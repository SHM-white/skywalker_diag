"""Tests for the offline classic CAN bus budget analyzer."""

import io
import json
import unittest
from contextlib import redirect_stdout
from unittest.mock import patch

if __package__:
    from .can_bus_budget import analyze_can_schedule, frame_bits_classic, main
else:
    from can_bus_budget import analyze_can_schedule, frame_bits_classic, main


TELEMETRY = [
    {"name": "chassis", "id": 512, "dlc": 8, "hz": 500},
    {"name": "gimbal", "id": 256, "dlc": 8, "hz": 1000},
]


class BusBudgetTests(unittest.TestCase):
    def test_frame_lengths(self):
        for extended, dlc, raw, stuffed in [
            (False, 0, 47, 55), (False, 8, 111, 135),
            (True, 0, 67, 80), (True, 8, 131, 160),
        ]:
            with self.subTest(extended=extended, dlc=dlc):
                self.assertEqual(frame_bits_classic(dlc, extended=extended,
                                                    worst_case_stuffing=False), raw)
                self.assertEqual(frame_bits_classic(dlc, extended=extended), stuffed)

    def test_healthy_schedule(self):
        report = analyze_can_schedule(TELEMETRY)
        self.assertEqual(report["total_utilization_pct"], 20.25)
        self.assertFalse(report["over_budget"])
        self.assertTrue(report["all_schedulable"])
        high, low = report["frames"]
        self.assertEqual(high["tx_ms"], 0.135)
        self.assertEqual(high["blocking_ms"], 0.135)
        self.assertEqual(low["deadline_ms"], 2)
        self.assertEqual(low["wcrt_ms"], 0.27)

    def test_priority_and_release_at_arbitration(self):
        frames = TELEMETRY + [{"name": "status", "id": 768, "dlc": 8, "hz": 100}]
        frames[1] = dict(frames[1], hz=4000)
        high, middle, low = analyze_can_schedule(frames, bitrate_bps=1_080_000)["frames"]
        # Blocking and one high-priority frame take exactly one high period.
        self.assertEqual(high["wcrt_ms"], 0.25)
        self.assertEqual(middle["wcrt_ms"], 0.5)
        self.assertLess(high["wcrt_ms"], low["wcrt_ms"])
        self.assertTrue(high["schedulable"])

    def test_overload(self):
        report = analyze_can_schedule(TELEMETRY, bitrate_bps=135_000)
        self.assertTrue(report["over_budget"])
        self.assertFalse(report["all_schedulable"])
        self.assertIsNone(report["frames"][1]["wcrt_ms"])

    def test_invalid_frames(self):
        for change in ({"id": 2048}, {"id": -1}, {"hz": 0}, {"hz": float("nan")},
                       {"dlc": 9}, {"extended": 1}, {"deadline_ms": -1}, {"name": ""}):
            with self.subTest(change=change), self.assertRaises(ValueError):
                analyze_can_schedule([dict(TELEMETRY[0], **change)])
        with self.assertRaises(ValueError):
            analyze_can_schedule([TELEMETRY[0]] * 2)

    def test_cli_json_and_exit_codes(self):
        for frames, limit, expected, over, schedulable in [
            (TELEMETRY, "20.25", 0, False, True),
            (TELEMETRY, "20", 1, True, True),
            ([dict(TELEMETRY[0], deadline_ms=0.1)], "70", 1, False, False),
        ]:
            output = io.StringIO()
            with patch("pathlib.Path.read_text", return_value=json.dumps(frames)), redirect_stdout(output):
                code = main(["--schedule", "schedule.json", "--max-util", limit, "--json"])
            self.assertEqual(code, expected)
            report = json.loads(output.getvalue())
            self.assertEqual(report["over_budget"], over)
            self.assertEqual(report["all_schedulable"], schedulable)


if __name__ == "__main__":
    unittest.main()
