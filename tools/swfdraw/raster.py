"""A scanline rasterizer: polygons in device pixels -> RGBA bytes.

    img = render(w, h, [Layer(polygons, paint)], ss=4)

A sample is the point (i + 0.5, j + 0.5) at ss times the resolution; a pixel is
the average of its ss*ss samples (anti-aliasing). Spans follow the winding rule
of their layer: non-zero by default (a Flash fill is the union of its contours:
even-odd would punch a hole where two contours of one fill overlap), even-odd
when a layer asks for it.

A paint is anything with at(x, y) -> (r, g, b, a) and an optional `solid` RGBA
(the fast path: a run of one colour is one slice assignment). Layers are painted
in order, so a later one covers an earlier one; a layer may carry a mask: an
alpha byte per pixel (0..255) that scales its alpha.

A paint may also have row(xs, y) -> an array of RGBA rows for an array of x: with NumPy long spans are filled at once. The
bytes are the same as without it (test_raster_numpy.py).
"""
import math

try:
    import numpy as np
except ImportError:  # slower, the same pictures
    np = None

ROW_MIN = 12  # samples: a shorter span is quicker one by one

MAX_SAMPLES = 16 * 1024 * 1024  # ss is lowered until w*h*ss*ss fits (a 4K picture at ss=1)


class Layer:
    def __init__(self, polygons, paint, nonzero=True, mask=None):
        self.polygons = polygons  # [[(x, y)]] device pixels, each closed
        self.paint = paint
        self.nonzero = nonzero
        self.mask = mask          # bytes, width*height, or None


class Solid:
    def __init__(self, rgba):
        self.solid = tuple(rgba)

    def at(self, x, y):
        return self.solid


def render(width, height, layers, ss=4):
    """-> RGBA bytes (width*height*4), transparent where no layer painted."""
    if width <= 0 or height <= 0:
        raise ValueError("a %dx%d picture" % (width, height))
    while ss > 1 and width * height * ss * ss > MAX_SAMPLES:
        ss //= 2
    W, H = width * ss, height * ss
    canvas = bytearray(W * H * 4)
    sweeps = []
    for layer in layers:
        edges = _edges(layer.polygons, ss)
        if edges:
            sweeps.append((_Sweep(edges), layer))
    for row in range(H):
        yc = row + 0.5
        for sweep, layer in sweeps:
            crossings = sweep.crossings(yc)
            if len(crossings) < 2:
                continue
            crossings.sort(key=lambda t: t[0])
            mask_row = None
            if layer.mask is not None:
                y = row // ss
                mask_row = layer.mask[y * width:(y + 1) * width]
            for xa, xb in _spans(crossings, layer.nonzero):
                _span(canvas, row, W, xa, xb, layer.paint, mask_row, ss)
    return _downsample(canvas, width, height, ss)


def _edges(polygons, ss):
    """(ymin, ymax, x at ymin, dx/dy, winding) of every non-horizontal edge, in samples"""
    edges = []
    for pts in polygons:
        n = len(pts)
        if n < 2:
            continue
        for k in range(n):
            x0, y0 = pts[k]
            x1, y1 = pts[(k + 1) % n]
            x0, y0, x1, y1 = x0 * ss, y0 * ss, x1 * ss, y1 * ss
            if y0 == y1:
                continue
            if y0 < y1:
                edges.append((y0, y1, x0, (x1 - x0) / (y1 - y0), 1))
            else:
                edges.append((y1, y0, x1, (x0 - x1) / (y0 - y1), -1))
    return edges


class _Sweep:
    """one layer's active edges over the sample rows, added once, advanced a row"""

    def __init__(self, edges):
        self.edges = sorted(edges)
        self.next = 0
        self.active = []

    def crossings(self, yc):
        while self.next < len(self.edges) and self.edges[self.next][0] <= yc:
            ymin, ymax, x, dxdy, wind = self.edges[self.next]
            if ymax > yc:
                self.active.append((ymax, ymin, x, dxdy, wind))
            self.next += 1
        out = []
        keep = []
        for ymax, ymin, x, dxdy, wind in self.active:
            if ymax > yc:
                keep.append((ymax, ymin, x, dxdy, wind))
                out.append((x + (yc - ymin) * dxdy, wind))
        self.active = keep
        return out


def _spans(crossings, nonzero):
    spans = []
    if nonzero:
        wind = 0
        start = 0.0
        for x, w in crossings:
            before = wind
            wind += w
            if before == 0 and wind != 0:
                start = x
            elif before != 0 and wind == 0:
                spans.append((start, x))
    else:
        inside = False
        start = 0.0
        for x, _w in crossings:
            if inside:
                spans.append((start, x))
            else:
                start = x
            inside = not inside
    return spans


def _span(canvas, row, W, xa, xb, paint, mask_row, ss):
    """fill the samples of [xa, xb) on one sample row (sample i is at i + 0.5)"""
    i0 = max(0, int(math.ceil(xa - 0.5)))
    i1 = min(W - 1, int(math.ceil(xb - 0.5)) - 1)
    if i1 < i0:
        return
    base = row * W * 4
    solid = getattr(paint, "solid", None)
    if solid is not None and (mask_row is None or solid[3] == 0):
        n, first, end = i1 - i0 + 1, base + i0 * 4, base + (i1 + 1) * 4
        if solid[3] <= 0:
            return
        # (nothing under it: the colour itself, as _over writes it. Burrito Bison's pictures: 448 million samples one by one, 170 s of 230)
        if solid[3] >= 255 or canvas.count(0, first, end) == end - first:
            canvas[first:end] = bytes((solid[0], solid[1], solid[2], min(solid[3], 255))) * n
        elif np is not None and n > ROW_MIN:
            _over_row(np.frombuffer(canvas, np.uint8, n * 4, first).reshape(-1, 4), np.broadcast_to(np.array(solid, np.int64), (n, 4)))
        else:
            for i in range(i0, i1 + 1):
                _over(canvas, base + i * 4, solid)
        return
    py = (row + 0.5) / ss
    if np is not None and i1 - i0 >= ROW_MIN and hasattr(paint, "row"):
        at = np.arange(i0, i1 + 1)
        c = paint.row((at + 0.5) / ss, py)
        if mask_row is not None:
            c = c.copy()
            c[:, 3] = c[:, 3] * np.frombuffer(mask_row, np.uint8)[at // ss].astype(np.int64) // 255
        _over_row(np.frombuffer(canvas, np.uint8, len(at) * 4, base + i0 * 4).reshape(-1, 4), c)
        return
    for i in range(i0, i1 + 1):
        c = paint.at((i + 0.5) / ss, py)
        if mask_row is not None:
            m = mask_row[i // ss]
            if m == 0:
                continue
            c = (c[0], c[1], c[2], c[3] * m // 255)
        _over(canvas, base + i * 4, c)


def _over(canvas, o, c):
    """canvas sample o = c over it (8-bit source-over, rounded)"""
    a = c[3]
    if a <= 0:
        return
    if a >= 255:
        canvas[o], canvas[o + 1], canvas[o + 2], canvas[o + 3] = c[0], c[1], c[2], 255
        return
    da = canvas[o + 3]
    if da == 0:
        canvas[o], canvas[o + 1], canvas[o + 2], canvas[o + 3] = c[0], c[1], c[2], a
        return
    sa = a / 255.0
    daf = da / 255.0
    oa = sa + daf * (1.0 - sa)
    for k in range(3):
        canvas[o + k] = int((c[k] * sa + canvas[o + k] * daf * (1.0 - sa)) / oa + 0.5)
    canvas[o + 3] = int(oa * 255.0 + 0.5)


def _over_row(under, c):
    """_over for many samples: `under` (bytes) = c (integers) over it"""
    a = c[:, 3]
    da = under[:, 3].astype(np.int64)
    whole = a >= 255
    mixed = (a > 0) & ~whole & (da != 0)
    plain = (a > 0) & ~mixed
    if mixed.any():
        sa = a[mixed] / 255.0
        daf = da[mixed] / 255.0
        oa = sa + daf * (1.0 - sa)
        for k in range(3):
            under[mixed, k] = ((c[mixed, k] * sa + under[mixed, k] * daf * (1.0 - sa)) / oa + 0.5).astype(np.int64)
        under[mixed, 3] = (oa * 255.0 + 0.5).astype(np.int64)
    if plain.all():
        under[:] = c
    else:
        under[plain] = c[plain]
    under[whole, 3] = 255


def _downsample(canvas, w, h, ss):
    """sample buffer -> pixels: alpha averaged, colour weighted by alpha (no dark fringe)"""
    if ss == 1:
        return bytes(canvas)
    if np is not None:
        rows = []
        for y in range(h):
            part = np.frombuffer(canvas, np.uint8, ss * w * ss * 4, y * ss * w * ss * 4).reshape(ss, w, ss, 4).astype(np.int64)
            alpha = part[..., 3]
            a = alpha.sum(axis=(0, 2))
            out = np.zeros((w, 4), np.uint8)
            some = np.maximum(a, 1)
            for k in range(3):
                out[:, k] = np.where(a > 0, ((part[..., k] * alpha).sum(axis=(0, 2)) + a // 2) // some, 0)
            out[:, 3] = (a + ss * ss // 2) // (ss * ss)
            rows.append(out.tobytes())
        return b"".join(rows)
    out = bytearray(w * h * 4)
    n = ss * ss
    W = w * ss
    for y in range(h):
        for x in range(w):
            r = g = b = a = 0
            for j in range(ss):
                o = ((y * ss + j) * W + x * ss) * 4
                for _ in range(ss):
                    ca = canvas[o + 3]
                    a += ca
                    r += canvas[o] * ca
                    g += canvas[o + 1] * ca
                    b += canvas[o + 2] * ca
                    o += 4
            d = (y * w + x) * 4
            if a:
                out[d] = (r + a // 2) // a
                out[d + 1] = (g + a // 2) // a
                out[d + 2] = (b + a // 2) // a
                out[d + 3] = (a + n // 2) // n
    return bytes(out)
