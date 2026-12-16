#!/usr/bin/env python3
"""Tests of tools/build_log.py: failed build lines sorted into kinds with a hint.

    python -m unittest discover tools/tests

The lines are written as gcc 13 / GNU ld and MSVC print them.
"""
import io
import json
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import build_log  # noqa: E402

GCC = """\
generated/game/gen/PlayState.c:12:10: fatal error: game.h: No such file or directory
   12 | #include "game.h"
compilation terminated.
platform/3ds/gpu.c:431:2: error: this 'if' clause does not guard... [-Werror=misleading-indentation]
flash/text.c:90:3: warning: implicit declaration of function 'Font_find'; did you mean 'Font_free'? [-Wimplicit-function-declaration]
/opt/devkitpro/devkitARM/bin/../lib/gcc/arm-none-eabi/14.1.0/../../../../arm-none-eabi/bin/ld: build/3ds/PlayState.o: in function `PlayState_update':
PlayState.c:(.text.PlayState_update+0x1c): undefined reference to `FlxG_shake'
PlayState.c:(.text.PlayState_update+0x2c): undefined reference to `FlxG_shake'
ld: build/3ds/b.o:(.bss.KG_deep+0x0): multiple definition of `KG_deep'; build/3ds/a.o:(.bss.KG_deep+0x0): first defined here
ld: cannot find -lcitro2d: No such file or directory
ld: game.elf section `.data' will not fit in region `ram'
collect2: error: ld returned 1 exit status
"""

MSVC = """\
PlayState.c
C:\\games\\x\\generated\\game\\gen\\PlayState.c(12): fatal error C1083: Cannot open include file: 'game.h': No such file or directory
text.c(90): warning C4013: 'Font_find' undefined; assuming extern returning int
PlayState.obj : error LNK2019: unresolved external symbol FlxG_shake referenced in function PlayState_update
b.obj : error LNK2005: KG_deep already defined in a.obj
LINK : fatal error LNK1104: cannot open file 'build\\canabalt.exe'
"""


class HintsTest(unittest.TestCase):
    def kinds(self, text):
        return [(f["kind"], f["line"]) for f in build_log.hints(text)]

    def test_gcc_and_ld(self):
        found = build_log.hints(GCC)
        self.assertEqual([f["kind"] for f in found], ["missing-header", "braces", "implicit-declaration", "undefined-symbol",
                                                     "defined-twice", "missing-library", "too-large"])
        by = {f["kind"]: f for f in found}
        self.assertIn("game.h", by["missing-header"]["hint"])
        self.assertIn("braces.py --fix", by["braces"]["hint"])
        self.assertIn("Font_find", by["implicit-declaration"]["hint"])
        self.assertIn('git grep -n "FlxG_shake"', by["undefined-symbol"]["hint"])
        self.assertEqual(by["undefined-symbol"]["line"], 7)  # the second FlxG_shake line is the same finding
        self.assertIn("KG_deep", by["defined-twice"]["hint"])
        self.assertIn("library citro2d not found", by["missing-library"]["hint"])

    def test_gcc_in_a_utf8_locale(self):
        """gcc quotes names with \u2018 \u2019 when the locale is UTF-8 (LANG=C.UTF-8 gcc 13)"""
        text = ("a.c:1:24: error: implicit declaration of function \u2018foo\u2019 [-Wimplicit-function-declaration]\n"
                "d.c:1:15: error: this \u2018if\u2019 clause does not guard... [-Werror=misleading-indentation]\n")
        found = build_log.hints(text)
        self.assertEqual([f["kind"] for f in found], ["implicit-declaration", "braces"])
        self.assertIn("foo is called without a prototype", found[0]["hint"])

    def test_msvc(self):
        self.assertEqual(self.kinds(MSVC), [("missing-header", 2), ("implicit-declaration", 3), ("undefined-symbol", 4),
                                            ("defined-twice", 5), ("missing-library", 6)])
        by = {f["kind"]: f for f in build_log.hints(MSVC)}
        self.assertIn("FlxG_shake", by["undefined-symbol"]["hint"])
        self.assertIn("KG_deep", by["defined-twice"]["hint"])

    def test_nothing_known(self):
        self.assertEqual(build_log.hints("compiled 12 of 500 files\nsomething else went wrong\n"), [])
        out = io.StringIO()
        build_log.show("nothing here", out)
        self.assertEqual(out.getvalue(), "")

    def test_bounded(self):
        text = "".join("x.c:1: undefined reference to `f%d'\n" % i for i in range(100))
        self.assertEqual(len(build_log.hints(text)), build_log.MAX_FINDINGS)

    def test_show_and_command_line(self):
        out = io.StringIO()
        build_log.show(GCC, out)
        self.assertIn("hints, not checked fixes", out.getvalue())
        with tempfile.TemporaryDirectory() as tmp:
            p = Path(tmp) / "build.log"
            p.write_text(MSVC, encoding="utf-8")
            old = sys.stdout
            sys.stdout = io.StringIO()
            try:
                build_log.main([str(p), "--json"])
                data = json.loads(sys.stdout.getvalue())
            finally:
                sys.stdout = old
            self.assertEqual(data[0]["kind"], "missing-header")
            with self.assertRaises(SystemExit):
                build_log.main([str(Path(tmp) / "missing.log")])

    def test_port_py_calls_it_on_a_failed_build(self):
        text = (Path(__file__).resolve().parents[1] / "port.py").read_text(encoding="utf-8")
        self.assertIn("from build_log import show", text)
        self.assertEqual(text.count("build_hints("), 4)  # the definition and the three failures

    def test_a_game_copy_has_it(self):
        """port.py goes into each game's engine/tools: so does the module it imports (game_sync.py ENGINE_TOOLS)"""
        sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
        import game_sync
        self.assertIn("build_log.py", game_sync.ENGINE_TOOLS)


if __name__ == "__main__":
    unittest.main()
