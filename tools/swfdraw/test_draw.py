"""The tests of tools/swfdraw: shapes, matrices, sprites, depth order, masks
of malformed tags, curves, and the output formats.

    python tools/swfdraw/test_draw.py

Fixtures are built in memory: a small tag writer (bits, RECT, MATRIX, CXFORM)
and the SWF around it, then read by movie.read_movie through a temporary file.
"""
import os
import struct
import sys
import tempfile
import unittest
import zlib
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))

import draw  # noqa: E402
import movie  # noqa: E402
import output  # noqa: E402
import shape  # noqa: E402
import swfread  # noqa: E402

try:  # the optional decoder of movie.py
    from PIL import Image
    HAVE_PIL = True
except ImportError:
    HAVE_PIL = False


# --- a fixture writer ----------------------------------------------------------

class Bits:
    def __init__(self):
        self.out = []
        self.acc = 0
        self.n = 0

    def write(self, v, n):
        for i in range(n - 1, -1, -1):
            self.acc = (self.acc << 1) | ((v >> i) & 1)
            self.n += 1
            if self.n == 8:
                self.out.append(self.acc)
                self.acc = 0
                self.n = 0

    def signed(self, v, n):
        self.write(v & ((1 << n) - 1), n)

    def align(self):
        while self.n:
            self.write(0, 1)

    def bytes(self):
        self.align()
        return bytes(self.out)


def rect(xmin, xmax, ymin, ymax):
    vals = [xmin, xmax, ymin, ymax]
    n = max([abs(v).bit_length() + 1 for v in vals] + [1])
    b = Bits()
    b.write(n, 5)
    for v in vals:
        b.signed(v, n)
    return b.bytes()


def matrix(a=1.0, b=0.0, c=0.0, d=1.0, tx=0, ty=0):
    m = Bits()
    sx, sy = int(round(a * 65536)), int(round(d * 65536))
    if sx != 65536 or sy != 65536:
        m.write(1, 1)
        n = max(1, max(abs(sx), abs(sy)).bit_length() + 1)
        m.write(n, 5)
        m.signed(sx, n)
        m.signed(sy, n)
    else:
        m.write(0, 1)
    rb, rc = int(round(b * 65536)), int(round(c * 65536))
    if rb or rc:
        m.write(1, 1)
        n = max(1, max(abs(rb), abs(rc)).bit_length() + 1)
        m.write(n, 5)
        m.signed(rb, n)
        m.signed(rc, n)
    else:
        m.write(0, 1)
    n = max(1, max(abs(tx), abs(ty)).bit_length() + 1)
    m.write(n, 5)
    m.signed(tx, n)
    m.signed(ty, n)
    return m.bytes()


def cxform(mult=(256, 256, 256, 256), add=(0, 0, 0, 0)):
    b = Bits()
    has_mult = any(v != 256 for v in mult)
    has_add = any(v != 0 for v in add)
    b.write(1 if has_add else 0, 1)
    b.write(1 if has_mult else 0, 1)
    n = max([abs(v).bit_length() + 1 for v in list(mult) + list(add)] + [1])
    b.write(n, 4)
    if has_mult:
        for v in mult:
            b.write(v, n)
    if has_add:
        for v in add:
            b.signed(v, n)
    return b.bytes()


def tag(code, body):
    if len(body) < 63:
        return struct.pack("<H", (code << 6) | len(body)) + body
    return struct.pack("<HI", (code << 6) | 63, len(body)) + body


def swf(tags, width=11000, height=8000):
    body = rect(0, width, 0, height) + struct.pack("<HH", 12 * 256, 1)
    body += b"".join(tags) + struct.pack("<H", 0)
    return b"FWS" + bytes([10]) + struct.pack("<I", len(body) + 8) + body


def _line_edge(b, p, q):
    """a straight edge record from p to q"""
    dx, dy = q[0] - p[0], q[1] - p[1]
    n = max(0, max(abs(dx), abs(dy)).bit_length() - 1)
    b.write(1, 1)  # an edge
    b.write(1, 1)  # straight
    b.write(n, 4)
    if dx and dy:
        b.write(1, 1)
        b.signed(dx, n + 2)
        b.signed(dy, n + 2)
    elif dx:
        b.write(0, 1)
        b.write(0, 1)
        b.signed(dx, n + 2)
    else:
        b.write(0, 1)
        b.write(1, 1)
        b.signed(dy, n + 2)


def _rect_edges(b, box):
    x0, y0, x1, y1 = box
    for p, q in (((x0, y0), (x1, y0)), ((x1, y0), (x1, y1)), ((x1, y1), (x0, y1)), ((x0, y1), (x0, y0))):
        _line_edge(b, p, q)


def split_square_shape(sid, size=2000, color=(255, 0, 0, 255)):
    """One fill whose outline comes in three pieces, as Flash writes the faces of a bevelled tile (GROW CUBE's
    buttons): A->B->C on the fill's right side (fill1), then D->C and A->D on its left (fill0), each after a move."""
    a, bb, c, d = (0, 0), (size, 0), (size, size), (0, size)
    out = struct.pack("<H", sid) + rect(0, size, 0, size) + bytes([1, 0x00]) + bytes(color) + bytes([0])
    b = Bits()
    b.write(1, 4)
    b.write(0, 4)
    b.write(0, 1)
    b.write(0x01 | 0x04, 5)  # moveTo A, fill1 = 1
    b.write(16, 5)
    b.signed(a[0], 16)
    b.signed(a[1], 16)
    b.write(1, 1)
    _line_edge(b, a, bb)
    _line_edge(b, bb, c)
    for start, end in ((d, c), (a, d)):
        b.write(0, 1)
        b.write(0x01 | 0x02 | 0x04, 5)  # moveTo, fill0 = 1, fill1 = 0
        b.write(16, 5)
        b.signed(start[0], 16)
        b.signed(start[1], 16)
        b.write(1, 1)
        b.write(0, 1)
        _line_edge(b, start, end)
    b.write(0, 1)
    b.write(0, 5)
    return tag(32, out + b.bytes())


def shape_tag(code, sid, box, color=(255, 0, 0, 255), bounds=None, line=None):
    """A shape of one rectangle contour: fill style 1, or a line style 1 of
    (width, color) when line is given."""
    rgba = code not in (2, 22)
    x0, y0, x1, y1 = box
    bounds = bounds or (min(x0, x1), max(x0, x1), min(y0, y1), max(y0, y1))
    out = struct.pack("<H", sid) + rect(*bounds)
    fills = [] if line else [bytes([0x00]) + (bytes(color) if rgba else bytes(color[:3]))]
    out += bytes([len(fills)]) + b"".join(fills)
    lines = [struct.pack("<H", line[0]) + (bytes(line[1]) if rgba else bytes(line[1][:3]))] if line else []
    out += bytes([len(lines)]) + b"".join(lines)
    b = Bits()
    b.write(1 if fills else 0, 4)  # NumFillBits
    b.write(1 if lines else 0, 4)  # NumLineBits
    b.write(0, 1)  # a style change
    b.write(0x01 | (0x04 if fills else 0x08), 5)  # moveTo + fill1 / line
    b.write(16, 5)
    b.signed(x0, 16)
    b.signed(y0, 16)
    if fills:
        b.write(1, 1)
    if lines:
        b.write(1, 1)
    _rect_edges(b, box)
    b.write(0, 1)  # EndShapeRecord
    b.write(0, 5)
    return tag(code, out + b.bytes())


def two_box_shape(sid, box1, box2, color=(255, 0, 0, 255)):
    """One fill style 1 over two square contours: for the winding rule."""
    out = struct.pack("<H", sid) + rect(0, 3000, 0, 3000)
    out += bytes([1, 0x00]) + bytes(color)
    out += bytes([0])
    b = Bits()
    b.write(1, 4)
    b.write(0, 4)
    for box in (box1, box2):
        b.write(0, 1)
        b.write(0x01 | 0x04, 5)
        b.write(16, 5)
        b.signed(box[0], 16)
        b.signed(box[1], 16)
        b.write(1, 1)
        _rect_edges(b, box)
    b.write(0, 1)
    b.write(0, 5)
    return tag(32, out + b.bytes())


def le16(b, v):
    """A UI16 of the bit stream: low byte first (SWF's little-endian)."""
    b.write(v & 255, 8)
    b.write((v >> 8) & 255, 8)


def painted_shape(sid, box, fill, line=None):
    """A Shape3 whose fill style 1 and shape records are written into ONE bit
    stream (as SWF packs them: a gradient's 4-bit stop count is not realigned):
    fill(b) writes the fill style, line(b) the line style."""
    x0, y0, x1, y1 = box
    b = Bits()
    le16(b, sid)
    for byte in rect(min(x0, x1), max(x0, x1), min(y0, y1), max(y0, y1)):
        b.write(byte, 8)
    b.write(1, 8)  # one fill style
    fill(b)
    b.write(1 if line else 0, 8)
    if line:
        line(b)
    b.write(1, 4)  # NumFillBits
    b.write(1 if line else 0, 4)  # NumLineBits
    b.write(0, 1)
    b.write(0x01 | 0x04 | (0x08 if line else 0), 5)
    b.write(16, 5)
    b.signed(x0, 16)
    b.signed(y0, 16)
    b.write(1, 1)
    if line:
        b.write(1, 1)
    _rect_edges(b, box)
    b.write(0, 1)
    b.write(0, 5)
    return tag(32, b.bytes())


def solid_fill(color):
    def write(b):
        b.write(0x00, 8)
        for v in color:
            b.write(v, 8)
    return write


def linear_fill(stops, matrix_bytes):
    def write(b):
        b.write(0x10, 8)
        for byte in matrix_bytes:
            b.write(byte, 8)
        b.write(len(stops), 8)  # UB[2] spread, UB[2] interpolation, UB[4] NumGradients
        for ratio, r, g, bl, a in stops:
            b.write(ratio, 8)
            for v in (r, g, bl, a):
                b.write(v, 8)
    return write


def newstyles_shape(sid, box1, box2, shift=(500, 500), line=0):
    """A Shape3 with two style sets: the second (StateNewStyles) starts at an
    odd bit position, so its arrays must be read from the next byte boundary.
    line: the first set has a black line of that width too."""
    b = Bits()
    le16(b, sid)
    for byte in rect(0, 2500, 0, 2500):
        b.write(byte, 8)
    b.write(1, 8)  # one fill: red
    b.write(0x00, 8)
    for v in (255, 0, 0, 255):
        b.write(v, 8)
    b.write(1 if line else 0, 8)
    if line:
        for v in (line & 255, line >> 8, 0, 0, 0, 255):
            b.write(v, 8)
    b.write(1, 4)
    b.write(1 if line else 0, 4)
    # a move + fill1 record, then the first contour
    b.write(0, 1)
    b.write(0x01 | 0x04 | (0x08 if line else 0), 5)
    b.write(1, 5)  # moveBits
    b.signed(0, 1)
    b.signed(0, 1)
    b.write(1, 1)  # fill1 = 1
    if line:
        b.write(1, 1)
    _rect_edges(b, box1)
    # move + fill0 + fill1 + newStyles: 15 bits, so the arrays start mid-byte
    b.write(0, 1)
    b.write(0x01 | 0x02 | 0x04 | 0x10 | (0x08 if line else 0), 5)
    b.write(12, 5)  # moveBits
    b.signed(shift[0], 12)
    b.signed(shift[1], 12)
    b.write(0, 1)  # fill0 = 0
    b.write(0, 1)  # fill1 = 0
    if line:
        b.write(0, 1)
    b.align()      # the arrays are written from the next byte boundary
    b.write(1, 8)  # one fill: blue
    b.write(0x00, 8)
    for v in (0, 0, 255, 255):
        b.write(v, 8)
    b.write(0, 8)  # no lines
    b.write(1, 4)
    b.write(0, 4)
    b.write(0, 1)
    b.write(0x04, 5)  # fill1 = 1 (of the new set); no move: the pen stays at shift
    b.write(1, 1)
    _rect_edges(b, box2)
    b.write(0, 1)
    b.write(0, 5)
    return tag(32, b.bytes())


def moved_shape(sid):
    """Two squares: the second MoveTo is stored (0,0) - absolute in Flash, a
    delta from the pen (back at 500,500) per the spec's wording."""
    b = Bits()
    le16(b, sid)
    for byte in rect(0, 2000, 0, 2000):
        b.write(byte, 8)
    b.write(1, 8)
    b.write(0x00, 8)
    for v in (255, 0, 0, 255):
        b.write(v, 8)
    b.write(0, 8)
    b.write(1, 4)
    b.write(0, 4)
    b.write(0, 1)
    b.write(0x05, 5)
    b.write(10, 5)
    b.signed(500, 10)
    b.signed(500, 10)
    b.write(1, 1)  # fill1 = 1
    _rect_edges(b, (500, 500, 1500, 1500))
    # the pen is back at (500,500); this move is (0,0)
    b.write(0, 1)
    b.write(0x01, 5)
    b.write(10, 5)
    b.signed(0, 10)
    b.signed(0, 10)
    _rect_edges(b, (0, 0, 400, 400))  # fill1 is still 1
    b.write(0, 1)
    b.write(0, 5)
    return tag(32, b.bytes())


def bitmap_fill(bid, matrix_bytes):
    def write(b):
        b.write(0x20, 8)  # repeating smoothed bitmap
        le16(b, bid)
        for byte in matrix_bytes:
            b.write(byte, 8)
    return write


def lossless2(sid, w, h, pixels):
    """DefineBitsLossless2, format 5 (32-bit): pixels are (r, g, b, a), stored ARGB."""
    raw = b"".join(bytes([a, r, g, b]) for r, g, b, a in pixels)
    return tag(36, struct.pack("<HBHH", sid, 5, w, h) + zlib.compress(raw))


def shape4(sid, box, color=(255, 0, 0, 255), style=0, limit=False):
    """DefineShape4: bounds, edge bounds, the flags byte, a solid fill and a
    LINESTYLE2 line (0 width: only its record is read)."""
    x0, y0, x1, y1 = box
    rb = rect(min(x0, x1), max(x0, x1), min(y0, y1), max(y0, y1))
    b = Bits()
    le16(b, sid)
    for byte in rb:
        b.write(byte, 8)
    for byte in rb:  # edge bounds
        b.write(byte, 8)
    b.write(0x04, 8)  # UsesFillWindingRule
    b.write(1, 8)
    b.write(0x00, 8)
    for v in color:
        b.write(v, 8)
    b.write(1, 8)  # one line style
    le16(b, 0)  # width
    le16(b, style)  # LINESTYLE2 flags, as bits of the little-endian UI16: join at 4-5, has fill at 3
    if limit:
        le16(b, 3 << 8)  # a miter join's limit, 3.0
    for v in color:
        b.write(v, 8)
    b.write(1, 4)
    b.write(1, 4)
    b.write(0, 1)
    b.write(0x05, 5)
    b.write(16, 5)
    b.signed(x0, 16)
    b.signed(y0, 16)
    b.write(1, 1)
    _rect_edges(b, box)
    b.write(0, 1)
    b.write(0, 5)
    return tag(83, b.bytes())


def place2(char, depth, m=None, cx=None, move=False, clip=None):
    f = (0x01 if move else 0) | (0x02 if char is not None else 0) | (0x04 if m is not None else 0)
    f |= 0x08 if cx is not None else 0
    f |= 0x40 if clip is not None else 0
    body = struct.pack("<BH", f, depth)
    if char is not None:
        body += struct.pack("<H", char)
    if m is not None:
        body += m
    if cx is not None:
        body += cx
    if clip is not None:
        body += struct.pack("<H", clip)
    return tag(26, body)


def place3(char, depth, m=None):
    f = 0x0002 | (0x0004 if m is not None else 0)
    body = struct.pack("<HH", f, depth)
    if char is not None:
        body += struct.pack("<H", char)
    if m is not None:
        body += m
    return tag(70, body)


def sprite(sid, inner, frames=1):
    return tag(39, struct.pack("<HH", sid, frames) + b"".join(inner))


def show_frame():
    return tag(1, b"")


def exports(pairs):
    return tag(56, struct.pack("<H", len(pairs)) + b"".join(
        struct.pack("<H", cid) + name.encode() + b"\0" for cid, name in pairs))


def symbol_class(pairs):
    return tag(76, struct.pack("<H", len(pairs)) + b"".join(
        struct.pack("<H", cid) + name.encode() + b"\0" for cid, name in pairs))


def text_tag(sid, bounds):
    """DefineText: id, bounds, then bytes nothing here reads (its room is kept)."""
    return tag(11, struct.pack("<H", sid) + rect(*bounds) + b"\x00" * 8)


def button2(bid, records):
    """DefineButton2: (state, character id, depth, matrix, cxform bytes)."""
    body = struct.pack("<HBH", bid, 0, 0)
    for state, ch, depth, mat, cx in records:
        body += bytes([state]) + struct.pack("<HH", ch, depth) + mat + cx
    return tag(34, body + b"\x00")


def button(bid, records):
    """DefineButton: (state, character id, depth, matrix), no cxform a record."""
    body = struct.pack("<H", bid)
    for state, ch, depth, mat in records:
        body += bytes([state]) + struct.pack("<HH", ch, depth) + mat
    return tag(7, body + b"\x00")


def jpeg2(sid, data):
    """DefineBitsJPEG2: a JPEG, PNG or GIF payload."""
    return tag(21, struct.pack("<H", sid) + data)


def jpeg3(sid, data, alpha):
    """DefineBitsJPEG3: the image, then zlib alpha."""
    return tag(35, struct.pack("<H", sid) + struct.pack("<I", len(data)) + data + zlib.compress(bytes(alpha)))


def load(data):
    with tempfile.NamedTemporaryFile(suffix=".swf", delete=False) as f:
        f.write(data)
        name = f.name
    try:
        return movie.read_movie(name)
    finally:
        os.unlink(name)


def pixel(rgba, w, x, y):
    o = (y * w + x) * 4
    return tuple(rgba[o:o + 4])


def inflate(block):
    zlen, rawlen = struct.unpack_from("<II", block)
    raw = zlib.decompress(block[8:8 + zlen], -15)
    assert len(raw) == rawlen
    return raw


def decode_argb(data):
    word, h = struct.unpack_from("<II", data)
    w = word & output.ARGB_WIDTH
    p = 8
    if word & output.ARGB_PALETTE:
        count = struct.unpack_from("<I", data, p)[0]
        p += 4
        pal = list(struct.unpack_from("<%dI" % count, data, p))
        p += 4 * count
        raw = inflate(data[p:]) if word & output.ARGB_DEFLATE else data[p:]
        px = [pal[i] for i in raw]
    elif word & output.ARGB_RLE:
        raw = inflate(data[p:]) if word & output.ARGB_DEFLATE else data[p:]
        tokens = struct.unpack("<%dI" % (len(raw) // 4), raw)
        px, k = [], 0
        while k < len(tokens):
            t = tokens[k]
            k += 1
            n = t & 0x7FFFFFFF
            if t & 0x80000000:
                px += [tokens[k]] * n
                k += 1
            else:
                px += list(tokens[k:k + n])
                k += n
    else:
        raw = inflate(data[p:]) if word & output.ARGB_DEFLATE else data[p:]
        px = list(struct.unpack("<%dI" % (len(raw) // 4), raw))
    return w, h, px


# --- tests ---------------------------------------------------------------------

class ShapeTest(unittest.TestCase):
    def test_rectangle(self):
        m = load(swf([shape_tag(2, 1, (0, 0, 2000, 2000))]))
        w, h, rgba = draw.render(m, 1)
        self.assertEqual((w, h), (100, 100))
        self.assertEqual(pixel(rgba, w, 50, 50), (255, 0, 0, 255))
        self.assertEqual(pixel(rgba, w, 0, 0), (255, 0, 0, 255))
        self.assertEqual(pixel(rgba, w, 99, 99), (255, 0, 0, 255))

    def test_shape3_alpha(self):
        m = load(swf([shape_tag(32, 1, (0, 0, 2000, 2000), color=(255, 0, 0, 128))]))
        w, h, rgba = draw.render(m, 1, ss=1)
        self.assertEqual(pixel(rgba, w, 50, 50), (255, 0, 0, 128))

    def test_bounds_bigger_than_the_drawing(self):
        m = load(swf([shape_tag(2, 1, (0, 0, 1000, 1000), bounds=(0, 2000, 0, 2000))]))
        w, h, rgba = draw.render(m, 1)
        self.assertEqual((w, h), (100, 100))
        self.assertEqual(pixel(rgba, w, 25, 25), (255, 0, 0, 255))
        self.assertEqual(pixel(rgba, w, 75, 75), (0, 0, 0, 0))

    def test_stroke(self):
        m = load(swf([shape_tag(32, 1, (0, 0, 2000, 2000), line=(200, (0, 255, 0, 255)))]))
        w, h, rgba = draw.render(m, 1)
        self.assertEqual((w, h), (100, 100))
        self.assertEqual(pixel(rgba, w, 50, 2)[:3], (0, 255, 0))  # on the top edge
        self.assertEqual(pixel(rgba, w, 50, 50), (0, 0, 0, 0))    # the inside is not filled

    def test_open_stroke_stays_open(self):
        # Flash closes a fill's outline, never a line's: Microputt's walls are open polylines, and the segment
        # that closed one stood across the course (2026-12-11)
        out = struct.pack("<H", 1) + rect(0, 2000, 0, 2000)
        out += bytes([0, 1]) + struct.pack("<H", 200) + bytes((0, 255, 0, 255))  # no fill; one line style
        b = Bits()
        b.write(0, 4)  # NumFillBits
        b.write(1, 4)  # NumLineBits
        b.write(0, 1)  # a style change: moveTo (0, 0) + line style 1
        b.write(0x01 | 0x08, 5)
        b.write(16, 5)
        b.signed(0, 16)
        b.signed(0, 16)
        b.write(1, 1)
        for dx, dy in ((2000, 0), (0, 2000)):  # along the top, then down the right side: two sides of a square
            b.write(1, 1)  # an edge
            b.write(1, 1)  # straight
            b.write(11, 4)
            b.write(1, 1)  # a general line
            b.signed(dx, 13)
            b.signed(dy, 13)
        b.write(0, 1)  # EndShapeRecord
        b.write(0, 5)
        w, h, rgba = draw.render(load(swf([tag(32, out + b.bytes())])), 1)
        self.assertEqual(pixel(rgba, w, 50, 2)[:3], (0, 255, 0))
        self.assertEqual(pixel(rgba, w, 97, 50)[:3], (0, 255, 0))
        self.assertEqual(pixel(rgba, w, 50, 50), (0, 0, 0, 0))  # no line back to where it began

    def test_stroke_ends_and_joins_are_solid(self):
        # the discs of the joins were wound against the edges' quads: under non-zero the two cancelled and a
        # stroke had holes at every corner (2026-12-11, Microputt's walls)
        m = load(swf([shape_tag(32, 1, (0, 0, 2000, 2000), line=(200, (0, 255, 0, 255)))]))
        w, h, rgba = draw.render(m, 1)
        for x, y in ((2, 2), (97, 2), (97, 97), (2, 97)):  # each corner, where an edge and a join overlap
            self.assertEqual(pixel(rgba, w, x, y), (0, 255, 0, 255), (x, y))

    def test_fill_outline_in_pieces_is_joined(self):
        # a fill's edges come as pieces (the right and the left side of the edges, a move between them) and the
        # outline is where they meet: each piece closed on its own gave one triangle of the square and nothing of
        # the rest (GROW CUBE's buttons had a grey triangle and the scene behind the other half, 2026-12-11)
        w, h, rgba = draw.render(load(swf([split_square_shape(1)])), 1)
        self.assertEqual(pixel(rgba, w, 90, 10), (255, 0, 0, 255))  # in the triangle A-B-C
        self.assertEqual(pixel(rgba, w, 10, 90), (255, 0, 0, 255))  # in the other one, A-C-D
        self.assertEqual(pixel(rgba, w, 50, 50), (255, 0, 0, 255))

    def test_curve_flatten(self):
        pts = shape.flatten((0, 0), (100, 0), (100, 100))
        self.assertEqual(pts[-1], (100, 100))
        self.assertGreater(len(pts), 1)
        # every point is near the curve x^2-ish: just check it stays in the box
        for x, y in pts:
            self.assertTrue(0 <= x <= 100 and 0 <= y <= 100)
        self.assertEqual(shape.flatten((0, 0), (50, 0), (100, 0)), [(100, 0)])  # already a chord

    def test_malformed_shape(self):
        bad = tag(32, struct.pack("<H", 1) + b"\x00\x00")
        m = load(swf([bad]))
        self.assertTrue(m.errors)
        self.assertIn(1, m.unsupported)
        self.assertNotIn(1, m.shapes)
        with self.assertRaises(shape.ShapeError):
            shape.read_shape(32, struct.pack("<H", 1) + b"\x00\x00")
        with self.assertRaises(draw.DrawError):
            draw.render(m, 1)

    def test_shape4(self):
        m = load(swf([shape4(1, (0, 0, 2000, 2000))]))
        s = m.shapes[1]
        self.assertTrue(s.winding_nonzero)
        self.assertEqual(len(s.paths), 1)  # the fill (the 0-width line has no edges)
        w, h, rgba = draw.render(m, 1)
        self.assertEqual(pixel(rgba, w, 50, 50), (255, 0, 0, 255))

    def test_end_tag_is_no_frame(self):
        m = load(swf([shape4(1, (0, 0, 2000, 2000)), place2(1, 1, matrix()), show_frame()]))
        self.assertEqual(len(m.root), 1)

    def test_shape4_miter_join(self):
        # the miter limit follows the flags: read from the wrong byte, every later record was out of step
        m = load(swf([shape4(1, (0, 0, 2000, 2000), style=0x0020, limit=True)]))
        self.assertEqual(m.unsupported, {})
        w, h, rgba = draw.render(m, 1)
        self.assertEqual(pixel(rgba, w, 50, 50), (255, 0, 0, 255))

    def test_line_style2_miter_limit_comes_before_colour_or_fill(self):
        from swfread import Cursor

        def stream(has_fill):
            b = Bits()
            b.write(1, 8)  # one line style
            le16(b, 120)   # width
            le16(b, 0x0020 | (0x0008 if has_fill else 0))  # miter join, maybe filled
            le16(b, 3 << 8)  # miter limit factor 3.0
            if has_fill:
                b.write(0, 8)  # solid fill type
                for v in (9, 8, 7, 255):
                    b.write(v, 8)
            else:
                for v in (10, 20, 30, 255):
                    b.write(v, 8)
            return b.bytes()

        for has_fill in (False, True):
            with self.subTest(has_fill=has_fill):
                [(paint, width)] = shape._line_styles(Cursor(stream(has_fill)), 83)
                self.assertEqual(width, 120)
                self.assertEqual(paint.color, (9, 8, 7, 255) if has_fill else (10, 20, 30, 255))

    def test_linestyle2_miter_limit_comes_before_the_colour(self):
        # LINESTYLE2: width, flags, the miter limit when the join is a miter, then the colour or the fill
        # (SWF spec; Ruffle and morph.py read it so): read after it, the colour took the limit's bytes
        colour = (10, 20, 30, 255)
        for has_fill in (False, True):
            with self.subTest(has_fill=has_fill):
                body = bytes([1]) + struct.pack("<HHH", 40, 0x0020 | (0x0008 if has_fill else 0), 3 << 8)
                body += (bytes([0x00]) if has_fill else b"") + bytes(colour) + b"\xab"
                c = shape.Cursor(body)
                (paint, width), = shape._line_styles(c, 83)
                self.assertEqual((paint.kind, paint.color, width), (shape.SOLID, colour, 40))
                self.assertEqual(c.bits(8), 0xAB)  # the next byte is the one after the colour

    def test_linear_gradient(self):
        # the gradient square (-16384..16384 twips) stretched over the 2000 twips of the shape
        scale = 2000 / 32768.0
        m = load(swf([painted_shape(1, (0, 0, 2000, 2000),
                                    linear_fill([(0, 255, 0, 0, 255), (255, 0, 0, 255, 255)],
                                                matrix(scale, 0, 0, scale, 1000, 1000)))]))
        w, h, rgba = draw.render(m, 1, ss=1)
        left = pixel(rgba, w, 0, 50)
        mid = pixel(rgba, w, 50, 50)
        right = pixel(rgba, w, 99, 50)
        self.assertGreater(left[0], 240)
        self.assertLess(left[2], 15)
        self.assertGreater(right[2], 240)
        self.assertLess(right[0], 15)
        self.assertTrue(100 <= mid[0] <= 160 and 100 <= mid[2] <= 160)

    def test_move_to_is_absolute(self):
        # Flash places MoveTo absolutely; as a delta the second square would be at (500,500)
        m = load(swf([moved_shape(1)]))
        w, h, rgba = draw.render(m, 1, ss=1)
        self.assertEqual((w, h), (100, 100))
        self.assertEqual(pixel(rgba, w, 10, 10), (255, 0, 0, 255))
        self.assertEqual(pixel(rgba, w, 70, 70), (255, 0, 0, 255))

    def test_lines_of_a_lower_layer(self):
        """The lines of the first style set lie under the fills of the second (StateNewStyles is a layer): they were
        drawn last of all, and Battle Panic's white letters were black (2026-12-22)."""
        import shape
        record = newstyles_shape(1, (0, 0, 1000, 1000), (500, 500, 1500, 1500), line=200)
        body = record[6:] if record[0] & 0x3F == 0x3F else record[2:]
        got = shape.read_shape(32, body)
        self.assertEqual(got.warnings, [])
        self.assertEqual([("line", p.line.color) if p.line else ("fill", p.fill.color) for p in got.paths],
                         [("fill", (255, 0, 0, 255)), ("line", (0, 0, 0, 255)), ("fill", (0, 0, 255, 255))])

    def test_newstyles_midbyte(self):
        # the second style set starts at an odd bit: its arrays are byte-aligned
        m = load(swf([newstyles_shape(1, (0, 0, 1000, 1000), (500, 500, 2500, 2500))]))
        s = m.shapes[1]
        self.assertEqual(len(s.paths), 2)
        self.assertEqual(s.paths[0].fill.color, (255, 0, 0, 255))
        self.assertEqual(s.paths[1].fill.color, (0, 0, 255, 255))
        w, h, rgba = draw.render(m, 1, ss=1)
        self.assertEqual((w, h), (125, 125))  # the tag bounds
        self.assertEqual(pixel(rgba, w, 10, 10), (255, 0, 0, 255))   # red only
        self.assertEqual(pixel(rgba, w, 40, 40), (0, 0, 255, 255))   # both: blue is later
        self.assertEqual(pixel(rgba, w, 75, 75), (0, 0, 255, 255))   # blue only

    def test_bitmap_fill(self):
        bmp = lossless2(5, 2, 2, [(255, 0, 0, 255), (0, 255, 0, 255),
                                 (0, 0, 255, 255), (255, 255, 0, 255)])
        m = load(swf([bmp, painted_shape(1, (0, 0, 2000, 2000),
                                        bitmap_fill(5, matrix(1000, 0, 0, 1000)))]))
        w, h, rgba = draw.render(m, 1, ss=1)
        self.assertEqual(pixel(rgba, w, 25, 25), (255, 0, 0, 255))
        self.assertEqual(pixel(rgba, w, 75, 25), (0, 255, 0, 255))
        self.assertEqual(pixel(rgba, w, 25, 75), (0, 0, 255, 255))
        self.assertEqual(pixel(rgba, w, 75, 75), (255, 255, 0, 255))
        # the bitmap character itself, drawn at its natural size
        w, h, rgba = draw.render(m, 5, ss=1)
        self.assertEqual((w, h), (2, 2))
        self.assertEqual(pixel(rgba, w, 0, 0), (255, 0, 0, 255))
        self.assertEqual(pixel(rgba, w, 1, 1), (255, 255, 0, 255))

    def test_lossless2_colors_unpremultiplied(self):
        # DefineBitsLossless2 keeps its colors multiplied by alpha; the drawing keeps them straight
        bmp = lossless2(5, 2, 1, [(128, 64, 0, 128), (51, 0, 51, 51)])
        m = load(swf([bmp]))
        w, h, rgba = draw.render(m, 5, ss=1)
        self.assertEqual(pixel(rgba, w, 0, 0), (255, 127, 0, 128))
        self.assertEqual(pixel(rgba, w, 1, 0), (255, 0, 255, 51))

    def test_winding(self):
        # two overlapping squares of one fill: even-odd (SWF's rule) makes a
        # hole, --winding nonzero their union
        m = load(swf([two_box_shape(1, (0, 0, 2000, 2000), (1000, 1000, 3000, 3000))]))
        w, h, rgba = draw.render(m, 1, ss=1)
        self.assertEqual((w, h), (150, 150))
        self.assertEqual(pixel(rgba, w, 75, 75), (0, 0, 0, 0))
        w, h, rgba = draw.render(m, 1, ss=1, winding="nonzero")
        self.assertEqual(pixel(rgba, w, 75, 75), (255, 0, 0, 255))


class CursorTest(unittest.TestCase):
    def test_bits_past_the_end_is_an_eof_error(self):
        from swfread import Cursor, read_rect
        c = Cursor(b"\xa5")
        self.assertEqual(c.bits(3), 0b101)
        with self.assertRaisesRegex(EOFError, "wanted 6 bits at bit 3, 5 left"):
            c.bits(6)
        self.assertEqual(c.bits(5), 0b00101)      # nothing was taken by the failed read
        with self.assertRaises(EOFError):
            c.signed(1)
        with self.assertRaises(EOFError):         # a RECT of 31-bit fields in two bytes
            read_rect(Cursor(b"\xf8\x00"))


class MatrixTest(unittest.TestCase):
    def test_scale(self):
        inner = [place2(1, 1, matrix(2.0, 0, 0, 2.0)), show_frame()]
        m = load(swf([shape_tag(2, 1, (0, 0, 2000, 1000)), sprite(10, inner)]))
        w, h, rgba = draw.render(m, 10)
        self.assertEqual((w, h), (200, 100))
        self.assertEqual(pixel(rgba, w, 100, 50), (255, 0, 0, 255))
        self.assertEqual(pixel(rgba, w, 190, 90), (255, 0, 0, 255))

    def test_rotate_90(self):
        inner = [place2(1, 1, matrix(0, 1, -1, 0)), show_frame()]
        m = load(swf([shape_tag(2, 1, (0, 0, 2000, 1000)), sprite(10, inner)]))
        w, h, rgba = draw.render(m, 10)
        self.assertEqual((w, h), (50, 100))  # 100x50 turned
        self.assertEqual(pixel(rgba, w, 25, 50), (255, 0, 0, 255))

    def test_translate(self):
        inner = [place2(1, 1, matrix(tx=1000, ty=500)), show_frame()]
        m = load(swf([shape_tag(2, 1, (0, 0, 2000, 1000)), sprite(10, inner)]))
        w, h, _rgba = draw.render(m, 10)
        self.assertEqual((w, h), (100, 50))  # the bounds move with it

    def test_cxform_alpha(self):
        inner = [place2(1, 1, cx=cxform(mult=(256, 256, 256, 128))), show_frame()]
        m = load(swf([shape_tag(2, 1, (0, 0, 2000, 1000)), sprite(10, inner)]))
        w, h, rgba = draw.render(m, 10, ss=1)
        self.assertEqual(pixel(rgba, w, 50, 25), (255, 0, 0, 128))


class CxformTest(unittest.TestCase):
    def test_same_numbers_as_the_plain_loop(self):
        # apply_cx / combine_cx are written out for speed (every pixel of a bitmap or gradient fill): the same
        # numbers as the loop they replace, the identity included
        def apply_loop(cx, rgba):
            out = []
            for i in range(4):
                v = rgba[i] * cx[i] + cx[4 + i]
                out.append(0 if v <= 0 else 255 if v >= 255 else int(v + 0.5))
            return tuple(out)

        def combine_loop(o, i):
            return tuple(a * b for a, b in zip(o[:4], i[:4])) + tuple(a * b + c for a, b, c in zip(o[:4], i[4:], o[4:]))

        cxs = [swfread.IDENTITY_CX, swfread.cxform((128, 256, 512, 256), (10, -5, 0, 0)),
               (1.0, 1.0, 1.0, 1.0, 0.4, -0.4, 254.6, 0.0), (0.5, 0.25, 1.0, 0.0, -255.0, 300.0, 0.0, 128.0)]
        colors = [(0, 0, 0, 0), (255, 255, 255, 255), (1, 17, 128, 254), (200, 100, 50, 128)]
        for cx in cxs:
            for c in colors:
                self.assertEqual(swfread.apply_cx(cx, c), apply_loop(cx, c), (cx, c))
            for inner in cxs:
                self.assertEqual(swfread.combine_cx(cx, inner), combine_loop(cx, inner), (cx, inner))


class SpriteTest(unittest.TestCase):
    def test_a_cached_bitmap_flag_without_its_byte(self):
        # Flash CS3 writes HasCacheAsBitmap and no byte for it: the object was dropped without a word (Relic of War's
        # button on the disclaimer, its tag as it is in the SWF)
        import types
        import display
        body = bytes.fromhex("26050a0074011ca283ed00706c6179427574746f6e000100253333ff00000000000000001f9201000000020000"
                             "0121")
        errors = []
        items = list(display.states([[types.SimpleNamespace(code=70, body=body)]], errors))[0]
        self.assertEqual(([(i.char, i.depth, i.name) for i in items], errors), ([(372, 10, "playButton")], []))

    def _two(self, blue_depth, red_depth):
        inner = [
            place2(2, blue_depth, matrix(tx=500, ty=500)),
            place2(1, red_depth),
            show_frame(),
        ]
        return load(swf([
            shape_tag(2, 1, (0, 0, 2000, 2000), color=(255, 0, 0, 255)),
            shape_tag(2, 2, (0, 0, 1000, 1000), color=(0, 0, 255, 255)),
            sprite(10, inner),
        ]))

    def test_depth_order(self):
        m = self._two(blue_depth=2, red_depth=1)
        w, h, rgba = draw.render(m, 10)
        self.assertEqual((w, h), (100, 100))
        self.assertEqual(pixel(rgba, w, 50, 50), (0, 0, 255, 255))  # the blue is above
        self.assertEqual(pixel(rgba, w, 10, 10), (255, 0, 0, 255))

    def test_depth_order_reversed(self):
        m = self._two(blue_depth=1, red_depth=2)
        w, h, rgba = draw.render(m, 10)
        self.assertEqual(pixel(rgba, w, 50, 50), (255, 0, 0, 255))  # the red is above

    def test_frames(self):
        inner = [
            place2(1, 1, matrix()),
            show_frame(),
            place2(2, 1, matrix(), move=True),
            show_frame(),
        ]
        m = load(swf([
            shape_tag(2, 1, (0, 0, 1000, 1000), color=(255, 0, 0, 255)),
            shape_tag(2, 2, (0, 0, 1000, 1000), color=(0, 0, 255, 255)),
            sprite(10, inner, frames=2),
        ]))
        w, h, rgba = draw.render(m, 10, frame=0, ss=1)
        self.assertEqual(pixel(rgba, w, 25, 25), (255, 0, 0, 255))
        w, h, rgba = draw.render(m, 10, frame=1, ss=1)
        self.assertEqual(pixel(rgba, w, 25, 25), (0, 0, 255, 255))

    def test_nested_sprite(self):
        outer = [place2(20, 1), show_frame()]
        inner = [place2(1, 1), show_frame()]
        m = load(swf([
            shape_tag(2, 1, (0, 0, 2000, 2000)),
            sprite(20, inner),
            sprite(30, outer),
        ]))
        w, h, rgba = draw.render(m, 30)
        self.assertEqual((w, h), (100, 100))
        self.assertEqual(pixel(rgba, w, 50, 50), (255, 0, 0, 255))

    def test_place3(self):
        inner = [place3(1, 1, matrix(tx=0, ty=0)), show_frame()]
        m = load(swf([shape_tag(2, 1, (0, 0, 2000, 2000)), sprite(10, inner)]))
        w, h, rgba = draw.render(m, 10)
        self.assertEqual((w, h), (100, 100))
        self.assertEqual(pixel(rgba, w, 50, 50), (255, 0, 0, 255))

    def test_root_timeline(self):
        m = load(swf([shape_tag(2, 1, (0, 0, 2000, 2000)), place2(1, 1), show_frame()]))
        w, h, rgba = draw.render(m, None, frame=0)
        self.assertEqual((w, h), (550, 400))  # the stage
        self.assertEqual(pixel(rgba, w, 50, 50), (255, 0, 0, 255))
        self.assertEqual(pixel(rgba, w, 200, 200), (255, 255, 255, 255))  # white, the default

    def test_root_background(self):
        m = load(swf([tag(9, bytes((10, 20, 30)))]))
        w, h, rgba = draw.render(m, None)
        self.assertEqual((w, h), (550, 400))
        self.assertEqual(pixel(rgba, w, 0, 0), (10, 20, 30, 255))
        self.assertEqual(pixel(rgba, w, 549, 399), (10, 20, 30, 255))
        # content over it
        m = load(swf([tag(9, bytes((10, 20, 30))), shape_tag(2, 1, (0, 0, 2000, 2000)),
                      place2(1, 1), show_frame()]))
        w, h, rgba = draw.render(m, None, ss=1)
        self.assertEqual(pixel(rgba, w, 50, 50), (255, 0, 0, 255))
        self.assertEqual(pixel(rgba, w, 200, 200), (10, 20, 30, 255))
        # a character is still transparent behind its own bounds
        m = load(swf([tag(9, bytes((10, 20, 30))), shape_tag(2, 1, (0, 0, 2000, 2000))]))
        w, h, rgba = draw.render(m, 1)
        self.assertEqual((w, h), (100, 100))
        self.assertEqual(pixel(rgba, w, 50, 50), (255, 0, 0, 255))

    def test_sprite_cycle_is_caught(self):
        # a sprite that places itself: depth limit, a warning, no crash
        inner = [place2(10, 1), show_frame()]
        m = load(swf([sprite(10, inner)]))
        with self.assertRaises(draw.DrawError):
            draw.render(m, 10)

    def test_mask(self):
        # the green square at depth 1 (clip 2) masks the red one at depth 2:
        # only the green square's part of the red is drawn, the clipper is not
        inner = [
            place2(2, 1, clip=2),
            place2(1, 2),
            show_frame(),
        ]
        m = load(swf([
            shape_tag(2, 1, (0, 0, 2000, 2000), color=(255, 0, 0, 255)),
            shape_tag(2, 2, (0, 0, 1000, 1000), color=(0, 255, 0, 255)),
            sprite(10, inner),
        ]))
        w, h, rgba = draw.render(m, 10, ss=1)
        self.assertEqual(pixel(rgba, w, 25, 25), (255, 0, 0, 255))  # red under the mask
        self.assertEqual(pixel(rgba, w, 75, 75), (0, 0, 0, 0))      # red outside it
        self.assertEqual(pixel(rgba, w, 5, 5), (255, 0, 0, 255))    # the red shows, the green clipper is not drawn

    def test_canvas_includes_room_of_undrawn(self):
        # a text's room counts in the canvas although it is not drawn (as FFDec's export)
        inner = [place2(1, 1), place2(50, 2), show_frame()]
        m = load(swf([shape_tag(2, 1, (0, 0, 1000, 1000)), text_tag(50, (0, 2000, 0, 500)),
                      sprite(10, inner)]))
        w, h, rgba = draw.render(m, 10, ss=1)
        self.assertEqual((w, h), (100, 50))
        self.assertEqual(pixel(rgba, w, 25, 25), (255, 0, 0, 255))
        self.assertEqual(pixel(rgba, w, 75, 10), (0, 0, 0, 0))

    def test_canvas_includes_button_room(self):
        # the button (over state only, not drawn) places the shape 1000 twips right:
        # its room is in the canvas, its pixels are not
        inner = [place2(1, 1), place2(60, 2), show_frame()]
        m = load(swf([shape_tag(2, 1, (0, 0, 1000, 1000)),
                      button2(60, [(2, 1, 1, matrix(tx=1000), cxform())]),
                      sprite(10, inner)]))
        w, h, rgba = draw.render(m, 10, ss=1)
        self.assertEqual((w, h), (100, 50))
        self.assertEqual(pixel(rgba, w, 10, 10), (255, 0, 0, 255))  # the shape itself
        self.assertEqual(pixel(rgba, w, 75, 10), (0, 0, 0, 0))     # the button's room only

    def test_button_two_records(self):
        # DefineButton (7): two shape records, drawn by depth (the blue is higher)
        recs = [(1, 2, 2, matrix(tx=500, ty=500)),  # blue 50x50 at (25,25), depth 2
                (1, 1, 1, matrix())]                # red 100x100, depth 1
        m = load(swf([shape_tag(2, 1, (0, 0, 2000, 2000), color=(255, 0, 0, 255)),
                      shape_tag(2, 2, (0, 0, 1000, 1000), color=(0, 0, 255, 255)),
                      button(40, recs)]))
        w, h, rgba = draw.render(m, 40, ss=1)
        self.assertEqual((w, h), (100, 100))
        self.assertEqual(pixel(rgba, w, 10, 10), (255, 0, 0, 255))
        self.assertEqual(pixel(rgba, w, 30, 30), (0, 0, 255, 255))

    def test_button2_only_up_state(self):
        recs = [(1, 1, 1, matrix(), cxform()),  # up: red
                (2, 2, 1, matrix(), cxform()),  # over: blue, not drawn
                (4, 2, 1, matrix(), cxform())]  # down: blue, not drawn
        m = load(swf([shape_tag(2, 1, (0, 0, 2000, 2000), color=(255, 0, 0, 255)),
                      shape_tag(2, 2, (0, 0, 2000, 2000), color=(0, 0, 255, 255)),
                      button2(41, recs)]))
        w, h, rgba = draw.render(m, 41, ss=1)
        self.assertEqual(pixel(rgba, w, 50, 50), (255, 0, 0, 255))

    def test_button2_cxform(self):
        m = load(swf([shape_tag(2, 1, (0, 0, 2000, 2000)),
                      button2(42, [(1, 1, 1, matrix(), cxform(mult=(256, 256, 256, 128)))])]))
        w, h, rgba = draw.render(m, 42, ss=1)
        self.assertEqual(pixel(rgba, w, 50, 50), (255, 0, 0, 128))

    def test_nested_sprite_in_button(self):
        inner = [place2(1, 1), show_frame()]
        m = load(swf([shape_tag(2, 1, (0, 0, 2000, 2000)),
                      sprite(20, inner),
                      button2(43, [(1, 20, 1, matrix(), cxform())])]))
        w, h, rgba = draw.render(m, 43, ss=1)
        self.assertEqual((w, h), (100, 100))
        self.assertEqual(pixel(rgba, w, 50, 50), (255, 0, 0, 255))

    def test_nested_button(self):
        inner = button2(44, [(1, 1, 1, matrix(tx=500), cxform())])
        outer = button2(45, [(1, 44, 1, matrix(), cxform())])
        m = load(swf([shape_tag(2, 1, (0, 0, 1000, 1000)), inner, outer]))
        w, h, rgba = draw.render(m, 45, ss=1)
        self.assertEqual((w, h), (50, 50))  # the shape through two buttons, moved 500 twips
        self.assertEqual(pixel(rgba, w, 25, 25), (255, 0, 0, 255))

    def test_symbol(self):
        m = load(swf([shape_tag(2, 1, (0, 0, 2000, 2000)), exports([(1, "com.example.Box")])]))
        self.assertEqual(draw._symbol_id(m, "Box"), 1)
        self.assertEqual(draw._symbol_id(m, "com.example.Box"), 1)
        self.assertIsNone(draw._symbol_id(m, "Nope"))

    def test_symbolclass(self):
        m = load(swf([shape_tag(2, 1, (0, 0, 2000, 2000)), symbol_class([(1, "com.example.Box")])]))
        self.assertEqual(draw._symbol_id(m, "Box"), 1)

    def test_scale_option(self):
        m = load(swf([shape_tag(2, 1, (0, 0, 2000, 2000))]))
        w, h, _rgba = draw.render(m, 1, scale=2.0)
        self.assertEqual((w, h), (200, 200))


class MovieTest(unittest.TestCase):
    def test_compressed(self):
        # the same picture from a FWS, a CWS and a ZWS
        fws = swf([shape_tag(2, 1, (0, 0, 2000, 2000))])
        body = fws[8:]
        cws = b"CWS" + fws[3:8] + zlib.compress(body)
        import lzma
        filters = [{"id": lzma.FILTER_LZMA1, "dict_size": 1 << 16, "lc": 3, "lp": 0, "pb": 2}]
        comp = lzma.LZMACompressor(format=lzma.FORMAT_RAW, filters=filters)
        stream = comp.compress(body) + comp.flush()
        props = bytes([(2 * 5 + 0) * 9 + 3]) + struct.pack("<I", 1 << 16)
        zws = b"ZWS" + fws[3:8] + struct.pack("<I", len(stream)) + props + stream
        for data in (fws, cws, zws):
            m = load(data)
            w, h, rgba = draw.render(m, 1)
            self.assertEqual((w, h), (100, 100))
            self.assertEqual(pixel(rgba, w, 50, 50), (255, 0, 0, 255))


def _encoded(fmt, size=(4, 4), color=(200, 30, 40)):
    import io
    buf = io.BytesIO()
    Image.new("RGB", size, color).save(buf, fmt)
    return buf.getvalue()


@unittest.skipUnless(HAVE_PIL, "Pillow is not installed")
class JpegTest(unittest.TestCase):
    def test_shared_tables(self):
        # 2026-12-12: DefineBits with its own SOI failed after JPEGTables (Super Mario 63).
        jpeg = _encoded("JPEG")
        start = jpeg.index(b"\xff\xdb")  # extract just the first quantization table
        end = start + 2 + struct.unpack_from(">H", jpeg, start + 2)[0]
        tables = jpeg[:2] + jpeg[start:end] + jpeg[-2:]
        image = jpeg[:start] + jpeg[end:]
        ref = load(swf([jpeg2(5, jpeg)])).bitmaps[5]
        for part in (image, image[2:]):
            m = load(swf([tag(8, tables), tag(6, struct.pack("<H", 5) + part)]))
            self.assertFalse(m.errors)
            self.assertEqual(m.bitmaps[5], ref)

    def test_jpeg_bitmap(self):
        m = load(swf([jpeg2(5, _encoded("JPEG"))]))
        w, h, rgba = draw.render(m, 5, ss=1)
        self.assertEqual((w, h), (4, 4))
        r, g, b, a = pixel(rgba, w, 2, 2)
        self.assertEqual(a, 255)
        self.assertLessEqual(abs(r - 200), 16)
        self.assertLessEqual(abs(g - 30), 24)
        self.assertLessEqual(abs(b - 40), 24)

    def test_jpeg_erroneous_header(self):
        """2026-12-24: FF D9 FF D8 before the real start: the picture and all shapes filled with it were left out
        (the backdrops of the film "Bitey of Brackenwood")"""
        jpeg = _encoded("JPEG")
        want = load(swf([jpeg2(5, jpeg)])).bitmaps[5]
        m = load(swf([jpeg2(5, bytes([0xFF, 0xD9, 0xFF, 0xD8]) + jpeg)]))
        self.assertFalse(m.errors)
        self.assertEqual(m.bitmaps[5], want)

    def test_jpeg_alpha(self):
        alpha = [0, 64, 128, 255] * 4
        m = load(swf([jpeg3(5, _encoded("JPEG"), alpha)]))
        w, h, rgba = draw.render(m, 5, ss=1)
        self.assertEqual((w, h), (4, 4))
        self.assertEqual([rgba[i * 4 + 3] for i in range(16)], alpha)

    def test_jpeg_alpha_colours(self):
        """a JPEG's colours are multiplied by its alpha: half-seen white is (128, 128, 128, 128) in the tag, and was drawn grey"""
        white, grey = _encoded("JPEG", color=(128, 128, 128)), [128] * 16
        rgba = load(swf([jpeg3(5, white, grey)])).bitmaps[5].rgba
        self.assertEqual(rgba[3], 128)
        for v in rgba[:3]:
            self.assertGreaterEqual(v, 250)

    def test_jpeg4(self):
        """DefineBitsJPEG4 (90) is DefineBitsJPEG3 with a deblocking strength before the image; it was not read"""
        jpeg, alpha = _encoded("JPEG"), bytes([0, 64, 128, 255] * 4)
        want = load(swf([jpeg3(5, jpeg, alpha)])).bitmaps[5]
        m = load(swf([tag(90, struct.pack("<HIH", 5, len(jpeg), 0x0100) + jpeg + zlib.compress(alpha))]))
        self.assertFalse(m.errors)
        self.assertEqual(m.bitmaps[5], want)

    def test_jpeg_without_alpha_data(self):
        """nothing after the image: an opaque picture"""
        jpeg = _encoded("JPEG")
        want = load(swf([jpeg2(5, jpeg)])).bitmaps[5]
        for code, head in ((35, struct.pack("<HI", 5, len(jpeg))), (90, struct.pack("<HIH", 5, len(jpeg), 0))):
            m = load(swf([tag(code, head + jpeg)]))
            self.assertFalse(m.errors)
            self.assertEqual(m.bitmaps[5], want)

    def test_jpeg_bitmap_fill(self):
        m = load(swf([jpeg2(5, _encoded("JPEG")),
                      painted_shape(1, (0, 0, 2000, 2000), bitmap_fill(5, matrix(500, 0, 0, 500)))]))
        w, h, rgba = draw.render(m, 1, ss=1)
        self.assertEqual((w, h), (100, 100))
        r, _g, _b, a = pixel(rgba, w, 10, 10)
        self.assertEqual(a, 255)
        self.assertLessEqual(abs(r - 200), 16)

    def test_gif_bitmap(self):
        m = load(swf([jpeg2(5, _encoded("GIF", color=(20, 200, 60)))]))  # a GIF in DefineBitsJPEG2
        w, h, rgba = draw.render(m, 5, ss=1)
        self.assertEqual((w, h), (4, 4))
        r, g, b, _a = pixel(rgba, w, 2, 2)
        self.assertLessEqual(abs(r - 20), 8)
        self.assertLessEqual(abs(g - 200), 8)
        self.assertLessEqual(abs(b - 60), 8)

    def test_jpeg_without_pillow(self):
        # Pillow missing: the same clear error as before, no crash
        import unittest.mock as mock
        data = _encoded("JPEG")
        with mock.patch.dict(sys.modules, {"PIL": None, "PIL.Image": None}):
            with self.assertRaises(ValueError) as cm:
                movie._image(data)
        self.assertIn("only PNG is decoded", str(cm.exception))


def png_chunk(kind, data):
    return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data) & 0xFFFFFFFF)


def raw_png(w, h, rows, ihdr_tail=b"\x08\x06\x00\x00\x00", ihdr=None):
    """a PNG of 8-bit RGBA rows (filter byte 0) with the IHDR as given"""
    head = ihdr if ihdr is not None else struct.pack(">II", w, h) + ihdr_tail
    raw = b"".join(b"\0" + r for r in rows)
    return (b"\x89PNG\r\n\x1a\n" + png_chunk(b"IHDR", head) + png_chunk(b"IDAT", zlib.compress(raw))
            + png_chunk(b"IEND", b""))


class PngCheckTest(unittest.TestCase):
    """decode_png refuses what it would read wrong (both copies: swfdraw/output and swfexport)"""

    def decoders(self):
        sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "swfexport"))
        import export_assets
        return (output.decode_png, export_assets.decode_png)

    def test_good_png(self):
        png = raw_png(2, 1, [bytes([1, 2, 3, 4, 5, 6, 7, 8])])
        for decode in self.decoders():
            self.assertEqual(decode(png), (2, 1, bytes([1, 2, 3, 4, 5, 6, 7, 8])))

    def test_short_data(self):
        png = raw_png(2, 2, [bytes(8)])             # 2 rows said, 1 row of data
        for decode in self.decoders():
            with self.assertRaisesRegex(ValueError, "short"):
                decode(png)

    def test_methods_other_than_0(self):
        for tail in (b"\x08\x06\x01\x00\x00", b"\x08\x06\x00\x01\x00"):
            png = raw_png(1, 1, [bytes(4)], ihdr_tail=tail)
            for decode in self.decoders():
                with self.assertRaisesRegex(ValueError, "compression method"):
                    decode(png)

    def test_ihdr_of_another_size(self):
        png = raw_png(1, 1, [bytes(4)], ihdr=struct.pack(">II", 1, 1) + b"\x08\x06\x00\x00\x00\x00")
        for decode in self.decoders():
            with self.assertRaisesRegex(ValueError, "IHDR of 14 bytes"):
                decode(png)

    def test_cut_idat(self):
        png = raw_png(2, 2, [bytes(8), bytes(8)])
        cut = png[:png.index(b"IEND") - 4 - 4 - 6]   # the IDAT loses its last bytes and its CRC
        for decode in self.decoders():
            with self.assertRaisesRegex(ValueError, "IDAT chunk is cut"):
                decode(cut)


class OutputTest(unittest.TestCase):
    def test_png_round_trip(self):
        rgba = bytes([255, 0, 0, 255, 0, 255, 0, 128, 0, 0, 255, 0, 1, 2, 3, 4])
        w, h, back = output.decode_png(output.png_bytes(2, 2, rgba))
        self.assertEqual((w, h), (2, 2))
        self.assertEqual(back, rgba)

    def test_argb_palette(self):
        rgba = bytes([255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255])
        data = output.argb_bytes(3, 1, rgba)
        word = struct.unpack_from("<I", data)[0]
        self.assertTrue(word & output.ARGB_PALETTE)
        self.assertTrue(word & output.ARGB_DEFLATE)
        w, h, px = decode_argb(data)
        self.assertEqual((w, h), (3, 1))
        self.assertEqual(px, [0xFFFF0000, 0xFF00FF00, 0xFF0000FF])

    def test_argb_rle(self):
        # more than 256 colours: the palette cannot hold it, the run-length codes do
        rgba = bytearray()
        for i in range(400):
            rgba += bytes([i % 256, i // 256, (i * 13) % 256, 255])
        data = output.argb_bytes(20, 20, bytes(rgba))
        word = struct.unpack_from("<I", data)[0]
        self.assertFalse(word & output.ARGB_PALETTE)
        self.assertTrue(word & output.ARGB_RLE)
        w, h, px = decode_argb(data)
        self.assertEqual((w, h), (20, 20))
        self.assertEqual(px, output.argb_pixels(bytes(rgba)))

    def test_argb_large(self):
        # as tools/port.py convert_png (a timeline's pictures kept their run-length codes, and Lume had no room to read them)
        w, h = 160, 128
        many = bytes(v for y in range(h) for x in range(w) for v in (x * 7 % 256, y * 5 % 256, x ^ y, 255))
        data = output.argb_bytes(w, h, many)
        word, high, _packed, plain = struct.unpack_from("<4I", data)
        self.assertEqual((word & 0x03FFFFFF, high, plain), (w, h, w * h * 4))
        self.assertEqual(word & (output.ARGB_RLE | output.ARGB_PALETTE), 0)
        pixels = zlib.decompressobj(-15).decompress(data[16:])
        self.assertEqual(list(struct.unpack("<%dI" % (w * h), pixels)), output.argb_pixels(many))
        # few colours in each square of 32x32, many in all: a palette a square
        squares = bytes(v for y in range(h) for x in range(w) for v in (x // 32 * 40 + x % 8, y // 32 * 40 + y % 8, 7, 255))
        data = output.argb_bytes(w, h, squares)
        word, high, count, _packed, plain = struct.unpack_from("<5I", data)
        self.assertEqual(word & (output.ARGB_RLE | output.ARGB_PALETTE), output.ARGB_RLE | output.ARGB_PALETTE)
        block = zlib.decompressobj(-15).decompress(data[20:])
        self.assertEqual((count, len(block)), (64 * 20, plain))
        self.assertEqual(block, output.argb_squares.squares_block(output.argb_pixels(squares), w, h))

    def test_argb_runs(self):
        rgba = bytes([10, 20, 30, 255]) * 10
        data = output.argb_bytes(5, 2, rgba, palette=False)
        self.assertTrue(struct.unpack_from("<I", data)[0] & output.ARGB_RLE)
        self.assertEqual(decode_argb(data)[2], [0xFF0A141E] * 10)

    @staticmethod
    def _png_raw(w, h, ctype, raw):
        def chunk(kind, data):
            return (struct.pack(">I", len(data)) + kind + data
                    + struct.pack(">I", zlib.crc32(kind + data) & 0xFFFFFFFF))
        return (b"\x89PNG\r\n\x1a\n"
                + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, ctype, 0, 0, 0))
                + chunk(b"IDAT", zlib.compress(raw))
                + chunk(b"IEND", b""))

    def test_png_gray_rgb_gray_alpha(self):
        self.assertEqual(output.decode_png(self._png_raw(2, 1, 0, bytes([0, 16, 32]))),
                         (2, 1, bytes([16, 16, 16, 255, 32, 32, 32, 255])))
        self.assertEqual(output.decode_png(self._png_raw(1, 1, 2, bytes([0, 1, 2, 3]))),
                         (1, 1, bytes([1, 2, 3, 255])))
        self.assertEqual(output.decode_png(self._png_raw(1, 1, 4, bytes([0, 5, 6]))),
                         (1, 1, bytes([5, 5, 5, 6])))

    def test_png_bytes_refuses_a_size_with_no_pixels(self):
        # 0x1 was written as a PNG that both decoders refuse; -1x-1 with 4 bytes ended in struct.error
        sys.path.insert(0, str(HERE.parent / "swfexport"))
        import export_assets
        for write in (output.png_bytes, export_assets.png_bytes):
            for w, h, rgba in ((0, 1, b""), (1, 0, b""), (0, 0, b""), (-1, -1, b"\0" * 4), (1.0, 1, b"\0" * 4)):
                with self.subTest(write=write.__module__, w=w, h=h):
                    with self.assertRaisesRegex(ValueError, "each side must be"):
                        write(w, h, rgba)
            self.assertEqual(output.decode_png(write(1, 1, b"\1\2\3\4")), (1, 1, b"\1\2\3\4"))

    def test_png_zero_size(self):
        # both came back as an empty picture
        for w, h in ((0, 1), (1, 0)):
            with self.assertRaisesRegex(ValueError, "no pixels"):
                output.decode_png(self._png_raw(w, h, 6, b"\0"))

    def test_argb_pixels_must_match_the_size(self):
        # 2x1 from 4 bytes was written with a header the payload does not fill
        for w, h, rgba in ((1, 1, b""), (1, 1, b"\0" * 3), (1, 1, b"\0" * 5),
                           (2, 1, b"\0" * 4), (1, 2, b"\0" * 7)):
            with self.assertRaisesRegex(ValueError, "RGBA bytes"):
                output.argb_bytes(w, h, rgba)
        for w, h in ((0, 1), (1, 0), (output.ARGB_WIDTH + 1, 1), (1, 0x100000000)):
            with self.assertRaises(ValueError):
                output.argb_bytes(w, h, b"\0" * 4)

    def test_argb_one_pixel_every_encoding(self):
        rgba = bytes([1, 2, 3, 4])
        for kwargs in ({}, {"deflate": False}, {"palette": False}):
            w, h, px = decode_argb(output.argb_bytes(1, 1, rgba, **kwargs))
            self.assertEqual((w, h, px), (1, 1, [0x04010203]))
        raw = output.argb_bytes(1, 1, rgba, palette=False, rle=False, deflate=False)
        self.assertEqual(struct.unpack("<III", raw), (1, 1, 0x04010203))

    def test_cli(self):
        with tempfile.TemporaryDirectory() as tmp:
            src = Path(tmp) / "in.swf"
            src.write_bytes(swf([shape_tag(2, 1, (0, 0, 2000, 2000))]))
            out, argb = Path(tmp) / "out.png", Path(tmp) / "out.argb"
            self.assertEqual(draw.main([str(src), "--id", "1", "--out", str(out), "--argb", str(argb)]), 0)
            self.assertTrue(out.is_file())
            self.assertTrue(argb.is_file())
            self.assertEqual(draw.main([str(src), "--id", "99", "--out", str(out)]), 1)  # not in the SWF


REAL_SWF = Path(r"C:\Users\furka\Documents\GitHub\_platformgame\assets_r2\sprites_0005.swf")


@unittest.skipUnless(REAL_SWF.is_file(), "the real SWF is not there")
class RealSwfTest(unittest.TestCase):
    """the shapes that desynced: a gradient's flags byte, new styles mid-byte"""

    def test_shapes_6_10_12(self):
        m = movie.read_movie(REAL_SWF)
        self.assertEqual(m.errors, [])
        for cid in (6, 10, 12):
            self.assertIn(cid, m.shapes)
        w, h, rgba = draw.render(m, 6)
        self.assertEqual((w, h), (37, 38))
        self.assertGreater(sum(1 for i in range(3, len(rgba), 4) if rgba[i] > 0), 900)

    def test_contours_fit_bounds(self):
        # a MoveTo read as a delta took contours far outside the declared bounds
        m = movie.read_movie(REAL_SWF)
        for cid, s in m.shapes.items():
            xmin, xmax, ymin, ymax = s.bounds
            for p in s.paths:
                for ct in p.contours:
                    for x, y in ct:
                        self.assertTrue(xmin - 40 <= x <= xmax + 40 and ymin - 40 <= y <= ymax + 40,
                                        "shape %d: point %r outside %r" % (cid, (x, y), s.bounds))


if __name__ == "__main__":
    unittest.main(verbosity=2)
