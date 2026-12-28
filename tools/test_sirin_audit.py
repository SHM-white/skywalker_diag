"""Fixture-only tests for the SirinLink audit CLI."""

from contextlib import redirect_stdout
import io
import json
from pathlib import Path
import tempfile
import unittest

if __package__:
    from . import sirin_audit as audit
else:
    import sirin_audit as audit


FRAME = """
namespace sl {
inline constexpr quint8 Magic = 0xa5;
inline constexpr quint8 Version = 2;
inline constexpr int HeaderSize = 12;
inline constexpr int MaxPayload = 480;
inline constexpr int MaxRaw = HeaderSize + MaxPayload + 4;
inline constexpr int MaxBlock = MaxRaw + 2;
inline constexpr int MaxWire = MaxBlock + 2;
inline constexpr quint8 More = 1;
enum class Kind : quint8 { Request, Response, Event };
}
"""
MESSAGES = """
namespace sl {
namespace System { inline constexpr quint8 Id = 0; }
namespace Config { inline constexpr quint8 Id = 2; }
namespace Telemetry {
    inline constexpr quint8 Id = 4;
    enum Message : quint8 { List = 0x10, Subscribe, Data, Cancel, CancelAll };
}
enum class Status : quint16 { Ok, Accepted, BadLength = 0x0101, BadKind };
constexpr int EndCursor = 0xffff;
constexpr int TotalRate = 8000;
}
"""
HEADER = """
namespace skywalker::robotics::diagnostics {
constexpr std::size_t kMaxPayload = 480u;
constexpr std::size_t kMaxRaw = 496;
constexpr std::size_t kMaxEncoded = 498;
constexpr std::size_t kMaxWire = 500;
enum class Kind { Request = 0, Response = 1, Event = 2 };
enum class Status : std::uint16_t {
    Ok = 0, Accepted = 1, BadLength = 257, BadKind = 258,
};
}
"""
PROTOCOL = """
namespace {
constexpr std::uint8_t kMagic = 0xA5;
constexpr std::uint8_t kVersion = 2;
constexpr std::size_t kHeaderSize = 12;
}
"""
LINK = """
constexpr int kSystemService = 0;
constexpr int kConfigService = 2;
constexpr int kSourceService = 4;
constexpr int kListV2 = 0x10;
constexpr int kSubscribeV2 = 0x11;
constexpr int kDataV2 = 0x12;
constexpr int kCancelV2 = 0x13;
constexpr int kCancelAllV2 = 0x14;
constexpr int kMoreFlag = 0x01;
constexpr int kEndOfCatalog = 65535;
constexpr int kMaxTotalRateHz = 8000;
"""

MAP = """
Discarded input sections
 .text.discarded 0x08000000 0x999 discarded.o
Memory Configuration

Name             Origin             Length             Attributes
FLASH            0x08000000         0x00100000         xr
SRAM0            0x24000000         0x00050000         rw
RAM              0x24000000         0x00050000         xw
ITCM             0x00000000         0x00010000         rw
DTCM             0x20000000         0x00020000         rw
BACKUP_SRAM      0x38800000         0x00001000         rw
SRAM4            0x38000000         0x00004000         rw
EXTMEM           0x90000000         0x10000000         rw
IDT_LIST         0xffff7fff         0x00008000         rw
*default*        0x00000000         0xffffffff

Linker script and memory map
.text          0x08000000 0x300
 *(.text*)
 .text.foo     0x08000000 0x120 app/libapp.a(main.cpp.obj)
 .text.a_very_long_section_name
                0x08000120 0x20 app/libapp.a(main.cpp.obj)
 .rodata        0x08000140 0x10 modules/lib/robotics/lib.a(core.o)
 *fill*         0x08000150 0x40 ignored.o
.data           0x24000000 0x20 load address 0x08000190
 .data.wrapped_input_section
                0x24000000 0x20 app/libapp.a(main.cpp.obj)
 .bss           0x24000020 0x10 zephyr/kernel/libkernel.a(thread.c.obj)
 COMMON         0x24000030 0x08 zephyr/drivers/driver.o
 COMMON         0x24000038 0x10
 COMMON         0x24000038 0x0 zero.o
 .debug_info
                0x00000000 0x200 ignore.o
 .ARM.attributes 0x00000000 0x10 ignore.o
 .comment       0x00000000 0x20 ignore.o
 .itcm          0x00000000 0x04 modules/hal/chip.o
 .dtcm          0x20000000 0x04 libc.a(mem.o)
 .noinit        0x38800000 0x04 startup.obj
 .bss.more      0x38000000 0x04 startup.obj
 .external      0x90000000 0x10 startup.obj
 .unknown       0x24050000 0x10 outside.o
OUTPUT(zephyr/zephyr.elf elf32-littlearm)
 .text.extra    0x08001000 0x60 ignored.o
"""


class ParserTests(unittest.TestCase):
    def test_strip_comments(self):
        source = '"http://test" /* ignored\ntext */ int x; // ignored\n'
        clean = audit.strip_comments(source)
        self.assertIn('"http://test"', clean)
        self.assertIn("int x;", clean)
        self.assertNotIn("ignored", clean)
        self.assertNotIn("text", clean)
        self.assertEqual(clean.count("\n"), source.count("\n"))

    def test_expressions_and_enums(self):
        symbols, enums = audit.parse_cpp("""
            constexpr int MaxPayload = 480;
            constexpr int Count = (MaxPayload /* bytes */ - 5) / 4;
            // constexpr int Count = 100;
            enum Message { List = 0x10, /* Hidden, */ Subscribe, Data };
            enum class Kind : unsigned { A, B = 0xFFu, C, D = C + 2 };
        """)
        self.assertEqual(symbols["Count"], 118)
        self.assertEqual(enums["Message"], {"List": 16, "Subscribe": 17, "Data": 18})
        self.assertEqual(enums["Kind"], {"A": 0, "B": 255, "C": 256, "D": 258})

    def test_map_totals_and_aliases(self):
        lines = MAP.splitlines()
        alias = next(i for i, line in enumerate(lines) if line.startswith("SRAM0 "))
        swapped = lines.copy()
        swapped[alias:alias + 2] = reversed(lines[alias:alias + 2])
        for source in (lines, swapped):
            report = audit.parse_map(source, top=1)
            self.assertEqual(report["flash"], 0x150)
            self.assertEqual(report["ram"], 0x48)
            regions = report["regions"]
            self.assertNotIn("SRAM0", regions)
            self.assertNotIn("IDT_LIST", regions)
            self.assertNotIn("*default*", regions)
            self.assertEqual(regions["RAM"]["capacity"], 0x50000)
            self.assertEqual(regions["RAM"]["used"], 0x38)
            self.assertEqual(regions["ITCM"]["used"], 4)
            self.assertEqual(regions["EXTMEM"]["used"], 0x10)
            self.assertEqual(regions["FLASH"]["percent"], round(100 * 0x150 / 0x100000, 2))
            self.assertEqual(report["subsystems"]["app"], {"flash": 0x140, "ram": 0x20})
            self.assertEqual(report["subsystems"]["zephyr/kernel"]["ram"], 16)
            self.assertEqual(report["subsystems"]["zephyr/drivers"]["ram"], 8)
            self.assertEqual(report["subsystems"]["hal/cmsis"]["ram"], 4)
            self.assertEqual(report["subsystems"]["libc/libstdc++"]["ram"], 4)
            self.assertEqual(report["subsystems"]["other"]["ram"], 8)
            self.assertEqual(report["top"]["flash"], [
                {"object": "app/libapp.a(main.cpp.obj)", "bytes": 0x140}])
            self.assertEqual(report["top"]["ram"][0]["bytes"], 32)
        self.assertEqual(audit.subsystem("/app/lib/robotics/core.o"), "lib/robotics")


class CommandTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)

    def write(self, relative, contents):
        path = self.root / relative
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(contents, encoding="utf-8")
        return path

    def run_json(self, expected, *args):
        output = io.StringIO()
        with redirect_stdout(output):
            code = audit.main([str(a) for a in args] + ["--json"])
        self.assertEqual(code, expected, output.getvalue())
        return json.loads(output.getvalue())

    def test_parity_and_drift(self):
        self.write("host/src/protocol/frame.h", FRAME)
        self.write("host/src/protocol/messages.h", MESSAGES)
        header = self.write("fw/include/robotics/diagnostics/sirin_link_protocol.hpp", HEADER)
        self.write("fw/lib/robotics/sirin_link_protocol.cpp", PROTOCOL)
        link = self.write("fw/lib/robotics/sirin_link.cpp", LINK)
        args = ("parity", "--host-root", self.root / "host", "--firmware-root", self.root / "fw")
        report = self.run_json(0, *args)
        self.assertTrue(report["ok"])
        self.assertEqual(len(report["checks"]), 18 + 3 + 4)

        header.write_text(HEADER.replace("Event = 2", "Event = 3")
                          .replace("BadLength = 257", "BadLength = 259")
                          .replace("BadKind", "Extra"), encoding="utf-8")
        link.write_text(LINK.replace("0x11", "0x42").replace("kSourceService", "removed"),
                        encoding="utf-8")
        report = self.run_json(1, *args)
        self.assertFalse(report["ok"])
        failures = {c["host_symbol"]: c["status"] for c in report["checks"] if c["status"] != "ok"}
        self.assertEqual(failures, {
            "Telemetry::Id": "missing firmware", "Telemetry::Subscribe": "mismatch",
            "Kind::Event": "mismatch", "Status::BadLength": "mismatch",
            "Status::BadKind": "missing firmware", "Status::Extra": "missing host",
        })

    def test_baseline_and_budgets(self):
        path = self.write("board/zephyr/zephyr.map", MAP)
        baseline = self.root / "snapshot.json"
        self.run_json(0, "footprint", "--map", path, "--write-baseline", baseline)
        path.write_text(MAP.replace("0x120 app/", "0x130 app/")
                        .replace("0x08 zephyr/", "0x0c zephyr/"), encoding="utf-8")
        args = ("footprint", "--build-dir", self.root / "board", "--diff", baseline)
        result = self.run_json(0, *args, "--max-flash-delta", 16, "--max-ram-delta", 4)
        change = result["diff"]["board"]
        self.assertEqual((change["flash"], change["ram"]), (16, 4))
        self.assertEqual(change["subsystems"]["app"]["flash"], 16)
        self.assertEqual(change["subsystems"]["zephyr/drivers"]["ram"], 4)
        self.assertEqual(result["budget_exceeded"], [])
        for kind, limit in (("flash", 15), ("ram", 3)):
            result = self.run_json(1, *args, f"--max-{kind}-delta", limit)
            self.assertEqual(result["budget_exceeded"][0]["memory"], kind)

    def test_discovery_and_fallback(self):
        self.write("z/zephyr/zephyr.map", MAP)
        self.write("a/zephyr/zephyr.map", MAP)
        self.write("b/zephyr/zephyr_final.map", MAP)
        report = self.run_json(0, "footprint", "--all-builds", self.root, "--top", 0)
        self.assertEqual(list(report["targets"]), ["a", "z"])
        self.assertEqual(report["targets"]["a"]["top"]["ram"], [])
        report = self.run_json(0, "footprint", "--build-dir", self.root / "b")
        self.assertEqual(report["targets"]["b"]["flash"], 0x150)


if __name__ == "__main__":
    unittest.main()
