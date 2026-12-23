"""PNG and the runtime's .argb pictures, without pip packages.

    png = png_bytes(w, h, rgba)
    argb = argb_bytes(w, h, rgba)     # what tools/port.py convert_png writes

The .argb header (flash/flash.c embed_read): u32 width with flags, u32 height.

  bit 31   run-length coded: 0x80000000|n then a pixel = n copies, n then n
           pixels = literals (tools/port.py rle_pixels)
  bit 30   a palette: u32 colours, the colours (ARGB), then an index byte a pixel
  bits 31 and 30   a palette for each square of 32x32 pixels: u32 colours, then the block of tools/argb_squares.py
  bit 29   ARGB_CHECKED: "a converter that tries the palette made this"
  bit 28   deflated: [u32 deflated bytes][u32 bytes][raw deflate] of what follows
           the header (and the palette)
  bits 0-27 the width

A pixel is ARGB in a little-endian u32: (a << 24) | (r << 16) | (g << 8) | b.
"""
import struct
import sys
import zlib
from pathlib import Path

sys.path.append(str(Path(__file__).resolve().parents[1]))
import argb_squares  # noqa: E402

try:
    import numpy as np
except ImportError:  # slower, the same files
    np = None

ARGB_RLE = 0x80000000
ARGB_PALETTE = 0x40000000
ARGB_CHECKED = 0x20000000
ARGB_DEFLATE = 0x10000000
ARGB_WIDTH = 0x0FFFFFFF
ARGB_DIRECT = 16384  # pixels, as tools/port.py: deflated without run-length codes from here on (they need a second block
# while the picture is read: Lume at 64 MB had no room for it, 2026-12-22)


# --- PNG -----------------------------------------------------------------------

PNG_MAX_SIDE = 0x7FFFFFFF

def png_bytes(w, h, rgba):
    """An 8-bit RGBA PNG, no filter on the rows (a reader has nothing to undo)."""
    if not (isinstance(w, int) and isinstance(h, int) and 0 < w <= PNG_MAX_SIDE and 0 < h <= PNG_MAX_SIDE):
        # the PNG standard: width and height are 1 to 2^31 - 1; decode_png refuses a picture with no pixels
        raise ValueError("a PNG of %r x %r: each side must be 1 to %d pixels" % (w, h, PNG_MAX_SIDE))
    stride = w * 4
    if len(rgba) != stride * h:
        raise ValueError("a %dx%d picture needs %d RGBA bytes, not %d" % (w, h, w * h * 4, len(rgba)))
    rows = b"".join(b"\0" + rgba[y * stride:(y + 1) * stride] for y in range(h))

    def chunk(kind, data):
        return (struct.pack(">I", len(data)) + kind + data
                + struct.pack(">I", zlib.crc32(kind + data) & 0xFFFFFFFF))

    return (b"\x89PNG\r\n\x1a\n"
            + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(rows, 9))
            + chunk(b"IEND", b""))


def decode_png(data):
    """-> (w, h, RGBA bytes) of an 8-bit, not interlaced PNG (color types 0, 2, 4, 6)."""
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError("not a PNG")
    p = 8
    idat = b""
    w = h = ctype = 0
    while p + 8 <= len(data):
        n = struct.unpack_from(">I", data, p)[0]
        kind, chunk = data[p + 4:p + 8], data[p + 8:p + 8 + n]
        if len(chunk) != n and kind in (b"IHDR", b"IDAT"):
            raise ValueError("the PNG %s chunk is cut: %d of %d bytes" % (kind.decode("latin-1"), len(chunk), n))
        if p + 12 + n > len(data):
            raise ValueError("truncated PNG chunk")
        if kind == b"IHDR":
            if n != 13:
                raise ValueError("a PNG IHDR of %d bytes" % n)
            w, h, depth, ctype, comp, filt, interlace = struct.unpack(">IIBBBBB", chunk)
            if depth != 8 or interlace:
                raise ValueError("a PNG of depth %d, interlace %d is not read" % (depth, interlace))
            if comp or filt:  # 0 is the only method the PNG standard has for either
                raise ValueError("a PNG of compression method %d, filter method %d" % (comp, filt))
        elif kind == b"IDAT":
            idat += chunk
        elif kind == b"IEND":
            break
        p += 12 + n
    channels = {0: 1, 2: 3, 4: 2, 6: 4}.get(ctype)
    if not channels:
        raise ValueError("PNG color type %d is not read" % ctype)
    if not (w and h):  # the PNG standard has no empty picture
        raise ValueError("a %dx%d PNG has no pixels" % (w, h))
    raw = zlib.decompress(idat)
    stride = w * channels
    out = bytearray()
    prev = bytearray(stride)
    q = 0
    for _ in range(h):
        if q >= len(raw):
            raise ValueError("the PNG data is short: %d bytes for %dx%d" % (len(raw), w, h))
        f = raw[q]
        q += 1
        if q + stride > len(raw):
            raise ValueError("the PNG data is short: %d bytes for %dx%d" % (len(raw), w, h))
        row = bytearray(raw[q:q + stride])
        q += stride
        _unfilter(f, row, prev, channels)
        if ctype == 6:
            out += row
        elif ctype == 2:
            for x in range(w):
                out += row[x * 3:x * 3 + 3] + b"\xff"
        elif ctype == 0:
            for x in range(w):
                out += bytes((row[x],) * 3 + (255,))
        else:  # gray + alpha
            for x in range(w):
                out += bytes((row[x * 2],) * 3 + (row[x * 2 + 1],))
        prev = row
    return w, h, bytes(out)


def _unfilter(f, row, prev, bpp):
    if f == 0:
        return
    for i in range(len(row)):
        a = row[i - bpp] if i >= bpp else 0
        b = prev[i]
        c = prev[i - bpp] if i >= bpp else 0
        if f == 1:
            row[i] = (row[i] + a) & 255
        elif f == 2:
            row[i] = (row[i] + b) & 255
        elif f == 3:
            row[i] = (row[i] + (a + b) // 2) & 255
        elif f == 4:
            p = a + b - c
            pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
            row[i] = (row[i] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
        else:
            raise ValueError("PNG filter %d is not known" % f)


# --- .argb ---------------------------------------------------------------------

def argb_pixels(rgba):
    """RGBA bytes -> ARGB u32 values (the runtime's pixel)"""
    if np is not None:
        c = np.frombuffer(rgba, ">u4").astype(np.uint32)
        return (c >> 8 | c << 24).tolist()
    return [(rgba[i + 3] << 24) | (rgba[i] << 16) | (rgba[i + 1] << 8) | rgba[i + 2]
            for i in range(0, len(rgba), 4)]


def rle_pixels(px):
    """The run-length tokens tools/port.py rle_pixels makes: a run of 3 or more
    is 0x80000000|n then the pixel, the rest are literals (n then n pixels)."""
    out = []
    lit = []
    i, n = 0, len(px)
    while i < n:
        j = i + 1
        p = px[i]
        while j < n and px[j] == p:
            j += 1
        if j - i >= 3:
            if lit:
                out.append(len(lit))
                out.extend(lit)
                lit = []
            out.append(ARGB_RLE | (j - i))
            out.append(p)
        else:
            lit.extend(px[i:j])
        i = j
    if lit:
        out.append(len(lit))
        out.extend(lit)
    return out


def _deflated(data):
    c = zlib.compressobj(9, zlib.DEFLATED, -15, 9)
    z = c.compress(data) + c.flush()
    return struct.pack("<II", len(z), len(data)) + z


def argb_bytes(w, h, rgba, rle=True, palette=True, deflate=True):
    """The runtime's picture: the palette when it fits in 256 colours, else a palette a square
    (tools/argb_squares.py), else run-length codes (a small one, or one not deflated), else the plain pixels;
    deflated when asked."""
    if not (1 <= w <= ARGB_WIDTH and 1 <= h <= 0xFFFFFFFF):
        raise ValueError("a %dx%d .argb picture does not fit its header" % (w, h))
    if len(rgba) != w * h * 4:
        raise ValueError("a %dx%d picture needs %d RGBA bytes, not %d" % (w, h, w * h * 4, len(rgba)))
    px = argb_pixels(rgba)
    colours = {}
    if palette:
        for k in range(0, len(px), 4096):  # (dict.fromkeys: the colours in the order they come)
            colours.update(dict.fromkeys(px[k:k + 4096]))
            if len(colours) > 256:
                colours = None
                break
        else:
            colours = {p: k for k, p in enumerate(colours)}
    checked = ARGB_CHECKED if palette else 0
    pack = _deflated if deflate else (lambda b: b)
    flag = ARGB_DEFLATE if deflate else 0
    if palette and colours is not None:
        pal = list(colours)
        return (struct.pack("<III", w | ARGB_PALETTE | ARGB_CHECKED | flag, h, len(pal))
                + struct.pack("<%dI" % len(pal), *pal)
                + pack(bytes(map(colours.__getitem__, px))))
    block = argb_squares.squares_block(px, w, h) if palette else None
    if block is not None:
        count = struct.unpack_from("<I", block)[0] & 0x7FFFFFFF
        return struct.pack("<III", w | ARGB_RLE | ARGB_PALETTE | checked | flag, h, count) + pack(block)
    if rle and not (deflate and w * h >= ARGB_DIRECT):
        tokens = rle_pixels(px)
        return struct.pack("<II", w | ARGB_RLE | checked | flag, h) + pack(struct.pack("<%dI" % len(tokens), *tokens))
    return struct.pack("<II", w | checked | flag, h) + pack(struct.pack("<%dI" % len(px), *px))
