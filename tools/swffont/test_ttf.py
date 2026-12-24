"""Tests for ttf: a TrueType file from a DefineFont2/3 tag, as FFDec writes it (2026-12-10).

The numbers below are FFDec's, read from the six games' _assets/*.ttf: its first three glyphs, its rounding of
points (up, on the SWF's axes), its advance when the font has no layout (width + 100), its hdmx widths."""
import io
import struct
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import ttf  # noqa: E402
from test_export_fonts import define_font2, rect, shape  # noqa: E402

# a box 100..400 wide, 0..700 high (y down in a SWF), and a triangle with a curve
GLYPH_A = [("M", 100, 0), ("L", 100, -700), ("L", 400, -700), ("L", 400, 0), ("L", 100, 0)]
GLYPH_B = [("M", 0, 0), ("Q", 250, -600, 500, 0), ("L", 0, 0)]


def tables(data):
    n = struct.unpack_from(">H", data, 4)[0]
    out = {}
    for i in range(n):
        tag, _c, off, ln = struct.unpack_from(">4sIII", data, 12 + 16 * i)
        out[tag.decode()] = data[off:off + ln]
    return out


def cmap(t):
    """{code: glyph} of a format 4 cmap"""
    sub = t["cmap"][12:]
    segs = struct.unpack_from(">H", sub, 6)[0] // 2
    ends = struct.unpack_from(">%dH" % segs, sub, 14)
    starts = struct.unpack_from(">%dH" % segs, sub, 16 + 2 * segs)
    deltas = struct.unpack_from(">%dh" % segs, sub, 16 + 4 * segs)
    return {c: (c + d) & 0xFFFF for s, e, d in zip(starts, ends, deltas) if e != 0xFFFF for c in range(s, e + 1)}


class FromDefineFontTest(unittest.TestCase):
    def setUp(self):
        layout = (800, 200, 0, [350, 600], [rect(0, 500, -700, 0), rect(0, 500, -600, 0)], [])
        self.data = ttf.from_define_font(48, define_font2([shape(GLYPH_A), shape(GLYPH_B)], layout=layout,
                                                          name="Pixel Font"))
        self.t = tables(self.data)

    def test_tables(self):
        self.assertEqual(sorted(self.t), sorted(["OS/2", "cmap", "glyf", "hdmx", "head", "hhea", "hmtx",
                                                 "loca", "maxp", "name", "post"]))

    def test_whole_file_checksum(self):
        # head.checkSumAdjustment makes the file sum to 0xB1B0AFBA
        self.assertEqual(ttf.checksum(self.data), 0xB1B0AFBA)

    def test_ffdec_first_glyphs_then_the_swf_glyphs(self):
        count = struct.unpack_from(">H", self.t["maxp"], 4)[0]
        self.assertEqual(count, 3 + 2)
        advances = [struct.unpack_from(">H", self.t["hmtx"], 4 * i)[0] for i in range(count)]
        self.assertEqual(advances, [512, 0, 512, 350, 600])

    def test_cmap_maps_the_codes_to_glyphs_3_and_4(self):
        # FFDec's file maps only the SWF's own codes; ours also maps a space to glyph 2 (the test below)
        self.assertEqual(cmap(self.t), {32: 2, 65: 3, 66: 4})

    def test_path_backwards_with_y_up(self):
        # FFDec: contours reversed, each one's points reversed, the closing point kept
        contours = ttf.to_contours(GLYPH_A + [("Z",)], 1.0)
        self.assertEqual(contours, [[(100, 0, True), (400, 0, True), (400, 700, True), (100, 700, True),
                                     (100, 0, True)]])
        curve = ttf.to_contours(GLYPH_B, 1.0)[0]
        self.assertIn((250, 600, False), curve)

    def test_points_round_up_on_the_swf_axes(self):
        # Snailplanes: 2048 twips at 20480 an EM is 102.4 units -> 103. y turns after the rounding: SWF y 102.4
        # -> 103 -> -103, SWF y -102.4 -> -102 -> 102 (FFDec's '-' glyph: 103..204, not 102..205)
        pts = ttf.to_contours([("M", 2048, 2048), ("L", 2048, -2048), ("L", 4096, 0)], 1 / 20.0)[0]
        self.assertEqual(sorted({p[0] for p in pts}), [103, 205])
        self.assertEqual(sorted({p[1] for p in pts}), [-103, 0, 102])

    def test_family_name_is_the_swf_name(self):
        from PIL import ImageFont
        font = ImageFont.truetype(io.BytesIO(self.data), 12)
        self.assertEqual(font.getname(), ("Pixel Font", "Regular"))

    def test_hdmx_widths_are_rounded(self):
        h = self.t["hdmx"]
        size = struct.unpack_from(">I", h, 4)[0]
        rec = h[8:8 + size]                     # the first size: 11 pixels
        self.assertEqual(rec[0], 11)
        # 350 * 11 / 1024 = 3.76 -> 4, 600 * 11 / 1024 = 6.45 -> 6
        self.assertEqual(list(rec[2:2 + 5]), [6, 0, 6, 4, 6])


class NegativeAdvanceTest(unittest.TestCase):
    def test_negative_advance_is_zero_in_hmtx_and_hdmx(self):
        # the layout's advances are SI16: -40 must not stop the export (hdmx widths are bytes)
        layout = (800, 200, 0, [-40, 600], [rect(0, 500, -700, 0), rect(0, 500, -600, 0)], [])
        t = tables(ttf.from_define_font(48, define_font2([shape(GLYPH_A), shape(GLYPH_B)], layout=layout)))
        advances = [struct.unpack_from(">H", t["hmtx"], 4 * i)[0] for i in range(5)]
        self.assertEqual(advances[3:], [0, 600])
        size = struct.unpack_from(">I", t["hdmx"], 4)[0]
        rec = t["hdmx"][8:8 + size]
        self.assertEqual(list(rec[2 + 3:2 + 5]), [0, 6])

    def test_wide_glyph(self):
        # Submachine's "#" is 34540 wide in a DefineFont3 (20 units to one of ours): read as SI16 it was negative, so 0
        layout = (800, 200, 0, [34540 - 0x10000, 600], [rect(0, 500, -700, 0), rect(0, 500, -600, 0)], [])
        t = tables(ttf.from_define_font(48, define_font2([shape(GLYPH_A), shape(GLYPH_B)], layout=layout)))
        self.assertEqual(struct.unpack_from(">H", t["hmtx"], 4 * 3)[0], 34540)

    def test_negative_advance_is_zero_in_the_average_width(self):
        # OS/2 xAvgCharWidth averages the same advances as hmtx: (512 + 0 + 512 + 0 + 600) / 5, not -40 in the sum
        layout = (800, 200, 0, [-40, 600], [rect(0, 500, -700, 0), rect(0, 500, -600, 0)], [])
        t = tables(ttf.from_define_font(48, define_font2([shape(GLYPH_A), shape(GLYPH_B)], layout=layout)))
        self.assertEqual(struct.unpack_from(">h", t["OS/2"], 2)[0], 324)


class NoLayoutTest(unittest.TestCase):
    def test_advance_is_width_plus_100(self):
        data = ttf.from_define_font(48, define_font2([shape(GLYPH_A), shape(GLYPH_B)]))
        t = tables(data)
        advances = [struct.unpack_from(">H", t["hmtx"], 4 * i)[0] for i in range(5)]
        self.assertEqual(advances[3:], [300 + 100, 500 + 100])

    def test_line_metrics_are_ffdecs(self):
        data = ttf.from_define_font(48, define_font2([shape(GLYPH_A)], codes=(65,)))
        os2 = tables(data)["OS/2"]
        self.assertEqual(struct.unpack_from(">hh", os2, 68), (683, -171))


class SpaceTest(unittest.TestCase):
    """A SWF font may have no space glyph. FFDec's file then maps no U+0020, and FreeType draws a text field's
    spaces as .notdef, the hollow box."""

    def test_a_font_without_space_maps_it_to_the_empty_glyph(self):
        t = tables(ttf.from_define_font(48, define_font2([shape(GLYPH_A)], codes=(65,))))
        self.assertEqual(cmap(t), {32: 2, 65: 3})
        self.assertEqual(struct.unpack_from(">H", t["maxp"], 4)[0], 3 + 1)  # no glyph is added

    def test_a_font_with_space_keeps_its_own(self):
        t = tables(ttf.from_define_font(48, define_font2([shape([]), shape(GLYPH_A)], codes=(32, 65))))
        self.assertEqual(cmap(t), {32: 3, 65: 4})

    def test_pil_draws_no_box_for_a_space(self):
        try:
            from PIL import ImageFont
        except ImportError:
            self.skipTest("Pillow is not installed")
        data = ttf.from_define_font(48, define_font2([shape(GLYPH_A)], codes=(65,)))
        font = ImageFont.truetype(io.BytesIO(data), 64)
        self.assertIsNone(font.getmask(" ").getbbox())
        self.assertIsNotNone(font.getmask("A").getbbox())


if __name__ == "__main__":
    unittest.main()
