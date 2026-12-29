"""Tests for the first-order motor winding model."""

import io
import json
import math
import unittest
from contextlib import redirect_stdout

if __package__:
    from . import motor_thermal_budget as thermal
else:
    import motor_thermal_budget as thermal


class MotorThermalBudgetTests(unittest.TestCase):
    model = dict(resistance_ohm=0.5, thermal_resistance_k_w=4.0,
                 thermal_capacitance_j_k=5.0)

    def test_constant_current_convergence(self):
        steady = 25 + 4**2 * 0.5 * 4
        previous = 25
        for seconds in (1, 10, 20, 100, 400):
            result = thermal.simulate_thermal_profile([4] * seconds, 1, **self.model)
            temp = result["final_c"]
            self.assertGreater(temp, previous)
            self.assertLess(temp, steady)
            self.assertAlmostEqual(temp, steady - (steady - 25) * math.exp(-seconds / 20))
            self.assertEqual(result["steady_state_c"], steady)
            previous = temp
        self.assertAlmostEqual(previous, steady, places=6)

    def test_zero_current(self):
        result = thermal.simulate_thermal_profile([0] * 50, 100, ambient_c=17, **self.model)
        for key in ("peak_c", "final_c", "steady_state_c"):
            self.assertEqual(result[key], 17)
        self.assertIsNone(result["time_to_derate_s"])
        self.assertIsNone(result["time_to_max_s"])
        self.assertFalse(result["derated"])
        self.assertFalse(result["overtemp"])

    def test_duty_cycle_rms(self):
        samples = thermal.duty_cycle_current_profile(8, 2, 0.35, 10)
        self.assertEqual(len(samples), 100)
        result = thermal.simulate_thermal_profile(samples, 0.1, **self.model)
        self.assertAlmostEqual(result["rms_current_a"], math.sqrt(0.35 * 8**2 + 0.65 * 2**2))

    def test_crossings_survive_cooling(self):
        result = thermal.simulate_thermal_profile([10, 0], 100, **self.model)
        self.assertAlmostEqual(result["time_to_derate_s"], 20 * math.log(200 / 125))
        self.assertAlmostEqual(result["time_to_max_s"], 20 * math.log(2))
        self.assertAlmostEqual(result["peak_c"], 225 - 200 * math.exp(-5))
        self.assertLess(result["final_c"], 100)
        self.assertTrue(result["derated"])
        self.assertTrue(result["overtemp"])

    def test_cli_exit_status(self):
        for current, expected in (("10", 1), ("1", 0)):
            output = io.StringIO()
            with redirect_stdout(output):
                status = thermal.main(["--peak-a", current, "--duration", "20",
                                       "--resistance", "0.5", "--r-th", "4",
                                       "--c-th", "5", "--json"])
            self.assertEqual(status, expected)
            self.assertEqual(json.loads(output.getvalue())["overtemp"], bool(expected))

    def test_invalid_parameters(self):
        for name in ("dt_s", *self.model):
            params = dict(self.model, dt_s=1)
            params[name] = -1
            with self.subTest(name=name), self.assertRaises(ValueError):
                thermal.simulate_thermal_profile([1], **params)
        for index in range(5):
            args = [8, 2, 0.5, 10, 0.1]
            args[index] = -1
            with self.subTest(index=index), self.assertRaises(ValueError):
                thermal.duty_cycle_current_profile(*args)


if __name__ == "__main__":
    unittest.main()
