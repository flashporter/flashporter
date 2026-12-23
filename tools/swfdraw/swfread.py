"""SWF's bit records and 2x3 matrices, with the values kept.

tools/avm1/swf.py reads the movie around them, but read_matrix / read_cxform
there only *skip* a record: a drawing needs the numbers. This module is the
base layer of tools/swfdraw:

    c = Cursor(tag_body)
    xmin, xmax, ymin, ymax = read_rect(c)
    m = read_matrix(c)            # (a, b, c, d, tx, ty), the translation in twips
    mult, add = read_cxform(c, True)

Everything stays in twips (1/20 px), the SWF's unit, until the renderer maps
it to pixels. A MATRIX maps its child space to its parent space:

    x' = a*x + c*y + tx        y' = b*x + d*y + ty

(the same order as an SVG matrix(a b c d e f)).
"""
import struct


class Cursor:
    """bits (MSB first) and bytes of one tag body"""

    def __init__(self, data, at=0):
        self.data = data
        self.pos = at * 8

    def left(self):
        return len(self.data) - (self.pos >> 3)

    def bits(self, n):
        if self.pos + n > len(self.data) * 8:   # the same EOFError as take(), not an IndexError
            raise EOFError("wanted %d bits at bit %d, %d left" % (n, self.pos, len(self.data) * 8 - self.pos))
        at, end = self.pos, self.pos + n
        self.pos = end
        last = (end + 7) >> 3
        return int.from_bytes(self.data[at >> 3:last], "big") >> ((last << 3) - end) & ((1 << n) - 1)

    def signed(self, n):
        v = self.bits(n)
        return v - (1 << n) if n and v & (1 << (n - 1)) else v

    def align(self):
        self.pos = (self.pos + 7) & ~7

    def take(self, n):
        """n bytes from the next byte boundary (a short body is an EOFError)"""
        self.align()
        at = self.pos >> 3
        b = self.data[at:at + n]
        if len(b) != n:
            raise EOFError("wanted %d bytes at %d, %d left" % (n, at, len(self.data) - at))
        self.pos += n * 8
        return b

    def u8(self):
        return self.take(1)[0]

    def u16(self):
        return struct.unpack("<H", self.take(2))[0]

    def i16(self):
        return struct.unpack("<h", self.take(2))[0]

    def u32(self):
        return struct.unpack("<I", self.take(4))[0]

    def fixed8(self):
        return self.i16() / 256.0

    def cstr(self):
        self.align()
        at = self.pos >> 3
        end = self.data.find(b"\0", at)
        if end < 0:
            raise EOFError("a string with no end at %d" % at)
        self.pos = (end + 1) * 8
        return self.data[at:end].decode("utf-8", "replace")


def read_rect(c):
    """(xmin, xmax, ymin, ymax) of a RECT, in twips"""
    n = c.bits(5)
    xmin, xmax = c.signed(n), c.signed(n)
    ymin, ymax = c.signed(n), c.signed(n)
    c.align()
    return xmin, xmax, ymin, ymax


def read_matrix(c):
    """(a, b, c, d, tx, ty): the SWF MATRIX, scales as 16.16, tx/ty in twips"""
    a = d = 1.0
    b = cc = 0.0
    if c.bits(1):  # HasScale
        n = c.bits(5)
        a = c.signed(n) / 65536.0
        d = c.signed(n) / 65536.0
    if c.bits(1):  # HasRotate
        n = c.bits(5)
        b = c.signed(n) / 65536.0
        cc = c.signed(n) / 65536.0
    n = c.bits(5)
    tx = c.signed(n)
    ty = c.signed(n)
    c.align()
    return (a, b, cc, d, tx, ty)


def read_cxform(c, alpha):
    """((rm, gm, bm, am), (ra, ga, ba, aa)): multipliers as signed 8.8 fixed
    terms, adds signed. The bit order is the add flag first, then multiply
    flag, multiply terms, then adds.
    """
    has_add = c.bits(1)
    has_mult = c.bits(1)
    n = c.bits(4)
    mult = [256] * 4
    add = [0] * 4
    terms = 4 if alpha else 3
    if has_mult:
        for i in range(terms):
            mult[i] = c.signed(n)
    if has_add:
        for i in range(terms):
            add[i] = c.signed(n)
    c.align()
    return tuple(mult), tuple(add)


# --- matrices ---------------------------------------------------------------

IDENTITY = (1.0, 0.0, 0.0, 1.0, 0.0, 0.0)


def apply(m, x, y):
    return (m[0] * x + m[2] * y + m[4], m[1] * x + m[3] * y + m[5])


def compose(m, n):
    """m after n: a point goes through n first, then m"""
    a, b, c, d, tx, ty = n
    return (m[0] * a + m[2] * b, m[1] * a + m[3] * b,
            m[0] * c + m[2] * d, m[1] * c + m[3] * d,
            m[0] * tx + m[2] * ty + m[4], m[1] * tx + m[3] * ty + m[5])


def invert(m):
    det = m[0] * m[3] - m[1] * m[2]
    if abs(det) < 1e-12:
        raise ValueError("a matrix with no inverse (%r)" % (m,))
    ia, ib = m[3] / det, -m[1] / det
    ic, id_ = -m[2] / det, m[0] / det
    return (ia, ib, ic, id_, -(ia * m[4] + ic * m[5]), -(ib * m[4] + id_ * m[5]))


def scale_matrix(sx, sy):
    return (sx, 0.0, 0.0, sy, 0.0, 0.0)


# --- colour transforms ------------------------------------------------------

IDENTITY_CX = (1.0, 1.0, 1.0, 1.0, 0.0, 0.0, 0.0, 0.0)


def cxform(mult, add):
    """read_cxform's terms -> (rm, gm, bm, am, ra, ga, ba, aa): fractions, adds 0..255"""
    m = tuple(v / 256.0 for v in mult) + (1.0,) * (4 - len(mult))
    a = tuple(add) + (0.0,) * (4 - len(add))
    return m + a


def combine_cx(outer, inner):
    """outer after inner"""
    if outer == IDENTITY_CX:
        return inner
    if inner == IDENTITY_CX:
        return outer
    om0, om1, om2, om3, oa0, oa1, oa2, oa3 = outer
    im0, im1, im2, im3, ia0, ia1, ia2, ia3 = inner
    return (om0 * im0, om1 * im1, om2 * im2, om3 * im3,
            om0 * ia0 + oa0, om1 * ia1 + oa1, om2 * ia2 + oa2, om3 * ia3 + oa3)


def apply_cx(cx, rgba):
    """a colour (0..255 integers) through a colour transform. Called for every pixel of a bitmap or gradient fill,
    so the loop is written out and the identity (most fills) returns the colour as it is."""
    if cx == IDENTITY_CX:
        return tuple(rgba)
    rm, gm, bm, am, ra, ga, ba, aa = cx
    r, g, b, a = rgba
    r = r * rm + ra
    g = g * gm + ga
    b = b * bm + ba
    a = a * am + aa
    return (0 if r <= 0 else 255 if r >= 255 else int(r + 0.5),
            0 if g <= 0 else 255 if g >= 255 else int(g + 0.5),
            0 if b <= 0 else 255 if b >= 255 else int(b + 0.5),
            0 if a <= 0 else 255 if a >= 255 else int(a + 0.5))


def is_identity_cx(cx):
    return cx == IDENTITY_CX
