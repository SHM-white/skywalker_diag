#!/usr/bin/env python3
"""Inspect SL2 recording directories or their immediate parent directories."""

import argparse
import json
import math
import sys
from datetime import datetime
from pathlib import Path
from typing import Any


def finite_number(token):
    value = float(token)
    if not math.isfinite(value):
        raise ValueError(f"Non-finite number {token}")
    return value


def valid_timestamp(value):
    if type(value) in (int, float):
        return value >= 0
    if isinstance(value, str):
        if value.endswith("Z"):
            value = value[:-1] + "+00:00"
        try:
            datetime.fromisoformat(value)
            return True
        except ValueError:
            pass
    return False


def validate_metadata(data, report):
    keys = {k.lower().replace("_", "").replace("-", ""): v for k, v in data.items()}
    sources = (keys.get("source"), keys.get("transport"))
    if not any(isinstance(s, str) and s.strip() for s in sources):
        report("warning", "invalid_source", "Expected a nonempty source or transport.")
    baud = keys.get("baudrate")
    if type(baud) is not int or baud <= 0:
        report("warning", "invalid_baud_rate", "Expected a positive integer baud_rate.")
    for key in ("timestamp", "recordingtimestamp", "recordedat", "starttime"):
        if key in keys and not valid_timestamp(keys[key]):
            report("warning", "invalid_timestamp", f"Expected ISO 8601 or a Unix timestamp for {key}.")


def inspect_recording(directory: Path) -> dict[str, Any]:
    """Group immediate files by lowercase suffix, mapping each name to its byte size."""
    findings = []
    extensions = {}
    metadata = {}
    count = total = 0

    def report(severity, code, message):
        findings.append({"severity": severity, "code": code, "message": message})

    try:
        files = sorted(p for p in directory.iterdir() if p.is_file())
    except OSError as exc:
        report("error", "directory_error", str(exc))
    else:
        if not files:
            report("error", "empty_directory", "Recording contains no files.")
        for path in files:
            try:
                size = path.stat().st_size
            except OSError as exc:
                report("error", "file_error", str(exc))
                continue
            extensions.setdefault(path.suffix.lower(), {})[path.name] = size
            count += 1
            total += size
            if size == 0:
                report("warning", "zero_byte_file", f"{path.name} is empty.")

        path = directory / "metadata.json"
        if path not in files:
            report("error", "missing_metadata", "Missing metadata.json.")
        else:
            try:
                data = json.loads(path.read_text(encoding="utf-8-sig"),
                                  parse_constant=finite_number, parse_float=finite_number)
            except OSError as exc:
                report("error", "metadata_read_error", str(exc))
            except ValueError as exc:
                report("error", "malformed_metadata", f"Invalid metadata.json ({exc}).")
            else:
                if isinstance(data, dict):
                    metadata = data
                    validate_metadata(data, report)
                else:
                    report("error", "invalid_metadata", "metadata.json must contain an object.")

    return {
        "recording_id": directory.name,
        "path": str(directory),
        "ok": not any(f["severity"] == "error" for f in findings),
        "file_count": count,
        "total_bytes": total,
        "extensions": extensions,
        "metadata": metadata,
        "findings": findings,
    }


def discover_recordings(paths):
    directories = {}
    for path in paths:
        if path.name.startswith("SL2_") or not path.is_dir():
            matches = [path]
        else:
            matches = sorted(p for p in path.iterdir() if p.name.startswith("SL2_") and p.is_dir())
            if not matches:
                raise ValueError(f"No SL2_* recording directories in {path}")
        for directory in matches:
            directories.setdefault(directory.resolve(), directory)
    return list(directories.values())


def format_json(records):
    return json.dumps(records, ensure_ascii=False, indent=2, sort_keys=True) + "\n"


def format_markdown(records):
    lines = ["# SL2 recording inspection"]
    for record in records:
        status = "OK" if record["ok"] else "ERROR"
        lines.extend([
            "", f"## {record['recording_id']} — {status}", "",
            f"`{record['path']}` · {record['file_count']} files · {record['total_bytes']} bytes", "",
        ])
        for finding in record["findings"]:
            lines.append(f"- **{finding['severity']}** `{finding['code']}` {finding['message']}")
        for suffix, files in sorted(record["extensions"].items()):
            for name, size in files.items():
                lines.append(f"- `{name}` ({suffix or 'no extension'}, {size} bytes)")
    return "\n".join(lines) + "\n"


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("paths", nargs="+", type=Path)
    parser.add_argument("--json", action="store_true", help="Print JSON instead of Markdown")
    parser.add_argument("--md-out", type=Path, metavar="PATH",
                        help="Also save the Markdown report to PATH")
    parser.add_argument("--json-out", type=Path)
    parser.add_argument("--strict", action="store_true", help="Fail on warnings too")
    args = parser.parse_args(argv)

    try:
        directories = discover_recordings(args.paths)
        try:
            md_path = args.md_out.resolve() if args.md_out else None
        except OSError as exc:
            parser.error(f"--md-out: {exc}")
        json_path = args.json_out.resolve() if args.json_out else None
        if md_path and md_path == json_path:
            raise ValueError("Choose separate Markdown and JSON report paths.")
        for path in (md_path, json_path):
            if path and any(path.is_relative_to(d.resolve()) for d in directories):
                raise ValueError(f"Report must be outside recording directories ({path})")
        records = [inspect_recording(d) for d in directories]
        if md_path or not args.json:
            markdown = format_markdown(records)
        if md_path:
            try:
                md_path.parent.mkdir(parents=True, exist_ok=True)
                md_path.write_text(markdown, encoding="utf-8")
            except OSError as exc:
                parser.error(f"--md-out: {exc}")
        if json_path:
            json_path.write_text(format_json(records), encoding="utf-8")
        print(format_json(records) if args.json else markdown, end="")
    except (OSError, ValueError) as exc:
        print(f"sl2_inspect: {exc}", file=sys.stderr)
        return 1
    return int(any(not r["ok"] or (args.strict and r["findings"]) for r in records))


if __name__ == "__main__":
    sys.exit(main())
