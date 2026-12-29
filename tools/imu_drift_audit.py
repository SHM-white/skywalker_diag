#!/usr/bin/env python3
"""Measure bias drift and overlapping Allan deviation of one stationary IMU channel."""

import argparse
import csv
import json
import math
import statistics
import sys
from itertools import accumulate
from pathlib import Path


def _series(samples):
    data = list(map(float, samples))
    if not data or not all(map(math.isfinite, data)):
        raise ValueError("expected a nonempty series of finite numbers")
    return data


def stationary_noise_stats(samples):
    """Return population statistics, including RMS about zero."""
    data = _series(samples)
    return {
        "mean": statistics.fmean(data),
        "std": statistics.pstdev(data),
        "rms": math.sqrt(statistics.fmean(x * x for x in data)),
        "peak_to_peak": max(data) - min(data),
    }


def fit_linear_drift(times_s, values):
    """Fit y = slope * t + intercept, using a mean-only fit for equal times."""
    times, data = _series(times_s), _series(values)
    if len(times) != len(data):
        raise ValueError("time and value counts differ")
    t0, y0 = statistics.mean(times), statistics.mean(data)
    dt = [t - t0 for t in times]
    dy = [y - y0 for y in data]
    sxx = math.fsum(t * t for t in dt)
    sxy = math.fsum(t * y for t, y in zip(dt, dy))
    slope = sxy / sxx if sxx else 0.0
    residuals = [y - slope * t for t, y in zip(dt, dy)]
    total = math.fsum(y * y for y in dy)
    error = math.fsum(r * r for r in residuals)
    return {
        "slope": slope,
        "intercept": y0 - slope * t0,
        "r_squared": 1.0 - error / total if total else 1.0,
        "residual_std": statistics.pstdev(residuals),
    }


def overlapping_allan_deviation(values, rate_hz, cluster_sizes=None):
    """Compare adjacent m-sample means at every possible starting index."""
    data = _series(values)
    if not math.isfinite(rate_hz) or rate_hz <= 0:
        raise ValueError("sample rate must be positive and finite")
    n = len(data)
    if cluster_sizes is None:
        cluster_sizes = (1 << k for k in range(n.bit_length()))
    # Remove a fixed offset to reduce cancellation in the prefix sums.
    sums = list(accumulate((x - data[0] for x in data), initial=0.0))
    points = []
    for m in cluster_sizes:
        if not isinstance(m, int) or m < 1:
            raise ValueError("cluster sizes must be positive integers")
        if 2 * m >= n:
            continue
        count = n - 2 * m + 1
        squares = math.fsum(
            ((sums[i + 2 * m] - 2 * sums[i + m] + sums[i]) / m) ** 2
            for i in range(count)
        )
        points.append({"m": m, "tau_s": m / rate_hz,
                       "sigma_adev": math.sqrt(squares / (2 * count))})
    return points


def analyze_imu_series(times_s, values, *, max_bias_drift=None, max_noise_rms=None):
    """Infer the average sample rate and check absolute slope and raw RMS."""
    times, data = _series(times_s), _series(values)
    if len(times) < 2 or any(b <= a for a, b in zip(times, times[1:])):
        raise ValueError("need at least two strictly increasing timestamps")
    rate = (len(times) - 1) / (times[-1] - times[0])
    drift = fit_linear_drift(times, data)
    noise = stationary_noise_stats(data)
    warnings = []
    for name, measured, limit in (
        ("bias_drift", abs(drift["slope"]), max_bias_drift),
        ("noise_rms", noise["rms"], max_noise_rms),
    ):
        if limit is not None:
            if not math.isfinite(limit) or limit < 0:
                raise ValueError(f"{name} limit must be finite and nonnegative")
            if measured > limit:
                warnings.append(name)
    return {
        "samples": len(data),
        "rate_hz": rate,
        "noise": noise,
        "drift": drift,
        "allan_deviation": overlapping_allan_deviation(data, rate),
        "passed": not warnings,
        "warnings": warnings,
    }


def _load_csv(args):
    rate = args.rate_hz
    if rate is not None and (not math.isfinite(rate) or rate <= 0):
        raise ValueError("--rate-hz must be positive and finite")
    times, values = [], []
    with open(args.csv, newline="", encoding="utf-8-sig") as stream:
        rows = csv.DictReader(stream, strict=True)
        fields = rows.fieldnames or []
        if args.value_col not in fields or len(fields) != len(set(fields)):
            raise ValueError("missing value column or duplicate CSV headers")
        has_time = args.time_col in fields
        if not has_time and rate is None:
            raise ValueError("missing time column, supply --rate-hz")
        for i, row in enumerate(rows):
            if None in row or None in row.values():
                raise ValueError(f"wrong field count on line {rows.line_num}")
            times.append(float(row[args.time_col]) if has_time else i / rate)
            values.append(float(row[args.value_col]))
    return times, values


def _format_report(result):
    lines = [
        "PASS" if result["passed"] else "WARN " + ", ".join(result["warnings"]),
        f"{result['samples']} samples at {result['rate_hz']:.8g} Hz",
    ]
    for key in ("noise", "drift"):
        lines.append(" ".join(f"{k}={v:.8g}" for k, v in result[key].items()))
    lines.append("tau_s sigma_adev")
    for point in result["allan_deviation"]:
        lines.append(f"{point['tau_s']:.8g} {point['sigma_adev']:.8g}")
    return "\n".join(lines) + "\n"


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--csv", required=True)
    parser.add_argument("--time-col", default="time_s")
    parser.add_argument("--value-col", default="value")
    parser.add_argument("--rate-hz", type=float, help="sample rate if time column is absent")
    parser.add_argument("--max-drift", type=float, help="maximum absolute slope per second")
    parser.add_argument("--max-rms", type=float, help="maximum RMS including bias")
    parser.add_argument("--json", action="store_true")
    parser.add_argument("--md-out", type=Path, metavar="PATH",
                        help="also save the text report to PATH, even with --json")
    args = parser.parse_args(argv)
    try:
        result = analyze_imu_series(
            *_load_csv(args), max_bias_drift=args.max_drift, max_noise_rms=args.max_rms
        )
        if args.md_out or not args.json:
            report = _format_report(result)
        if args.md_out:
            try:
                args.md_out.parent.mkdir(parents=True, exist_ok=True)
                args.md_out.write_text(report, encoding="utf-8")
            except OSError as exc:
                parser.error(f"--md-out: {exc}")
        if args.json:
            print(json.dumps(result, allow_nan=False))
        else:
            print(report, end="")
    except (OSError, ValueError, csv.Error, OverflowError) as exc:
        print(f"IMU audit failed: {exc}", file=sys.stderr)
        return 1
    return int(not result["passed"])


if __name__ == "__main__":
    sys.exit(main())
