"""tools/pictures/picture_sheets.py: a game's pictures on sheets, each once, to look for words in them"""
import sys
import tempfile
import unittest
from pathlib import Path

from PIL import Image

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "pictures"))
import picture_sheets  # noqa: E402


class PictureSheets(unittest.TestCase):
    def make(self, path, size, color):
        path.parent.mkdir(parents=True, exist_ok=True)
        Image.new("RGBA", size, color).save(path)

    def test_each_picture_once(self):
        with tempfile.TemporaryDirectory() as d:
            g = Path(d)
            self.make(g / "original/a.png", (40, 20), (255, 0, 0, 255))
            self.make(g / "original_swf/_assets/1_a.png", (40, 20), (255, 0, 0, 255))  # the same bytes
            self.make(g / "port/assets/b.png", (40, 20), (0, 255, 0, 255))
            self.make(g / "original/tiny.png", (4, 4), (0, 0, 255, 255))  # too small for a word
            names = sorted(p.name for p, _im in picture_sheets.game_pictures(g))
            self.assertEqual(len(names), 2)
            self.assertIn("b.png", names)

    def test_sheets(self):
        with tempfile.TemporaryDirectory() as d:
            g = Path(d)
            for i in range(5):
                self.make(g / "original" / ("p%d.png" % i), (30, 10), (i * 40, 0, 0, 255))
            files = picture_sheets.write_sheets(picture_sheets.game_pictures(g), g / "out", cols=2, rows=2)
            self.assertEqual(len(files), 2)  # 4 on the first sheet, 1 on the second
            self.assertEqual(Image.open(files[0]).size, (2 * picture_sheets.CELL_W, 2 * picture_sheets.CELL_H))

    def test_old_sheets_go(self):
        with tempfile.TemporaryDirectory() as d:
            g = Path(d)
            self.make(g / "original/p.png", (30, 10), (9, 9, 9, 255))
            out = g / "build/picture_sheets"
            self.make(out / "sheet_07.png", (2, 2), (0, 0, 0, 255))
            picture_sheets.main([str(g)])
            self.assertEqual(sorted(p.name for p in out.glob("sheet_*.png")), ["sheet_00.png"])


if __name__ == "__main__":
    unittest.main()
