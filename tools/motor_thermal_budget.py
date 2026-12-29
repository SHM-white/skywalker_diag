#!/usr/bin/env python3
"""Estimate winding temperature from uniformly spaced motor current samples."""

import argparse
import json
import math
from pathlib import Path


def simulate_thermal_profile(current_samples_a, dt_s, *, resistance_ohm,
                             thermal_resistance_k_w, thermal_capacitance_j_k,
                             ambient_c=25.0, derate_c=100.0, max_c=125.0):
    """Start at ambient and hold each signed current constant for dt_s."""
    parameters = (dt_s, resistance_ohm, thermal_resistance_k_w, thermal_capacitance_j_k)
    if not all(math.isfinite(x) and x > 0 for x in parameters):
        raise ValueError("time step, resistances and capacitance must be finite and positive")
    if not all(map(math.isfinite, (ambient_c, derate_c, max_c))) or derate_c > max_c:
        raise ValueError("temperatures must be finite with derate_c <= max_c")

    tau = thermal_resistance_k_w * thermal_capacitance_j_k
    gain = resistance_ohm * thermal_resistance_k_w
    step = -math.expm1(-dt_s / tau)
    temp = peak = ambient_c
    derate_time = 0.0 if temp >= derate_c else None
    max_time = 0.0 if temp >= max_c else None
    sum_sq = 0.0
    count = 0

    def crossing_time(limit):
        # Invert the exponential within the first sample reaching this limit.
        fraction = (limit - temp) / rise
        offset = -tau * math.log1p(-fraction) if fraction < 1 else dt_s
        return (count - 1) * dt_s + min(offset, dt_s)

    for count, current in enumerate(current_samples_a, 1):
        if not math.isfinite(current):
            raise ValueError("current samples must be finite")
        square = current * current
        sum_sq += square
        rise = ambient_c + square * gain - temp
        next_temp = temp + rise * step
        if derate_time is None and next_temp >= derate_c:
            derate_time = crossing_time(derate_c)
        if max_time is None and next_temp >= max_c:
            max_time = crossing_time(max_c)
        temp = next_temp
        peak = max(peak, temp)

    if not count:
        raise ValueError("at least one current sample is required")
    mean_sq = sum_sq / count
    return {
        "peak_c": peak,
        "final_c": temp,
        "time_to_derate_s": derate_time,
        "time_to_max_s": max_time,
        "rms_current_a": math.sqrt(mean_sq),
        "steady_state_c": ambient_c + mean_sq * gain,
        "derated": derate_time is not None,
        "overtemp": max_time is not None,
    }


def duty_cycle_current_profile(peak_a, idle_a, duty_ratio, duration_s, dt_s=0.1):
    """Spread peak samples evenly, rounding duration and on-time to whole samples."""
    if not all(math.isfinite(x) and x >= 0 for x in (peak_a, idle_a)):
        raise ValueError("peak and idle currents must be finite and nonnegative")
    if not 0 <= duty_ratio <= 1:
        raise ValueError("duty ratio must be between 0 and 1")
    if not all(math.isfinite(x) and x > 0 for x in (duration_s, dt_s)):
        raise ValueError("duration and time step must be finite and positive")
    count = max(1, round(duration_s / dt_s))
    active = round(count * duty_ratio)
    return [peak_a if i * active % count < active else idle_a for i in range(count)]


def format_markdown(result):
    lines = ["# Motor Thermal Budget", "", "| Metric | Value |", "| --- | ---: |"]
    for key, value in result.items():
        if value is None:
            value = "Not reached"
        lines.append(f"| `{key}` | {value} |")
    return "\n".join(lines) + "\n"


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--peak-a", type=float, required=True)
    parser.add_argument("--idle-a", type=float, default=0.0)
    parser.add_argument("--duty", type=float, default=1.0, help="peak fraction (0 to 1)")
    parser.add_argument("--duration", type=float, required=True, help="seconds")
    parser.add_argument("--resistance", type=float, required=True, help="winding ohms")
    parser.add_argument("--r-th", type=float, required=True, help="K/W")
    parser.add_argument("--c-th", type=float, required=True, help="J/K")
    parser.add_argument("--ambient", type=float, default=25.0)
    parser.add_argument("--derate", type=float, default=100.0)
    parser.add_argument("--max-temp", type=float, default=125.0)
    parser.add_argument("--json", action="store_true")
    parser.add_argument("--md-out", type=Path, metavar="PATH",
                        help="also write a UTF-8 Markdown report to PATH")
    args = parser.parse_args(argv)
    dt_s = 0.1
    try:
        samples = duty_cycle_current_profile(
            args.peak_a, args.idle_a, args.duty, args.duration, dt_s)
        result = simulate_thermal_profile(
            samples, dt_s, resistance_ohm=args.resistance,
            thermal_resistance_k_w=args.r_th, thermal_capacitance_j_k=args.c_th,
            ambient_c=args.ambient, derate_c=args.derate, max_c=args.max_temp)
        if args.md_out is not None:
            args.md_out.parent.mkdir(parents=True, exist_ok=True)
            args.md_out.write_text(format_markdown(result), encoding="utf-8")
    except (ValueError, OSError) as exc:
        parser.error(str(exc))
    if args.json:
        print(json.dumps(result))
    else:
        for key, value in result.items():
            print(f"{key} = {value}")
    return int(result["overtemp"])


if __name__ == "__main__":
    raise SystemExit(main())
