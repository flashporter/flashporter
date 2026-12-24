"""The display list of a timeline played to one frame, and the drawing of it.

    items = play(movie.sprites[10], frame)     # the placements, depth sorted
    layers = expand(movie, items, frame)       # sprites opened, matrices composed
    img = raster.render(w, h, raster_layers(movie, layers, w, h))

A frame is 1-based here (the CLI's --frame is 0-based). PlaceObject / 2 / 3,
RemoveObject / 2 and ShowFrame are played; a nested sprite plays its own
timeline, one frame a parent frame, looping (its scripts are not run) and
limited by MAX_DEPTH. A placement's clip depth masks the objects under it.
A morph shape placement is drawn at its PlaceObject2/3 ratio (0 without one).
"""
import math
from dataclasses import dataclass, replace

try:
    import numpy as np
except ImportError:
    np = None  # raster.py then never calls row()

import morph
import raster
import shape
from swfread import (IDENTITY, IDENTITY_CX, Cursor, apply, apply_cx, combine_cx, compose,
                     cxform, invert, read_cxform, read_matrix, scale_matrix)

MAX_DEPTH = 64
G_HALF = 16384.0       # the gradient square: -16384..16384 twips around (0,0) (SWF spec, Gradients)
G_SPAN = 32768.0


@dataclass
class Placed:
    char: int
    depth: int
    matrix: tuple = IDENTITY
    cxform: tuple = IDENTITY_CX
    clip_depth: int = 0
    placed_frame: int = 1
    name: str = ""
    visible: bool = True
    visible_set: bool = False
    blend: int = 0           # PlaceObject3's blend mode (0 and 1: normal)
    blend_set: bool = False
    ratio: int | None = None
    filters: tuple = ()      # swf.Filter: read for tools/swftimeline, not drawn here


@dataclass
class Layer:
    kind: str            # "shape" or "bitmap"
    data: object
    matrix: tuple        # character space -> device pixels
    cxform: tuple = IDENTITY_CX
    masks: tuple = ()    # each: [Layer], rendered to alpha and multiplied


class DrawError(ValueError):
    """a character this tool cannot draw"""


# --- the timeline --------------------------------------------------------------

def play(frames, frame, errors=None):
    """The display list after `frame` frames (1-based, clamped to the timeline)."""
    dl = {}
    if frame > len(frames):
        _error(errors, "frame %d of %d: the last frame is drawn" % (frame, len(frames)))
    for n in range(1, min(frame, len(frames)) + 1):
        _apply_frame(frames[n - 1], dl, n, errors)
    return [dl[d] for d in sorted(dl)]


def states(frames, errors=None):
    """One pass. A move replaces its record so earlier frames keep their own transforms."""
    dl = {}
    for n, tags in enumerate(frames, 1):
        _apply_frame(tags, dl, n, errors)
        yield [dl[d] for d in sorted(dl)]


def _apply_frame(tags, dl, n, errors):
    for tag in tags:
        try:
            _tag(tag, dl, n, errors)
        except Exception as e:
            _error(errors, "frame %d tag %d: %s" % (n, tag.code, e))


def _tag(tag, dl, n, errors):
    code = tag.code
    if code == 4:  # PlaceObject (SWF 1-2)
        c = _cur(tag)
        char, depth = c.u16(), c.u16()
        matrix = read_matrix(c)
        cx = cxform(*read_cxform(c, False)) if c.left() > 0 else IDENTITY_CX
        _place(dl, Placed(char, depth, matrix, cx, placed_frame=n))
    elif code == 26:  # PlaceObject2
        c = _cur(tag)
        f = c.u8()
        rec = Placed(0, c.u16(), placed_frame=n, filters=None)
        rec.char = c.u16() if f & 0x02 else None
        rec.matrix = read_matrix(c) if f & 0x04 else None
        rec.cxform = cxform(*read_cxform(c, True)) if f & 0x08 else None
        if f & 0x10:
            rec.ratio = c.u16()
        if f & 0x20:
            rec.name = c.cstr()
        rec.clip_depth = c.u16() if f & 0x40 else None
        _move(dl, rec, bool(f & 0x01), errors)
    elif code == 70:  # PlaceObject3
        c = _cur(tag)
        f = c.u16()
        rec = Placed(0, c.u16(), placed_frame=n, filters=None)
        if f & 0x0800 or (f & 0x1000 and not (f & 2)):  # class name
            c.cstr()
        rec.char = c.u16() if f & 0x0002 else None
        rec.matrix = read_matrix(c) if f & 0x0004 else None
        rec.cxform = cxform(*read_cxform(c, True)) if f & 0x0008 else None
        if f & 0x0010:
            rec.ratio = c.u16()
        if f & 0x0020:
            rec.name = c.cstr()
        rec.clip_depth = c.u16() if f & 0x0040 else None
        if f & 0x0100:
            from swf import filter_list
            rec.filters = filter_list(c)
        if f & 0x0200:  # blend mode
            rec.blend = c.u8()
            rec.blend_set = True
        if f & 0x0400 and c.left() > 0:  # bitmap cache (Flash CS3 leaves its byte out)
            c.u8()
        if f & 0x2000:  # visible
            rec.visible = c.u8() != 0
            rec.visible_set = True
        if f & 0x4000:  # background colour
            c.take(4)
        if f & 0x0080:  # clip actions: scripts, not run
            c.take(c.left())
        _move(dl, rec, bool(f & 0x0001), errors)
    elif code == 5:  # RemoveObject
        c = _cur(tag)
        char, depth = c.u16(), c.u16()
        old = dl.get(depth)
        if old is not None and old.char == char:
            del dl[depth]
        else:
            _error(errors, "RemoveObject %d at depth %d: not there" % (char, depth))
    elif code == 28:  # RemoveObject2
        dl.pop(_cur(tag).u16(), None)


def _cur(tag):
    return Cursor(tag.body)


def _place(dl, rec):
    rec.matrix = IDENTITY if rec.matrix is None else rec.matrix
    rec.cxform = IDENTITY_CX if rec.cxform is None else rec.cxform
    rec.clip_depth = 0 if rec.clip_depth is None else rec.clip_depth
    rec.filters = rec.filters or ()
    dl[rec.depth] = rec  # hidden placements stay so a later HasVisible=1 Move can show them


def _move(dl, rec, move, errors):
    old = dl.get(rec.depth)
    if move and old is not None:
        old = dl[rec.depth] = replace(old)
        if rec.ratio is not None:
            old.ratio = rec.ratio
        if rec.char is not None:
            old.char = rec.char
            old.placed_frame = rec.placed_frame
        if rec.matrix is not None:
            old.matrix = rec.matrix
        if rec.cxform is not None:
            old.cxform = rec.cxform
        if rec.clip_depth is not None:
            old.clip_depth = rec.clip_depth
        if rec.blend_set:
            old.blend = rec.blend
        if rec.filters is not None:
            old.filters = rec.filters
        if rec.name:
            old.name = rec.name
        if rec.visible_set:
            old.visible = rec.visible
        return
    if rec.char is None:
        _error(errors, "a placement at depth %d with no character" % rec.depth)
        return
    _place(dl, rec)


def background(m, frame):
    """The root timeline's background colour up to a frame (1-based): the last
    SetBackgroundColor tag (9), or white (the player's default) when there is none."""
    color = (255, 255, 255)
    for tags in m.root[:frame]:
        for t in tags:
            if t.code == 9 and len(t.body) >= 3:
                color = tuple(t.body[:3])
    return color


def _error(errors, msg):
    if errors is not None:
        errors.append(msg)


# --- expanding sprites ----------------------------------------------------------

def expand(m, items, frame, matrix=IDENTITY, cx=IDENTITY_CX, depth=0, stack=(), errors=None):
    """Placements -> [Layer] of leaf characters, matrices and colour transforms
    composed; a sprite's placements are opened recursively."""
    out = []
    masks = []  # [[Layer], ...] of the clip-depth objects the next ones sit under
    for it in sorted(items, key=lambda i: i.depth):
        while masks and it.depth > masks[-1][0]:
            masks.pop()
        if not it.visible:
            continue
        mtx = compose(matrix, it.matrix)
        cxx = combine_cx(cx, it.cxform)
        if it.char in m.sprites:
            if depth >= MAX_DEPTH or it.char in stack:
                _error(errors, "sprite %d nests too deep (or contains itself)" % it.char)
                continue
            frames = m.sprites[it.char]
            if not frames:
                continue
            child = (frame - it.placed_frame) % len(frames) + 1
            inner = play(frames, child, errors)
            layers = expand(m, inner, child, mtx, cxx, depth + 1, stack + (it.char,), errors)
        elif it.char in m.buttons:
            layers = _button_layers(m, it.char, mtx, cxx, depth, stack, errors)
        elif it.char in m.morphshapes:
            layers = [Layer("shape", morph.interpolate(*m.morphshapes[it.char], it.ratio or 0), mtx, cxx)]
        elif it.char in m.shapes:
            layers = [Layer("shape", m.shapes[it.char], mtx, cxx)]
        elif it.char in m.bitmaps:
            layers = [Layer("bitmap", m.bitmaps[it.char], mtx, cxx)]
        else:
            why = m.unsupported.get(it.char, "not in the SWF")
            _error(errors, "character %d is not drawn: %s" % (it.char, why))
            continue
        if it.clip_depth:
            masks.append((it.clip_depth, layers))  # a clipper is a mask, not a picture
            continue
        chain = tuple(mask for _cd, mask in masks)
        for layer in layers:
            layer.masks = layer.masks + chain
            out.append(layer)
    return out


def _button_layers(m, bid, matrix, cx, depth, stack, errors):
    """A button's UP state (records whose flags have bit 0 set), in depth order.
    The other states are for the mouse, which a picture does not have; the
    hit-test state is not drawn either."""
    recs = [r for r in m.buttons.get(bid, ()) if r[0] & 0x01]
    if not recs:
        return []
    if depth >= MAX_DEPTH:
        _error(errors, "button %d nests too deep" % bid)
        return []
    cx = combine_cx(cx, m.button_cx.get(bid, IDENTITY_CX))
    items = [Placed(ch, place_depth, mat, rec_cx, placed_frame=1)
             for _state, ch, place_depth, mat, rec_cx in sorted(recs, key=lambda r: r[2])]
    return expand(m, items, 1, matrix, cx, depth + 1, stack, errors)


# --- the canvas -----------------------------------------------------------------

def scene_points(m, items, frame, matrix=IDENTITY, depth=0, stack=()):
    """Every placed character's bounds corners through the placement matrices,
    in the parent space (twips): the canvas is their union. A character that is
    not drawn (text, an unsupported tag) still gives its room, as FFDec's
    export does, and a button the characters of its states."""
    pts = []
    for it in items:
        if not it.visible:
            continue
        pts += _char_points(m, it.char, compose(matrix, it.matrix), frame, it.placed_frame, depth, stack)
    return pts


def _char_points(m, char, mtx, frame, placed_frame, depth, stack):
    if depth >= MAX_DEPTH:
        return []
    if char in m.sprites:
        frames = m.sprites[char]
        if not frames or char in stack:
            return []
        child = (frame - placed_frame) % len(frames) + 1
        return scene_points(m, play(frames, child), child, mtx, depth + 1, stack + (char,))
    if char in m.shapes:
        x0, x1, y0, y1 = m.shapes[char].bounds
    elif char in m.morphshapes:
        a, b = m.morphshapes[char]
        x0, x1, y0, y1 = (op(x, y) for op, x, y in
                          zip((min, max, min, max), a.bounds, b.bounds))
    elif char in m.bitmaps:
        bm = m.bitmaps[char]
        x0, y0, x1, y1 = 0, 0, bm.width * 20, bm.height * 20
    elif char in m.buttons:
        pts = []
        for _state, ch, _depth, mat, _cx in m.buttons[char]:
            pts += _char_points(m, ch, compose(mtx, mat), 1, 1, depth + 1, stack)
        return pts
    elif char in m.tag_bounds:
        x0, x1, y0, y1 = m.tag_bounds[char]
    else:
        return []
    return [apply(mtx, x, y) for x, y in ((x0, y0), (x1, y0), (x0, y1), (x1, y1))]


# --- geometry and paints --------------------------------------------------------

def raster_layers(m, layers, width, height, ss, winding="auto"):
    """[Layer] -> [raster.Layer], paints built and masks rendered."""
    out = []
    mask_cache = {}
    for layer in layers:
        mask = None
        if layer.masks:
            key = id(layer.masks)
            if key not in mask_cache:
                mask_cache[key] = _mask(m, layer.masks, width, height, ss, winding)
            mask = mask_cache[key]
        for rl in _geometry(m, layer, winding):
            rl.mask = mask
            out.append(rl)
    return out


def _mask(m, chain, width, height, ss, winding):
    alpha = bytearray(b"\xff") * (width * height)
    for layers in chain:
        img = raster.render(width, height, raster_layers(m, layers, width, height, ss, winding), ss=ss)
        for i in range(width * height):
            alpha[i] = alpha[i] * img[i * 4 + 3] // 255
    return bytes(alpha)


def _geometry(m, layer, winding):
    if layer.kind == "shape":
        s = layer.data
        if winding == "auto":
            # SWF's rule: even-odd unless DefineShape4's flag asks for non-zero
            # (Ruffle's FillRule::from_flags; holes are made by even-odd)
            nonzero = bool(s.winding_nonzero)
        else:
            nonzero = winding == "nonzero"
        out = []
        for path in s.paths:
            if path.fill is not None:
                polys = [_transform(ct, layer.matrix) for ct in path.contours]
                out.append(raster.Layer(polys, _paint(m, path.fill, layer.matrix, layer.cxform),
                                        nonzero=nonzero))
            if path.line is not None:
                polys = [_transform(p, layer.matrix) for p in _stroke(path.contours, path.width)]
                # round joins and caps overlap: only a non-zero fill counts them once
                out.append(raster.Layer(polys, _paint(m, path.line, layer.matrix, layer.cxform), nonzero=True))
        return out
    bm = layer.data
    rect = [(0, 0), (bm.width * 20, 0), (bm.width * 20, bm.height * 20), (0, bm.height * 20)]
    paint = BitmapPaint(bm, compose(scale_matrix(1 / 20.0, 1 / 20.0), invert(layer.matrix)),
                        False, layer.cxform)
    return [raster.Layer([_transform(rect, layer.matrix)], paint)]


def _transform(pts, m):
    return [apply(m, x, y) for x, y in pts]


def _paint(m, p, matrix, cx):
    if p.kind == shape.SOLID:
        return raster.Solid(apply_cx(cx, p.color))
    inv = invert(matrix)
    if p.kind == shape.GRADIENT:
        # gradient space -> shape space (the style's matrix); device -> gradient for a pixel
        return GradientPaint(p.gradient, compose(invert(p.gradient.matrix), inv), cx)
    if p.kind == shape.BITMAP:
        bm = m.bitmaps.get(p.bitmap)
        if bm is None:
            why = m.unsupported.get(p.bitmap, "not in the SWF")
            raise DrawError("bitmap %d of a bitmap fill is not drawn: %s" % (p.bitmap, why))
        return BitmapPaint(bm, compose(invert(p.matrix), inv), p.repeat, cx)
    raise DrawError("fill kind %r is not drawn" % (p.kind,))


class GradientPaint:
    def __init__(self, grad, inv, cx):
        self.grad = grad
        self.inv = inv     # device -> gradient space
        self.cx = cx
        self.solid = None

    def at(self, x, y):
        gx, gy = apply(self.inv, x, y)
        if self.grad.kind == "linear":
            t = (gx + G_HALF) / G_SPAN
        elif self.grad.kind == "radial":
            t = math.hypot(gx, gy) / G_HALF
        else:
            t = _focal_t(gx, gy, self.grad.focal)
        return apply_cx(self.cx, _ramp(self.grad.stops, _spread(t, self.grad.spread)))

    def row(self, xs, y):
        """at() for an array of x: the same arithmetic in the same order, so the same colours"""
        gx, gy = apply(self.inv, xs, y)
        if self.grad.kind == "linear":
            t = (gx + G_HALF) / G_SPAN
        elif self.grad.kind == "radial":  # (NumPy's hypot rounds the last bit differently)
            t = np.fromiter(map(math.hypot, gx.tolist(), gy.tolist()), float, len(xs)) / G_HALF
        else:
            t = np.array([_focal_t(a, b, self.grad.focal) for a, b in zip(gx.tolist(), gy.tolist())])
        if self.grad.spread == 2:
            t = t % 1.0
        elif self.grad.spread == 1:
            t = t % 2.0
            t = np.where(t > 1.0, 2.0 - t, t)
        return _cx_row(self.cx, _ramp_row(self.grad.stops, t))


def _ramp_row(stops, t):
    """_ramp for an array of t"""
    out = np.zeros((len(t), 4), np.int64)
    if not stops:
        return out
    ratio = np.where(t <= 0, 0.0, np.where(t >= 1, 1.0, t)) * 255.0
    out[:] = stops[-1][1:]
    left = np.ones(len(t), bool)
    for i, stop in enumerate(stops):
        here = left & (ratio <= stop[0])
        left &= ~here
        if i == 0:
            out[here] = stop[1:]
        elif here.any():
            r0, span = stops[i - 1][0], stop[0] - stops[i - 1][0]
            k = (ratio[here] - r0) / (span if span > 1e-9 else 1e-9)
            c0, c1 = stops[i - 1][1:], stop[1:]
            for j in range(4):
                out[here, j] = (c0[j] * (1 - k) + c1[j] * k + 0.5).astype(np.int64)
    return out


def _cx_row(cx, c):
    """apply_cx for an array of colours"""
    if cx == IDENTITY_CX:
        return c
    out = np.empty_like(c)
    for j in range(4):
        out[:, j] = np.clip(c[:, j] * cx[j] + cx[j + 4] + 0.5, 0, 255).astype(np.int64)
    return out


def _spread(t, mode):
    """the gradient's spread: pad (0), reflect (1), repeat (2)"""
    if mode == 2:
        return t % 1.0
    if mode == 1:
        t %= 2.0
        return 2.0 - t if t > 1.0 else t
    return t


class BitmapPaint:
    def __init__(self, bm, inv, repeat, cx):
        self.bm = bm
        self.inv = inv     # device -> bitmap pixels
        self.repeat = repeat
        self.cx = cx
        self.solid = None

    def at(self, x, y):
        bx, by = apply(self.inv, x, y)
        ix, iy = math.floor(bx), math.floor(by)
        if self.repeat:
            ix %= self.bm.width
            iy %= self.bm.height
        elif not (0 <= ix < self.bm.width and 0 <= iy < self.bm.height):
            return (0, 0, 0, 0)
        o = (iy * self.bm.width + ix) * 4
        return apply_cx(self.cx, tuple(self.bm.rgba[o:o + 4]))

    def row(self, xs, y):
        """at() for an array of x"""
        w, h = self.bm.width, self.bm.height
        bx, by = apply(self.inv, xs, y)
        ix, iy = np.floor(bx).astype(np.int64), np.floor(by).astype(np.int64)
        pixels = np.frombuffer(self.bm.rgba, np.uint8).reshape(-1, 4)
        if self.repeat:
            return _cx_row(self.cx, pixels[(iy % h) * w + ix % w].astype(np.int64))
        inside = (ix >= 0) & (ix < w) & (iy >= 0) & (iy < h)
        out = np.zeros((len(xs), 4), np.int64)
        out[inside] = _cx_row(self.cx, pixels[iy[inside] * w + ix[inside]].astype(np.int64))
        return out


def _focal_t(gx, gy, focal):
    """The radial parameter of a focal gradient: the focus at f*R, the circle R; t is
    the ray parameter from the focus to the circle (1 on it, 0 at the focus)."""
    R = G_HALF
    fx = focal * R
    ux, uy = gx - fx, gy
    a = ux * ux + uy * uy
    if a < 1e-12:
        return 0.0
    bq = fx * ux
    cq = fx * fx - R * R
    disc = bq * bq - a * cq
    if disc < 0:
        disc = 0.0
    s = (-bq + math.sqrt(disc)) / a
    return 1.0 / s if s > 1e-9 else 0.0


def _ramp(stops, t):
    """The gradient's colour at t (0..1), the same stop interpolation as
    flash/raster.c fill_color: clamped, a first stop above 0 is its colour below it."""
    if not stops:
        return (0, 0, 0, 0)
    ratio = (0.0 if t <= 0 else 1.0 if t >= 1 else t) * 255.0
    if ratio <= stops[0][0]:
        return stops[0][1:]
    for i in range(1, len(stops)):
        if ratio <= stops[i][0]:
            r0, r1 = stops[i - 1][0], stops[i][0]
            span = r1 - r0
            k = (ratio - r0) / (span if span > 1e-9 else 1e-9)
            c0, c1 = stops[i - 1][1:], stops[i][1:]
            return tuple(int(c0[j] * (1 - k) + c1[j] * k + 0.5) for j in range(4))
    return stops[-1][1:]


def _stroke(contours, width):
    """A contour's stroke as polygons: a quad an edge and a disc a vertex (round
    joins and caps), in shape space, so a matrix scales the width with it.
    The edges drawn are the ones the shape has: Flash closes a fill's outline,
    never a line's."""
    polys = []
    hw = max(width, 0.0) / 2.0
    if hw <= 0:
        return polys
    for pts in contours:
        n = len(pts)
        if n < 2:
            continue
        segs = [(pts[i], pts[i + 1]) for i in range(n - 1)]
        for p, q in segs:
            dx, dy = q[0] - p[0], q[1] - p[1]
            d = math.hypot(dx, dy)
            if d < 1e-9:
                continue
            nx, ny = -dy / d * hw, dx / d * hw
            polys.append([(p[0] + nx, p[1] + ny), (q[0] + nx, q[1] + ny),
                          (q[0] - nx, q[1] - ny), (p[0] - nx, p[1] - ny)])
        for p in pts:  # wound as the quads are: under non-zero, opposite windings would cancel
            polys.append([(p[0] + hw * math.cos(-2 * math.pi * k / 12),
                           p[1] + hw * math.sin(-2 * math.pi * k / 12)) for k in range(12)])
    return polys
