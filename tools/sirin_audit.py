#!/usr/bin/env python3
"""Compare SirinLink V2 declarations and summarize GNU ld input sections."""

import argparse
import ast
import json
import operator
from pathlib import Path
import re
import sys


HOST_FILES = ("src/protocol/frame.h", "src/protocol/messages.h")
FIRMWARE_FILES = (
    "include/robotics/diagnostics/sirin_link_protocol.hpp",
    "lib/robotics/sirin_link_protocol.cpp",
    "lib/robotics/sirin_link.cpp",
)
PAIRS = {
    "Magic": "kMagic",
    "Version": "kVersion",
    "HeaderSize": "kHeaderSize",
    "MaxPayload": "kMaxPayload",
    "MaxRaw": "kMaxRaw",
    "MaxBlock": "kMaxEncoded",
    "MaxWire": "kMaxWire",
    "More": "kMoreFlag",
    "EndCursor": "kEndOfCatalog",
    "TotalRate": "kMaxTotalRateHz",
    "System::Id": "kSystemService",
    "Config::Id": "kConfigService",
    "Telemetry::Id": "kSourceService",
    "Telemetry::List": "kListV2",
    "Telemetry::Subscribe": "kSubscribeV2",
    "Telemetry::Data": "kDataV2",
    "Telemetry::Cancel": "kCancelV2",
    "Telemetry::CancelAll": "kCancelAllV2",
}

LITERAL = r"""(?: "(?:\\.|[^"\\])*" | '(?:\\.|[^'\\])*' )"""
COMMENTS = re.compile(LITERAL + r"|//[^\n]*|/\*.*?\*/", re.S | re.X)


def strip_comments(source):
    def replace(match):
        token = match.group()
        return " " + "\n" * token.count("\n") if token.startswith("/") else token

    return COMMENTS.sub(replace, source)


BINARY = {
    ast.Add: operator.add, ast.Sub: operator.sub, ast.Mult: operator.mul,
    ast.BitOr: operator.or_, ast.BitAnd: operator.and_, ast.BitXor: operator.xor,
    ast.LShift: operator.lshift, ast.RShift: operator.rshift,
}
UNARY = {ast.USub: operator.neg, ast.UAdd: operator.pos, ast.Invert: operator.invert}


def integer(expression, names):
    """Evaluate a small integer expression without executing source code."""
    def visit(node):
        if isinstance(node, ast.Constant) and type(node.value) is int:
            return node.value
        if isinstance(node, ast.Name):
            return names[node.id]
        if isinstance(node, ast.UnaryOp):
            return UNARY[type(node.op)](visit(node.operand))
        if isinstance(node, ast.BinOp):
            left, right = visit(node.left), visit(node.right)
            if isinstance(node.op, (ast.LShift, ast.RShift)) and not 0 <= right < 64:
                raise ValueError
            if isinstance(node.op, (ast.Div, ast.Mod)):
                # C++ integer division truncates toward zero.
                quotient = abs(left) // abs(right)
                if (left < 0) != (right < 0):
                    quotient = -quotient
                return quotient if isinstance(node.op, ast.Div) else left - quotient * right
            return BINARY[type(node.op)](left, right)
        raise ValueError

    expression = re.sub(r"\b(0[xX][\da-fA-F]+|\d+)[uUlL]+\b", r"\1", expression)
    try:
        return visit(ast.parse(" ".join(expression.split()), mode="eval").body)
    except (KeyError, SyntaxError, ValueError, ArithmeticError, TypeError, RecursionError):
        return None


DECLARATION = re.compile(
    r"\bnamespace\s*(?P<namespace>[\w:]*)\s*\{"
    r"|\benum\s+(?:(?:class|struct)\s+)?(?P<enum>\w+)\s*(?::[^;{}]+)?"
    r"\{(?P<body>[^{}]*)\}"
    r"|\bconstexpr\s+[\w:\s]+?\s+(?P<const>\w+)\s*=\s*(?P<expr>[^;{}]+);"
    r"|[{}]"
)


def parse_cpp(source):
    """Collect namespace constants and named enums from the protocol sources."""
    source = re.sub(LITERAL, " ", strip_comments(source), flags=re.X)
    symbols, enums = {}, {}
    scopes = []
    for token in DECLARATION.finditer(source):
        if token["namespace"] is not None:
            scopes.append(token["namespace"].split("::")[-1])
        elif token[0] == "{":
            scopes.append(None)
        elif token[0] == "}":
            if scopes:
                scopes.pop()
        elif None not in scopes:  # Ignore local variables and class internals.
            service = next((s for s in reversed(scopes) if s in ("System", "Config", "Telemetry")), "")
            prefix = service + "::" if service else ""
            names = {k: v for k, v in symbols.items() if "::" not in k}
            if prefix:
                names.update((k[len(prefix):], v) for k, v in symbols.items() if k.startswith(prefix))
            if token["const"]:
                symbols[prefix + token["const"]] = integer(token["expr"], names)
                continue

            members = {}
            value = -1
            for field in token["body"].split(","):
                name, equals, expr = field.strip().partition("=")
                name = name.strip()
                if not name:
                    continue
                if equals:
                    value = integer(expr, names)
                elif value is not None:
                    value += 1
                members[name] = names[name] = value
                if service and token["enum"] == "Message":
                    symbols[prefix + name] = value
            enums[prefix + token["enum"]] = members
    return symbols, enums


def compare_protocol(host, firmware):
    host_values, host_enums = parse_cpp(host)
    fw_values, fw_enums = parse_cpp(firmware)
    pairs = dict(PAIRS)
    for enum in ("Kind", "Status"):
        left = host_enums.get(enum, {})
        right = fw_enums.get(enum, {})
        names = sorted(left.keys() | right.keys())
        if not names:
            pairs[enum] = enum  # An empty comparison must not pass.
        for name in names:
            key = enum + "::" + name
            pairs[key] = key
            if name in left:
                host_values[key] = left[name]
            if name in right:
                fw_values[key] = right[name]

    checks = []
    for host_name, fw_name in pairs.items():
        left, right = host_values.get(host_name), fw_values.get(fw_name)
        problems = []
        for side, key, values in (("host", host_name, host_values), ("firmware", fw_name, fw_values)):
            if key not in values:
                problems.append("missing " + side)
            elif values[key] is None:
                problems.append("unresolved " + side)
        if not problems and left != right:
            problems.append("mismatch")
        checks.append(dict(host_symbol=host_name, firmware_symbol=fw_name,
                           host=left, firmware=right, status=", ".join(problems) or "ok"))
    return {"ok": all(c["status"] == "ok" for c in checks), "checks": checks}


def parity(args):
    def read(root, paths):
        return "\n".join((root.expanduser() / path).read_text(encoding="utf-8") for path in paths)

    report = compare_protocol(read(args.host_root, HOST_FILES), read(args.firmware_root, FIRMWARE_FILES))
    print_report(args, report, print_parity)
    return 0 if report["ok"] else 1


CANONICAL = {"FLASH", "RAM", "DTCM", "ITCM", "BACKUP_SRAM"}
REGIONS = CANONICAL | {"SRAM0", "SRAM1", "SRAM2", "SRAM3", "SRAM4", "EXTMEM"}
MEMORY = ("flash", "ram")
REGION_ROW = re.compile(r"(\w+)\s+(0x[\da-f]+)\s+(0x[\da-f]+)\b", re.I)
SECTION = re.compile(r"[.\w$][^\s]*")
LEAF = re.compile(
    r"(0x[\da-f]+)\s+(0x[\da-f]+)\s+"
    r"(\S+?\.(?:o|obj)|\S+?\.a\([^()]+\.(?:o|obj)\))", re.I
)
METADATA = (".debug", ".zdebug", ".comment", ".ARM.attributes", ".gnu.attributes",
            ".symtab", ".strtab", ".shstrtab", ".stab", ".xt", ".note.GNU-stack",
            ".gnu_debug", ".gnu.lto_", ".llvm_addrsig")


def subsystem(path):
    path = "/" + path.lower().replace("\\", "/")
    if "robotics" in path:
        return "lib/robotics"
    if "/app/" in path:
        return "app"
    if "kernel" in path:
        return "zephyr/kernel"
    if "drivers" in path:
        return "zephyr/drivers"
    if "modules/hal" in path or "cmsis" in path:
        return "hal/cmsis"
    if any(s in path for s in ("libc", "libstdc++", "libgcc", "libm", "newlib", "picolibc")):
        return "libc/libstdc++"
    return "other"


def read_regions(lines):
    """Consume the map header, leaving the iterator at the first script line."""
    ranges = {}
    in_table = False
    for raw in lines:
        line = raw.strip()
        if line == "Memory Configuration":
            in_table = True
        elif line == "Linker script and memory map":
            break
        elif in_table:
            match = REGION_ROW.match(line)
            if match and match[1] in REGIONS:
                key = int(match[2], 16), int(match[3], 16)
                if key not in ranges or (match[1] in CANONICAL and ranges[key] not in CANONICAL):
                    ranges[key] = match[1]
    else:
        raise ValueError("missing linker script and memory map")
    if not ranges:
        raise ValueError("no recognized regions in Memory Configuration")
    return {name: dict(origin=start, capacity=size, used=0)
            for (start, size), name in ranges.items()}


def input_sections(lines):
    pending = None
    for raw in lines:
        line = raw.strip()
        if line.startswith("OUTPUT("):
            break
        section, pending = pending, None
        if not line:
            continue
        if line.lower().startswith("0x"):
            if not section or not raw[0].isspace():
                continue
            fields = line
        else:
            parts = line.split(None, 1)
            section = parts[0]
            if not SECTION.fullmatch(section) or section.startswith(METADATA):
                continue
            if len(parts) == 1:
                pending = section
                continue
            fields = parts[1]
        match = LEAF.fullmatch(fields)
        if match:
            size = int(match[2], 16)
            if size:
                yield int(match[1], 16), size, match[3]


def parse_map(lines, top=15):
    lines = iter(lines)
    regions = read_regions(lines)
    totals = dict(flash=0, ram=0)
    groups, objects = {}, {}
    for address, size, obj in input_sections(lines):
        for name, region in regions.items():
            if 0 <= address - region["origin"] < region["capacity"]:
                region["used"] += size
                if name != "EXTMEM":
                    kind = "flash" if name == "FLASH" else "ram"
                    totals[kind] += size
                    groups.setdefault(subsystem(obj), dict(flash=0, ram=0))[kind] += size
                    objects.setdefault(obj, dict(flash=0, ram=0))[kind] += size
                break
    for region in regions.values():
        capacity = region["capacity"]
        region["percent"] = round(100 * region["used"] / capacity, 2) if capacity else 0
    largest = {}
    for kind in MEMORY:
        ranked = sorted((obj for obj in objects if objects[obj][kind]),
                        key=lambda obj: (-objects[obj][kind], obj))
        largest[kind] = [dict(object=obj, bytes=objects[obj][kind]) for obj in ranked[:top]]
    return dict(**totals, regions=regions, subsystems=groups, top=largest)


def map_paths(args):
    if args.map:
        path = args.map.expanduser().absolute()
        if path.parent.name == "zephyr":
            name = path.parent.parent.name
        else:
            name = path.parent.name if path.stem in ("zephyr", "zephyr_final") else path.stem
        return {name: path}
    if args.build_dir:
        build = args.build_dir.expanduser().absolute()
        for filename in ("zephyr.map", "zephyr_final.map"):
            path = build / "zephyr" / filename
            if path.is_file():
                return {build.name: path}
        raise ValueError(f"no zephyr.map or zephyr_final.map under {build / 'zephyr'}")
    root = args.all_builds.expanduser()
    paths = {p.parent.parent.name: p for p in sorted(root.glob("*/zephyr/zephyr.map")) if p.is_file()}
    if not paths:
        raise ValueError(f"no */zephyr/zephyr.map under {root}")
    return paths


def read_baseline(path):
    data = json.loads(path.expanduser().read_text(encoding="utf-8"))

    def valid_counts(row):
        return isinstance(row, dict) and all(type(row.get(k)) is int for k in MEMORY)

    targets = data.get("targets") if isinstance(data, dict) else None
    if not isinstance(targets, dict) or not targets:
        raise ValueError(f"{path} has no baseline targets")
    for name, row in targets.items():
        if (not valid_counts(row) or not isinstance(row.get("subsystems"), dict)
                or not all(valid_counts(group) for group in row["subsystems"].values())):
            raise ValueError(f"invalid baseline counts for {name}")
    return targets


def delta(current, previous):
    def subtract(new, old):
        return {kind: new.get(kind, 0) - old.get(kind, 0) for kind in MEMORY}

    groups = current.get("subsystems", {})
    old_groups = previous.get("subsystems", {})
    changes = subtract(current, previous)
    changes["subsystems"] = {
        name: subtract(groups.get(name, {}), old_groups.get(name, {}))
        for name in sorted(groups.keys() | old_groups.keys())
    }
    return changes


def print_report(args, report, render):
    if args.json:
        print(json.dumps(report, indent=2))
    else:
        render(report)
    if args.md_out:
        try:
            args.md_out.parent.mkdir(parents=True, exist_ok=True)
            with args.md_out.open("w", encoding="utf-8") as output:
                render(report, file=output)
        except OSError as exc:
            raise argparse.ArgumentError(None, f"--md-out: {exc}") from exc


def print_parity(report, *, file=None):
    print("| Host symbol | Host | Firmware symbol | Firmware | Result |", file=file)
    print("|---|---:|---|---:|---|", file=file)
    for check in report["checks"]:
        print("| {host_symbol} | {host} | {firmware_symbol} | {firmware} | {status} |".format(**check),
              file=file)


def print_counts(name, counts, signed=False, *, file=None):
    fmt = "+d" if signed else "d"
    print(f"| {name} | {counts['flash']:{fmt}} | {counts['ram']:{fmt}} |", file=file)
    for group, row in sorted(counts["subsystems"].items()):
        print(f"| {group} | {row['flash']:{fmt}} | {row['ram']:{fmt}} |", file=file)


def print_footprint(report, *, file=None):
    for name, target in report["targets"].items():
        print(f"## {name}\n", file=file)
        print("| Subsystem | Flash (B) | RAM (B) |\n|---|---:|---:|", file=file)
        print_counts("Total", target, file=file)
        print("\n| Region | Used (B) | Capacity (B) | Used (%) |\n|---|---:|---:|---:|", file=file)
        for region, row in target["regions"].items():
            print(f"| {region} | {row['used']} | {row['capacity']} | {row['percent']:.2f} |", file=file)
        for kind, objects in target["top"].items():
            if objects:
                print(f"\n| Top {kind.upper()} objects | Bytes |\n|---|---:|", file=file)
                for obj in objects:
                    print(f"| {obj['object']} | {obj['bytes']} |", file=file)
        print(file=file)
    for name, change in report.get("diff", {}).items():
        print(f"## {name} delta ({change['state']})\n", file=file)
        print("| Subsystem | Flash delta (B) | RAM delta (B) |\n|---|---:|---:|", file=file)
        print_counts("Total", change, signed=True, file=file)
        print(file=file)
    for failure in report.get("budget_exceeded", []):
        print("Budget exceeded for {target} {memory} ({delta:+d} B, limit {limit:+d} B)".format(**failure),
              file=file)


def footprint(args):
    paths = map_paths(args)
    targets = {}
    skipped = []
    for name, path in paths.items():
        with path.open(encoding="utf-8", errors="replace") as lines:
            try:
                targets[name] = parse_map(lines, args.top)
            except ValueError as exc:
                if args.all_builds and "no recognized regions" in str(exc):
                    skipped.append(name)
                    print(f"[skip] {name}: {exc}", file=sys.stderr)
                    continue
                raise ValueError(f"{path} ({exc})") from exc
    if args.all_builds and not targets:
        raise ValueError("no embedded builds with recognized Memory Configuration regions")

    report = {"targets": targets}
    failures = []
    if args.diff:
        baseline = read_baseline(args.diff)
        limits = {"flash": args.max_flash_delta, "ram": args.max_ram_delta}
        changes = {}
        names = set(targets)
        if args.all_builds:
            names.update(baseline)
        for name in sorted(names):
            change = delta(targets.get(name, {}), baseline.get(name, {}))
            change["state"] = "matched"
            if name not in baseline:
                change["state"] = "added"
            if name not in targets:
                change["state"] = "removed"
            changes[name] = change
            for kind, limit in limits.items():
                if limit is not None and change[kind] > limit:
                    failures.append(dict(target=name, memory=kind, delta=change[kind], limit=limit))
        report.update(diff=changes, budget_exceeded=failures)
    if args.write_baseline:
        output = args.write_baseline.expanduser()
        if any(output.resolve() == path.resolve() for path in paths.values()):
            raise ValueError("baseline would overwrite an input map")
        output.write_text(json.dumps({"targets": targets}, indent=2) + "\n", encoding="utf-8")
    print_report(args, report, print_footprint)
    return int(bool(failures))


def self_test():
    """Run the companion tests against temporary fixtures only."""
    import unittest
    if __package__:
        from . import test_sirin_audit
    else:
        import test_sirin_audit

    suite = unittest.defaultTestLoader.loadTestsFromModule(test_sirin_audit)
    result = unittest.TestResult()
    suite.run(result)
    if not result.wasSuccessful() or not result.testsRun:
        for test, details in result.errors + result.failures:
            print(test, details, file=sys.stderr)
        return 1
    print("SELF-TEST OK")
    return 0


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--self-test", action="store_true", help="run the bundled fixture tests")
    commands = parser.add_subparsers(dest="command")
    protocol = commands.add_parser("parity", help="compare host and firmware wire values")
    protocol.add_argument("--host-root", type=Path, default=Path(__file__).resolve().parents[1])
    protocol.add_argument("--firmware-root", type=Path, default=Path("~/skywalker_ws/skywalker_code"))
    size = commands.add_parser("footprint", help="summarize allocated input sections by address")
    inputs = size.add_mutually_exclusive_group(required=True)
    inputs.add_argument("--map", type=Path)
    inputs.add_argument("--build-dir", type=Path)
    inputs.add_argument("--all-builds", type=Path)
    size.add_argument("--top", type=int, default=15, help="objects per memory type (default 15)")
    for command in (protocol, size):
        command.add_argument("--json", action="store_true")
        command.add_argument("--md-out", type=Path, metavar="PATH", help="also save the Markdown report")
    size.add_argument("--write-baseline", type=Path)
    size.add_argument("--diff", type=Path, help="compare target names against a JSON snapshot")
    size.add_argument("--max-flash-delta", type=int, help="maximum Flash growth in bytes per target")
    size.add_argument("--max-ram-delta", type=int, help="maximum RAM growth in bytes per target")
    args = parser.parse_args(argv)
    if args.self_test:
        return self_test()
    if not args.command:
        parser.error("choose parity, footprint or --self-test")
    if args.command == "footprint":
        if args.top < 0:
            size.error("--top must be nonnegative")
        if not args.diff and (args.max_flash_delta is not None or args.max_ram_delta is not None):
            size.error("delta limits require --diff")
    try:
        return parity(args) if args.command == "parity" else footprint(args)
    except argparse.ArgumentError as exc:
        parser.error(str(exc))
    except (OSError, ValueError) as exc:
        if args.json:
            print(json.dumps({"error": str(exc)}))
        else:
            print(f"Error reading or writing audit data ({exc})", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
