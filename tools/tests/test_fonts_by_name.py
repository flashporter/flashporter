"""tools/port.py fonts_by_name: a font name that several files have goes to the one with the most letters"""
import shutil
import sys
import tempfile
import unittest
from pathlib import Path

TOOLS = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(TOOLS))
import port  # noqa: E402

NOKIA = TOOLS / "flixel_src/2.55/org/flixel/data/nokiafc22.ttf"


class FontsByName(unittest.TestCase):
    def test_the_larger_file(self):
        with tempfile.TemporaryDirectory() as d:
            few, many, broken = Path(d) / "119_a.ttf", Path(d) / "13_a.ttf", Path(d) / "1_a.ttf"
            shutil.copy(NOKIA, few)
            many.write_bytes(NOKIA.read_bytes() + b"\0" * 64)
            broken.write_bytes(b"not a font")
            self.assertEqual(list(port.fonts_by_name([few, broken, many]).values()), [many])
            self.assertEqual(list(port.fonts_by_name([many, broken, few]).values()), [many])

    def test_a_copy_of_the_swfs_font_is_made_from_the_swf(self):
        # Hack Slash Crawl (2026-12-23): 478_Gotham Medium.ttf gave lines of 10 pixels, the SWF's font says 12
        names = {"Gotham Medium"}
        self.assertTrue(port.from_the_swf(Path("478_Gotham Medium.ttf"), "Gotham Medium", names))
        self.assertFalse(port.from_the_swf(Path("Gotham Medium.ttf"), "Gotham Medium", names))  # the game's own file
        self.assertFalse(port.from_the_swf(Path("9_Other.ttf"), "Other", names))


if __name__ == "__main__":
    unittest.main()
