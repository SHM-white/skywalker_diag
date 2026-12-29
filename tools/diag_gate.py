#!/usr/bin/env python3
"""Run selected offline diagnostics and summarize their results for CI."""

import argparse
import io
import json
import sys
from contextlib import redirect_stdout
from pathlib import Path

if __package__:
    from . import sirin_audit, sl2_inspect, telemetry_anomaly_report
else:
    import sirin_audit
    import sl2_inspect
    import telemetry_anomaly_report


def summarize(items):
    errors = sum(item["error_count"] for item in items)
    warnings = sum(item["warning_count"] for item in items)
    return {
        "status": "FAIL" if errors else "WARN" if warnings else "PASS",
        "error_count": errors,
        "warning_count": warnings,
    }


def item(name, errors=(), warnings=(), **details):
    return {
        "name": str(name), "errors": errors, "warnings": warnings,
        "error_count": len(errors), "warning_count": len(warnings), **details,
    }


def check_sirin():
    try:
        with redirect_stdout(io.StringIO()):
            code = sirin_audit.self_test()
    except (ImportError, OSError) as exc:
        return item("Sirin self-test", [str(exc)])
    return item("Sirin self-test", [f"Self-test exited with {code}"] if code else [])


def check_recordings(paths):
    directories = {}
    items = []
    for path in paths:
        try:
            for directory in sl2_inspect.discover_recordings([path]):
                directories.setdefault(directory.resolve(), directory)
        except (OSError, ValueError) as exc:
            items.append(item(path, [str(exc)]))
    for directory in directories.values():
        record = sl2_inspect.inspect_recording(directory)
        errors, warnings = [], []
        for finding in record["findings"]:
            messages = errors if finding["severity"] == "error" else warnings
            messages.append(f"{finding['code']} {finding['message']}")
        items.append(item(directory, errors, warnings))
    return items, directories.keys()


def quality_item(report, minimum):
    score, grade = report["score"], report["grade"]
    errors, warnings = [], []
    for anomaly in report["anomalies"]:
        message = f"{anomaly['code']} {anomaly['message']}"
        if anomaly["severity"] == "critical":
            errors.append(message)
        else:
            warnings.append(message)
    if grade == "FAIL" and not errors:
        errors.append("Quality grade FAIL")
    if grade == "WARN" and not (errors or warnings):
        warnings.append("Quality grade WARN")
    if score < minimum:
        errors.append(f"Score {score} below minimum {minimum}")
    return item(report["recording_id"], errors, warnings, score=score, grade=grade)


def check_quality(paths, minimum):
    items = []
    inputs = set()
    for source in paths:
        try:
            files = sorted(source.glob("*.json")) if source.is_dir() else [source]
            if not files:
                raise ValueError("No JSON reports found")
        except (OSError, ValueError) as exc:
            items.append(item(source, [str(exc)]))
            continue
        for path in files:
            try:
                inputs.add(path.resolve())
                # load_reports calls detect_anomalies for each entry, including batches.
                reports = telemetry_anomaly_report.load_reports(path)
                items.extend(quality_item(report, minimum) for report in reports)
            except (OSError, ValueError, KeyError, TypeError, AttributeError, ArithmeticError) as exc:
                items.append(item(path, [str(exc)]))
    return items, inputs


def run_gate(args):
    sections = {}
    directories, inputs = (), set()
    if args.run_sirin_self_test:
        sections["sirin_self_test"] = [check_sirin()]
    if args.recordings:
        sections["recordings"], directories = check_recordings(args.recordings)
    if args.quality_reports:
        sections["quality_reports"], inputs = check_quality(args.quality_reports, args.min_score)
    summaries = {name: {**summarize(items), "items": items} for name, items in sections.items()}
    return {**summarize(summaries.values()), "sections": summaries}, directories, inputs


def format_markdown(result):
    lines = [f"# Diagnostic gate — {result['status']}", "",
             f"Errors {result['error_count']} · Warnings {result['warning_count']}"]
    for name, section in result["sections"].items():
        lines.extend(["", f"## {name} — {section['status']}", ""])
        for row in section["items"]:
            score = f" · score {row['score']} ({row['grade']})" if "score" in row else ""
            lines.append(f"- `{row['name']}`{score}")
            for kind in ("errors", "warnings"):
                for message in row[kind]:
                    lines.append(f"  - **{kind[:-1]}** {message}")
    return "\n".join(lines) + "\n"


def format_markdown_summary(result):
    lines = [
        "| Check | Status | Items | Errors | Warnings |",
        "| --- | --- | ---: | ---: | ---: |",
    ]
    total = 0
    for name, section in result["sections"].items():
        count = len(section["items"])
        total += count
        lines.append(
            f"| {name.replace('_', ' ').capitalize()} | {section['status']} | {count} | "
            f"{section['error_count']} | {section['warning_count']} |"
        )
    lines.append(
        f"| **Overall** | **{result['status']}** | {total} | "
        f"{result['error_count']} | {result['warning_count']} |"
    )
    return "\n".join(lines) + "\n"


def write_outputs(args, directories, inputs, markdown, encoded):
    outputs = [(path.resolve(), content) for path, content in
               ((args.md_out, markdown), (args.json_out, encoded)) if path]
    if len({path for path, _ in outputs}) != len(outputs):
        raise ValueError("Choose separate Markdown and JSON output paths")
    for path, _ in outputs:
        if any(path.is_relative_to(directory) for directory in directories):
            raise ValueError(f"Output inside recording directory ({path})")
        if path in inputs:
            raise ValueError(f"Output conflicts with quality input ({path})")
        if path.exists() and path.stat().st_nlink > 1:
            raise ValueError(f"Refusing to overwrite a shared file ({path})")
    for path, content in outputs:
        path.write_text(content, encoding="utf-8")


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--run-sirin-self-test", action="store_true")
    parser.add_argument("--recordings", type=Path, nargs="+", default=[], metavar="PATH")
    parser.add_argument("--quality-reports", type=Path, nargs="+", default=[], metavar="PATH")
    parser.add_argument("--min-score", type=int, default=0)
    parser.add_argument("--strict", action="store_true", help="Exit 1 on warnings too")
    output = parser.add_mutually_exclusive_group()
    output.add_argument("--json", action="store_true", help="Print JSON instead of Markdown")
    output.add_argument("--markdown", action="store_true", help="Print a Markdown summary table")
    parser.add_argument("--md-out", type=Path)
    parser.add_argument("--json-out", type=Path)
    args = parser.parse_args(argv)
    if not (args.run_sirin_self_test or args.recordings or args.quality_reports):
        parser.error("select at least one diagnostic check")
    if not 0 <= args.min_score <= 100:
        parser.error("--min-score must be between 0 and 100")

    result, directories, inputs = run_gate(args)
    markdown = format_markdown(result)
    encoded = json.dumps(result, indent=2, sort_keys=True) + "\n"
    try:
        write_outputs(args, directories, inputs, markdown, encoded)
    except (OSError, ValueError) as exc:
        print(f"diag_gate: {exc}", file=sys.stderr)
        return 1
    if args.markdown:
        print(format_markdown_summary(result), end="")
    else:
        print(encoded if args.json else markdown, end="")
    return int(result["status"] == "FAIL" or (args.strict and result["status"] == "WARN"))


if __name__ == "__main__":
    sys.exit(main())
