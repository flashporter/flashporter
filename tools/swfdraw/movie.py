"""A SWF read for drawing: the tag stream, the shape / sprite / bitmap
definitions and the export names.

    m = read_movie("game.swf")
    m.shapes, m.morphshapes, m.sprites, m.bitmaps  # id -> definition
    m.exports                                     # id -> name (ExportAssets, SymbolClass)
    m.unsupported                                 # id -> why it cannot be drawn
    m.root                                        # [[Tag]], one list a frame

The container is read by the in-house reader's tag_stream (tools/avm1/swf.py);
FWS, CWS and ZWS are decompressed here. A tag that cannot be read is recorded
in m.errors and the reading goes on, as tools/swfexport/export_assets.py does.
"""
import struct
import sys
from dataclasses import dataclass, field
from pathlib import Path
import zlib

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "avm1"))

from swf import decompress, filter_list, tag_stream, unpremultiply  # noqa: E402

import output  # noqa: E402
import shape  # noqa: E402
import morph  # noqa: E402
from swfread import Cursor, IDENTITY_CX, cxform, read_cxform, read_matrix, read_rect  # noqa: E402
from swf import jpeg3_straight, jpeg_and_alpha  # noqa: E402


@dataclass
class Bitmap:
    id: int
    width: int
    height: int
    rgba: bytes


@dataclass
class Movie:
    path: str = ""
    version: int = 0
    width: int = 0          # the stage, in pixels
    height: int = 0
    stage: tuple = (0, 0, 0, 0)  # xmin, xmax, ymin, ymax (twips), the header's RECT
    frame_rate: float = 0.0
    frame_count: int = 0
    root: list = field(default_factory=list)        # [[Tag]]
    sprites: dict = field(default_factory=dict)     # id -> [[Tag]]
    shapes: dict = field(default_factory=dict)      # id -> shape.Shape
    morphshapes: dict = field(default_factory=dict)  # id -> (start shape.Shape, end shape.Shape)
    bitmaps: dict = field(default_factory=dict)     # id -> Bitmap
    jpeg_tables: bytes = b""                        # tag 8: the shared JPEG tables of DefineBits
    exports: dict = field(default_factory=dict)     # id -> name
    unsupported: dict = field(default_factory=dict)  # id -> why
    buttons: dict = field(default_factory=dict)     # id -> [(state, char id, depth, matrix, cxform)]
    button_looks: dict = field(default_factory=dict)  # id -> {number of a record above: (filters, blend mode)} of those with any
    button_cx: dict = field(default_factory=dict)   # id -> cxform of DefineButtonCxform
    tag_bounds: dict = field(default_factory=dict)  # id -> RECT of an unsupported tag
    errors: list = field(default_factory=list)      # (place, message)
    pictures: bool = True   # False: shapes, morph shapes and bitmaps are not read (read_movie)


# tags that name a character this tool cannot draw (id first). A morph shape is
# drawn here (m.morphshapes) but stays named: a still picture of the character
# alone, as tools/swftimeline exports, has no ratio to draw it at.
UNSUPPORTED_TAGS = {
    7: "DefineButton", 10: "DefineFont", 11: "DefineText",
    14: "DefineSound", 33: "DefineText2", 34: "DefineButton2", 37: "DefineEditText",
    48: "DefineFont2", 75: "DefineFont3",
    87: "DefineBinaryData",
}
# of those, the ones whose body starts id then a RECT: their room is still known
BOUNDS_TAGS = (11, 33, 37)
BITMAP_TAGS = (6, 20, 21, 35, 36, 90)  # DefineBits, Lossless, JPEG2, JPEG3, Lossless2, JPEG4
MAX_SPRITE_DEPTH = 64


def read_movie(path, pictures=True):
    """pictures False: no shape, morph shape or bitmap (a question about names and frames: Relic of War 0.6 s instead of 9)"""
    path = Path(path)
    data = path.read_bytes()
    body = decompress(data)
    m = Movie(path=str(path), version=data[3])
    m.pictures = pictures
    c = Cursor(body)
    xmin, xmax, ymin, ymax = read_rect(c)
    m.stage = (xmin, xmax, ymin, ymax)
    m.width = int(round((xmax - xmin) / 20.0))
    m.height = int(round((ymax - ymin) / 20.0))
    m.frame_rate = c.u16() / 256.0
    m.frame_count = c.u16()
    m.root = _collect(m, tag_stream(body[c.pos >> 3:]), "root", 0)
    return m


def _collect(m, tags, place, depth):
    """One tag stream -> its frames; definitions (shapes, sprites, bitmaps,
    symbols) are collected into m as they are met, sprites recursively."""
    frames = [[]]
    saw_show = False
    for t in tags:
        if t.code == 0:  # End: no part of a frame (it made one more frame after the last ShowFrame)
            break
        if t.code == 1:  # ShowFrame
            frames.append([])
            saw_show = True
            continue
        frames[-1].append(t)
        try:
            _define(m, t, place, depth)
        except Exception as e:  # a malformed tag never stops the reading
            m.errors.append(("%s %s" % (place, _tag_name(t.code)), str(e)))
    if frames and (not frames[-1] or saw_show):
        frames.pop()  # trailing tags after the last ShowFrame are not another frame
    return frames


def _define(m, t, place, depth):
    code, b = t.code, t.body
    if not m.pictures and (code in shape.SHAPE_TAGS or code in morph.MORPH_TAGS or code in BITMAP_TAGS):
        return
    if code in shape.SHAPE_TAGS and len(b) >= 2:
        sid = struct.unpack_from("<H", b, 0)[0]
        try:
            m.shapes[sid] = shape.read_shape(code, b)
        except shape.ShapeError as e:
            m.unsupported[sid] = "DefineShape: %s" % e
            raise
    elif code in morph.MORPH_TAGS:
        if len(b) < 2:
            raise ValueError("truncated %s" % _tag_name(code))
        sid = struct.unpack_from("<H", b, 0)[0]
        cc = Cursor(b)
        cc.u16()
        m.tag_bounds[sid] = read_rect(cc)
        try:
            sid, start, end = morph.read_morph_shape(code, b)
            m.morphshapes[sid] = (start, end)
        except shape.ShapeError as e:
            m.unsupported[sid] = "%s: %s" % (_tag_name(code), e)
            raise
    elif code == 39 and len(b) >= 4:  # DefineSprite: id, frame count, tags
        sid = struct.unpack_from("<H", b, 0)[0]
        if sid in m.sprites:
            m.errors.append((place, "sprite %d defined twice: the first is kept" % sid))
            return
        if depth >= MAX_SPRITE_DEPTH:
            m.errors.append((place, "sprite %d nests too deep" % sid))
            return
        m.sprites[sid] = _collect(m, tag_stream(b[4:]), "sprite %d" % sid, depth + 1)
    elif code in BITMAP_TAGS and len(b) >= 2:
        bid = struct.unpack_from("<H", b, 0)[0]
        try:
            m.bitmaps[bid] = _bitmap(code, b, m.jpeg_tables)
        except Exception as e:
            m.unsupported[bid] = "%s: %s" % (_tag_name(code), e)
            raise
    elif code == 8:  # JPEGTables: the shared encoding tables of DefineBits images
        m.jpeg_tables = b
    elif code in (56, 76) and len(b) >= 2:  # ExportAssets, SymbolClass
        c = Cursor(b)
        for _ in range(c.u16()):
            cid = c.u16()
            m.exports.setdefault(cid, c.cstr())
    elif code in (7, 34) and len(b) >= 2:  # DefineButton / 2: its records, drawn in display.py
        bid = struct.unpack_from("<H", b, 0)[0]
        try:
            m.buttons[bid] = _button_records(code, b, m.button_looks.setdefault(bid, {}))
        except Exception as e:
            m.unsupported[bid] = "%s: %s" % (_tag_name(code), e)
            raise
    elif code == 23 and len(b) >= 2:  # DefineButtonCxform: a colour transform over a button
        cc = Cursor(b)
        bid = cc.u16()
        m.button_cx[bid] = cxform(*read_cxform(cc, False))
    elif code in UNSUPPORTED_TAGS and len(b) >= 2:
        cid = struct.unpack_from("<H", b, 0)[0]
        m.unsupported.setdefault(cid, UNSUPPORTED_TAGS[code])
        if code in BOUNDS_TAGS:  # the tag's own room, so the canvas is the same as FFDec's
            try:
                cc = Cursor(b)
                cc.u16()
                m.tag_bounds[cid] = read_rect(cc)
            except Exception:
                pass


def _tag_name(code):
    import swf
    return swf.TAG_NAMES.get(code, "Tag%d" % code)


def _button_records(code, b, looks):
    """[(state, character id, depth, matrix, cxform)] of a DefineButton/2: the
    state flags byte (1 up, 2 over, 4 down, 8 hit test), the character and its
    placement; its filters and blend mode go into looks. The actions after the visual records are not read."""
    c = Cursor(b)
    c.u16()
    if code == 34:
        c.u8()
        c.u16()  # action offset (the records end at the 0 state byte)
    out = []
    while True:
        state = c.u8()
        if state == 0:
            break
        ch = c.u16()
        place_depth = c.u16()
        mat = read_matrix(c)
        # DefineButton2 records carry CXFORMWITHALPHA; DefineButton's have none
        cx = cxform(*read_cxform(c, True)) if code == 34 else IDENTITY_CX
        filters = filter_list(c) if code == 34 and state & 0x10 else ()
        blend = c.u8() if code == 34 and state & 0x20 else 0
        if filters or blend > 1:
            looks[len(out)] = (filters, blend)
        out.append((state, ch, place_depth, mat, cx))
    return out


# --- bitmaps -------------------------------------------------------------------

def _bitmap(code, b, jpeg_tables=b""):
    """A Bitmap of DefineBits, DefineBitsLossless/2 or DefineBitsJPEG2/3/4 (PNG always;
    JPEG and GIF through Pillow when it is installed, see _image)."""
    c = Cursor(b)
    bid = c.u16()
    if code in (20, 36):
        fmt = c.u8()
        w, h = c.u16(), c.u16()
        if fmt == 3:
            c.u8()  # the colour table count, one more than it is (the data length says)
        raw = zlib.decompress(c.take(c.left()))
        rgba = _lossless(fmt, w, h, raw, alpha=code == 36)
        if code == 36:
            rgba = unpremultiply(rgba)  # raster.py blends straight colours
    elif code == 6:  # DefineBits: the image shares tag 8's JPEG tables (they end in EOI)
        image = c.take(c.left())
        # A shared table and its image can each be framed as a JPEG. Keep just
        # one SOI at the beginning and one EOI at the end of the joined stream.
        if jpeg_tables:
            tables = jpeg_tables.removesuffix(b"\xff\xd9")
            if tables.startswith(b"\xff\xd8"):
                image = image.removeprefix(b"\xff\xd8")
            image = tables + image
        w, h, rgba = _image(image)
    elif code == 21:  # DefineBitsJPEG2: the image as it is (JPEG, PNG or GIF)
        w, h, rgba = _image(c.take(c.left()))
    else:  # DefineBitsJPEG3 / 4: the image, then zlib alpha
        image, alpha = jpeg_and_alpha(code, b)
        w, h, rgba = _image(image)
        if alpha:
            if len(alpha) != w * h:
                raise ValueError("alpha of %d bytes for a %dx%d image" % (len(alpha), w, h))
            px = bytearray(rgba)
            px[3::4] = alpha
            # (a JPEG's colours are multiplied by the alpha; raster.py blends straight ones, and a PNG has those)
            rgba = jpeg3_straight(px) if _image_ext(image) == "JPEG" else bytes(px)
    return Bitmap(bid, w, h, rgba)


def _image(data):
    """-> (w, h, RGBA) of an embedded PNG, or of a JPEG/GIF through Pillow.

    Pillow is optional (and already needed by tools/port.py's convert_png):
    without it a JPEG or GIF is the same clear error as before, and PNG is
    still read by output.decode_png (stdlib zlib)."""
    if data[:8] == b"\x89PNG\r\n\x1a\n":
        return output.decode_png(data)
    if data[:2] == b"\xff\xd9" and data[-2:] == b"\xff\xd8":  # the known SOI/EOI swap
        data = b"\xff\xd8" + data[2:-2] + b"\xff\xd9"
    try:
        from PIL import Image
    except ImportError:
        raise ValueError("embedded %s: only PNG is decoded (no JPEG decoder in the stdlib)" % _image_ext(data)) from None
    import io
    with Image.open(io.BytesIO(data)) as img:
        img = img.convert("RGBA")
        return img.width, img.height, img.tobytes()


def _image_ext(data):
    if data[:2] in (b"\xff\xd8", b"\xff\xd9"):  # (the erroneous header of old files: FF D9 FF D8)
        return "JPEG"
    if data[:3] == b"GIF":
        return "GIF"
    return "image"


def _lossless(fmt, w, h, raw, alpha):
    """The RGBA bytes of a DefineBitsLossless(2) zlib payload. A palette entry is
    RGB (RGBA with alpha), a 32-bit pixel A, R, G, B (X without alpha), a 15-bit
    pixel 5 bits each of R, G, B. Rows are padded to a 4-byte boundary."""
    out = bytearray()
    if fmt == 3:  # a palette, then an index a pixel
        bpp = 4 if alpha else 3
        stride = (w + 3) & ~3
        table = len(raw) - h * stride
        if table <= 0 or table % bpp:
            raise ValueError("%d bytes cannot hold a %dx%d palette image" % (len(raw), w, h))
        colours = [raw[i:i + bpp] for i in range(0, table, bpp)]
        for y in range(h):
            row = raw[table + y * stride:table + (y + 1) * stride]
            for x in range(w):
                idx = row[x]
                if idx >= len(colours):
                    raise ValueError("pixel %d of row %d uses colour %d of %d" % (x, y, idx, len(colours)))
                col = colours[idx]
                out += col if bpp == 4 else col + b"\xff"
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
