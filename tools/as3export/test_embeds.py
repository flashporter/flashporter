"""Tests for embeds (the [Embed] lines and _assets named as FFDec names them) and the FFDec file layout of
export_as3 (2026-12-10)."""
import struct
import sys
import unittest
import zlib
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))

import embeds  # noqa: E402
import export_as3  # noqa: E402


def tag(code, body):
    if len(body) < 0x3F:
        return struct.pack("<H", code << 6 | len(body)) + body
    return struct.pack("<HI", code << 6 | 0x3F, len(body)) + body


def swf(tags, rate=30):
    # 320 x 240 pixels: a RECT of 5 fields, 15 bits each (6400 / 4800 twips)
    bits = "01111" + format(0, "015b") + format(6400, "015b") + format(0, "015b") + format(4800, "015b")
    bits += "0" * (-len(bits) % 8)
    rect = bytes(int(bits[i:i + 8], 2) for i in range(0, len(bits), 8))
    body = rect + struct.pack("<HH", rate << 8, 1) + b"".join(tags) + tag(0, b"")
    return b"FWS" + bytes([10]) + struct.pack("<I", 8 + len(body)) + body


def symbol_class(pairs):
    return tag(76, struct.pack("<H", len(pairs)) + b"".join(struct.pack("<H", c) + n.encode() + b"\0"
                                                            for c, n in pairs))


def lossless2(cid, w, h, rgba_premultiplied):
    argb = b"".join(bytes([p[3], p[0], p[1], p[2]]) for p in rgba_premultiplied)
    return tag(36, struct.pack("<HBHH", cid, 5, w, h) + zlib.compress(argb))


class UnpremultiplyTest(unittest.TestCase):
    def test_ffdec_java_float_rounding(self):
        # (int) (c * (255f / a)): c == a is 254 for a 191, 255 for a 140 (FFDec's files, 5557 pairs agree)
        out = embeds.unpremultiply(bytes([191, 191, 191, 191, 140, 140, 140, 140, 1, 2, 3, 0]))
        self.assertEqual(list(out), [254, 254, 254, 191, 255, 255, 255, 140, 0, 0, 0, 0])

    def test_half_alpha(self):
        self.assertEqual(list(embeds.unpremultiply(bytes([29, 50, 1, 53]))), [139, 240, 4, 53])


class RangesTest(unittest.TestCase):
    def test_unicode_ranges(self):
        self.assertEqual(embeds.unicode_ranges([32, 33, 34, 126, 161]), "U+0020-0022,U+007E-007E,U+00A1-00A1")
        self.assertEqual(embeds.unicode_ranges([]), "")


class EmbedsTest(unittest.TestCase):
    def setUp(self):
        import tempfile
        self.tmp = tempfile.TemporaryDirectory()
        pixel = [(10, 20, 30, 255)]
        data = swf([
            tag(9, bytes([0x12, 0x34, 0x56])),                  # SetBackgroundColor
            lossless2(5, 1, 1, pixel),
            lossless2(6, 1, 1, pixel),
            tag(87, struct.pack("<HI", 7, 0) + b"level data"),
            symbol_class([(5, "game.Assets_ImgHero"), (6, "a.Shared"), (6, "b.Shared"), (7, "game.Level1"),
                          (0, "game.Main")]),
        ])
        self.path = Path(self.tmp.name) / "t.swf"
        self.path.write_bytes(data)
        self.e = embeds.Embeds(self.path)

    def tearDown(self):
        self.tmp.cleanup()

    def test_file_names(self):
        self.assertEqual(self.e.file_name(5), "5_game.Assets_ImgHero.png")
        self.assertEqual(self.e.file_name(6), "6.png")              # two classes: the id alone
        self.assertEqual(self.e.file_name(7), "7_game.Level1.bin")

    def test_lines(self):
        self.assertEqual(self.e.metadata("game.Assets_ImgHero"),
                         ['[Embed(source="/_assets/5_game.Assets_ImgHero.png")]'])
        self.assertEqual(self.e.metadata("game.Level1"),
                         ['[Embed(source="/_assets/7_game.Level1.bin", mimeType="application/octet-stream")]'])
        self.assertEqual(self.e.metadata("game.Main"), [])

    def test_swf_line_on_the_document_class(self):
        self.assertEqual(self.e.class_metadata("game.Main"),
                         ['[SWF(width="320", height="240", backgroundColor="#123456", frameRate="30")]'])

    def test_write(self):
        out = Path(self.tmp.name) / "_assets"
        written = sorted(self.e.write(out))
        self.assertEqual(written, ["5_game.Assets_ImgHero.png", "6.png", "7_game.Level1.bin"])
        self.assertEqual((out / "7_game.Level1.bin").read_bytes(), b"level data")


class ErroneousJpegHeaderTest(unittest.TestCase):
    """Before SWF 8 a JPEG could start with FF D9 FF D8 before its SOI (SWF 19 spec, DefineBits). FFDec names such
    an image .jpg (ImageTag.getImageFormat: hasErrorHeader) and writes it through its JpegFixer, without the header."""
    JPEG = b"\xff\xd8\xff\xc0" + struct.pack(">H", 11) + b"\x08" + struct.pack(">HH", 1, 1) + b"\x03" + b"\0" * 6 \
        + b"\xff\xd9"

    def setUp(self):
        import tempfile
        self.tmp = tempfile.TemporaryDirectory()
        bad = b"\xff\xd9\xff\xd8" + self.JPEG
        data = swf([
            tag(21, struct.pack("<H", 5) + bad),                                          # DefineBitsJPEG2
            tag(35, struct.pack("<HI", 6, len(bad)) + bad + zlib.compress(b"\xff")),     # DefineBitsJPEG3
            tag(90, struct.pack("<HIH", 7, len(bad), 0x0100) + bad + zlib.compress(b"\xff")),  # DefineBitsJPEG4
            symbol_class([(5, "game.Pic"), (6, "game.Pic3"), (7, "game.Pic4")]),
        ])
        self.path = Path(self.tmp.name) / "t.swf"
        self.path.write_bytes(data)
        self.e = embeds.Embeds(self.path)

    def tearDown(self):
        self.tmp.cleanup()

    def test_jpeg2_is_a_jpg_without_the_header(self):
        self.assertEqual(self.e.file_name(5), "5_game.Pic.jpg")
        self.assertEqual(self.e.metadata("game.Pic"), ['[Embed(source="/_assets/5_game.Pic.jpg")]'])
        self.assertEqual(self.e.file_data(5), self.JPEG)

    def test_jpeg3_image_part_without_the_header(self):
        # the JPEG alone, as before this fix (the alpha is not merged here)
        self.assertEqual(self.e.file_name(6), "6_game.Pic3.jpg")
        self.assertEqual(self.e.file_data(6), self.JPEG)

    def test_jpeg4_is_a_picture_as_jpeg3_is(self):
        self.assertEqual(self.e.metadata("game.Pic4"), ['[Embed(source="/_assets/7_game.Pic4.jpg")]'])
        self.assertEqual(self.e.file_data(7), self.JPEG)



class MalformedTest(unittest.TestCase):
    """one broken tag must cost only its own character, never the whole export"""

    def setUp(self):
        import tempfile
        self.tmp = tempfile.TemporaryDirectory()
        self.path = Path(self.tmp.name) / "t.swf"

    def tearDown(self):
        self.tmp.cleanup()

    def test_font_tag_with_only_an_id(self):
        self.path.write_bytes(swf([
            tag(48, struct.pack("<H", 9)),                       # DefineFont2: the id and nothing more
            lossless2(5, 1, 1, [(10, 20, 30, 255)]),
            symbol_class([(9, "Bad"), (5, "Hero")]),
        ]))
        e = embeds.Embeds(self.path)
        self.assertEqual(e.metadata("Bad"), [])
        self.assertEqual(e.metadata("Hero"), ['[Embed(source="/_assets/5_Hero.png")]'])
        self.assertEqual(e.write(Path(self.tmp.name) / "out"), ["5_Hero.png"])
        self.assertTrue(any("character 9" in where for where, _why in e.errors), e.errors)

    def test_cut_symbol_class_keeps_the_names_before_the_cut(self):
        cut = tag(76, struct.pack("<H", 3) + struct.pack("<H", 5) + b"Hero\0" + struct.pack("<H", 0) + b"Main")
        self.path.write_bytes(swf([lossless2(5, 1, 1, [(10, 20, 30, 255)]), cut]))
        e = embeds.Embeds(self.path)
        self.assertEqual(e.metadata("Hero"), ['[Embed(source="/_assets/5_Hero.png")]'])
        self.assertIsNone(e.document)
        self.assertTrue(e.errors)


class Jpeg3Test(unittest.TestCase):
    """DefineBitsJPEG3 with a JPEG: the alpha merged into a PNG when Pillow can (the port turns the
    embedded file into the 3DS picture, so a .jpg there would lose the transparency)"""

    def setUp(self):
        try:
            from PIL import Image
        except ImportError:
            self.skipTest("Pillow is not installed")
        import io
        import tempfile
        im = Image.new("RGB", (2, 2), (200, 100, 50))
        buf = io.BytesIO()
        im.save(buf, "JPEG", quality=95)
        self.jpeg = buf.getvalue()
        self.alpha = bytes([0, 85, 170, 255])
        body = struct.pack("<HI", 8, len(self.jpeg)) + self.jpeg + zlib.compress(self.alpha)
        bad = struct.pack("<HI", 9, len(self.jpeg)) + self.jpeg + zlib.compress(self.alpha + b"\0")
        self.tmp = tempfile.TemporaryDirectory()
        self.path = Path(self.tmp.name) / "t.swf"
        self.path.write_bytes(swf([tag(35, body), tag(35, bad),
                                   symbol_class([(8, "game.Glass"), (9, "game.Odd")])]))

    def tearDown(self):
        self.tmp.cleanup()

    def test_merged_png(self):
        e = embeds.Embeds(self.path)
        self.assertEqual(e.file_name(8), "8_game.Glass.png")
        self.assertEqual(e.metadata("game.Glass"), ['[Embed(source="/_assets/8_game.Glass.png")]'])
        out = Path(self.tmp.name) / "_assets"
        self.assertIn("8_game.Glass.png", e.write(out))
        w, h, rgba = embeds.ea.decode_png((out / "8_game.Glass.png").read_bytes())
        self.assertEqual((w, h), (2, 2))
        self.assertEqual(rgba[3::4], self.alpha)

    def test_merged_colours_are_straight(self):
        # JPEG3 colours are premultiplied: (200, 100, 50) is clamped to the alpha, then divided by it
        # (Flash clamps, Ruffle render/src/utils.rs; FFDec DefineBitsJPEG3Tag: floor(c * 255.0 / a))
        rgba = embeds.ea.decode_png(embeds.image_png(embeds.Embeds(self.path).tags[8]))[2]
        self.assertEqual([tuple(rgba[i:i + 4]) for i in range(0, 16, 4)],
                         [(0, 0, 0, 0), (255, 255, 150, 85), (255, 150, 75, 170), (200, 100, 50, 255)])

    def test_alpha_of_another_size_keeps_the_jpeg(self):
        e = embeds.Embeds(self.path)
        self.assertEqual(e.file_name(9), "9_game.Odd.jpg")
        out = Path(self.tmp.name) / "_assets"
        self.assertIn("9_game.Odd.jpg", e.write(out))
        self.assertEqual((out / "9_game.Odd.jpg").read_bytes(), self.jpeg)

    def test_without_pillow_the_jpeg_as_before(self):
        from unittest import mock
        with mock.patch.object(embeds.ea, "_pillow", return_value=None):
            e = embeds.Embeds(self.path)
            self.assertEqual(e.file_name(8), "8_game.Glass.jpg")
            out = Path(self.tmp.name) / "_assets"
            self.assertIn("8_game.Glass.jpg", e.write(out))
        self.assertEqual((out / "8_game.Glass.jpg").read_bytes(), self.jpeg)


class LayoutTest(unittest.TestCase):
    def test_private_class_after_the_package(self):
        text = ("// x\n\npackage a.b\n{\n    import flash.utils.Proxy;\n\n    public dynamic class P extends Proxy\n"
                "    {\n        public function P()\n        {\n        }\n    }\n}\n")
        out = export_as3.outside_package(text)
        self.assertTrue(out.startswith("import flash.utils.Proxy;\n"))
        self.assertIn("\ndynamic class P extends Proxy\n{\n    public function P()\n", out)
        self.assertNotIn("public dynamic", out)


if __name__ == "__main__":
    unittest.main()
