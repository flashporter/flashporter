"""DefineMorphShape / DefineMorphShape2 -> a start and an end Shape, and the shape between them.

    cid, start, end = read_morph_shape(46, body)
    s = interpolate(start, end, ratio)   # ratio 0..65535, PlaceObject2/3's

The start and end edge streams are read together, record by record: the style
indices are the start records', the end records give the end points and their
moves. A straight edge paired with a curve, or two curves, are sampled with the
same number of points (the approach of SWFRecomp-CC 48f6ca59, src/swf.cpp), so
each start contour has an end contour of the same length and interpolate()
moves every point linearly. Where the two do not pair up (a different number of
paths or points), the start shape's geometry is kept and only the paints move.

The bounds are the tag's own start and end RECTs, the room the canvas already
used for a morph shape (movie.tag_bounds). Colours follow Flash's integer
weights; interpolate(..., ffdec_compat=True) rounds half up as FFDec does
(MORPHGRADIENT.morphColor), which differs by one level at some ratios.
"""
from dataclasses import replace
import math
import struct

from swfread import Cursor, read_matrix, read_rect

import shape

MORPH_TAGS = (46, 84)


def _u16(c):
    lo = c.bits(8)
    return lo | (c.bits(8) << 8)


def _s16(c):
    v = _u16(c)
    return v - 65536 if v & 0x8000 else v


def _rgba(c):
    return tuple(c.bits(8) for _ in range(4))


def _fill(c):
    """-> (start Paint, end Paint) of a MORPHFILLSTYLE."""
    t = c.bits(8)
    if t == 0x00:
        start = _rgba(c)
        end = _rgba(c)
        return shape.Paint(shape.SOLID, color=start), shape.Paint(shape.SOLID, color=end)
    if t in (0x10, 0x12, 0x13):
        m1 = read_matrix(c)
        m2 = read_matrix(c)
        flags = c.bits(8)
        n = flags & 0x0F
        s1, s2 = [], []
        for _ in range(n):
            r1 = c.bits(8)
            c1 = _rgba(c)
            r2 = c.bits(8)
            c2 = _rgba(c)
            s1.append((r1,) + c1)
            s2.append((r2,) + c2)
        f1 = _s16(c) / 256.0 if t == 0x13 else 0.0
        f2 = _s16(c) / 256.0 if t == 0x13 else 0.0
        kind = {0x10: "linear", 0x12: "radial", 0x13: "focal"}[t]
        spread = (flags >> 6) & 3
        return (shape.Paint(shape.GRADIENT, gradient=shape.Gradient(kind, m1, s1, f1, spread)),
                shape.Paint(shape.GRADIENT, gradient=shape.Gradient(kind, m2, s2, f2, spread)))
    if 0x20 <= t <= 0x23 or 0x40 <= t <= 0x43:
        bid = _u16(c)
        m1 = read_matrix(c)
        m2 = read_matrix(c)
        return (shape.Paint(shape.BITMAP, bitmap=bid, matrix=m1, repeat=(t & 1) == 0,
                            smoothed=(t & 2) == 0),
                shape.Paint(shape.BITMAP, bitmap=bid, matrix=m2, repeat=(t & 1) == 0,
                            smoothed=(t & 2) == 0))
    raise shape.ShapeError("morph fill style type 0x%02X is not read" % t)


def _fill_styles(c):
    n = c.bits(8)
    if n == 0xFF:
        n = _u16(c)
    if n > 4096:
        raise shape.ShapeError("%d morph fill styles" % n)
    start, end = [], []
    for _ in range(n):
        s, e = _fill(c)
        start.append(s)
        end.append(e)
    return start, end


def _line_styles(c, code):
    n = c.bits(8)
    if n == 0xFF:
        n = _u16(c)
    if n > 4096:
        raise shape.ShapeError("%d morph line styles" % n)
    start, end = [], []
    for _ in range(n):
        w1 = _u16(c)
        w2 = _u16(c)
        if code == 84:  # LINESTYLE2
            flags = _u16(c)
            has_fill = (flags >> 3) & 1
            join = (flags >> 4) & 3
            if join == 2:
                _u16(c)  # miter limit
            if has_fill:
                s, e = _fill(c)
            else:
                s = shape.Paint(shape.SOLID, color=_rgba(c))
                e = shape.Paint(shape.SOLID, color=_rgba(c))
        else:
            s = shape.Paint(shape.SOLID, color=_rgba(c))
            e = shape.Paint(shape.SOLID, color=_rgba(c))
        start.append((s, w1))
        end.append((e, w2))
    return start, end


def _read_record(c, nfill, nline):
    """One SHAPE record of a morph edge stream (no style arrays on new styles)."""
    if c.bits(1):  # edge
        straight = c.bits(1)
        n = c.bits(4)
        if straight:
            if c.bits(1):  # general line
                dx, dy = c.signed(n + 2), c.signed(n + 2)
            elif c.bits(1):  # vertical
                dx, dy = 0, c.signed(n + 2)
            else:
                dx, dy = c.signed(n + 2), 0
            return ("line", dx, dy)
        cdx, cdy = c.signed(n + 2), c.signed(n + 2)
        adx, ady = c.signed(n + 2), c.signed(n + 2)
        return ("quad", cdx, cdy, adx, ady)

    flags = c.bits(5)
    if flags == 0:
        return ("end",)
    move = None
    if flags & 0x01:
        n = c.bits(5)
        move = (c.signed(n), c.signed(n))
    fill0 = c.bits(nfill) if flags & 0x02 else None
    fill1 = c.bits(nfill) if flags & 0x04 else None
    line = c.bits(nline) if flags & 0x08 else None
    if flags & 0x10:
        # FFDec throws here too: a valid morph shape has no new style arrays.
        raise shape.ShapeError("morph shape has new styles")
    return ("style", move, fill0, fill1, line)


def _add_edge(chains, done, p0, p1, fill0, fill1, line, piece):
    if p0 == p1:
        return
    for kind, idx in (("f0", fill0), ("f1", fill1), ("l", line)):
        if not idx:
            continue
        key = (kind, piece, idx)
        chain = chains.get(key)
        if chain is not None and chain[-1] == p0:
            chain.append(p1)
            if len(chain) > 2 and chain[-1] == chain[0]:
                done.setdefault(key, []).append(chain)
                del chains[key]
        else:
            if chain is not None and len(chain) >= 2:
                done.setdefault(key, []).append(chain)
            chains[key] = [p0, p1]


def _flush(chains, done):
    for key, chain in chains.items():
        if len(chain) >= 2:
            done.setdefault(key, []).append(chain)
    chains.clear()


def _paths_from_chains(done, fill_styles, line_styles, side):
    """The paths of one side (0 start, 1 end) of the paired chains: pieces join where both sides meet."""
    paths = []
    warnings = []
    fill_indices = sorted({key[2] for key in done if key[0] in ("f0", "f1")})
    for idx in fill_indices:
        if idx > len(fill_styles):
            warnings.append("fill style %d of %d used" % (idx, len(fill_styles)))
            continue
        contours = []
        for key, chains in done.items():
            if key[0] == "f0" and key[2] == idx:
                contours.extend(chains)
        for key, chains in done.items():
            if key[0] == "f1" and key[2] == idx:
                contours.extend(chain[::-1] for chain in chains)
        contours = shape.join_pieces(contours)
        if contours:
            paths.append(shape.Path(fill=fill_styles[idx - 1], contours=_side(contours, side)))

    line_indices = sorted({key[2] for key in done if key[0] == "l"})
    for idx in line_indices:
        if idx > len(line_styles):
            warnings.append("line style %d of %d used" % (idx, len(line_styles)))
            continue
        paint, width = line_styles[idx - 1]
        contours = []
        for key, chains in done.items():
            if key[0] == "l" and key[2] == idx:
                contours.extend(chains)
        paths.append(shape.Path(line=paint, width=width, contours=_side(contours, side)))
    return paths, warnings


def _side(contours, side):
    return [[p[side] for p in c] for c in contours]


def _sample_edge(start, ctrl, end, count):
    # Paired-edge approach from SWFRecomp-CC 48f6ca59, src/swf.cpp.
    # A straight edge is a quadratic with its control at the midpoint.
    if ctrl is None:
        ctrl = tuple((a + b) / 2 for a, b in zip(start, end))
    points = [start]
    for i in range(1, count):
        t = i / count
        u = 1 - t
        points.append(tuple(u*u*a + 2*u*t*c + t*t*b for a, c, b in zip(start, ctrl, end)))
    return points + [end]


def _morph_datasets(c1, c2, fs1, fs2, ls1, ls2):
    """The start and end edge streams read together -> (start paths, warnings, end paths, warnings).

    Style indices are carried by the start records; the end records hold the
    matching end geometry and their MoveTo records. A pair with a curve shares one
    subdivision count, so ratio 0 is the start shape, 65535 the end shape and
    every point between is a straight move.
    """
    nf1, nl1 = c1.bits(4), c1.bits(4)
    nf2, nl2 = c2.bits(4), c2.bits(4)
    r1 = _read_record(c1, nf1, nl1)
    r2 = _read_record(c2, nf2, nl2)
    x1 = y1 = x2 = y2 = 0
    fill0 = fill1 = line = 0
    piece = 0
    # one set of chains for both shapes: a point is (start point, end point), so an edge that has no length on
    # one side only, or a contour that closes on one side only, cannot give the two shapes another structure
    chains, done = {}, {}
    while r1[0] != "end" and r2[0] != "end":
        if r1[0] == "style" or r2[0] == "style":
            moved = False
            if r1[0] == "style":
                if r1[2] is not None:
                    fill0 = r1[2]
                if r1[3] is not None:
                    fill1 = r1[3]
                if r1[4] is not None:
                    line = r1[4]
                if r1[1] is not None:
                    x1, y1 = r1[1]
                    moved = True
            if r2[0] == "style":
                if r2[1] is not None:
                    x2, y2 = r2[1]
                    moved = True
            if moved:
                piece += 1
                _flush(chains, done)
            if r1[0] == "style":
                r1 = _read_record(c1, nf1, nl1)
            if r2[0] == "style":
                r2 = _read_record(c2, nf2, nl2)
            continue

        ctrl1 = ctrl2 = None
        if r1[0] == "quad":
            ctrl1 = (x1 + r1[1], y1 + r1[2])
            anchor1 = (ctrl1[0] + r1[3], ctrl1[1] + r1[4])
            pts1 = [(x1, y1)] + list(shape.flatten((x1, y1), ctrl1, anchor1))
        else:
            anchor1 = (x1 + r1[1], y1 + r1[2])
            pts1 = [(x1, y1), anchor1]

        if r2[0] == "quad":
            ctrl2 = (x2 + r2[1], y2 + r2[2])
            anchor2 = (ctrl2[0] + r2[3], ctrl2[1] + r2[4])
            pts2 = [(x2, y2)] + list(shape.flatten((x2, y2), ctrl2, anchor2))
        else:
            anchor2 = (x2 + r2[1], y2 + r2[2])
            pts2 = [(x2, y2), anchor2]

        # Adaptive flattening can split at different parameters even for equal counts.
        if ctrl1 is not None or ctrl2 is not None:
            count = max(len(pts1), len(pts2)) - 1
            pts1 = _sample_edge((x1, y1), ctrl1, anchor1, count)
            pts2 = _sample_edge((x2, y2), ctrl2, anchor2, count)
        pairs = list(zip(pts1, pts2))  # as many points on both sides (two each for two straight edges)
        for i in range(len(pairs) - 1):
            _add_edge(chains, done, pairs[i], pairs[i + 1], fill0, fill1, line, piece)

        x1, y1 = anchor1
        x2, y2 = anchor2
        r1 = _read_record(c1, nf1, nl1)
        r2 = _read_record(c2, nf2, nl2)

    _flush(chains, done)
    paths1, w1 = _paths_from_chains(done, fs1, ls1, 0)
    paths2, w2 = _paths_from_chains(done, fs2, ls2, 1)
    return paths1, w1, paths2, w2


def read_morph_shape(code, body):
    """-> (character id, start Shape, end Shape)."""
    if code not in MORPH_TAGS:
        raise shape.ShapeError("tag %d is not a morph shape" % code)
    try:
        return _read_morph_shape(code, body)
    except shape.ShapeError:
        raise
    except (EOFError, IndexError, struct.error) as e:
        raise shape.ShapeError("truncated or malformed morph shape: %s" % e) from None


def _read_morph_shape(code, body):
    c = Cursor(body)
    cid = c.u16()
    start_bounds = read_rect(c)
    end_bounds = read_rect(c)
    if code == 84:
        read_rect(c)  # start edge bounds
        read_rect(c)  # end edge bounds
        c.bits(6)     # reserved
        c.bits(1)     # uses non-scaling strokes
        c.bits(1)     # uses scaling strokes
    offset = c.u32()
    edges_pos = (c.pos >> 3) + offset
    fs1, fs2 = _fill_styles(c)
    ls1, ls2 = _line_styles(c, code)
    end_c = Cursor(body, edges_pos)
    paths1, w1, paths2, w2 = _morph_datasets(c, end_c, fs1, fs2, ls1, ls2)
    start = shape.Shape(cid, start_bounds, paths1, None, w1)
    end = shape.Shape(cid, end_bounds, paths2, None, w2)
    return cid, start, end


def _round(v):
    """Java Math.round: floor(v + 0.5), not int(v + 0.5) (which truncates
    toward zero and moves negative morph coordinates one twip)."""
    return math.floor(v + 0.5)


def morph_color(c1, c2, ratio, ffdec_compat=False):
    """Flash truncates exact integer weights; ffdec_compat rounds half up."""
    if ffdec_compat:
        return tuple(math.floor(c1[i] + (c2[i] - c1[i]) * ratio / 65535.0 + 0.5)
                     for i in range(4))
    return tuple((c1[i] * (65535 - ratio) + c2[i] * ratio) // 65535
                 for i in range(4))


def _interp_matrix(start, end, ratio):
    if ratio == 0:
        return start
    if ratio == 65535:
        return end
    r = ratio / 65535.0
    return tuple(a + (b - a) * r for a, b in zip(start, end))


def _interp_paint(p1, p2, ratio, ffdec_compat=False):
    if p1 is None or p2 is None or ratio == 0:
        return p1
    if p1.kind == "solid" and p2.kind == "solid":
        return replace(p1, color=morph_color(p1.color, p2.color, ratio,
                                        ffdec_compat))
    if (p1.kind == "gradient" and p2.kind == "gradient"
            and p1.gradient.kind == p2.gradient.kind
            and len(p1.gradient.stops) == len(p2.gradient.stops)):
        stops = []
        for s1, s2 in zip(p1.gradient.stops, p2.gradient.stops):
            gr = int(s1[0] + (s2[0] - s1[0]) * ratio / 65535.0)
            stops.append((gr,) + morph_color(s1[1:], s2[1:], ratio,
                                           ffdec_compat))
        a, b = p1.gradient, p2.gradient
        g = replace(a, stops=stops, matrix=_interp_matrix(a.matrix, b.matrix, ratio),
                    focal=a.focal + (b.focal - a.focal) * (ratio / 65535.0))
        return replace(p1, gradient=g)
    if p1.kind == p2.kind == "bitmap" and p1.bitmap == p2.bitmap:
        return replace(p1, matrix=_interp_matrix(p1.matrix, p2.matrix, ratio))
    return p1


def interpolate(start, end, ratio, ffdec_compat=False):
    """MorphShapeTag.getShapeAtRatio: linear geometry and MORPHGRADIENT colours."""
    if ratio <= 0:
        return start
    if ratio >= 65535:
        return end
    r = ratio / 65535.0
    if len(start.paths) != len(end.paths):
        return start
    paths = []
    for p1, p2 in zip(start.paths, end.paths):
        contours = []
        if len(p1.contours) == len(p2.contours):
            for c1, c2 in zip(p1.contours, p2.contours):
                if len(c1) == len(c2):
                    contours.append([(_round(a[0] + (b[0] - a[0]) * r),
                                      _round(a[1] + (b[1] - a[1]) * r))
                                     for a, b in zip(c1, c2)])
                else:
                    contours.append(c1)
        else:
            contours = p1.contours
        fill = _interp_paint(p1.fill, p2.fill, ratio, ffdec_compat)
        line = _interp_paint(p1.line, p2.line, ratio, ffdec_compat)
        width = _round(p1.width + (p2.width - p1.width) * r)
        paths.append(replace(p1, fill=fill, line=line, width=width, contours=contours))
    bounds = tuple(_round(start.bounds[i] + (end.bounds[i] - start.bounds[i]) * r)
                   for i in range(4))
    return replace(start, bounds=bounds, paths=paths)
