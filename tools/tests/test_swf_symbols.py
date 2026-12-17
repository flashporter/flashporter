"""tools/swftimeline/symbols.py: the class table a game with a timeline gets (flash.display.SwfSymbols)."""
import struct
import sys
import tempfile
import unittest
from pathlib import Path

TOOLS = Path(__file__).resolve().parents[1]
for folder in ("swfdraw", "swftimeline"):
    sys.path.insert(0, str(TOOLS / folder))
import symbols  # noqa: E402
import test_draw as fx  # noqa: E402


class TestSwfSymbols(unittest.TestCase):
    def make(self, links, sources):
        movie = [fx.sprite(2, [fx.show_frame()]), fx.sprite(3, [fx.show_frame()]), fx.symbol_class(links),
                 fx.show_frame()]
        with tempfile.TemporaryDirectory() as tmp:
            swf = Path(tmp) / "a.swf"
            swf.write_bytes(fx.swf(movie))
            for name, text in sources.items():
                (Path(tmp) / name).write_text(text, encoding="utf-8")
            return symbols.source(swf, tmp)

    def test_a_subclass_is_asked_before_its_parent(self):
        text = self.make([(2, "ui.Base"), (3, "ui.Child"), (0, "Main")],
                         {"Child.as": "package ui { public class Child extends Base {} }"})
        self.assertLess(text.index("o is §ui§.§Child§) return 3;"), text.index("o is §ui§.§Base§) return 2;"))
        self.assertLess(text.index("return 2;"), text.index("o is §Main§) return 0;"))
        self.assertIn("case 3: return new §ui§.§Child§();", text)
        self.assertNotIn("case 0:", text)  # the program makes the document class itself
        self.assertIn("import §ui§.§Base§;", text)

    def test_every_class_of_the_swf_is_linked(self):
        # a sound's class is named only by a string (getDefinitionByName): the Flash compiler had it in the SWF
        text = self.make([(9, "thud1"), (0, "Main")], {"thud1.as": "package { public class thud1 extends Sound {} }"})
        self.assertIn("[§thud1§]", text)
        self.assertNotIn("is §thud1§", text)

    def test_the_table_is_walked_once_for_a_class(self):
        text = self.make([(2, "Base"), (0, "Main")], {})
        asked = text[text.index("function idOf("):text.index("function find(")]
        self.assertIn("_ids[made]", asked)
        self.assertNotIn("o is ", asked)

    def test_no_linked_class_no_table(self):
        self.assertIsNone(self.make([], {}))


if __name__ == "__main__":
    unittest.main()
