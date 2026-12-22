"""tools/port.py convert_font: a smooth font's letters keep the fraction of their width (format 3), a pixel font's are whole."""
import struct
import sys
import tempfile
import unittest
from pathlib import Path

ENG = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ENG / "tools"))
import port  # noqa: E402

FONT = next(iter(sorted(ENG.rglob("nokiafc22.ttf"))), None)


def widths(path):
    """{letter: width in pixels} of a .font file, and its format"""
    d = path.read_bytes()
    _magic, version, _ascent, _descent, _line, count = struct.unpack_from("<IIiiiI", d)
    at, out = 24, {}
    for _ in range(count):
        code = struct.unpack_from("<I", d, at)[0]
        at += 4
        if version == 3:
            wide, at = struct.unpack_from(">H", d, at)[0] / 256, at + 2
        else:
            wide, at = d[at], at + 1
        w, h = d[at], d[at + 1]
        at += 4 + w * h
        out[chr(code)] = wide
    assert at == len(d)
    return out, version


@unittest.skipIf(FONT is None, "no font in the engine's folder")
class TestSmoothFont(unittest.TestCase):
    def make(self, size, smooth):
        with tempfile.TemporaryDirectory() as tmp:
            port.convert_font(FONT, "f", size, Path(tmp), smooth=smooth)
            return widths(Path(tmp) / ("f_%d.font" % size))

    def test_a_smooth_text_is_as_wide_as_the_font_says(self):
        # GROW CUBE's "Lvl.MAX": seven widths rounded one by one were 4 of 45 pixels too many, and it broke into two lines
        from PIL import ImageFont
        size, text = 13, "Lvl.MAX"
        exact = ImageFont.truetype(str(FONT), size * 64).getlength(text) / 64
        got, version = self.make(size, True)
        self.assertEqual(version, 3)
        self.assertLess(abs(sum(got[c] for c in text) - exact), 0.5)

    def test_a_pixel_font_is_as_before(self):
        got, version = self.make(8, False)
        self.assertEqual(version, 2)
        self.assertTrue(all(isinstance(w, int) for w in got.values()))

    def test_letters_a_games_font_has_not_got(self):
        # Lume's own Arial has only the letters the game wrote: the German and Spanish texts showed boxes (2026-12-22)
        from PIL import ImageFont

        class Small(port.FontGlyphs):
            def has(self, ch):
                return ch < "\x7f" and super().has(ch)

        for smooth in (False, True):
            glyphs = Small(ImageFont.truetype(str(FONT), 32), 32, smooth=smooth)
            box = lambda ch: glyphs.glyph(ch)[0].getbbox()
            for ch in "ß¡¿":
                self.assertIsNotNone(glyphs.make(ch), ch)
            self.assertEqual(glyphs.glyph("ß")[1], 2 * glyphs.glyph("s")[1])
            self.assertGreater(box("¡")[3], box("!")[3])  # it hangs below the line
            self.assertEqual(box("¡")[3] - box("¡")[1], box("!")[3] - box("!")[1])
            plain, _w = glyphs.glyph("ı")
            accented, _w = glyphs.glyph("í")  # an i without its dot under the accent
            top = plain.getbbox()[1]
            stem = (0, top - 1, plain.size[0], plain.size[1])
            self.assertEqual(accented.crop(stem).tobytes(), plain.crop(stem).tobytes())


if __name__ == "__main__":
    unittest.main()
