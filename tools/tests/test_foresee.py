#!/usr/bin/env python3
"""Tests of tools/foresee.py: scenes from the files a play asked for.

    python -m unittest discover tools/tests
"""
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import foresee  # noqa: E402

LOG = "2 menu.png\n2 @system 8\n10 menu.png\n12 cursor.png\n300 @system 64\n300 menu.png\n320 level.png\n"


class ForeseeTest(unittest.TestCase):
    def test_scenes(self):
        self.assertEqual(foresee.scenes(LOG), [["menu.png", "@system 8", "cursor.png"], ["@system 64"], ["level.png"]])

    def test_plays(self):
        other = "2 menu.png\n400 shop.png\n"
        self.assertEqual(foresee.text([other, LOG, "2 menu.png\n90 cursor.png\n"]),
                         "menu.png\n@system 8\ncursor.png\n\n@system 64\n\nlevel.png\n--\nmenu.png\n\nshop.png\n")

    def test_nothing_learned(self):
        with tempfile.TemporaryDirectory() as folder:
            out = Path(folder) / "foresee.txt"
            out.write_text("old", encoding="utf-8")
            self.assertEqual(foresee.write([Path(folder) / "none.log"], out), 0)
            self.assertFalse(out.exists())


if __name__ == "__main__":
    unittest.main()
