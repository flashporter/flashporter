#!/usr/bin/env python3
"""The assets of a SWF, exported without the Free Flash Decompiler (FFDec):

    python tools/swfexport/export_assets.py INPUT.swf OUTDIR [--types image,sound,binary,text,symbolclass,video] [--manifest]

tools/avm1/swf.py reads the movie (the same tag reader the AS2 line uses) and
every asset tag is decoded here: images (DefineBitsJPEG2/3, DefineBitsLossless/2)
to PNG (a small writer over zlib and struct), sounds (DefineSound) to MP3 / WAV,
binary data (DefineBinaryData), text (DefineText/2, DefineEditText) and the
symbol table (ExportAssets, SymbolClass) as symbols.csv, embedded video
(DefineVideoStream, VideoFrame) as FLV (swfvideo.py). --manifest writes
manifest.json with every asset and every error.

A malformed tag is recorded in the manifest and the export goes on. FWS, CWS
and ZWS (LZMA) come from swf.py. Shapes, fonts, buttons and
scripts are not exported (scripts are as2c's part).
"""
import argparse
import json
import struct
import sys
import zlib
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "avm1"))
sys.path.insert(0, str(Path(__file__).resolve().parent))

import swf  # noqa: E402
import swfvideo  # noqa: E402  (tools/swfexport/swfvideo.py)
from bytecode import Reader  # noqa: E402
from swf import Bits, decompress, read_matrix, read_rect, tag_stream  # noqa: E402

ALL_TYPES = ("image", "sound", "binary", "text", "symbolclass", "video")

# The tags this tool exports, with the name the manifest shows.
ASSET_TAGS = {
    6: "DefineBits", 11: "DefineText", 13: "DefineFontInfo", 14: "DefineSound", 20: "DefineBitsLossless",
    21: "DefineBitsJPEG2", 33: "DefineText2", 35: "DefineBitsJPEG3", 36: "DefineBitsLossless2",
    37: "DefineEditText", 48: "DefineFont2", 62: "DefineFontInfo2", 75: "DefineFont3",
    87: "DefineBinaryData", 60: "DefineVideoStream", 61: "VideoFrame",
}


def tag_name(code):
    return ASSET_TAGS.get(code) or swf.TAG_NAMES.get(code) or "Tag%d" % code


# --- the SWF ------------------------------------------------------------------


def read_movie(path):
    """swf.py's Movie (FWS, CWS or ZWS)."""
    return swf.read(path)


def sprite_tags(body, place, depth=0):
    """Every tag of a tag stream, and of the sprites in it, as (Tag, place)."""
    for t in tag_stream(body):
        yield t, place
        if t.code == 39 and len(t.body) >= 4 and depth < 8:  # DefineSprite: id, frames, tags
            sid = struct.unpack_from("<H", t.body, 0)[0]
            yield from sprite_tags(t.body[4:], "sprite %d" % sid, depth + 1)


def raw_tags(path):
    """The tags of the raw tag stream, for a movie the avm1 reader stopped on."""
    body = decompress(Path(path).read_bytes())
    _w, _h, at = read_rect(body, 0)
    yield from sprite_tags(body[at + 4:], "root")


def movie_tags(movie):
    """Every tag of the movie and of its sprites, as (Tag, place)."""
    for n, frame in enumerate(movie.root.frames, 1):
        for t in frame:
            yield t, "root frame %d" % n
    for sid, timeline in movie.sprites.items():
        for n, frame in enumerate(timeline.frames, 1):
            for t in frame:
                yield t, "sprite %d frame %d" % (sid, n)


def raw_frame_rate(path):
    """The frame rate in the header of a movie the avm1 reader stopped on (None when unreadable)."""
    try:
        body = decompress(Path(path).read_bytes())
        _w, _h, at = read_rect(body, 0)
        return struct.unpack_from("<H", body, at)[0] / 256.0
    except Exception:
        return None


def load(path):
    """-> (movie or None, [(Tag, place)], errors). A malformed tag never stops the
    reading: when the avm1 reader raises, the raw tag stream is walked instead."""
    errors = []
    try:
        movie = read_movie(path)
    except Exception as e:
        movie = None
        errors.append((str(path), "the avm1 reader stopped: %s: %s" % (type(e).__name__, e)))
    if movie is not None:
        errors.extend(movie.errors)
        return movie, list(movie_tags(movie)), errors
    try:
        tags = list(raw_tags(path))
    except Exception as e:
        errors.append((str(path), "not read as a SWF: %s" % e))
        tags = []
    return None, tags, errors


# --- PNG ----------------------------------------------------------------------

def png_bytes(w, h, pixels, color_type=6):
    """A PNG of 8-bit pixels: color_type 6 (RGBA, 4 bytes a pixel), 2 (RGB) or 0 (gray).
    No filter is used on the rows (filter 0), so a reader has nothing to undo."""
    channels = {0: 1, 2: 3, 6: 4}[color_type]
    if not (isinstance(w, int) and isinstance(h, int) and 0 < w <= 0x7FFFFFFF and 0 < h <= 0x7FFFFFFF):
        # the PNG standard: width and height are 1 to 2^31 - 1; decode_png refuses a picture with no pixels
        raise ValueError("a PNG of %r x %r: each side must be 1 to %d pixels" % (w, h, 0x7FFFFFFF))
    stride = w * channels
    if len(pixels) != stride * h:
        raise ValueError("%d bytes is not a %dx%d image of %d channels" % (len(pixels), w, h, channels))
    rows = b"".join(b"\0" + pixels[y * stride:(y + 1) * stride] for y in range(h))

    def chunk(kind, data):
        return (struct.pack(">I", len(data)) + kind + data
                + struct.pack(">I", zlib.crc32(kind + data) & 0xFFFFFFFF))

    return (b"\x89PNG\r\n\x1a\n"
            + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, color_type, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(rows, 9))
            + chunk(b"IEND", b""))


def unfilter(f, row, prev, bpp):
    """Undo one PNG filter on row (in place); prev is the row above."""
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


def decode_png(data):
    """-> (width, height, RGBA bytes) of an 8-bit, not interlaced PNG (color types
    0, 2, 4 and 6)."""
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
    raw = zlib.decompress(idat)
    stride = w * channels
    out = bytearray()
    prev = bytearray(stride)
    q = 0
    for _ in range(h):
        if q + 1 + stride > len(raw):  # the filter byte and the row
            raise ValueError("the PNG data is short: %d bytes for %dx%d" % (len(raw), w, h))
        f = raw[q]
        q += 1
        row = bytearray(raw[q:q + stride])
        q += stride
        unfilter(f, row, prev, channels)
        for x in range(w):
            px = row[x * channels:(x + 1) * channels]
            if ctype == 6:
                out += px
            elif ctype == 2:
                out += px + b"\xff"
            elif ctype == 0:
                out += bytes([px[0]] * 3 + [255])
            else:  # gray + alpha
                out += bytes([px[0]] * 3 + [px[1]])
        prev = row
    return w, h, bytes(out)


# --- lossless bitmaps ---------------------------------------------------------

def _f32(v):
    return struct.unpack("<f", struct.pack("<f", v))[0]


unpremultiply = swf.unpremultiply


def lossless_rgba(fmt, w, h, raw, alpha):
    """The RGBA pixels (4 bytes a pixel) of a DefineBitsLossless(2) zlib payload.
    The byte orders are FFDec's reading of the format: a palette entry is RGB
    (RGBA with alpha), a 32-bit pixel is A, R, G, B (X instead of A without
    alpha), a 15-bit pixel 1 reserved bit then 5 bits each of R, G, B. Rows are
    padded to a 4-byte boundary."""
    out = bytearray()
    if fmt == 3:  # a palette, then one index a pixel
        bpp = 4 if alpha else 3
        stride = (w + 3) & ~3
        table = len(raw) - h * stride
        if table <= 0 or table % bpp:
            raise ValueError("%d bytes cannot hold a %dx%d palette image" % (len(raw), w, h))
        colors = [raw[i:i + bpp] for i in range(0, table, bpp)]
        for y in range(h):
            row = raw[table + y * stride:table + (y + 1) * stride]
            for x in range(w):
                idx = row[x]
                if idx >= len(colors):
                    raise ValueError("pixel %d of row %d uses color %d of %d" % (x, y, idx, len(colors)))
                c = colors[idx]
                out += c if bpp == 4 else c + b"\xff"
    elif fmt == 4:  # 15-bit RGB, 2 bytes a pixel
        stride = (w * 2 + 3) & ~3
        if len(raw) < h * stride:
            raise ValueError("%d bytes cannot hold a %dx%d 15-bit image" % (len(raw), w, h))
        for y in range(h):
            for x in range(w):
                v = struct.unpack_from("<H", raw, y * stride + 2 * x)[0]
                r, g, b = (v >> 10) & 31, (v >> 5) & 31, v & 31
                out += bytes((r << 3 | r >> 2, g << 3 | g >> 2, b << 3 | b >> 2, 255))
    elif fmt == 5:  # 32-bit, 4 bytes a pixel
        if len(raw) < w * h * 4:
            raise ValueError("%d bytes cannot hold a %dx%d 32-bit image" % (len(raw), w, h))
        for i in range(0, w * h * 4, 4):
            a, r, g, b = raw[i:i + 4]
            out += bytes((r, g, b, a if alpha else 255))
    else:
        raise ValueError("bitmap format %d is not read" % fmt)
    return bytes(out)


def image_ext(data):
    """The extension of an embedded image by its first bytes."""
    if data[:2] == b"\xff\xd8":
        return ".jpg"
    if data[:8] == b"\x89PNG\r\n\x1a\n":
        return ".png"
    if data[:3] == b"GIF":
        return ".gif"
    return ".bin"


SOI, EOI = b"\xff\xd8", b"\xff\xd9"


def fix_jpeg(data):
    """The JPEG of a DefineBits / JPEG2 / JPEG3 tag with its known damage put right; -> (data, notes).

    Before SWF 8 a JPEG could start with an erroneous EOI + SOI (FF D9 FF D8) before its real
    SOI (SWF spec, DefineBits); some movies have SOI and EOI swapped. A PNG or GIF is untouched."""
    notes = []
    if data[:4] == EOI + SOI and data[4:6] == SOI:
        data = data[4:]
        notes.append("the erroneous FF D9 FF D8 header before the SOI was removed")
    if data[:2] == EOI and data[-2:] == SOI:  # the known SOI/EOI swap
        data = SOI + data[2:-2] + EOI
        notes.append("SOI and EOI were swapped: put back")
    return data, notes


def join_jpeg_tables(tables, image):
    """DefineBits' image after JPEGTables' shared tables, as one JPEG stream: one SOI at the
    start, one EOI at the end (tools/swfdraw/movie.py joins them the same way)."""
    if not tables:
        return image
    tables = tables.removesuffix(EOI)
    if tables.startswith(SOI):
        image = image.removeprefix(SOI)
    return tables + image


def jpeg_size(data):
    """(width, height) from a JPEG's SOF marker, or None (for the alpha part)."""
    if data[:2] != b"\xff\xd8":
        return None
    p = 2
    while p + 4 <= len(data):
        if data[p] != 0xFF:
            p += 1
            continue
        marker = data[p + 1]
        p += 2
        if marker in (0xD8, 0xD9) or 0xD0 <= marker <= 0xD7:
            continue
        length = struct.unpack_from(">H", data, p)[0]
        if 0xC0 <= marker <= 0xCF and marker not in (0xC4, 0xC8, 0xCC):
            if p + 7 > len(data):
                return None
            h, w = struct.unpack_from(">HH", data, p + 3)
            return w, h
        p += length
    return None


def merge_alpha(png, alpha):
    """A PNG's pixels with alpha (one byte a pixel) as (w, h, RGBA), or None."""
    w, h, rgba = decode_png(png)
    if len(alpha) != w * h:
        return None
    out = bytearray(rgba)
    out[3::4] = alpha
    return w, h, bytes(out)


def _pillow():
    """Pillow's Image module, or None: it is optional (only a JPEG with alpha needs it)."""
    try:
        from PIL import Image
    except ImportError:
        return None
    return Image


def jpeg3_straight(rgba):
    """DefineBitsJPEG3's colours are premultiplied by its alpha; a PNG keeps them straight.

    Each colour is first clamped to its alpha, as Flash Player does for JPEG3 files whose colours
    are not premultiplied (Ruffle, render/src/utils.rs decode_jpeg), then divided by the alpha with
    FFDec's arithmetic for JPEG3, floor(c * 255.0 / a) (DefineBitsJPEG3Tag.getImage): c * 255 // a
    is the same number. An alpha of 0 gives colour 0, as the clamp does in Flash (FFDec writes 255
    there for a colour above 0; the pixel is invisible either way)."""
    out = bytearray(rgba)
    for i in range(0, len(out), 4):
        a = out[i + 3]
        if a < 255:
            for k in range(3):
                out[i + k] = min(out[i + k], a) * 255 // a if a else 0
    return bytes(out)


def merge_jpeg_alpha(jpeg, alpha):
    """A JPEG's pixels with alpha (one byte a pixel) as straight (w, h, RGBA), or None.

    None when Pillow is not installed, when Pillow cannot read the JPEG or when the
    alpha is not one byte a pixel: the caller then keeps the two parts apart."""
    image = _pillow()
    if image is None:
        return None
    if jpeg[:2] == b"\xff\xd9" and jpeg[-2:] == b"\xff\xd8":  # the known SOI/EOI swap
        jpeg = b"\xff\xd8" + jpeg[2:-2] + b"\xff\xd9"
    import io
    try:
        with image.open(io.BytesIO(jpeg)) as img:
            w, h = img.size
            rgba = img.convert("RGBA").tobytes()
    except Exception:  # noqa: BLE001 - a JPEG Pillow cannot read: keep the parts
        return None
    if len(alpha) != w * h:
        return None
    out = bytearray(rgba)
    out[3::4] = alpha
    return w, h, jpeg3_straight(out)


# --- fonts (glyph index -> character) ------------------------------------------

def _codes(r, wide):
    n = 2 if wide else 1
    return [r.u16() if wide else r.u8() for _ in range(r.left() // n)]


def font2_codes(body, tag=48):
    """(font id, code by glyph index) of a DefineFont2/3: skip the glyph offset
    table to CodeTableOffset, then read one code per glyph."""
    r = Reader(body)
    fid = r.u16()
    flags = r.u8()
    r.u8()  # language
    r.take(r.u8())  # name
    count = r.u16()
    table = r.at
    wide_offsets = bool(flags & 0x08)
    r.take(count * (4 if wide_offsets else 2))  # OffsetTable
    code_offset = r.u32() if wide_offsets else r.u16()
    at = table + code_offset
    if at > len(body):
        raise ValueError("CodeTableOffset %d past the %d bytes" % (at, len(body)))
    cr = Reader(body, at)
    wide_codes = bool(flags & 0x04) or tag == 75
    return fid, [cr.u16() if wide_codes else cr.u8() for _ in range(count)]


def collect_fonts(tags, errors):
    """font id -> the character codes by glyph index (DefineFontInfo/2, DefineFont2/3)."""
    fonts = {}
    for t, place in tags:
        try:
            if t.code == 13:  # DefineFontInfo: name, flags, then the codes
                r = Reader(t.body)
                fid = r.u16()
                r.take(r.u8())
                fonts[fid] = _codes(r, r.u8() & 1)  # FontFlags bit 0: wide codes
            elif t.code == 62:  # DefineFontInfo2: name, flags, language, then u16 codes
                r = Reader(t.body)
                fid = r.u16()
                r.take(r.u8())
                r.u8()  # flags (wide codes is always set here)
                r.u8()  # language
                fonts[fid] = _codes(r, True)
            elif t.code in (48, 75):  # DefineFont2 / DefineFont3
                fid, codes = font2_codes(t.body, t.code)
                fonts[fid] = codes
        except Exception as e:
            errors.append(("%s %s" % (place, tag_name(t.code)), str(e)))
    return fonts


# --- symbols -------------------------------------------------------------------

def collect_symbols(tags, movie, errors):
    """id -> [name, kinds] from ExportAssets (56) and SymbolClass (76); SymbolClass
    also names the main class, id 0. The reader's own exports are merged in."""
    symbols = {}

    def add(cid, name, kind):
        if cid in symbols:
            symbols[cid][1].add(kind)
            if name:
                symbols[cid][0] = name
        else:
            symbols[cid] = [name, {kind}]

    if movie is not None:
        for cid, name in movie.exports.items():
            add(cid, name, "export")
    for t, place in tags:
        try:
            if t.code == 56:  # ExportAssets
                r = Reader(t.body)
                for _ in range(r.u16()):
                    cid = r.u16()
                    add(cid, r.cstr(), "export")
            elif t.code == 76:  # SymbolClass
                r = Reader(t.body)
                for _ in range(r.u16()):
                    cid = r.u16()
                    add(cid, r.cstr(), "main" if cid == 0 else "symbolclass")
        except Exception as e:
            errors.append(("%s %s" % (place, tag_name(t.code)), str(e)))
    return symbols


# --- the exporter ---------------------------------------------------------------

def safe_name(name):
    """A file name from a symbol name: no path separators, no Windows-invalid
    characters, no leading/trailing dots or spaces."""
    keep = "".join("_" if ch in '<>:"/\\|?*' or ord(ch) < 32 else ch for ch in name)
    return keep.strip(" .")[:80]


def csv_field(s):
    if any(ch in s for ch in ',"\r\n'):
        return '"' + s.replace('"', '""') + '"'
    return s


class Exporter:
    def __init__(self, source, outdir, types, symbols, fonts):
        self.source = str(source)
        self.outdir = Path(outdir)
        self.types = types
        self.symbols = symbols
        self.fonts = fonts
        self.jpeg_tables = b""  # the movie's JPEGTables (tag 8), which DefineBits images share
        self.assets = []
        self.errors = []
        self.written = set()
        self.videos = {}  # stream id -> swfvideo.Stream

    def name(self, cid):
        entry = self.symbols.get(cid)
        return safe_name(entry[0]) if entry and entry[0] else ""

    def write(self, kind, cid, ext, data, code, notes=(), part="", folder=None):
        stem = ("%d_%s" % (cid, self.name(cid)) if self.name(cid) else str(cid)) + part
        folder = self.outdir / (kind if folder is None else folder)
        path = folder / (stem + ext)
        n = 1
        while path in self.written:  # the same id twice (a broken movie): keep both
            path = folder / ("%s_%d%s" % (stem, n, ext))
            n += 1
        self.written.add(path)
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)
        self.assets.append({
            "type": kind, "id": cid, "name": self.name(cid), "tag": tag_name(code),
            "source": self.source, "output": path.relative_to(self.outdir).as_posix(),
            "bytes": len(data), "notes": list(notes),
        })
        return path

    def error(self, place, t, e):
        cid = ""
        try:
            cid = " id %d" % struct.unpack_from("<H", t.body, 0)[0]
        except struct.error:
            pass
        self.errors.append(("%s %s%s" % (place, tag_name(t.code), cid), str(e)))

    HANDLERS = ((14, "sound"), (6, "image"), (20, "image"), (21, "image"), (35, "image"), (36, "image"),
                (87, "binary"), (11, "text"), (33, "text"), (37, "text"))
    HANDLERS += ((60, "video"), (61, "video"))

    def handle(self, t, place):
        for code, kind in self.HANDLERS:
            if t.code == code and kind in self.types:
                try:
                    getattr(self, kind)(t)
                except Exception as e:  # a malformed tag: recorded, the export goes on
                    self.error(place, t, e)
                return

    # image: DefineBitsJPEG2/3, DefineBitsLossless/2
    def image(self, t):
        r = Reader(t.body)
        cid = r.u16()
        if t.code == 21:  # DefineBitsJPEG2: the image as it is (JPEG, PNG or GIF)
            data, fixes = fix_jpeg(r.take(r.left()))
            self.write("image", cid, image_ext(data), data, t.code, ["the image as it is"] + fixes)
        elif t.code == 6:  # DefineBits: a JPEG whose tables are in the movie's one JPEGTables tag
            data, fixes = fix_jpeg(r.take(r.left()))
            if self.jpeg_tables:
                tables, table_fixes = fix_jpeg(self.jpeg_tables)
                data = join_jpeg_tables(tables, data)
                notes = ["DefineBits: the JPEGTables put in front"] + fixes + ["JPEGTables: " + n for n in table_fixes]
            else:
                notes = ["DefineBits: no JPEGTables in the movie, the image as it is"] + fixes
            self.write("image", cid, image_ext(data), data, t.code, notes)
        elif t.code == 35:  # DefineBitsJPEG3: the image, then zlib alpha
            size = r.u32()
            image, fixes = fix_jpeg(r.take(size))
            alpha = zlib.decompress(r.take(r.left()))
            ext = image_ext(image)
            if ext == ".png":
                try:
                    merged = merge_alpha(image, alpha)
                except ValueError:  # a PNG this tool cannot read: keep the parts
                    merged = None
                if merged:
                    w, h, rgba = merged
                    self.write("image", cid, ".png", png_bytes(w, h, rgba), t.code,
                               ["DefineBitsJPEG3: the alpha merged into the PNG"])
                    return
            if ext == ".jpg":
                merged = merge_jpeg_alpha(image, alpha)
                if merged:
                    w, h, rgba = merged
                    self.write("image", cid, ".png", png_bytes(w, h, rgba), t.code,
                               ["DefineBitsJPEG3: the alpha merged into the JPEG's pixels (Pillow)"])
                    return
            self.write("image", cid, ext, image, t.code, ["the image part of DefineBitsJPEG3"] + fixes)
            size = jpeg_size(image) if ext == ".jpg" else None
            if size and len(alpha) == size[0] * size[1]:
                self.write("image", cid, ".png", png_bytes(size[0], size[1], alpha, color_type=0), t.code,
                           ["the alpha of DefineBitsJPEG3 as a gray PNG: %s" % (
                               "no Pillow to combine them" if _pillow() is None
                               else "Pillow could not combine them")],
                           part="_alpha")
            else:
                self.write("image", cid, ".bin", alpha, t.code,
                           ["the alpha of DefineBitsJPEG3 as it is: its size is not known"], part="_alpha")
        else:  # DefineBitsLossless / DefineBitsLossless2
            fmt = r.u8()
            w, h = r.u16(), r.u16()
            if fmt == 3:
                r.u8()  # the color table size, one more than it is: the data length says it
            raw = zlib.decompress(r.take(r.left()))
            rgba = lossless_rgba(fmt, w, h, raw, t.code == 36)
            if t.code == 36:
                rgba = swf.unpremultiply(rgba)  # PNG colours are straight
            self.write("image", cid, ".png", png_bytes(w, h, rgba), t.code,
                       ["%dx%d, format %d%s" % (w, h, fmt, " with alpha" if t.code == 36 else "")])

    # sound: DefineSound
    def sound(self, t):
        r = Reader(t.body)
        cid = r.u16()
        flags = r.u8()
        fmt, rate, size, stereo = flags >> 4, (flags >> 2) & 3, (flags >> 1) & 1, flags & 1
        samples = r.u32()
        data = r.take(r.left())
        if fmt == 2:  # MP3: a signed 16-bit SeekSamples, then the MP3 frames
            # (tools/as3export/embeds.py and tools/swftimeline drop the same two bytes, as FFDec does)
            if len(data) >= 2:
                seek = struct.unpack_from("<h", data, 0)[0]
                self.write("sound", cid, ".mp3", data[2:], t.code,
                           ["MP3, %d samples, seek %d" % (samples, seek)])
            else:
                self.write("sound", cid, ".mp3", data, t.code,
                           ["MP3, %d samples, short data: no SeekSamples" % samples])
        elif fmt in (0, 3):  # uncompressed PCM
            hz = int(5512.5 * (1 << rate))
            bits = 16 if size else 8
            channels = 2 if stereo else 1
            notes = ["PCM %d Hz, %d bit, %s, %d samples" % (hz, bits, "stereo" if stereo else "mono", samples)]
            if fmt == 0:
                notes.append("format 0 is host endian: the bytes are kept as they are")
            self.write("sound", cid, ".wav", wav_bytes(channels, hz, bits, data), t.code, notes)
        else:
            self.write("sound", cid, ".adpcm" if fmt == 1 else ".bin", data, t.code,
                       ["sound format %d is not converted: the bytes as they are" % fmt])

    # video: DefineVideoStream and its VideoFrames, written as FLV by write_videos() once every tag is read
    def video(self, t):
        if t.code == 60:
            stream = swfvideo.read_stream(t.body)
            self.videos[stream.cid] = stream
            return
        sid, num, packet = swfvideo.read_frame(t.body)
        if sid not in self.videos:
            raise ValueError("a frame of video stream %d, which is not defined" % sid)
        swfvideo.add_frame(self.videos[sid], num, packet)

    def write_videos(self, frame_rate):
        for cid in sorted(self.videos):
            stream = self.videos[cid]
            data, notes = swfvideo.flv_bytes(stream, frame_rate)
            self.write("video", cid, ".flv", data, 60, notes)
            for num in stream.conflicts:
                self.errors.append(("video %d frame %d" % (cid, num),
                                    "two different packets for one frame: the first is kept"))

    # binary: DefineBinaryData
    def binary(self, t):
        r = Reader(t.body)
        cid = r.u16()
        r.u32()  # reserved
        self.write("binary", cid, ".bin", r.take(r.left()), t.code)

    # text: DefineText/2, DefineEditText
    def text(self, t):
        if t.code == 37:
            self.edit_text(t)
        else:
            self.text_records(t)

    def text_records(self, t):
        r = Reader(t.body)
        cid = r.u16()
        xmin, xmax, ymin, ymax, at = rect_values(r.data, r.at)
        r.at = at
        read_matrix(r)
        glyph_bits, advance_bits = r.u8(), r.u8()
        lines = ["%s id %d" % (tag_name(t.code), cid),
                 "bounds x %d..%d y %d..%d (twips)" % (xmin, xmax, ymin, ymax),
                 "glyph bits %d, advance bits %d" % (glyph_bits, advance_bits),
                 "a glyph index is shown as ? when no font maps it"]
        n = 0
        while True:
            flags = r.u8()
            if flags == 0:
                break
            n += 1
            font = r.u16() if flags & 0x08 else None
            color = r.take(3 if t.code == 11 else 4) if flags & 0x04 else None
            x = r.i16() if flags & 0x01 else None
            y = r.i16() if flags & 0x02 else None
            height = r.u16() if flags & 0x08 else None
            count = r.u8()
            bits = Bits(r.data, r.at)
            glyphs = [(bits.read(glyph_bits), bits.signed(advance_bits)) for _ in range(count)]
            bits.align()
            r.at = bits.byte()
            codes = self.fonts.get(font)
            shown = "".join(chr(codes[g]) if codes and g < len(codes) and codes[g] else "?" for g, _a in glyphs)
            lines.append("record %d: %s%s%s%s glyphs %s %r" % (
                n,
                "font %d" % font if font is not None else "no font",
                " color #%s" % color.hex().upper() if color else "",
                " at (%d, %d)" % (x or 0, y or 0) if x is not None or y is not None else "",
                " height %d" % height if height is not None else "",
                ["%d" % g for g, _a in glyphs], shown))
        self.write("text", cid, ".txt", ("\n".join(lines) + "\n").encode("utf-8"), t.code,
                   ["%d records" % n])

    def edit_text(self, t):
        r = Reader(t.body)
        cid = r.u16()
        xmin, xmax, ymin, ymax, at = rect_values(r.data, r.at)
        r.at = at
        flags = r.u8() | r.u8() << 8
        font = r.u16() if flags & 0x0001 else None
        font_class = r.cstr() if flags & 0x8000 else None
        height = r.u16() if flags & 0x8001 else None
        color = r.take(4) if flags & 0x0004 else None
        max_length = r.u16() if flags & 0x0002 else None
        layout = None
        if flags & 0x2000:
            layout = (r.u8(), r.u16(), r.u16(), r.i16(), r.i16())
        variable = r.cstr()
        initial = r.cstr() if flags & 0x0080 else None
        lines = ["DefineEditText id %d" % cid,
                 "bounds x %d..%d y %d..%d (twips)" % (xmin, xmax, ymin, ymax),
                 "variable %r" % variable,
                 "initial text %r" % initial,
                 "font %s%s%s%s%s" % (
                     font if font is not None else "",
                     " class %r" % font_class if font_class is not None else "",
                     " height %d" % height if height is not None else "",
                     " color #%s" % color.hex().upper() if color else "",
                     " max length %d" % max_length if max_length is not None else ""),
                 "layout %r" % (layout,) if layout else "no layout",
                 "flags 0x%04X" % flags]
        self.write("text", cid, ".txt", ("\n".join(lines) + "\n").encode("utf-8"), t.code)

    def symbols_csv(self):
        rows = ["id,name,kind"]
        for cid in sorted(self.symbols):
            name, kinds = self.symbols[cid]
            rows.append("%d,%s,%s" % (cid, csv_field(name), "+".join(sorted(kinds))))
        data = ("\n".join(rows) + "\n").encode("utf-8")
        path = self.outdir / "symbols.csv"
        path.write_bytes(data)
        self.assets.append({
            "type": "symbolclass", "id": 0, "name": "symbols", "tag": "ExportAssets/SymbolClass",
            "source": self.source, "output": "symbols.csv", "bytes": len(data), "notes": [],
        })


def rect_values(data, at):
    """(xmin, xmax, ymin, ymax, the byte after) of a RECT."""
    b = Bits(data, at)
    n = b.read(5)
    xmin, xmax, ymin, ymax = b.signed(n), b.signed(n), b.signed(n), b.signed(n)
    b.align()
    return xmin, xmax, ymin, ymax, b.byte()


def wav_bytes(channels, rate, bits, pcm):
    """A WAV (RIFF) of the PCM bytes."""
    block = channels * bits // 8
    return (b"RIFF" + struct.pack("<I", 36 + len(pcm)) + b"WAVE"
            + b"fmt " + struct.pack("<IHHIIHH", 16, 1, channels, rate, rate * block, block, bits)
            + b"data" + struct.pack("<I", len(pcm)) + pcm)


# --- the command ------------------------------------------------------------------

def export(path, outdir, types, manifest=False):
    """Export the assets of one SWF; -> (assets, errors)."""
    outdir = Path(outdir)
    outdir.mkdir(parents=True, exist_ok=True)
    movie, tags, errors = load(path)
    fonts = collect_fonts(tags, errors) if "text" in types else {}
    symbols = collect_symbols(tags, movie, errors)
    ex = Exporter(path, outdir, set(types), symbols, fonts)
    ex.jpeg_tables = next((t.body for t, _place in tags if t.code == 8), b"")  # one a movie
    ex.errors = errors  # one list: the reader's, the fonts', the symbols' and the tags'
    for t, place in tags:
        ex.handle(t, place)
    if "video" in types and ex.videos:
        ex.write_videos(movie.frame_rate if movie else raw_frame_rate(path))
    if "symbolclass" in types:
        ex.symbols_csv()
    if manifest:
        (outdir / "manifest.json").write_text(json.dumps({
            "swf": str(path),
            "version": movie.version if movie else None,
            "size": [movie.width, movie.height] if movie else None,
            "frameRate": movie.frame_rate if movie else None,
            "types": sorted(types),
            "assets": ex.assets,
            "errors": [{"where": where, "error": why} for where, why in ex.errors],
        }, indent=1), encoding="utf-8")
    return ex.assets, ex.errors


def main(argv=None):
    ap = argparse.ArgumentParser(description="The assets of a SWF to PNG, MP3/WAV, binary, text and symbols.csv.")
    ap.add_argument("input", type=Path, help="the SWF (FWS, CWS or ZWS)")
    ap.add_argument("outdir", type=Path, help="the folder to write in")
    ap.add_argument("--types", default=",".join(ALL_TYPES),
                    help="comma separated: %s (default all)" % ",".join(ALL_TYPES))
    ap.add_argument("--manifest", action="store_true", help="write manifest.json too")
    args = ap.parse_args(argv)
    types = {s.strip() for s in args.types.split(",") if s.strip()}
    unknown = types - set(ALL_TYPES)
    if unknown:
        ap.error("unknown types %s (one of %s)" % (", ".join(sorted(unknown)), ",".join(ALL_TYPES)))
    assets, errors = export(args.input, args.outdir, types, args.manifest)
    print("%s: %d assets, %d errors -> %s" % (args.input, len(assets), len(errors), args.outdir))
    for where, why in errors[:20]:
        print("  ERROR %s: %s" % (where, why))
    return 1 if errors and not assets else 0


if __name__ == "__main__":
    sys.exit(main())
