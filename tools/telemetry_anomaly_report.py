#!/usr/bin/env python3
"""Score saved telemetry quality reports and compare recordings against a baseline."""

import argparse
import csv
import io
import json
import math
import sys
from pathlib import Path


DEFAULT_THRESHOLDS = {
    "max_gap_pct": 1.0,
    "max_p99_mult": 2.5,
    "max_crc_errors": 0,
    "max_malformed_frames": 0,
    "min_rate_ratio": 0.85,
    "max_qos_drop": 0,
    "max_burst_ratio": 3.0,
}
PENALTIES = {"critical": 25, "major": 15, "minor": 8}
CRITICAL_MALFORMED_FRAMES = 5


def channel_summary(channel):
    hz = channel.get("subscribed_hz")
    actual = channel.get("actual_hz")
    if actual is None:
        actual = channel.get("effective_hz")
    p50, p99 = channel.get("p50_ms"), channel.get("p99_ms")
    subscribed = hz is not None and hz > 0
    return {
        "name": channel.get("name"),
        "rate_ratio": actual / hz if subscribed and actual is not None else None,
        "p99_mult": p99 / (1000.0 / hz) if subscribed and p99 is not None else None,
        "burst_ratio": p99 / p50 if p99 is not None and p50 and p50 > 0 else None,
    }


def detect_anomalies(report, thresholds=None):
    limits = {**DEFAULT_THRESHOLDS, **(thresholds or {})}
    raw = report["raw_rx"]
    gap = raw["gap_ratio"] * 100.0
    malformed = raw["malformed_frames"]
    first = (raw.get("qos_first") or {}).get("tx_drops")
    last = (raw.get("qos_last") or {}).get("tx_drops")
    drops = report.get("qos_tx_drop_delta")
    if first is not None and last is not None:
        drops = last - first
    anomalies = []

    def check(code, severity, metric, value, limit, channel=None):
        threshold = limits[limit]
        minimum = limit.startswith("min_")
        if value is None or (value >= threshold if minimum else value <= threshold):
            return
        label = f"{channel} " if channel is not None else ""
        relation = "below" if minimum else "above"
        anomalies.append({
            "code": code, "severity": severity, "metric": metric,
            "value": value, "threshold": threshold,
            "message": f"{label}{metric} {value:.5g} is {relation} {threshold:g}",
        })

    check("GAP_RATIO_HIGH", "critical" if gap > 5 else "major",
          "gap_pct", gap, "max_gap_pct")
    check("CRC_ERRORS", "critical", "crc_errors", raw["crc_errors"], "max_crc_errors")
    check("MALFORMED_FRAMES", "critical" if malformed >= CRITICAL_MALFORMED_FRAMES else "major",
          "malformed_frames", malformed, "max_malformed_frames")
    check("QOS_DROP_SPIKE", "major", "qos_tx_drop_delta", drops, "max_qos_drop")

    channels = [channel_summary(channel) for channel in report["channels"]]
    for index, row in enumerate(channels):
        name = row["name"] or f"Channel {index + 1}"
        check("CHANNEL_RATE_LOW", "major", "rate_ratio", row["rate_ratio"], "min_rate_ratio", name)
        check("CHANNEL_P99_HIGH", "major", "p99_mult", row["p99_mult"], "max_p99_mult", name)
        check("CHANNEL_BURST_HIGH", "minor", "burst_ratio", row["burst_ratio"], "max_burst_ratio", name)

    score = max(0, 100 - sum(PENALTIES[a["severity"]] for a in anomalies))
    critical = any(a["severity"] == "critical" for a in anomalies)
    grade = "PASS" if score >= 85 and not critical else "WARN" if score >= 60 else "FAIL"
    return {
        "recording_id": report.get("recording_id", "unknown"),
        "score": score, "grade": grade, "anomalies": anomalies,
        "channel_summaries": channels, "gap_pct": gap,
        "p99_mult": max((c["p99_mult"] for c in channels if c["p99_mult"] is not None),
                        default=report.get("p99_mult")),
    }


def compare_against_baseline(current_items, baseline_items):
    """Compare matching IDs. Positive gap or worst P99 changes indicate regression."""
    baseline = {item["recording_id"]: item for item in baseline_items}
    deltas, regressions = [], []
    for item in current_items:
        name = item["recording_id"]
        if name not in baseline:
            continue
        old = baseline[name]
        delta = {"recording_id": name}
        for key in ("score", "gap_pct", "p99_mult"):
            before, after = old.get(key), item.get(key)
            delta[key + "_delta"] = after - before if None not in (before, after) else None
        deltas.append(delta)
        if (delta["score_delta"] < 0 or (delta["gap_pct_delta"] or 0) > 0
                or (delta["p99_mult_delta"] or 0) > 0):
            regressions.append(name)
    return {"deltas": deltas, "regressions": regressions}


def format_markdown(items, comparison=None):
    def cell(value):
        if value is None:
            return "—"
        if isinstance(value, float):
            return format(value, ".5g")
        return str(value).replace("\\", "\\\\").replace("|", "\\|").replace("\n", " ").replace("\r", " ")

    def row(*values):
        return "| " + " | ".join(map(cell, values)) + " |"

    lines = ["# Telemetry anomaly report", "",
             row("Recording ID", "Score", "Grade", "Gap %", "Worst P99 × period", "Anomalies"),
             row(*(["---"] * 6))]
    for item in items:
        details = "<br>".join(f"{a['code']} ({a['severity']}) {a['message']}"
                              for a in item["anomalies"])
        lines.append(row(item["recording_id"], item["score"], item["grade"],
                         item["gap_pct"], item["p99_mult"], details or "—"))
    if comparison is not None:
        lines.extend(["", "## Changes from baseline", "",
                      row("Recording ID", "Δ Score", "Δ Gap (pp)", "Δ P99 × period", "Regression"),
                      row(*(["---"] * 5))])
        regressions = set(comparison["regressions"])
        for delta in comparison["deltas"]:
            name = delta["recording_id"]
            lines.append(row(name, delta["score_delta"], delta["gap_pct_delta"],
                             delta["p99_mult_delta"], "Yes" if name in regressions else "No"))
    return "\n".join(lines) + "\n"


def format_csv(items):
    output = io.StringIO(newline="")
    writer = csv.writer(output)
    writer.writerow(["recording_id", "score", "grade", "gap_pct", "p99_mult", "anomalies"])
    for item in items:
        name = str(item["recording_id"])
        if name.startswith(("\t", "\r", "\n")) or name.lstrip().startswith(("=", "+", "-", "@")):
            name = "'" + name
        writer.writerow([name, item["score"], item["grade"], item["gap_pct"], item["p99_mult"],
                         ", ".join(a["code"] for a in item["anomalies"])])
    return output.getvalue()


def format_json(items, comparison=None):
    result = {"recordings": items}
    if comparison is not None:
        result["comparison"] = comparison
    return json.dumps(result, ensure_ascii=False, indent=2, allow_nan=False) + "\n"


def load_reports(path, thresholds=None, *, baseline=False):
    path = Path(path)
    data = json.loads(path.read_text(encoding="utf-8-sig"))
    if isinstance(data, dict):
        data = data.get("recordings", [data])
    if not isinstance(data, list) or not data:
        raise ValueError(f"{path} must contain one or more reports")
    items = []
    for index, report in enumerate(data, 1):
        if not isinstance(report, dict):
            raise ValueError(f"{path} has an invalid report at position {index}")
        if baseline and "score" in report and "channel_summaries" in report:
            items.append(report)
            continue
        name = report.get("recording_id") or (path.stem if len(data) == 1 else f"{path.stem}-{index}")
        if "error" in report:
            raise ValueError(f"{name} analysis failed: {report['error']}")
        if (report.get("format") != "skywalker.quality_report" or report.get("version") != 1
                or not isinstance(report.get("channels"), list)):
            raise ValueError(f"{name} is not a skywalker.quality_report v1 report")
        items.append(detect_anomalies({**report, "recording_id": name}, thresholds))
    return items


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("inputs", nargs="+", type=Path)
    parser.add_argument("--baseline", type=Path)
    parser.add_argument("--md-out", type=Path, metavar="PATH",
                        help="Also save the Markdown report to PATH")
    parser.add_argument("--json-out", type=Path)
    parser.add_argument("--csv-out", type=Path)
    parser.add_argument("--min-score", type=int, default=0)
    parser.add_argument("--strict", action="store_true", help="Exit 1 for any FAIL grade")
    keys = ("max_gap_pct", "max_p99_mult", "max_burst_ratio", "min_rate_ratio")
    for key in keys:
        parser.add_argument("--" + key.replace("_", "-"), type=float, default=DEFAULT_THRESHOLDS[key])
    args = parser.parse_args(argv)
    thresholds = {key: getattr(args, key) for key in keys}
    if not 0 <= args.min_score <= 100:
        parser.error("--min-score must be between 0 and 100")
    if not all(math.isfinite(value) and value >= 0 for value in thresholds.values()):
        parser.error("thresholds must be finite and nonnegative")

    try:
        items = []
        for source in args.inputs:
            if source.is_dir():
                paths = [p for p in sorted(source.glob("*.json"))
                         if p not in (args.baseline, args.json_out)]
                if not paths:
                    parser.error(f"no input JSON files in {source}")
            else:
                paths = [source]
            for path in paths:
                items.extend(load_reports(path, thresholds))
        comparison = None
        if args.baseline:
            baseline = load_reports(args.baseline, thresholds, baseline=True)
            comparison = compare_against_baseline(items, baseline)
        markdown = format_markdown(items, comparison)
        if args.md_out:
            args.md_out.parent.mkdir(parents=True, exist_ok=True)
            args.md_out.write_text(markdown, encoding="utf-8")
        if args.json_out:
            args.json_out.write_text(format_json(items, comparison), encoding="utf-8")
        if args.csv_out:
            with args.csv_out.open("w", encoding="utf-8", newline="") as output:
                output.write(format_csv(items))
        print(markdown, end="")
    except (OSError, ValueError, TypeError, KeyError, AttributeError, OverflowError) as exc:
        parser.error(str(exc))
    return int(any(item["score"] < args.min_score or (args.strict and item["grade"] == "FAIL")
                   for item in items))


if __name__ == "__main__":
    sys.exit(main())
