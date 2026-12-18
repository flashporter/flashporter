#!/usr/bin/env python3
"""Tests of tools/port.py lang_pictures / lang_assets: a language's own copy of a picture with words in it
(port/lang/pictures/<code>/<path> -> assets/lang/<code>/<path>.argb, read by as3rt.c as3_embed_path in place of the
game's picture). 2026-12-10: LevelUp's title has "a game about personal growth" drawn in it; before this a picture
could not change with the language.

    python -m unittest discover tools/tests
"""
import json
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import port  # noqa: E402


def picture(path, color):
    from PIL import Image
    path.parent.mkdir(parents=True, exist_ok=True)
    Image.new("RGBA", (4, 2), color).save(path)


class LangPicturesTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        root = Path(self.tmp.name)
        self.lang = root / "port" / "lang"
        self.romfs = root / "assets"
        self.saved = (port.LANG, port.ROMFS)
        port.LANG, port.ROMFS = self.lang, self.romfs
        # the game's pictures, converted
        for rel in ("_assets/title.png", "_assets/ready.png"):
            (self.romfs / (rel + ".argb")).parent.mkdir(parents=True, exist_ok=True)
            (self.romfs / (rel + ".argb")).write_bytes(b"x")
        for code in ("en", "tr", "fr"):
            self.lang.mkdir(parents=True, exist_ok=True)
            (self.lang / (code + ".json")).write_text(json.dumps({"code": {}}), encoding="utf-8")

    def tearDown(self):
        port.LANG, port.ROMFS = self.saved
        self.tmp.cleanup()

    def test_own_picture_over_english_one(self):
        picture(self.lang / "pictures/en/_assets/title.png", (255, 0, 0, 255))
        picture(self.lang / "pictures/tr/_assets/title.png", (0, 255, 0, 255))
        picture(self.lang / "pictures/fr/_assets/ready.png", (0, 0, 255, 255))
        tr = port.lang_pictures("tr")
        self.assertEqual(tr["_assets/title.png"], self.lang / "pictures/tr/_assets/title.png")
        self.assertNotIn("_assets/ready.png", tr)
        fr = port.lang_pictures("fr")
        self.assertEqual(fr["_assets/title.png"], self.lang / "pictures/en/_assets/title.png")  # en's, fr has none
        self.assertEqual(fr["_assets/ready.png"], self.lang / "pictures/fr/_assets/ready.png")

    def test_a_picture_the_game_does_not_have_fails(self):
        picture(self.lang / "pictures/tr/_assets/nothing.png", (0, 0, 0, 255))
        with self.assertRaises(SystemExit):
            port.lang_pictures("tr")

    def test_only_pictures(self):
        p = self.lang / "pictures/tr/_assets/title.txt"
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_text("x", encoding="utf-8")
        with self.assertRaises(SystemExit):
            port.lang_pictures("tr")

    def test_assets_written_and_old_ones_removed(self):
        picture(self.lang / "pictures/tr/_assets/title.png", (0, 255, 0, 255))
        old = self.romfs / "lang/fr/_assets/title.png.argb"  # fr's picture of an earlier run, gone from port/lang
        old.parent.mkdir(parents=True, exist_ok=True)
        old.write_bytes(b"old")
        port.lang_assets([])
        made = self.romfs / "lang/tr/_assets/title.png.argb"
        self.assertTrue(made.is_file())
        self.assertTrue(port.is_current_argb(made))
        self.assertFalse(old.exists())
        self.assertFalse((self.romfs / "lang/fr/_assets/ready.png.argb").exists())


class LangLettersTest(LangPicturesTest):
    """2026-12-18, Naya's Quest: its words are drawn from a picture of 256 letters, one for each character code
    (bfont[charCodeAt(i)]); Ş Ğ İ ı are above 255. A table's "letters" names the cell such a letter is drawn in, and the
    language's texts carry that code in its place."""

    def write(self, table):
        (self.lang / "tr.json").write_text(json.dumps(table, ensure_ascii=False), encoding="utf-8")

    def test_letters_put_in_the_texts(self):
        self.write({"letters": {"Ş": 128, "İ": 132}, "code": {"Main.a#1": "ŞİMDİ", "port.keys": "TUŞLAR"},
                    "keyboard": {"Main.b#1": "İŞ"}})
        fonts = []
        port.lang_assets(fonts)
        text = (self.romfs / "lang/tr.txt").read_text(encoding="utf-8")
        self.assertIn("Main.a#1\t\x80\x84MD\x84", text)
        self.assertIn("port.keys\tTU\x80LAR", text)
        self.assertIn("Main.b#1\t\x84\x80", (self.romfs / "lang/tr.keyboard.txt").read_text(encoding="utf-8"))
        self.assertNotIn("\x80", (self.romfs / "lang/en.txt").read_text(encoding="utf-8")
                         if (self.romfs / "lang/en.txt").exists() else "")

    def test_bad_letters_fail(self):
        for bad in ({"ŞŞ": 128}, {"Ş": 70000}, {"Ş": "x"}, ["Ş"]):
            self.write({"letters": bad, "code": {"Main.a#1": "Ş"}})
            with self.assertRaises(SystemExit):
                port.lang_assets([])


if __name__ == "__main__":
    unittest.main()
