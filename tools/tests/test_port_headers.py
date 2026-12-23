"""A changed header of the game's port/ folder: the files that were merged with its overrides are compiled again."""
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch


class PortHeadersTest(unittest.TestCase):
    def test_changed_header(self):
        tools = Path(__file__).resolve().parents[1]
        with patch.object(sys, "path", [str(tools)] + sys.path):
            import port
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            build = root / "build" / "translated"
            merged, plain = build / "port" / "pc" / "A.c", root / "generated" / "B.c"
            header = root / "port" / "common" / "deep.h"
            for f in (merged, plain, header):
                f.parent.mkdir(parents=True, exist_ok=True)
                f.write_text("1")
            made = []

            def command(source, obj):
                made.append(Path(source).name)
                return [sys.executable, "-c", "import sys; open(sys.argv[1], 'w').write('o')", str(obj)]

            pairs = [(merged, root / "A.obj"), (plain, root / "B.obj")]
            with patch.multiple(port, ROOT=root, BUILD=build, TR=root / "generated"):
                for text, want in (("1", ["A.c", "B.c"]), ("1", []), ("2", ["A.c"]), ("2", [])):
                    header.write_text(text)
                    made.clear()
                    port.compile_changed(pairs, command, "cc", root / "objects.json")
                    self.assertEqual(sorted(made), want)

    def test_only_who_reads_a_header_and_the_precompiled_one(self):
        tools = Path(__file__).resolve().parents[1]
        with patch.object(sys, "path", [str(tools)] + sys.path):
            import port
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            gen = root / "generated" / "game"
            (gen / "gen").mkdir(parents=True)
            (gen / "gen" / "A.c").write_text('/* A.as */\n#include "../game.h"\n')
            (gen / "gen" / "B.c").write_text('#include "part.inc"\n')
            (gen / "gen" / "C.c").write_text('#include <stdio.h>\nint x;\n#include "../game.h"\n')
            (gen / "game.h").write_text('#include "gen/gen.h"\n')
            (gen / "gen" / "gen.h").write_text("1")
            (gen / "gen" / "part.inc").write_text("1")
            write = "import sys; open(sys.argv[1], 'w').write('o')"
            made = []

            def command(kind):
                def of(source, obj):
                    made.append(kind + Path(source).name)
                    return [sys.executable, "-c", write, str(obj)]
                return of
            pairs = [(gen / "gen" / (n + ".c"), root / (n + ".obj")) for n in "ABC"]
            head = root / "game.pch"
            with patch.multiple(port, ROOT=root, BUILD=root / "build", TR=root / "generated"):
                for change, want in ((None, ["A.c", "plain B.c", "plain C.c"]), (None, []), ("gen.h", ["A.c", "plain C.c"]), ("part.inc", ["plain B.c"]),
                                     ("pch", ["A.c"])):
                    if change == "pch":
                        head.unlink()
                    elif change:
                        (gen / "gen" / change).write_text("2")
                    made.clear()
                    port.compile_changed(pairs, command("plain "), "cc", root / "objects.json", pch=([sys.executable, "-c", write, str(head)], [head], command("")))
                    self.assertEqual(sorted(made), want, change)


if __name__ == "__main__":
    unittest.main()
