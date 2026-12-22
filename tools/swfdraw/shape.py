"""SWF shape records (DefineShape, DefineShape2, DefineShape3, DefineShape4) ->
paints and closed contours.

    s = read_shape(83, tag_body)
    for path in s.paths:
        path.fill    # Paint or None
        path.line    # Paint or None
        path.width   # a line's width in twips
        path.contours  # [[(x, y)]], twips

The styles are read in full: solid RGBA, linear / radial / focal radial
gradients, bitmap fills (their bitmap id and matrix), line styles and
LINESTYLE2. Edges are straight or quadratic; a curve is flattened to line
segments (FLATTEN_TWIPS). Contours of fill style 0 are kept as they run and
those of fill style 1 reversed (Flash: fill 0 is left of an edge, fill 1
right), so one winding rule fills every region of a style correctly.

A malformed record raises ShapeError: never IndexError or struct.error.
"""
import struct
from dataclasses import dataclass, field

from swfread import Cursor, read_matrix, read_rect

SHAPE_TAGS = (2, 22, 32, 83)
SOLID, GRADIENT, BITMAP = "solid", "gradient", "bitmap"
FLATTEN_TWIPS = 1.0  # a curve is a chord when its control point is this near it (0.05 px at scale 1)


class ShapeError(ValueError):
    """a shape record that cannot be read"""


@dataclass
class Gradient:
    kind: str            # "linear", "radial" or "focal"
    matrix: tuple        # gradient space -> shape space (-16384..16384 is the gradient square, twips)
    stops: list          # [(ratio 0..255, r, g, b, a)]
    focal: float = 0.0   # the focal point as a fraction of the radius (-1..1)
    spread: int = 0      # 0 pad, 1 reflect, 2 repeat (the gradient flags' top 2 bits)


@dataclass
class Paint:
    kind: str
    color: tuple = (0, 0, 0, 255)                     # solid RGBA
    gradient: Gradient = None
    bitmap: int = 0
    matrix: tuple = (1.0, 0.0, 0.0, 1.0, 0.0, 0.0)    # bitmap space (pixels) -> shape space
    repeat: bool = True
    smoothed: bool = True


@dataclass
class Path:
    fill: Paint = None
    line: Paint = None
    width: float = 0.0
    contours: list = field(default_factory=list)      # [[(x, y)]] twips, closed by the filler


@dataclass
class Shape:
    id: int
    bounds: tuple        # xmin, xmax, ymin, ymax (twips, strokes included)
    paths: list
    winding_nonzero: bool = None  # DefineShape4's UsesFillWindingRule; None: no flag (Shape 1-3)
    warnings: list = field(default_factory=list)


# --- the tag -----------------------------------------------------------------

def read_shape(code, body):
    """A DefineShape/2/3/4 tag body -> Shape (raises ShapeError)."""
    try:
        return _read_shape(code, body)
    except ShapeError:
        raise
    except (EOFError, IndexError, struct.error) as e:
        raise ShapeError("truncated or malformed shape: %s" % e) from None


def _read_shape(code, body):
    if code not in SHAPE_TAGS:
        raise ShapeError("tag %d is not a shape" % code)
    c = Cursor(body)
    sid = c.u16()
    bounds = read_rect(c)
    winding = None
    if code == 83:  # DefineShape4: edge bounds, then the flags byte
        read_rect(c)
        flags = c.bits(8)
        winding = bool(flags & 0x04)  # UsesFillWindingRule (bits 2, 1, 0: fill, non-scaling, scaling)
    style_sets = [(_fill_styles(c, code), _line_styles(c, code))]  # StateNewStyles replaces both
    gen = 0
    nfill, nline = c.bits(4), c.bits(4)
    warnings = []

    # edges chained per (kind, style generation, style): "f0"/"f1" a fill's
    # left/right side, "l" a line
    chains = {}
    done = {}

    def flush():
        for key, chain in chains.items():
            if len(chain) >= 2:
                done.setdefault(key, []).append(chain)
        chains.clear()

    def edge(p0, p1):
        if p0 == p1:
            return
        for kind, idx in (("f0", fill0), ("f1", fill1), ("l", line)):
            if not idx:
                continue
            key = (kind, gen, idx)
            chain = chains.get(key)
            if chain is not None and chain[-1] == p0:
                chain.append(p1)
                if len(chain) > 2 and chain[-1] == chain[0]:  # closed: a new contour may start
                    done.setdefault(key, []).append(chain)
                    del chains[key]
            else:
                if chain is not None and len(chain) >= 2:
                    done.setdefault(key, []).append(chain)
                chains[key] = [p0, p1]

    x = y = 0
    fill0 = fill1 = line = 0
    while True:
        if c.bits(1):  # an edge
            straight = c.bits(1)
            n = c.bits(4)
            if straight:
                if c.bits(1):  # GeneralLineFlag
                    dx, dy = c.signed(n + 2), c.signed(n + 2)
                elif c.bits(1):  # VertLineFlag
                    dx, dy = 0, c.signed(n + 2)
                else:
                    dx, dy = c.signed(n + 2), 0
                edge((x, y), (x + dx, y + dy))
                x, y = x + dx, y + dy
            else:
                cdx, cdy = c.signed(n + 2), c.signed(n + 2)
                adx, ady = c.signed(n + 2), c.signed(n + 2)
                ctrl = (x + cdx, y + cdy)
                anchor = (ctrl[0] + adx, ctrl[1] + ady)
                px, py = x, y
                for qx, qy in flatten((x, y), ctrl, anchor):
                    edge((px, py), (qx, qy))
                    px, py = qx, qy
                x, y = anchor
            continue
        flags = c.bits(5)
        if flags == 0:  # EndShapeRecord
            break
        if flags & 0x01:  # StateMoveTo: the pen goes to this point
            # (the spec says "delta from the current position", but Flash, Ruffle
            # (self.cursor = *move_to) and FFDec all place it absolutely; the shape
            # bounds of real SWFs only match that way)
            flush()
            n = c.bits(5)
            x, y = c.signed(n), c.signed(n)
        if flags & 0x02:  # StateFillStyle0
            fill0 = c.bits(nfill)
        if flags & 0x04:  # StateFillStyle1
            fill1 = c.bits(nfill)
        if flags & 0x08:  # StateLineStyle
            line = c.bits(nline)
        if flags & 0x10:  # StateNewStyles: both arrays are replaced
            flush()
            c.align()  # the style arrays start on a byte boundary (Ruffle: bits.bytes_mut())
            style_sets.append((_fill_styles(c, code), _line_styles(c, code)))
            gen += 1
            nfill, nline = c.bits(4), c.bits(4)
    flush()

    # each StateNewStyles begins a layer of its own over the ones before: its fills, then its lines (Ruffle: flush_layer).
    # All the lines came last: Battle Panic's white letters lay under the wide black line of the layer below
    # (test_draw.py test_lines_of_a_lower_layer)
    paths = []
    for g, is_line, idx in sorted({(k[1], k[0] == "l", k[2]) for k in done}):
        styles = style_sets[g][1 if is_line else 0]
        if idx > len(styles):
            warnings.append("%s style %d of %d used" % ("line" if is_line else "fill", idx, len(styles)))
            continue
        if is_line:
            paint, width = styles[idx - 1]
            paths.append(Path(line=paint, width=width, contours=done[("l", g, idx)]))
            continue
        contours = list(done.get(("f0", g, idx), ()))
        contours += [ct[::-1] for ct in done.get(("f1", g, idx), ())]
        contours = join_pieces(contours)
        if contours:
            paths.append(Path(fill=styles[idx - 1], contours=contours))
    return Shape(sid, bounds, paths, winding, warnings)


def join_pieces(contours):
    """A fill's outline is made of the edges at its sides, in the order the file has them, and a move or a
    style change between them cuts it into pieces. Flash fills the outline where the pieces meet: a piece that
    ends where another begins is one line with it. A piece closed by the filler on its own (the last point to
    the first) is another shape: 3 pieces of a square were a triangle and two lines with no area (GROW CUBE's
    buttons). -> the closed contours as they were, and the open pieces joined end to start."""
    closed = [c for c in contours if len(c) > 2 and c[0] == c[-1]]
    pieces = [c for c in contours if not (len(c) > 2 and c[0] == c[-1])]
    starts = {}
    for i, c in enumerate(pieces):
        starts.setdefault(c[0], []).append(i)
    ends = {c[-1] for c in pieces}
    used = set()
    out = list(closed)
    # first the pieces nothing leads into, then what is left: loops of pieces
    for first in ([i for i, c in enumerate(pieces) if c[0] not in ends], range(len(pieces))):
        for i in first:
            if i in used:
                continue
            used.add(i)
            chain = list(pieces[i])
            while not (len(chain) > 2 and chain[-1] == chain[0]):
                nxt = next((j for j in starts.get(chain[-1], ()) if j not in used), None)
                if nxt is None:
                    break
                used.add(nxt)
                chain += pieces[nxt][1:]
            out.append(chain)
    return out


# --- styles -------------------------------------------------------------------

def _u16(c):
    """A UI16 of the bit stream: two bytes, low first (SWF's little-endian)."""
    lo = c.bits(8)
    return lo | (c.bits(8) << 8)


def _s16(c):
    v = _u16(c)
    return v - 65536 if v & 0x8000 else v


def _fill_styles(c, code):
    n = c.bits(8)
    if n == 0xFF and code != 2:
        n = _u16(c)
    if n > 4096:
        raise ShapeError("%d fill styles" % n)
    return [_fill(c, code) for _ in range(n)]


def _fill(c, code):
    t = c.bits(8)
    rgba = code not in (2, 22)  # DefineShape/2 colors are RGB, Shape3/4 RGBA
    if t == 0x00:
        col = tuple(c.bits(8) for _ in range(4 if rgba else 3)) + (() if rgba else (255,))
        return Paint(SOLID, color=col)
    if t in (0x10, 0x12, 0x13):  # linear, radial, focal radial
        matrix = read_matrix(c)
        flags = c.bits(8)  # UB[2] spread, UB[2] interpolation, UB[4] NumGradients
        n = flags & 0x0F
        stops = []
        for _ in range(n):
            ratio = c.bits(8)
            col = tuple(c.bits(8) for _ in range(4 if rgba else 3)) + (() if rgba else (255,))
            stops.append((ratio,) + col)
        focal = _s16(c) / 256.0 if t == 0x13 else 0.0
        return Paint(GRADIENT, gradient=Gradient({0x10: "linear", 0x12: "radial", 0x13: "focal"}[t],
                                                 matrix, stops, focal, (flags >> 6) & 3))
    if 0x20 <= t <= 0x23 or 0x40 <= t <= 0x43:  # bitmap: repeating/clipped, smoothed or not
        bid = _u16(c)
        matrix = read_matrix(c)
        return Paint(BITMAP, bitmap=bid, matrix=matrix, repeat=(t & 1) == 0, smoothed=(t & 2) == 0)
    raise ShapeError("fill style type 0x%02X is not read" % t)


def _line_styles(c, code):
    n = c.bits(8)
    if n == 0xFF and code != 2:
        n = _u16(c)
    if n > 4096:
        raise ShapeError("%d line styles" % n)
    out = []
    for _ in range(n):
        width = _u16(c)
        if code == 83:  # LINESTYLE2: caps/join flags, optional miter limit, then a colour or a fill style
            flags = _u16(c)
            join = (flags >> 4) & 3  # (the UI16 as read: the first byte holds start cap, join, has fill)
            has_fill = (flags >> 3) & 1
            if join == 2:  # miter join: the miter limit comes before the colour or fill style
                _u16(c)
            if has_fill:
                paint = _fill(c, code)
            else:
                paint = Paint(SOLID, color=tuple(c.bits(8) for _ in range(4)))
        else:
            col = tuple(c.bits(8) for _ in range(4 if code == 32 else 3)) + (() if code == 32 else (255,))
            paint = Paint(SOLID, color=col)
        out.append((paint, width))
    return out


# --- curves -------------------------------------------------------------------

def flatten(p0, p1, p2, tol=FLATTEN_TWIPS):
    """The points after p0 of the quadratic p0-p1-p2, as line segments (recursive
    de Casteljau: a half is a chord when its control point is near the chord)."""
    out = []
    stack = [(p0, p1, p2, 0)]
    while stack:
        a, b, d, depth = stack.pop()
        if depth >= 16 or _chord_distance(b, a, d) <= tol:
            out.append(d)
            continue
        ab = ((a[0] + b[0]) / 2.0, (a[1] + b[1]) / 2.0)
        bd = ((b[0] + d[0]) / 2.0, (b[1] + d[1]) / 2.0)
        mid = ((ab[0] + bd[0]) / 2.0, (ab[1] + bd[1]) / 2.0)
        stack.append((mid, bd, d, depth + 1))  # right half first: the left is popped first
        stack.append((a, ab, mid, depth + 1))
    return out


def _chord_distance(p, a, b):
    dx, dy = b[0] - a[0], b[1] - a[1]
    n = (dx * dx + dy * dy) ** 0.5
    if n < 1e-9:
        return ((p[0] - a[0]) ** 2 + (p[1] - a[1]) ** 2) ** 0.5
    return abs(dy * (p[0] - a[0]) - dx * (p[1] - a[1])) / n
