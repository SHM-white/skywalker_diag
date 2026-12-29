import io
import json
import tempfile
import unittest
from contextlib import redirect_stderr, redirect_stdout
from pathlib import Path

if __package__:
    from . import sl2_inspect as inspector
else:
    import sl2_inspect as inspector


class RecordingTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.directory = self.root / "SL2_001"
        self.directory.mkdir()
        self.metadata = self.directory / "metadata.json"

    def write_metadata(self, **fields):
        data = {"transport": "serial", "baud_rate": 115200, **fields}
        self.metadata.write_text(json.dumps(data), encoding="utf-8-sig")
        return data

    def assert_findings(self, ok, *codes):
        record = inspector.inspect_recording(self.directory)
        self.assertIs(record["ok"], ok)
        self.assertCountEqual([f["code"] for f in record["findings"]], codes)
        for finding in record["findings"]:
            self.assertIn(finding["severity"], ("error", "warning"))
            self.assertTrue(finding["message"])
        return record

    def test_healthy_bom_recording(self):
        data = self.write_metadata(recording_timestamp="2026-01-01T12:00:00Z")
        (self.directory / "data.BIN").write_bytes(b"abc")
        record = self.assert_findings(True)
        self.assertEqual(record["recording_id"], "SL2_001")
        self.assertEqual(record["path"], str(self.directory))
        self.assertEqual(record["metadata"], data)
        self.assertEqual(record["file_count"], 2)
        self.assertEqual(record["total_bytes"], self.metadata.stat().st_size + 3)
        self.assertEqual(record["extensions"][".bin"], {"data.BIN": 3})

    def test_missing_metadata(self):
        (self.directory / "data.bin").write_bytes(b"abc")
        self.assert_findings(False, "missing_metadata")

    def test_malformed_json(self):
        self.metadata.write_text("{", encoding="utf-8")
        self.assert_findings(False, "malformed_metadata")

    def test_non_object_metadata(self):
        self.metadata.write_text("[]", encoding="utf-8")
        self.assert_findings(False, "invalid_metadata")

    def test_metadata_warnings(self):
        self.write_metadata(transport=" ", baud_rate=True, timestamp="yesterday")
        self.assert_findings(True, "invalid_source", "invalid_baud_rate", "invalid_timestamp")

    def test_metadata_aliases(self):
        self.metadata.write_text('{"Source":"serial","BaudRate":9600}', encoding="utf-8")
        self.assert_findings(True)

    def test_zero_byte_file(self):
        self.write_metadata()
        (self.directory / "empty.bin").touch()
        record = self.assert_findings(True, "zero_byte_file")
        self.assertIn("empty.bin", record["findings"][0]["message"])

    def test_empty_directory(self):
        self.assert_findings(False, "empty_directory", "missing_metadata")

    def test_missing_directory(self):
        self.directory.rmdir()
        self.assert_findings(False, "directory_error")

    def test_discovery(self):
        second = self.root / "SL2_002"
        second.mkdir()
        (self.root / "other").mkdir()
        (self.root / "SL2_file").touch()
        self.assertEqual(inspector.discover_recordings([self.root, self.directory]),
                         [self.directory, second])

    def test_formatters(self):
        records = [inspector.inspect_recording(self.directory)]
        self.assertEqual(json.loads(inspector.format_json(records)), records)
        markdown = inspector.format_markdown(records)
        self.assertIn("SL2_001", markdown)
        self.assertIn("missing_metadata", markdown)
        self.assertIn("ERROR", markdown)

    def run_cli(self, *args):
        output = io.StringIO()
        with redirect_stdout(output):
            status = inspector.main([str(self.root), *args])
        return status, output.getvalue()

    def test_cli_strict(self):
        self.assertEqual(self.run_cli()[0], 1)
        self.write_metadata()
        self.assertEqual(self.run_cli("--strict")[0], 0)
        (self.directory / "empty.bin").touch()
        self.assertEqual(self.run_cli()[0], 0)
        self.assertEqual(self.run_cli("--strict")[0], 1)

    def test_cli_reports(self):
        self.write_metadata()
        md = self.root / "report.md"
        js = self.root / "report.json"
        status, output = self.run_cli("--json", "--md-out", str(md), "--json-out", str(js))
        self.assertEqual(status, 0)
        self.assertEqual(js.read_text(encoding="utf-8"), output)
        self.assertEqual(md.read_text(encoding="utf-8"), inspector.format_markdown(json.loads(output)))

    def test_cli_preserves_recording(self):
        self.write_metadata()
        original = self.metadata.read_bytes()
        with redirect_stderr(io.StringIO()):
            self.assertEqual(self.run_cli("--json-out", str(self.metadata))[0], 1)
        self.assertEqual(self.metadata.read_bytes(), original)


if __name__ == "__main__":
    unittest.main()
