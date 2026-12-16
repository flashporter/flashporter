"""Tests for export_fonts: fonts built in memory, a broken glyph, the outputs."""
import json
import struct
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import export_fonts as ef


def bits_needed(v):
    """the fewest bits of a signed field that hold v"""
    n = 1
    while not (-(1 << (n - 1)) <= v <= (1 << (n - 1)) - 1):
        n += 1
    return n


class BitWriter:
    """MSB-first bits, for building SHAPE records"""

    def __init__(self):
        self.bits = []

    def write(self, value, n):
        for i in range(n - 1, -1, -1):
            self.bits.append((value >> i) & 1)

    def signed(self, value, n):
        self.write(value & ((1 << n) - 1), n)

    def bytes(self):
        while len(self.bits) % 8:
            self.bits.append(0)
        out = bytearray()
        for i in range(0, len(self.bits), 8):
            b = 0
            for bit in self.bits[i:i + 8]:
                b = (b << 1) | bit
            out.append(b)
        return bytes(out)


def shape(commands):
    """a glyph SHAPE from absolute commands: ("M", x, y), ("L", x, y), ("Q", cx, cy, x, y)"""
    w = BitWriter()
    w.write(1, 4)  # NumFillBits: fill style 1 only
    w.write(0, 4)  # NumLineBits
    x = y = 0
    for c in commands:
        if c[0] == "M":
            nx, ny = c[1], c[2]
            w.write(0, 1)  # style change
            w.write(0, 1)  # new styles
            w.write(0, 1)  # line style
            w.write(1, 1)  # fill style 1
            w.write(0, 1)  # fill style 0
            w.write(1, 1)  # move to
            n = max(bits_needed(nx), bits_needed(ny), 1)
            w.write(n, 5)
            w.signed(nx, n)  # the move is absolute from the shape origin
            w.signed(ny, n)
            w.write(1, 1)  # fill style 1 = 1
            x, y = nx, ny
        elif c[0] == "L":
            nx, ny = c[1], c[2]
            dx, dy = nx - x, ny - y
            n = max(bits_needed(dx), bits_needed(dy), 2)
            w.write(1, 1)      # edge
            w.write(1, 1)      # straight
            w.write(n - 2, 4)
            if dx and dy:
                w.write(1, 1)  # general line
                w.signed(dx, n)
                w.signed(dy, n)
            elif dy:
                w.write(0, 1)
                w.write(1, 1)  # vertical
                w.signed(dy, n)
            else:
                w.write(0, 1)
                w.write(0, 1)  # horizontal
                w.signed(dx, n)
            x, y = nx, ny
        elif c[0] == "Q":
            cx, cy, nx, ny = c[1:]
            n = max(bits_needed(cx - x), bits_needed(cy - y),
                    bits_needed(nx - cx), bits_needed(ny - cy), 2)
            w.write(1, 1)      # edge
            w.write(0, 1)      # curved
            w.write(n - 2, 4)
            w.signed(cx - x, n)
            w.signed(cy - y, n)
            w.signed(nx - cx, n)
            w.signed(ny - cy, n)
            x, y = nx, ny
    w.write(0, 1)  # style change
    w.write(0, 5)  # all flags 0: end
    return w.bytes()


def rect(xmin, xmax, ymin, ymax):
    """a RECT as DefineFont2's bounds table holds it"""
    n = max(bits_needed(xmin), bits_needed(xmax), bits_needed(ymin), bits_needed(ymax))
    w = BitWriter()
    w.write(n, 5)
    w.signed(xmin, n)
    w.signed(xmax, n)
    w.signed(ymin, n)
    w.signed(ymax, n)
    return w.bytes()


GLYPH_A = [("M", 100, 0), ("L", 100, -700), ("L", 400, -700), ("L", 400, 0)]
GLYPH_B = [("M", 100, 0), ("L", 100, -350), ("Q", 250, -700, 400, -350), ("L", 400, 0)]
# a second subpath: its move must land at (50, -100), not (450, -100)
GLYPH_MULTI = GLYPH_A + [("M", 50, -100), ("L", 50, -200), ("L", 150, -200), ("L", 150, -100)]


def define_font2(shapes, codes=(65, 66), layout=None, name="TestFont", font_id=7):
    """a DefineFont2 tag body: u16 offsets, wide codes, optional layout"""
    flags = 0x04  # wide codes
    if layout is not None:
        flags |= 0x80
    body = bytearray(struct.pack("<HBB", font_id, flags, 0))
    body += bytes([len(name)]) + name.encode("ascii")
    body += struct.pack("<H", len(shapes))
    offset = 2 * len(shapes) + 2
    offsets = []
    for s in shapes:
        offsets.append(offset)
        offset += len(s)
    for o in offsets:
        body += struct.pack("<H", o)
    body += struct.pack("<H", offset)  # CodeTableOffset
    for s in shapes:
        body += s
    for c in codes:
        body += struct.pack("<H", c)
    if layout is not None:
        ascent, descent, leading, advances, bounds, kerning = layout
        body += struct.pack("<HHh", ascent, descent, leading)
        for a in advances:
            body += struct.pack("<h", a)
        for b in bounds:
            body += b
        body += struct.pack("<H", len(kerning))
        for left, right, adj in kerning:
            body += struct.pack("<HHh", left, right, adj)
    return bytes(body)


def define_font(shapes, font_id=3):
    """a DefineFont tag body: the glyph count is the first offset / 2"""
    body = bytearray(struct.pack("<H", font_id))
    offset = 2 * len(shapes)
    offsets = []
    for s in shapes:
        offsets.append(offset)
        offset += len(s)
    for o in offsets:
        body += struct.pack("<H", o)
    for s in shapes:
        body += s
    return bytes(body)


def tag_record(code, body):
    if len(body) < 63:
        return struct.pack("<H", (code << 6) | len(body)) + body
    return struct.pack("<HI", (code << 6) | 63, len(body)) + body


def swf_bytes(tags):
    """a minimal FWS movie: an empty RECT, 24 fps, one frame, the tags, End"""
    body = bytearray(b"\x08\x00")              # a 1-bit RECT of zeros: 0 x 0
    body += struct.pack("<HH", 0x1800, 1)      # 24 fps, one frame
    for code, tag_body in tags:
        body += tag_record(code, tag_body)
    body += tag_record(1, b"")                 # ShowFrame
    body += tag_record(0, b"")                 # End
    return b"FWS" + bytes([10]) + struct.pack("<I", 8 + len(body)) + body


class Font2Test(unittest.TestCase):
    def setUp(self):
        self.layout = (
            800, 200, 0,
            [350, 400],
            [rect(0, 500, -700, 0), rect(0, 500, -700, 0)],
            [(65, 66, -30)],
        )
        self.body = define_font2([shape(GLYPH_A), shape(GLYPH_B)], layout=self.layout)
        self.font = ef.parse_font_tag(48, self.body)

    def test_header(self):
        f = self.font
        self.assertEqual(f.id, 7)
        self.assertEqual(f.tag, 48)
        self.assertEqual(f.name, "TestFont")
        self.assertEqual(f.em, 1024)
        self.assertTrue(f.flags["layout"])
        self.assertTrue(f.flags["wideCodes"])
        self.assertFalse(f.flags["wideOffsets"])
        self.assertEqual(f.errors, [])

    def test_shapes(self):
        a, b = self.font.glyphs
        self.assertEqual(a.code, 65)
        self.assertEqual(b.code, 66)
        self.assertEqual(ef.svg_path(a.commands), "M 100 0 L 100 -700 L 400 -700 L 400 0 Z")
        self.assertEqual(ef.svg_path(b.commands),
                         "M 100 0 L 100 -350 Q 250 -700 400 -350 L 400 0 Z")
        self.assertEqual(ef.path_bounds(a.commands),
                         {"xmin": 100, "xmax": 400, "ymin": -700, "ymax": 0})

    def test_move_is_absolute(self):
        font = ef.parse_font_tag(48, define_font2([shape(GLYPH_MULTI)], codes=(77,)))
        self.assertEqual(
            ef.svg_path(font.glyphs[0].commands),
            "M 100 0 L 100 -700 L 400 -700 L 400 0 Z "
            "M 50 -100 L 50 -200 L 150 -200 L 150 -100 Z")

    def test_layout(self):
        f = self.font
        self.assertEqual((f.layout["ascent"], f.layout["descent"], f.layout["leading"]),
                         (800, 200, 0))
        self.assertEqual([g.advance for g in f.glyphs], [350, 400])
        self.assertEqual(f.glyphs[0].bounds,
                         {"xmin": 0, "xmax": 500, "ymin": -700, "ymax": 0})
        self.assertEqual(f.layout["kerning"],
                         [{"left": 65, "right": 66, "adjustment": -30}])

    def test_output_files(self):
        with tempfile.TemporaryDirectory() as tmp:
            files = ef.write_outputs([self.font], tmp, "both", source="test.swf")
            names = sorted(p.name for p in files)
            self.assertEqual(names, ["font_7.json", "font_7.svg", "summary.json"])
            data = json.loads((Path(tmp) / "font_7.json").read_text(encoding="utf-8"))
            self.assertEqual(data["glyph_count"], 2)
            self.assertEqual(data["code_table"], [65, 66])
            self.assertEqual(data["layout"]["ascent"], 800)
            self.assertEqual(data["glyphs"][0]["svg"],
                             "M 100 0 L 100 -700 L 400 -700 L 400 0 Z")
            self.assertEqual(data["glyphs"][1]["path"][2], ["Q", 250, -700, 400, -350])
            summary = json.loads((Path(tmp) / "summary.json").read_text(encoding="utf-8"))
            self.assertEqual(summary["fonts"][0]["name"], "TestFont")
            self.assertEqual(summary["fonts"][0]["glyph_count"], 2)
            self.assertEqual(summary["fonts"][0]["layout"]["kerning_count"], 1)
            svg = (Path(tmp) / "font_7.svg").read_text(encoding="utf-8")
            self.assertIn('<g id="glyph0" data-code="65"', svg)
            self.assertIn('d="M 100 0 L 100 -700 L 400 -700 L 400 0 Z"', svg)

    def test_cli_on_a_movie(self):
        with tempfile.TemporaryDirectory() as tmp:
            swf = Path(tmp) / "in.swf"
            swf.write_bytes(swf_bytes([(48, self.body)]))
            out = Path(tmp) / "out"
            self.assertEqual(ef.main([str(swf), str(out), "--format", "json"]), 0)
            self.assertTrue((out / "font_7.json").exists())
            self.assertFalse((out / "font_7.svg").exists())
            self.assertEqual(ef.main([str(swf), str(out), "--id", "99"]), 1)


class BrokenTest(unittest.TestCase):
    def test_truncated_glyph_is_reported_and_the_next_one_parsed(self):
        good = shape(GLYPH_A)
        truncated = shape(GLYPH_A)[:-1]  # the end record (or an edge) is cut
        font = ef.parse_font_tag(48, define_font2([truncated, good], codes=(65, 66)))
        self.assertIsNotNone(font.glyphs[0].error)
        self.assertEqual(font.glyphs[0].commands, [])
        self.assertEqual(ef.svg_path(font.glyphs[1].commands),
                         "M 100 0 L 100 -700 L 400 -700 L 400 0 Z")

    def test_truncated_offset_table(self):
        font = ef.parse_font_tag(48, struct.pack("<HBB", 7, 0x04, 0))
        self.assertEqual(font.id, 7)
        self.assertTrue(font.errors)

    def test_empty_glyph_region_is_empty_not_an_error(self):
        s = shape(GLYPH_A)
        # the second glyph has a zero-length region (its offset is the code table's)
        font = ef.parse_font_tag(48, define_font2([s, b""], codes=(65, 66)))
        self.assertEqual(font.glyphs[1].commands, [])
        self.assertIsNone(font.glyphs[1].error)

    def test_glyph_offset_past_the_code_table_is_reported(self):
        # the last glyph's offset points into the code table: its "shape" was read from the codes
        body = bytearray(define_font2([shape(GLYPH_A), b""], codes=(65, 66)))
        offsets_at = 4 + 1 + len("TestFont") + 2
        code_offset = struct.unpack_from("<H", body, offsets_at + 4)[0]  # after two u16 glyph offsets
        struct.pack_into("<H", body, offsets_at + 2, code_offset + 1)
        font = ef.parse_font_tag(48, bytes(body))
        self.assertIsNone(font.glyphs[0].error)
        self.assertEqual(ef.svg_path(font.glyphs[0].commands),
                         "M 100 0 L 100 -700 L 400 -700 L 400 0 Z")
        self.assertIn("past the code table", font.glyphs[1].error or "")
        self.assertEqual(font.glyphs[1].commands, [])
        self.assertEqual([g.code for g in font.glyphs], [65, 66])

    def test_glyph_end_past_the_code_table_is_cut(self):
        # a middle glyph whose next offset lies past the code table ends at the code table
        self.assertEqual(ef._glyph_region([4, 30], 0, 10, 20), (14, 20))
        self.assertEqual(ef._glyph_region([4, 8], 0, 10, 20), (14, 18))


class OtherTagsTest(unittest.TestCase):
    def test_define_font_offset_table(self):
        font = ef.parse_font_tag(10, define_font([shape(GLYPH_A), shape(GLYPH_B)]))
        self.assertEqual(font.id, 3)
        self.assertEqual(font.em, 1024)
        self.assertEqual(len(font.glyphs), 2)
        self.assertIsNone(font.glyphs[0].code)
        self.assertEqual(ef.svg_path(font.glyphs[1].commands),
                         "M 100 0 L 100 -350 Q 250 -700 400 -350 L 400 0 Z")

    def test_define_font4_cff_is_dumped(self):
        body = struct.pack("<HB", 9, 0x04) + b"CFFName\0" + b"\x01\x02\x03"
        font = ef.parse_font_tag(91, body)
        self.assertEqual(font.id, 9)
        self.assertEqual(font.name, "CFFName")
        self.assertTrue(font.flags["hasFontData"])
        self.assertEqual(font.cff, b"\x01\x02\x03")
        with tempfile.TemporaryDirectory() as tmp:
            ef.write_outputs([font], tmp, "svg")
            self.assertEqual((Path(tmp) / "font_9.cff").read_bytes(), b"\x01\x02\x03")
            summary = json.loads((Path(tmp) / "summary.json").read_text(encoding="utf-8"))
            self.assertEqual(summary["fonts"][0]["cff_bytes"], 3)
            self.assertIn("not parsed", summary["fonts"][0]["note"])


if __name__ == "__main__":
    unittest.main()
