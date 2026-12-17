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


if __name__ == "__main__":
    unittest.main()
