"""Tests for the standalone IMU drift audit."""

import io
import json
import math
import random
import unittest
from contextlib import redirect_stderr, redirect_stdout
from unittest.mock import patch

if __package__:
    from . import imu_drift_audit as audit
else:
    import imu_drift_audit as audit


class ImuStatsTests(unittest.TestCase):
    def test_constant(self):
        data = [-3.0] * 16
        self.assertEqual(audit.stationary_noise_stats(data), {
            "mean": -3.0, "std": 0.0, "rms": 3.0, "peak_to_peak": 0.0,
        })
        points = audit.overlapping_allan_deviation(data, 8)
        self.assertEqual([p["m"] for p in points], [1, 2, 4])
        self.assertTrue(all(p["sigma_adev"] == 0 for p in points))

    def test_linear_ramp(self):
        times = list(range(10, 30))
        fit = audit.fit_linear_drift(times, [-2.5 * t + 7 for t in times])
        self.assertEqual(fit["slope"], -2.5)
        self.assertEqual(fit["intercept"], 7)
        self.assertEqual(fit["r_squared"], 1.0)
        self.assertEqual(fit["residual_std"], 0.0)

    def test_equal_times(self):
        fit = audit.fit_linear_drift([0.1] * 3, [1, 2, 3])
        self.assertEqual(fit["slope"], 0)
        self.assertEqual(fit["intercept"], 2)
        self.assertEqual(fit["r_squared"], 0)

    def test_overlapping_windows(self):
        # For m=2, the differences of adjacent means are 1 and 3.
        points = audit.overlapping_allan_deviation([0, 0, 0, 2, 4], 4, [2])
        self.assertEqual(points[0]["tau_s"], 0.5)
        self.assertAlmostEqual(points[0]["sigma_adev"], math.sqrt(2.5))

    def test_white_noise(self):
        rng = random.Random(42)
        data = [rng.gauss(0, 1) for _ in range(32768)]
        points = audit.overlapping_allan_deviation(data, 100, [1, 4, 16, 64])
        self.assertEqual(len(points), 4)
        for point in points:
            expected = 1 / math.sqrt(100 * point["tau_s"])
            self.assertAlmostEqual(point["sigma_adev"] / expected, 1, delta=0.15)


class ImuCliTests(unittest.TestCase):
    def run_cli(self, csv_text, *args):
        out, err = io.StringIO(), io.StringIO()
        with patch("builtins.open", return_value=io.StringIO(csv_text)), \
                redirect_stdout(out), redirect_stderr(err):
            code = audit.main(["--csv", "imu.csv", "--json", *args])
        return code, out.getvalue(), err.getvalue()

    def test_thresholds(self):
        data = "sec,gyro\n0,2\n0.5,1\n1,0\n"
        cols = ["--time-col", "sec", "--value-col", "gyro"]
        for drift, rms, warnings in (
            ("2", "2", []),
            ("1", "2", ["bias_drift"]),
            ("2", "1", ["noise_rms"]),
        ):
            with self.subTest(drift=drift, rms=rms):
                code, out, err = self.run_cli(
                    data, *cols, "--max-drift", drift, "--max-rms", rms
                )
                self.assertEqual(code, int(bool(warnings)), err)
                report = json.loads(out)
                self.assertEqual(report["rate_hz"], 2)
                self.assertEqual(report["passed"], not warnings)
                self.assertEqual(report["warnings"], warnings)

    def test_rate_fallback(self):
        code, out, err = self.run_cli("value\n0\n1\n2\n", "--rate-hz", "10")
        self.assertEqual(code, 0, err)
        self.assertAlmostEqual(json.loads(out)["drift"]["slope"], 10)

    def test_invalid_csv(self):
        for data in ("", "time_s,value\n0,1\n1,bad\n", "time_s,value\n0,1\n0,2\n"):
            with self.subTest(data=data):
                code, out, err = self.run_cli(data)
                self.assertEqual(code, 1)
                self.assertEqual(out, "")
                self.assertTrue(err)


if __name__ == "__main__":
    unittest.main()
