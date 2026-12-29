#!/usr/bin/env python3
"""Unit tests for the offline telemetry anomaly report."""

import csv
import importlib.util
import io
import json
import tempfile
import unittest
from contextlib import redirect_stderr, redirect_stdout
from pathlib import Path


spec = importlib.util.spec_from_file_location(
    "telemetry_anomaly_report", Path(__file__).resolve().with_name("telemetry_anomaly_report.py")
)
reporter = importlib.util.module_from_spec(spec)
spec.loader.exec_module(reporter)


def report(name="run", **raw):
    return {
        "format": "skywalker.quality_report", "version": 1, "recording_id": name,
        "raw_rx": {
            "gap_ratio": 0.0, "crc_errors": 0, "malformed_frames": 0,
            "qos_first": {"tx_drops": 12}, "qos_last": {"tx_drops": 12}, **raw,
        },
        "summary": {},
        "channels": [{"name": "sample", "subscribed_hz": 100, "actual_hz": 98,
                      "p50_ms": 10, "p99_ms": 12}],
    }


class ScoringTests(unittest.TestCase):
    def test_healthy(self):
        item = reporter.detect_anomalies(report())
        self.assertEqual(item["recording_id"], "run")
        self.assertEqual((item["score"], item["grade"], item["anomalies"]), (100, "PASS", []))
        self.assertEqual(item["channel_summaries"], [
            {"name": "sample", "rate_ratio": 0.98, "p99_mult": 1.2, "burst_ratio": 1.2}
        ])

    def test_all_anomalies_and_score_floor(self):
        data = report(gap_ratio=0.06, crc_errors=2, malformed_frames=5, qos_last={"tx_drops": 15})
        data["channels"][0].update(actual_hz=0, p99_ms=40)
        item = reporter.detect_anomalies(data)
        self.assertEqual((item["score"], item["grade"]), (0, "FAIL"))
        by_code = {a["code"]: a for a in item["anomalies"]}
        self.assertEqual({code: a["severity"] for code, a in by_code.items()}, {
            "GAP_RATIO_HIGH": "critical", "CRC_ERRORS": "critical",
            "MALFORMED_FRAMES": "critical", "QOS_DROP_SPIKE": "major",
            "CHANNEL_RATE_LOW": "major", "CHANNEL_P99_HIGH": "major",
            "CHANNEL_BURST_HIGH": "minor",
        })
        self.assertEqual(by_code["QOS_DROP_SPIKE"]["value"], 3)
        self.assertEqual(by_code["CHANNEL_RATE_LOW"]["value"], 0)
        for anomaly in item["anomalies"]:
            self.assertEqual(set(anomaly), {"code", "severity", "metric", "value", "threshold", "message"})

    def test_penalties_and_grades(self):
        for raw, score, grade in [
            ({"gap_ratio": 0.05}, 85, "PASS"),
            ({"malformed_frames": 1}, 85, "PASS"),
            ({"crc_errors": 1}, 75, "WARN"),
            ({"crc_errors": 1, "gap_ratio": 0.02}, 60, "WARN"),
            ({"crc_errors": 1, "gap_ratio": 0.06}, 50, "FAIL"),
        ]:
            with self.subTest(raw=raw):
                item = reporter.detect_anomalies(report(**raw))
                self.assertEqual((item["score"], item["grade"]), (score, grade))
        data = report()
        data["channels"][0]["p50_ms"] = 3
        self.assertEqual(reporter.detect_anomalies(data)["score"], 92)

    def test_thresholds_and_unavailable_measurements(self):
        data = report(gap_ratio=0.01, qos_first=None)
        data["channels"] = [
            {"name": "a", "subscribed_hz": 100, "effective_hz": 85, "p99_ms": 25, "p50_ms": 0},
            {"name": "b", "subscribed_hz": 0, "p99_ms": 15, "p50_ms": 5},
        ]
        item = reporter.detect_anomalies(data)
        self.assertEqual(item["anomalies"], [])
        first, second = item["channel_summaries"]
        self.assertEqual(first["rate_ratio"], 0.85)
        self.assertIsNone(first["burst_ratio"])
        self.assertIsNone(second["rate_ratio"])
        self.assertIsNone(second["p99_mult"])
        self.assertEqual(item["p99_mult"], 2.5)
        stricter = reporter.detect_anomalies(data, {"min_rate_ratio": 0.9})
        self.assertEqual([a["code"] for a in stricter["anomalies"]], ["CHANNEL_RATE_LOW"])

    def test_compare_by_id(self):
        healthy = report("better")
        poor = report("worse", gap_ratio=0.02)
        poor["channels"][0]["p99_ms"] = 30
        current = [reporter.detect_anomalies(r) for r in [healthy, poor, report("new")]]
        baseline = [reporter.detect_anomalies({**poor, "recording_id": "better"}),
                    reporter.detect_anomalies(report("worse"))]
        comparison = reporter.compare_against_baseline(current, baseline[::-1])
        self.assertEqual(comparison["regressions"], ["worse"])
        self.assertEqual(comparison["deltas"], [
            {"recording_id": "better", "score_delta": 30, "gap_pct_delta": -2, "p99_mult_delta": -1.8},
            {"recording_id": "worse", "score_delta": -30, "gap_pct_delta": 2, "p99_mult_delta": 1.8},
        ])

    def test_formatters(self):
        items = [reporter.detect_anomalies(report(name, crc_errors=1))
                 for name in ["a|b", '=SUM(1,2)', " @formula", "+1", "-1", "\tvalue"]]
        comparison = reporter.compare_against_baseline(items, items)
        markdown = reporter.format_markdown(items, comparison)
        self.assertIn(r"a\|b", markdown)
        self.assertIn("CRC_ERRORS", markdown)
        self.assertIn("Changes from baseline", markdown)
        rows = list(csv.reader(io.StringIO(reporter.format_csv(items))))
        self.assertEqual(rows[0], ["recording_id", "score", "grade", "gap_pct", "p99_mult", "anomalies"])
        self.assertEqual(len(rows), len(items) + 1)
        self.assertEqual(rows[1][0], "a|b")
        for row, item in zip(rows[2:], items[1:]):
            self.assertEqual(row[0], "'" + item["recording_id"])
        self.assertEqual(json.loads(reporter.format_json(items, comparison)),
                         {"recordings": items, "comparison": comparison})


class FileTests(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name)

    def write(self, filename, data):
        path = self.root / filename
        path.write_text(json.dumps(data), encoding="utf-8")
        return path

    def cli(self, *args):
        with redirect_stdout(io.StringIO()), redirect_stderr(io.StringIO()):
            return reporter.main(list(map(str, args)))

    def test_input_shapes(self):
        data = report()
        expected = [reporter.detect_anomalies(data)]
        for value in [data, [data], {"recordings": [dict(data, flags=[], gap_pct=0)]}]:
            with self.subTest(value=value):
                path = self.write("input.json", value)
                self.assertEqual(reporter.load_reports(path), expected)
        del data["recording_id"]
        self.assertEqual(reporter.load_reports(self.write("sample.json", data))[0]["recording_id"],
                         "sample")

    def test_cli_outputs_and_exit_status(self):
        self.write("a.json", report("a"))
        failed = self.write("b.json", report("b", gap_ratio=0.07, crc_errors=1))
        baseline = self.write("baseline.json", {"recordings": [report("a"), report("b")]})
        md, output, table = (self.root / name for name in ("report.md", "report.json", "report.csv"))
        status = self.cli(self.root, "--baseline", baseline, "--md-out", md,
                          "--json-out", output, "--csv-out", table, "--strict")
        self.assertEqual(status, 1)
        result = json.loads(output.read_text(encoding="utf-8"))
        self.assertEqual(result["comparison"]["regressions"], ["b"])
        self.assertEqual([item["score"] for item in result["recordings"]], [100, 50])
        self.assertIn("FAIL", md.read_text(encoding="utf-8"))
        with table.open(encoding="utf-8", newline="") as stream:
            self.assertEqual(len(list(csv.reader(stream))), 3)
        self.assertEqual(self.cli(failed, "--min-score", 50), 0)
        self.assertEqual(self.cli(failed, "--min-score", 51), 1)
        self.assertEqual(self.cli(baseline, "--baseline", output, "--strict"), 0)

    def test_cli_overrides_and_argument_error(self):
        path = self.write("input.json", report())
        self.assertEqual(self.cli(path, "--strict", "--min-score", 100), 0)
        self.assertEqual(self.cli(path, "--max-gap-pct", 0, "--min-rate-ratio", 1,
                                  "--max-p99-mult", 1, "--max-burst-ratio", 1,
                                  "--min-score", 63), 1)
        with self.assertRaises(SystemExit) as error:
            self.cli(path, "--max-gap-pct", -1)
        self.assertEqual(error.exception.code, 2)


if __name__ == "__main__":
    unittest.main()
