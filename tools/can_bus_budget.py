#!/usr/bin/env python3
"""Estimate classic CAN load and fixed-priority response times offline."""

import argparse
import json
import math
import sys
from fractions import Fraction
from pathlib import Path
from typing import Any


def frame_bits_classic(dlc: int, *, extended: bool = False,
                       worst_case_stuffing: bool = True) -> int:
    """Return the frame length in bits, including intermission."""
    if type(dlc) is not int or not 0 <= dlc <= 8:
        raise ValueError("classic CAN dlc must be an integer from 0 to 8")
    if type(extended) is not bool or type(worst_case_stuffing) is not bool:
        raise ValueError("extended and worst_case_stuffing must be booleans")
    overhead, stuffable = (67, 54) if extended else (47, 34)
    data = 8 * dlc
    stuffing = (stuffable + data - 1) // 4 if worst_case_stuffing else 0
    return overhead + data + stuffing


def _number(value, field):
    if type(value) not in (int, float) or not math.isfinite(value):
        raise ValueError(f"{field} must be a finite number")
    return Fraction(str(value))


def _response_bits(bits, blocking, higher, higher_load):
    """Solve in bit times to keep ceiling operations exact at releases."""
    if higher_load >= 1:
        return None  # Higher priorities alone can keep the bus busy forever.
    # Replacing each ceiling by its argument gives a lower bound on the wait.
    wait = math.ceil((blocking + higher_load) / (1 - higher_load))
    while True:
        # One bit of arbitration margin includes simultaneous releases.
        updated = blocking + sum(math.ceil((wait + 1) / period) * cost
                                 for period, cost in higher)
        if updated == wait:
            return wait + bits
        wait = updated


def analyze_can_schedule(frames, *, bitrate_bps: int = 1_000_000,
                         max_utilization_pct: float = 70.0) -> dict[str, Any]:
    """Analyze periodic classic CAN frames in ascending numeric ID order."""
    if type(bitrate_bps) is not int or bitrate_bps <= 0:
        raise ValueError("bitrate_bps must be a positive integer")
    limit = _number(max_utilization_pct, "max_utilization_pct")
    if not 0 <= limit <= 100:
        raise ValueError("max_utilization_pct must be between 0 and 100")
    if not isinstance(frames, (list, tuple)):
        raise ValueError("frames must be an array")

    by_id = {}
    for frame in frames:
        if not isinstance(frame, dict):
            raise ValueError("each frame must be an object")
        if not isinstance(frame.get("name"), str) or not frame["name"].strip():
            raise ValueError("each frame needs a nonempty name")
        if frame.get("fd", False) is not False:
            raise ValueError("only classic CAN frames are supported")
        extended = frame.get("extended", False)
        bits = frame_bits_classic(frame.get("dlc"), extended=extended)
        can_id = frame.get("id")
        if type(can_id) is not int or not 0 <= can_id < (1 << (29 if extended else 11)):
            raise ValueError("id must fit the selected CAN identifier width")
        if can_id in by_id:
            raise ValueError(f"duplicate CAN id {can_id}")
        hz = _number(frame.get("hz"), "hz")
        if hz <= 0:
            raise ValueError("hz must be positive")
        deadline = (_number(frame["deadline_ms"], "deadline_ms")
                    if "deadline_ms" in frame else 1000 / hz)
        if deadline <= 0:
            raise ValueError("deadline_ms must be positive")
        by_id[can_id] = (frame, bits, bitrate_bps / hz, deadline)

    ms_per_bit = Fraction(1000, bitrate_bps)
    higher = []
    load = Fraction(0)
    rows = []
    for can_id in sorted(by_id):
        frame, bits, period, deadline = by_id[can_id]
        blocking = max((by_id[k][1] for k in by_id if k > can_id), default=0)
        response = _response_bits(bits, blocking, higher, load)
        utilization = bits / period
        load += utilization
        higher.append((period, bits))
        rows.append({
            "name": frame["name"], "id": can_id, "bits": bits,
            "tx_ms": float(bits * ms_per_bit),
            "blocking_ms": float(blocking * ms_per_bit),
            "utilization_pct": float(100 * utilization),
            "deadline_ms": float(deadline),
            "wcrt_ms": None if response is None else float(response * ms_per_bit),
            "schedulable": response is not None and response * ms_per_bit <= deadline,
        })
    return {
        "bitrate_bps": bitrate_bps,
        "total_utilization_pct": float(100 * load),
        "over_budget": 100 * load > limit,
        "all_schedulable": all(row["schedulable"] for row in rows),
        "frames": rows,
    }


def _markdown_report(report, max_util):
    lines = [
        "# CAN bus budget",
        "",
        f"Bitrate: {report['bitrate_bps']} bps  ",
        f"Load: {report['total_utilization_pct']:.2f}% (limit {max_util:g}%)  ",
        f"Over budget: {'yes' if report['over_budget'] else 'no'}  ",
        f"All schedulable: {'yes' if report['all_schedulable'] else 'no'}",
        "",
        "| ID | Name | Bits | TX (ms) | Blocking (ms) | Load | WCRT (ms) | Deadline (ms) | Status |",
        "| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | --- |",
    ]
    for row in report["frames"]:
        name = " ".join(row["name"].splitlines()).replace("\\", "\\\\").replace("|", "\\|")
        wcrt = "unbounded" if row["wcrt_ms"] is None else f"{row['wcrt_ms']:g}"
        status = "OK" if row["schedulable"] else "MISS"
        lines.append(
            f"| {row['id']:#x} | {name} | {row['bits']} | {row['tx_ms']:g} | "
            f"{row['blocking_ms']:g} | {row['utilization_pct']:.2f}% | {wcrt} | "
            f"{row['deadline_ms']:g} | {status} |"
        )
    return "\n".join(lines) + "\n"


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--schedule", required=True, type=Path)
    parser.add_argument("--bitrate", type=int, default=1_000_000)
    parser.add_argument("--max-util", type=float, default=70.0)
    parser.add_argument("--json", action="store_true")
    parser.add_argument("--md-out", type=Path, metavar="PATH",
                        help="Also write the Markdown report to PATH")
    args = parser.parse_args(argv)
    try:
        frames = json.loads(args.schedule.read_text(encoding="utf-8"))
        if isinstance(frames, dict):
            frames = frames.get("frames")
        report = analyze_can_schedule(frames, bitrate_bps=args.bitrate,
                                      max_utilization_pct=args.max_util)
    except (OSError, ValueError, OverflowError) as error:
        print(f"Invalid schedule: {error}", file=sys.stderr)
        return 1

    if args.json:
        print(json.dumps(report, indent=2))
    else:
        print(f"Load {report['total_utilization_pct']:.2f}% (limit {args.max_util:g}%)")
        for row in report["frames"]:
            wcrt = row["wcrt_ms"]
            duration = "unbounded" if wcrt is None else f"{wcrt:g} ms"
            status = "OK" if row["schedulable"] else "MISS"
            print(f"{row['id']:#x} {row['name']}  {row['utilization_pct']:.2f}%  "
                  f"WCRT {duration}  deadline {row['deadline_ms']:g} ms  {status}")
    if args.md_out is not None:
        try:
            args.md_out.parent.mkdir(parents=True, exist_ok=True)
            args.md_out.write_text(_markdown_report(report, args.max_util), encoding="utf-8")
        except (OSError, UnicodeError) as error:
            print(f"Cannot write Markdown report: {error}", file=sys.stderr)
            return 1
    return int(report["over_budget"] or not report["all_schedulable"])


if __name__ == "__main__":
    sys.exit(main())
