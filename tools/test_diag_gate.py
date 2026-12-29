"""Exercise the gate CLI from outside the repository."""

import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path


GATE = Path(__file__).resolve().with_name("diag_gate.py")


class DiagnosticGateTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.recording = self.root / "SL2_demo"
        self.recording.mkdir()
        self.metadata = self.recording / "metadata.json"
        self.metadata.write_text('{"source":"fixture","baud_rate":115200}', encoding="utf-8")
        self.data = self.recording / "data.bin"
        self.data.write_bytes(b"sample")
        self.quality = self.root / "quality.json"
        self.report = {
            "format": "skywalker.quality_report", "version": 1,
            "recording_id": self.recording.name,
            "raw_rx": {"gap_ratio": 0, "malformed_frames": 0, "crc_errors": 0},
            "channels": [{"name": "sample", "subscribed_hz": 10, "actual_hz": 10}],
        }
        self.save_report(self.report)

    def save_report(self, report):
        self.quality.write_text(json.dumps(report), encoding="utf-8")

    def run_gate(self, *args, expected=0):
        proc = subprocess.run(
            [sys.executable, "-B", GATE, *args], cwd=self.root,
            capture_output=True, encoding="utf-8",
        )
        self.assertEqual(proc.returncode, expected, proc.stderr or proc.stdout)
        return proc.stdout

    def test_all_checks_and_outputs(self):
        md = self.root / "gate.md"
        output = self.root / "gate.json"
        stdout = self.run_gate("--run-sirin-self-test", "--recordings", self.root,
                               "--quality-reports", self.quality, "--json",
                               "--md-out", md, "--json-out", output)
        result = json.loads(stdout)
        self.assertEqual(result["status"], "PASS")
        self.assertEqual((result["error_count"], result["warning_count"]), (0, 0))
        self.assertEqual(set(result["sections"]), {"sirin_self_test", "recordings", "quality_reports"})
        self.assertEqual(output.read_text(encoding="utf-8"), stdout)
        markdown = md.read_text(encoding="utf-8")
        self.assertIn("PASS", markdown)
        self.assertIn(self.recording.name, markdown)

    def test_empty_file_strict_only_changes_exit_code(self):
        self.data.write_bytes(b"")
        args = ("--recordings", self.recording, "--json")
        stdout = self.run_gate(*args)
        result = json.loads(stdout)
        self.assertEqual(result["status"], "WARN")
        self.assertEqual((result["error_count"], result["warning_count"]), (0, 1))
        self.assertIn("zero_byte_file", stdout)
        self.assertEqual(self.run_gate(*args, "--strict", expected=1), stdout)

    def test_invalid_metadata(self):
        self.metadata.write_text("{", encoding="utf-8")
        for code in ("malformed_metadata", "missing_metadata"):
            with self.subTest(code=code):
                if code == "missing_metadata":
                    self.metadata.unlink()
                stdout = self.run_gate("--recordings", self.recording, "--json", expected=1)
                self.assertEqual(json.loads(stdout)["status"], "FAIL")
                self.assertIn(code, stdout)

    def test_crc_fails_even_when_grade_is_warn(self):
        self.report["raw_rx"]["crc_errors"] = 1
        self.save_report({"recordings": [self.report]})
        stdout = self.run_gate("--quality-reports", self.quality, "--json", expected=1)
        result = json.loads(stdout)
        self.assertEqual(result["status"], "FAIL")
        self.assertEqual(result["error_count"], 1)
        self.assertIn("CRC_ERRORS", stdout)

    def test_minimum_score(self):
        self.report["raw_rx"]["gap_ratio"] = 0.02
        self.save_report(self.report)
        args = ("--quality-reports", self.quality, "--min-score")
        self.assertIn("WARN", self.run_gate(*args, "85"))
        self.assertIn("FAIL", self.run_gate(*args, "86", expected=1))

    def test_inputs_are_read_only(self):
        for flag, source, target in (("--recordings", self.recording, self.metadata),
                                     ("--quality-reports", self.quality, self.quality)):
            with self.subTest(target=target):
                original = target.read_bytes()
                self.run_gate(flag, source, "--json-out", target, expected=1)
                self.assertEqual(target.read_bytes(), original)


if __name__ == "__main__":
    unittest.main()
