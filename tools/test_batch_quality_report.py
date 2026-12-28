import importlib.util
import io
import json
import subprocess
import sys
import unittest
from pathlib import Path
from tempfile import TemporaryDirectory
from unittest.mock import patch


spec = importlib.util.spec_from_file_location(
    "batch_quality_report", Path(__file__).resolve().with_name("batch_quality_report.py")
)
quality = importlib.util.module_from_spec(spec)
spec.loader.exec_module(quality)

THRESHOLDS = {"max_gap_pct": 1.0, "max_p99_mult": 2.5}


class QualityReportTests(unittest.TestCase):
    def setUp(self):
        temp = TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.directory = Path(temp.name) / "SL2_sample"
        self.directory.mkdir()

    def test_metadata(self):
        path = self.directory / "metadata.json"
        for data in (
            {"SoUrCe": "serial", "transport": "other", "BAUD_RATE": 115200},
            {"TrAnSpOrT": "serial", "Baud-Rate": 115200},
        ):
            with self.subTest(data=data):
                path.write_text(json.dumps(data), encoding="utf-8")
                self.assertEqual(quality.metadata(self.directory),
                                 {"source": "serial", "baud_rate": 115200})

    def test_missing_or_malformed_metadata(self):
        self.assertEqual(quality.metadata(self.directory), {})
        (self.directory / "metadata.json").write_text("{", encoding="utf-8")
        self.assertEqual(quality.metadata(self.directory), {})

    def test_qos_delta(self):
        raw = {"qos_first": {"drops": 0}, "qos_last": {"drops": 3}}
        self.assertEqual(quality.qos_delta(raw, "drops"), 3)
        self.assertIsNone(quality.qos_delta(raw, "unknown"))
        self.assertIsNone(quality.qos_delta({"qos_first": {"drops": 2}}, "drops"))

    def test_p99_multiple(self):
        self.assertEqual(quality.p99_multiple({"subscribed_hz": 50, "p99_ms": 30}), 1.5)
        for channel in ({"p99_ms": 30}, {"subscribed_hz": 0, "p99_ms": 30},
                        {"subscribed_hz": 50}):
            with self.subTest(channel=channel):
                self.assertIsNone(quality.p99_multiple(channel))

    def analyze_sample(self, thresholds=THRESHOLDS):
        report = {
            "format": "skywalker.quality_report", "version": 1,
            "raw_rx": {"gap_ratio": 0.02, "crc_errors": 0, "malformed_frames": 0},
            "summary": {"worst_channel": "position", "worst_p99_ms": 30},
            "channels": [{"name": "position", "subscribed_hz": 100, "p99_ms": 30}],
        }
        result = subprocess.CompletedProcess([], 0, stdout=json.dumps(report))
        with patch.object(quality.subprocess, "run", return_value=result):
            return quality.analyze(self.directory, Path("analyzer"), thresholds)

    def test_analyze_thresholds(self):
        row = self.analyze_sample()
        self.assertEqual(row["recording_id"], "SL2_sample")
        self.assertEqual(row["gap_pct"], 2.0)
        self.assertEqual(row["p99_mult"], 3.0)
        self.assertEqual(row["flags"], ["High gap %", "High P99 (3.00×)"])
        at_limit = self.analyze_sample({"max_gap_pct": 2, "max_p99_mult": 3})
        self.assertEqual(at_limit["flags"], [])

    def test_analyzer_failure(self):
        result = subprocess.CompletedProcess([], 7, stderr="bad recording\n")
        with patch.object(quality.subprocess, "run", return_value=result):
            row = quality.analyze(self.directory, Path("analyzer"), THRESHOLDS)
        self.assertEqual(row["error"], "Analyzer exited with 7 bad recording")
        self.assertEqual(row["flags"], [])

    def test_batch_markdown(self):
        error = {"recording_id": "SL2_bad", "error": "bad\nrecording"}
        markdown = quality.batch_markdown({
            "generated_at": "2026-01-01T00:00:00Z", "recordings_root": "samples",
            "thresholds": THRESHOLDS, "count": 2, "recordings": [self.analyze_sample(), error],
        })
        self.assertIn("| SL2_sample |", markdown)
        self.assertIn("**SL2_sample** — High gap %, High P99 (3.00×)", markdown)
        self.assertIn("P99 3× period", markdown)
        self.assertIn("## Analysis errors\n\n- **SL2_bad** — bad recording", markdown)

    def test_diff_markdown(self):
        before = self.directory / "before.json"
        after = self.directory / "after.json"
        row = self.analyze_sample()
        failed = {"recording_id": "SL2_bad", "error": "failed"}
        updated = {**row, "gap_pct": 1, "qos_tx_drop_delta": 4}
        before.write_text(json.dumps({"recordings": [row, failed]}), encoding="utf-8")
        after.write_text(json.dumps({"recordings": [updated]}), encoding="utf-8")
        markdown = quality.diff_markdown(before, after)
        self.assertIn("(1 analyzed, 1 failed)", markdown)
        self.assertIn("| mean_gap_pct | 2 | 1 | -1 |", markdown)
        self.assertIn("| SL2_sample | gap_pct | 2 | 1 | -1 |", markdown)
        self.assertIn("| SL2_sample | tx_drops | — | 4 | — |", markdown)

    def test_cli_argument_errors(self):
        diff = ["--diff", "before.json", "after.json"]
        for args, message in (
            (["samples", *diff], "--diff cannot be combined"),
            ([*diff, "--json-out", "out.json"], "--diff cannot be combined"),
            ([], "provide recordings_root or --diff BEFORE AFTER"),
        ):
            with self.subTest(args=args), patch.object(sys, "argv", ["report", *args]):
                with patch.object(sys, "stderr", io.StringIO()) as stderr:
                    with self.assertRaises(SystemExit) as raised:
                        quality.main()
                self.assertEqual(raised.exception.code, 2)
                self.assertIn(message, stderr.getvalue())


if __name__ == "__main__":
    unittest.main()
