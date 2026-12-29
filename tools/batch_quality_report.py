#!/usr/bin/env python3
"""Summarize Skywalker offline quality reports or compare two saved batches."""

import argparse
import json
import math
import statistics
import subprocess
import sys
from datetime import datetime, timezone
from pathlib import Path


DEFAULT_ANALYZER = Path(__file__).resolve().parent.parent / "build-linux" / "skywalker_diag"


def metadata(directory):
    try:
        data = json.loads((directory / "metadata.json").read_text(encoding="utf-8-sig"))
    except (OSError, ValueError):
        return {}
    if not isinstance(data, dict):
        return {}
    keys = {key.lower().replace("_", "").replace("-", ""): val for key, val in data.items()}
    return {
        "source": keys.get("source") or keys.get("transport"),
        "baud_rate": keys.get("baudrate"),
    }


def qos_delta(raw, counter):
    first = (raw.get("qos_first") or {}).get(counter)
    last = (raw.get("qos_last") or {}).get(counter)
    return last - first if first is not None and last is not None else None


def p99_multiple(channel):
    hz = channel.get("subscribed_hz")
    if hz and hz > 0 and channel.get("p99_ms") is not None:
        return channel["p99_ms"] / (1000.0 / hz)
    return None


def analyze(directory, analyzer, thresholds):
    row = {"recording_id": directory.name, **metadata(directory), "flags": []}
    try:
        result = subprocess.run(
            [str(analyzer), "--analyze", str(directory)],
            capture_output=True, encoding="utf-8", errors="replace",
        )
        if result.returncode:
            detail = (result.stderr or result.stdout).strip()[:400]
            raise ValueError(f"Analyzer exited with {result.returncode} {detail}".rstrip())
        report = json.loads(result.stdout)
        if report["format"] != "skywalker.quality_report" or report["version"] != 1:
            raise ValueError("Unsupported analyzer report format or version")

        raw = report["raw_rx"]
        summary = report["summary"]
        if not isinstance(summary, dict) or not isinstance(report["channels"], list):
            raise ValueError("Invalid summary or channel list")
        gap = raw["gap_ratio"] * 100.0
        drops = qos_delta(raw, "tx_drops")
        multiples = map(p99_multiple, report["channels"])
        mult = max((value for value in multiples if value is not None), default=None)
        flags = []
        if gap > thresholds["max_gap_pct"]:
            flags.append("High gap %")
        if mult is not None and mult > thresholds["max_p99_mult"]:
            flags.append(f"High P99 ({mult:.2f}×)")
        if raw["crc_errors"] > 0:
            flags.append("CRC errors")
        if raw["malformed_frames"] > 0:
            flags.append("Malformed frames")
        if (drops or 0) > 0:
            flags.append("TX drops")
        return {
            **report, **row, "gap_pct": gap, "p99_mult": mult,
            "qos_tx_drop_delta": drops,
            "qos_uart_err_delta": qos_delta(raw, "uart_tx_errors"),
            "flags": flags,
        }
    except (OSError, ValueError, KeyError, TypeError, AttributeError) as exc:
        return {**row, "error": str(exc)}


def fmt(value, signed=False):
    if value is None:
        return "—"
    if isinstance(value, float):
        return format(value, "+.5g" if signed else ".5g")
    if signed and isinstance(value, int):
        return f"{value:+d}"
    return str(value)


def table_row(*values):
    cells = [fmt(v).replace("\\", "\\\\").replace("|", "\\|").replace("\n", " ")
             .replace("\r", " ") for v in values]
    return "| " + " | ".join(cells) + " |"


def table_header(*labels):
    return [table_row(*labels), table_row(*(["---"] * len(labels)))]


def highlights(row):
    worst = row["summary"].get("worst_channel")
    lines = [f"- **{row['recording_id']}** — {', '.join(row['flags'])}"]
    for channel in row["channels"]:
        mult = p99_multiple(channel)
        if channel.get("name") != worst and (mult is None or mult != row["p99_mult"]):
            continue
        lines.append(
            f"  - {channel.get('name')} · {fmt(channel.get('subscribed_hz'))} → "
            f"{fmt(channel.get('effective_hz'))} Hz · P95 {fmt(channel.get('p95_ms'))} ms · "
            f"P99 {fmt(channel.get('p99_ms'))} ms · max {fmt(channel.get('max_interval_ms'))} ms"
            + (f" · P99 {fmt(mult)}× period" if mult is not None else "")
        )
    return lines


def batch_markdown(batch):
    thresholds = batch["thresholds"]
    lines = [
        "# Telemetry quality report", "",
        f"- Generated at {batch['generated_at']}",
        f"- Recordings root `{batch['recordings_root']}`",
        f"- Recording count {batch['count']}",
        f"- Flag gaps above {thresholds['max_gap_pct']:g}% and P99 above "
        f"{thresholds['max_p99_mult']:g}× the subscribed period", "",
        *table_header("Recording ID", "Source", "Baud", "Events", "Missing Seqs", "Gap %",
                      "Bad Frames (COBS/CRC/Mal)", "Worst Channel", "Worst P99 (ms)",
                      "Worst Max (ms)", "TX Drop Δ", "Status/Flags"),
    ]
    flagged = []
    errors = []
    for row in batch["recordings"]:
        identity = row["recording_id"], row.get("source"), row.get("baud_rate")
        if "error" in row:
            lines.append(table_row(*identity, *([None] * 8), "ERROR"))
            errors.append(f"- **{row['recording_id']}** — {' '.join(row['error'].split())}")
            continue
        raw, summary = row["raw_rx"], row["summary"]
        bad = "/".join(fmt(raw.get(key)) for key in ("cobs_errors", "crc_errors", "malformed_frames"))
        lines.append(table_row(
            *identity, raw.get("data_v2_events"), raw.get("missing_event_seqs"), row["gap_pct"],
            bad, summary.get("worst_channel"), summary.get("worst_p99_ms"),
            summary.get("worst_max_interval_ms"), row["qos_tx_drop_delta"],
            ", ".join(row["flags"]) or "OK",
        ))
        if row["flags"]:
            flagged.extend(highlights(row))
    lines.extend(["", "## Anomalies", "", *(flagged or ["No flagged recordings."])])
    if errors:
        lines.extend(["", "## Analysis errors", "", *errors])
    return "\n".join(lines) + "\n"


def metrics(row):
    return {
        "gap_pct": row["gap_pct"],
        "malformed_frames": row["raw_rx"]["malformed_frames"],
        "crc_errors": row["raw_rx"]["crc_errors"],
        "tx_drops": row["qos_tx_drop_delta"],
        "max_p99_ms": row["summary"].get("worst_p99_ms"),
        "max_interval_ms": row["summary"].get("worst_max_interval_ms"),
    }


def aggregate(records):
    def reduce_metric(key, operation):
        values = [r[key] for r in records.values() if r[key] is not None]
        return operation(values) if values else None

    return {
        "mean_gap_pct": reduce_metric("gap_pct", statistics.fmean),
        "max_gap_pct": reduce_metric("gap_pct", max),
        "total_malformed_frames": reduce_metric("malformed_frames", sum),
        "total_crc_errors": reduce_metric("crc_errors", sum),
        "total_tx_drops": reduce_metric("tx_drops", sum),
        "max_p99_ms": reduce_metric("max_p99_ms", max),
        "max_interval_ms": reduce_metric("max_interval_ms", max),
    }


def load_batch(path):
    rows = json.loads(path.read_text(encoding="utf-8"))["recordings"]
    records = {r["recording_id"]: metrics(r) for r in rows if "error" not in r}
    return records, len(rows) - len(records)


def comparison(before, after):
    for key, old in before.items():
        new = after[key]
        delta = new - old if old is not None and new is not None else None
        yield key, old, new, fmt(delta, signed=True)


def diff_markdown(before_path, after_path):
    before, before_errors = load_batch(before_path)
    after, after_errors = load_batch(after_path)
    lines = [
        "# Telemetry quality comparison", "",
        f"- Before `{before_path}` ({len(before)} analyzed, {before_errors} failed)",
        f"- After `{after_path}` ({len(after)} analyzed, {after_errors} failed)", "",
        "Δ is after minus before. Gap deltas are percentage points. "
        "Aggregates use all successful recordings and omit unavailable values.", "",
        *table_header("Metric", "Before", "After", "Δ"),
    ]
    for values in comparison(aggregate(before), aggregate(after)):
        lines.append(table_row(*values))
    common = sorted(before.keys() & after.keys())
    lines.extend(["", "## Matching recordings", ""])
    if common:
        lines.extend(table_header("Recording ID", "Metric", "Before", "After", "Δ"))
        for name in common:
            for values in comparison(before[name], after[name]):
                lines.append(table_row(name, *values))
    else:
        lines.append("No matching successful recordings.")
    return "\n".join(lines) + "\n"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("recordings_root", nargs="?", type=Path)
    parser.add_argument("--analyzer", type=Path, default=DEFAULT_ANALYZER)
    parser.add_argument("--md-out", type=Path, metavar="PATH", help="also save the Markdown report")
    parser.add_argument("--json-out", type=Path)
    parser.add_argument("--max-gap-pct", type=float, default=1.0)
    parser.add_argument("--max-p99-mult", type=float, default=2.5)
    parser.add_argument("--diff", nargs=2, type=Path, metavar=("BEFORE", "AFTER"))
    args = parser.parse_args()
    if args.diff and (args.recordings_root or args.json_out):
        parser.error("--diff cannot be combined with recordings_root or --json-out")
    if not args.diff and not args.recordings_root:
        parser.error("provide recordings_root or --diff BEFORE AFTER")

    failed = False
    try:
        if args.diff:
            markdown = diff_markdown(*args.diff)
        else:
            thresholds = {"max_gap_pct": args.max_gap_pct, "max_p99_mult": args.max_p99_mult}
            if not all(math.isfinite(v) and v >= 0 for v in thresholds.values()):
                parser.error("thresholds must be finite and nonnegative")
            root = args.recordings_root.resolve()
            analyzer = args.analyzer.resolve()
            directories = sorted(
                (d for d in root.iterdir() if d.name.startswith("SL2_") and d.is_dir()),
                key=lambda d: d.name,
            )
            rows = [analyze(d, analyzer, thresholds) for d in directories]
            failed = any("error" in row for row in rows)
            batch = {
                "generated_at": datetime.now(timezone.utc).isoformat(timespec="seconds"),
                "recordings_root": str(root), "count": len(rows),
                "thresholds": thresholds, "recordings": rows,
            }
            markdown = batch_markdown(batch)

        print(markdown, end="")
        if args.md_out:
            args.md_out.parent.mkdir(parents=True, exist_ok=True)
            args.md_out.write_text(markdown, encoding="utf-8")
        if args.json_out:
            args.json_out.write_text(
                json.dumps(batch, ensure_ascii=False, indent=2) + "\n", encoding="utf-8"
            )
    except (OSError, ValueError, KeyError, TypeError, AttributeError) as exc:
        parser.error(str(exc))
    return int(failed)


if __name__ == "__main__":
    sys.exit(main())
