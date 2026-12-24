"""A SWF (Flash movie) read for the AS2 / AVM1 line: the tag list, the sprite
timelines, and every place that holds AVM1 action code (DoAction, DoInitAction,
clip actions of PlaceObject2/3, DefineButton / DefineButton2).

    from swf import read
    movie = read(r"game.swf")          # Movie
    for place, block in movie.action_blocks:   # ("root frame 2 DoAction", b"...")
        ...

Only what the AVM1 plan needs is parsed; the other tags are kept as (code, body)
and skipped. Shapes, fonts, sounds and pictures are not decoded. A tag that
cannot be read is recorded in movie.errors and the reading goes on.
"""
import math
import struct
from dataclasses import dataclass, field
from pathlib import Path
from typing import NamedTuple

from bytecode import DecodeError, Reader, decode_block, walk

TAG_NAMES = {
    46: "DefineMorphShape", 84: "DefineMorphShape2",
    0: "End", 1: "ShowFrame", 4: "PlaceObject", 5: "RemoveObject", 7: "DefineButton",
    12: "DoAction", 26: "PlaceObject2", 28: "RemoveObject2", 34: "DefineButton2",
    39: "DefineSprite", 43: "FrameLabel", 56: "ExportAssets", 59: "DoInitAction",
    70: "PlaceObject3", 76: "SymbolClass", 82: "DoABC",
}


@dataclass
class Tag:
    code: int
    offset: int          # in the tag stream it came from
    body: bytes

    @property
    def name(self):
        return TAG_NAMES.get(self.code, "Tag%d" % self.code)


@dataclass
class Timeline:
    """one movie clip's frames: the tags of each, in order (ShowFrame ends one)"""
    frames: list = field(default_factory=list)
    labels: dict = field(default_factory=dict)  # frame number -> label
    places: list = field(default_factory=list)  # (frame, depth, character id: -1 move, 0 remove, name, matrix)
    ratios: dict = field(default_factory=dict)  # place index -> UI16 morph ratio, including explicit zero
    moves: set = field(default_factory=set)  # indices with PlaceFlagMove
    opacity: dict = field(default_factory=dict)  # place index -> alpha multiplier in 8.8 format
    cxforms: dict = field(default_factory=dict) # place index -> (rm, gm, bm, am, ro, go, bo, ao)
    blends: dict = field(default_factory=dict)   # place index -> SWF blend mode (2..14)
    clips: dict = field(default_factory=dict)    # place index -> clip depth
    events: dict = field(default_factory=dict)  # place index -> [(flags, key or 0, action bytes)]
    filters: dict = field(default_factory=dict)  # place index -> [(kind, color, color2, p8, matrix, flags)]
    sounds: list = field(default_factory=list)  # [(frame, sound_id, flags, loops)]
    levels: dict = field(default_factory=dict)  # sound index -> its envelope [(44100ths of a second, left, right)], 32768: full
    stream_codec: object = None
    stream_start: int = 0
    stream_blocks: list = field(default_factory=list)


@dataclass
class Movie:
    path: str
    version: int
    width: int
    height: int
    frame_rate: float
    frame_count: int
    root: Timeline
    sprites: dict = field(default_factory=dict)   # id -> Timeline
    exports: dict = field(default_factory=dict)   # id -> name
    action_blocks: list = field(default_factory=list)  # (place, bytes)
    inits: dict = field(default_factory=dict)     # sprite id -> its DoInitAction blocks
    buttons: dict = field(default_factory=dict)   # button id -> [(conditions, action bytes)]
    errors: list = field(default_factory=list)    # (place, message)
    has_abc: bool = False                        # an AS3 DoABC tag (a mixed movie has both)
    edit_vars: dict = field(default_factory=dict)  # cid -> (var_name, is_html)

    morphs: set = field(default_factory=set)
    videos: dict = field(default_factory=dict)   # video stream id -> its number of frames
    reserved_ids: set = field(default_factory=set)
    bg_color: int = -1                           # SetBackgroundColor (tag 9), 0xRRGGBB or -1 if absent

    def decode(self):
        """-> (actions by place, errors): every action block decoded"""
        blocks = {}
        errors = []
        seen = {}
        for place, block in self.action_blocks:
            seen[place] = seen.get(place, 0) + 1
            if seen[place] > 1:
                place += " #%d" % seen[place]
            actions, bad = decode_block(block)
            blocks[place] = actions
            for at, why in bad:
                errors.append(("%s +%d" % (place, at), why))
        return blocks, errors

    def pushed_strings(self):
        """every String pushed (and every constant pool entry), by count"""
        from collections import Counter
        out = Counter()
        for _place, block in self.action_blocks:
            actions, _bad = decode_block(block)
            for a in walk(actions):
                for kind, v in a.parsed.get("values", []):
                    if kind == "str":
                        out[v] += 1
                for s in a.parsed.get("strings", []):
                    out[s] += 1
        return out


class Bits:
    """MSB-first bits over a byte string, from the byte at `at` on"""

    def __init__(self, data, at=0):
        self.data = data
        self.pos = at * 8

    def read(self, n):
        v = 0
        for _ in range(n):
            idx = self.pos >> 3
            byte = self.data[idx] if idx < len(self.data) else 0
            v = (v << 1) | ((byte >> (7 - (self.pos & 7))) & 1)
            self.pos += 1
        return v

    def signed(self, n):
        v = self.read(n)
        return v - (1 << n) if n and v & (1 << (n - 1)) else v

    def align(self):
        self.pos = (self.pos + 7) & ~7

    def byte(self):
        return self.pos >> 3


def read_matrix(r):
    """reads a MATRIX (bit-packed, byte-aligned at its end) -> (a, b, c, d, tx, ty) in pixels"""
    b = Bits(r.data, r.at)
    a = d = 1.0
    bb = cc = 0.0
    tx = ty = 0.0
    if b.read(1):  # has scale
        n = b.read(5)
        a, d = b.signed(n) / 65536.0, b.signed(n) / 65536.0
    if b.read(1):  # has rotate
        n = b.read(5)
        bb, cc = b.signed(n) / 65536.0, b.signed(n) / 65536.0
    n = b.read(5)
    tx, ty = b.signed(n) / 20.0, b.signed(n) / 20.0
    b.align()
    if b.byte() > len(r.data):
        raise ValueError("truncated MATRIX")
    r.at = b.byte()
    return (a, bb, cc, d, tx, ty)


def read_cxform(r, alpha):
    """Read CXFORM / CXFORMWITHALPHA -> ((rm, gm, bm, am), (ra, ga, ba, aa)).

    The four multiplier terms are 8.8 fixed point (256 = 1.0); the four add
    terms are signed integers added to the 0..255 channels (alpha too when the
    tag carries it). PlaceObject uses the three-colour form (alpha = 1).
    """
    b = Bits(r.data, r.at)
    has_add, has_mult = b.read(1), b.read(1)
    n = b.read(4)
    terms = 4 if alpha else 3
    mult = [256] * 4
    add = [0] * 4
    if has_mult:
        for i in range(terms):
            mult[i] = b.signed(n)
    if has_add:
        for i in range(terms):
            add[i] = b.signed(n)
    b.align()
    if b.byte() > len(r.data):
        raise ValueError("truncated CXFORM")
    r.at = b.byte()
    return tuple(mult), tuple(add)


def _f32(x):
    return struct.unpack("<f", struct.pack("<f", x))[0]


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
    start, one EOI at the end."""
    if not tables:
        return image
    tables = tables.removesuffix(EOI)
    if tables.startswith(SOI):
        image = image.removeprefix(SOI)
    return tables + image


def jpeg_and_alpha(code, body):
    """DefineBitsJPEG3 (35) or DefineBitsJPEG4 (90: a deblocking strength before the image, which only Flash's own decoder
    uses) -> (the image as it is in the tag, its alpha: a byte a pixel). b"" for the alpha when the tag has none: an opaque
    picture (a PNG or GIF there has its own)"""
    import zlib
    r = Reader(body)
    r.u16()
    size = r.u32()
    if code == 90:
        r.u16()
    image = r.take(size)
    rest = r.take(r.left())
    return image, zlib.decompress(rest) if rest else b""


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


def unpremultiply(rgba):
    """DefineBitsLossless2 keeps its colours multiplied by alpha; a PNG (and a straight-alpha drawing) keeps them
    straight. FFDec's arithmetic in Java floats, `(int) (c * (255f / a))`, as tools/as3export/embeds.py, so an
    exported picture has FFDec's bytes."""
    out = bytearray(rgba)
    table = {}
    for i in range(0, len(out), 4):
        a = out[i + 3]
        if a == 0:
            out[i] = out[i + 1] = out[i + 2] = 0
        elif a < 255:
            mul = table.get(a)
            if mul is None:
                mul = table[a] = _f32(255.0 / a)
            for k in range(3):
                out[i + k] = min(255, int(_f32(out[i + k] * mul)))
    return bytes(out)


def read_rect(data, at):
    """(width, height) of a RECT header, and the byte after it"""
    b = Bits(data, at)
    n = b.read(5)
    x0, x1 = b.signed(n), b.signed(n)
    y0, y1 = b.signed(n), b.signed(n)
    b.align()
    if b.byte() > len(data):
        raise ValueError("truncated RECT")
    return (x1 - x0) / 20.0, (y1 - y0) / 20.0, b.byte()


def tag_stream(body, base=0):
    """(Tag) for every tag of a tag stream (a movie's after its header, or a sprite's)"""
    p = 0
    while p + 2 <= len(body):
        code_len = struct.unpack_from("<H", body, p)[0]
        p += 2
        code, n = code_len >> 6, code_len & 63
        if n == 63:
            if p + 4 > len(body):
                return
            n = struct.unpack_from("<I", body, p)[0]
            p += 4
        if p + n > len(body):
            return
        yield Tag(code, base + p, body[p:p + n])
        p += n
        if code == 0:
            return


def _read_rgba(r):
    b = r.take(4)
    return (b[0] << 16) | (b[1] << 8) | b[2], b[3] / 255.0


def _read_fixed16(r):
    return struct.unpack("<i", r.take(4))[0] / 65536.0


def _read_fixed8(r):
    return struct.unpack("<h", r.take(2))[0] / 256.0


def read_filters(r):
    """Read a FILTERLIST, returning parsed filter tuples for supported kinds."""
    out = []
    for _ in range(r.u8()):
        kind = r.u8()
        if kind == 0:  # DropShadowFilter
            color, alpha = _read_rgba(r)
            bx, by = _read_fixed16(r), _read_fixed16(r)
            ang = math.degrees(_read_fixed16(r))
            dist, strg, fl = _read_fixed16(r), _read_fixed8(r), r.u8()
            out.append((0, color, 0, [dist, ang, bx, by, strg, alpha, float(fl & 0x1F), 0.0], None, fl))
        elif kind == 1:  # BlurFilter
            bx, by, fl = _read_fixed16(r), _read_fixed16(r), r.u8()
            out.append((1, 0, 0, [bx, by, float(fl >> 3), 0.0, 0.0, 0.0, 0.0, 0.0], None, fl))
        elif kind == 2:  # GlowFilter
            color, alpha = _read_rgba(r)
            bx, by, strg, fl = _read_fixed16(r), _read_fixed16(r), _read_fixed8(r), r.u8()
            out.append((2, color, 0, [alpha, bx, by, strg, float(fl & 0x1F), 0.0, 0.0, 0.0], None, fl))
        elif kind == 3:  # BevelFilter
            scol, salpha = _read_rgba(r)
            hcol, halpha = _read_rgba(r)
            bx, by = _read_fixed16(r), _read_fixed16(r)
            ang = math.degrees(_read_fixed16(r))
            dist, strg, fl = _read_fixed16(r), _read_fixed8(r), r.u8()
            out.append((3, hcol, scol, [dist, ang, halpha, salpha, bx, by, strg, float(fl & 0x0F)], None, fl))
        elif kind == 6:  # ColorMatrixFilter
            mat = list(struct.unpack("<20f", r.take(80)))
            out.append((6, 0, 0, [0.0] * 8, mat, 0))
        elif kind in (4, 7):  # gradient glow / bevel: RGBA and ratio per stop
            r.take(5 * r.u8() + 19)
        elif kind == 5:  # convolution: divisor, bias, kernel, default RGBA, flags
            r.take(13 + 4 * r.u8() * r.u8())
        else:
            raise DecodeError("unknown filter %d" % kind)
    return out


skip_filters = read_filters


class Filter(NamedTuple):
    """one filter of a placement, its numbers in the order flash.filters' constructors take them (filter_list)"""
    kind: int        # 0 shadow, 1 blur, 2 glow, 3 bevel, 4 gradient glow, 5 convolution, 6 colour matrix, 7 gradient bevel
    numbers: tuple   # 0, 3, 4, 7: distance, angle (degrees), blur x, blur y, strength; 1: blur x, blur y; 2: those and the
    #                  strength; 5: columns, rows, divisor, bias, the matrix; 6: the 20 of the matrix
    colors: tuple = ()  # ((0xRRGGBB, alpha 0..1, ratio 0..255), ...); 3: the highlight, then the shadow
    quality: int = 0
    flags: int = 0   # 1 inner, 2 knockout, 4 the object itself is not shown, 8 on top; 5: 1 clamp, 2 keep the alpha


def filter_list(r):
    """a FILTERLIST -> (Filter, ...): all eight kinds (read_filters above gives the AVM1 packer five of them)"""
    def color(ratio=0):
        rgb, alpha = _read_rgba(r)
        return rgb, alpha, ratio

    def shape(kind, colors, passes):
        bx, by = _read_fixed16(r), _read_fixed16(r)
        numbers = (bx, by) if kind == 2 else (math.degrees(_read_fixed16(r)), _read_fixed16(r), bx, by)
        numbers = numbers if kind == 2 else (numbers[1], numbers[0], bx, by)
        strength, f = _read_fixed8(r), r.u8()
        flags = (1 if f & 0x80 else 0) | (2 if f & 0x40 else 0) | (0 if f & 0x20 else 4) | (8 if passes == 15 and f & 0x10 else 0)
        return Filter(kind, (*numbers, strength), colors, f & passes, flags)
    out = []
    for _ in range(r.u8()):
        kind = r.u8()
        if kind in (0, 2):
            out.append(shape(kind, (color(),), 31))
        elif kind == 1:
            out.append(Filter(1, (_read_fixed16(r), _read_fixed16(r)), quality=r.u8() >> 3))
        elif kind == 3:
            shadow = color()
            out.append(shape(3, (color(), shadow), 15))
        elif kind in (4, 7):
            stops = [color() for _ in range(r.u8())]
            out.append(shape(kind, tuple((rgb, alpha, r.u8()) for rgb, alpha, _ in stops), 15))
        elif kind == 5:
            w, h = r.u8(), r.u8()
            numbers = struct.unpack("<%df" % (2 + w * h), r.take(8 + 4 * w * h))
            c, f = color(), r.u8()
            out.append(Filter(5, (w, h, *numbers), (c,), 0, (1 if f & 2 else 0) | (2 if f & 1 else 0)))
        elif kind == 6:
            out.append(Filter(6, struct.unpack("<20f", r.take(80))))
        else:
            raise DecodeError("unknown filter %d" % kind)
    return tuple(out)


def _clip_actions(r, version):
    """CLIPACTIONRECORD size includes the optional key code, never the size field."""
    r.u16()  # reserved
    read_flags = r.u16 if version <= 5 else r.u32
    read_flags()  # union of all events
    records = []
    while True:
        flags = read_flags()
        if not flags:
            return records
        record = Reader(r.take(r.u32()))
        key = record.u8() if flags & 0x20000 else 0
        records.append((flags, key, record.take(record.left())))


def _placement(t, movie, tl, place, version):
    r = Reader(t.body)
    f = r.u16() if t.code == 70 else r.u8()
    depth = r.u16()
    if f & 0x0800 or (f & 0x1000 and not (f & 2)):
        r.cstr()  # class name
    cid = r.u16() if f & 2 else -1
    mat = read_matrix(r) if f & 4 else None
    cx = read_cxform(r, True) if f & 8 else None
    opacity = cx[0][3] if cx is not None else None
    ratio = r.u16() if f & 0x10 else None
    name = r.cstr() if f & 0x20 else None
    clip_depth = r.u16() if f & 0x40 else 0
    blend = None
    has_actions = bool(f & 0x80)
    filters = None
    if t.code == 70:
        if f & 0x0100:
            filters = read_filters(r)
        if f & 0x0200:
            blend = r.u8()
        for flag in (0x0400, 0x2000):  # cache, visible
            if f & flag:
                r.u8()
        if f & 0x4000:
            r.take(4)  # background
    frame = len(tl.frames) + 1
    index = len(tl.places)
    if cid >= 0 or f & 1:
        tl.places.append((frame, depth, cid, name, mat))
        if ratio is not None:
            tl.ratios[index] = ratio
        if f & 1:
            tl.moves.add(index)
        if opacity is not None:
            tl.opacity[index] = opacity
        if cx is not None:
            mult, add = cx
            tl.cxforms[index] = tuple(v / 256.0 for v in mult) + tuple(float(v) for v in add)
        if clip_depth > 0:
            tl.clips[index] = clip_depth
        # normal and no filters are said too when a move ends the ones before
        if blend is not None and (blend > 1 or cid < 0 or f & 1):
            tl.blends[index] = max(1, blend)
        if filters is not None and (filters or cid < 0 or f & 1):
            tl.filters[index] = filters
    if not has_actions:
        return
    records = _clip_actions(r, version)
    if index < len(tl.places):
        tl.events[index] = records
    where = "%s frame %d depth %d%s" % (place, frame, depth, "" if name is None else " " + name)
    for flags, key, block in records:
        movie.action_blocks.append(("%s clip event 0x%X" % (where, flags), block))


def _read_edit_text(body):
    """-> (cid, var_name, is_html) from a DefineEditText (tag 37) body"""
    cid = struct.unpack_from("<H", body, 0)[0]
    _w, _h, at = read_rect(body, 2)
    r = Reader(body, at)
    flags, more = r.u8(), r.u8()
    if flags & 0x01:
        r.u16()  # fontId
    if more & 0x80:
        r.cstr()  # fontClass
    if flags & 0x01 or more & 0x80:
        r.u16()  # fontHeight
    if flags & 0x04:
        r.take(4)  # textColor
    if flags & 0x02:
        r.u16()  # maxLength
    if more & 0x20:
        r.take(9)  # align, leftMargin, rightMargin, indent, leading
    var_name = r.cstr()
    return cid, var_name, bool(more & 0x02)


def _timeline(body, movie, place, version):
    tl = Timeline()
    frame = []
    saw_show = False
    for t in tag_stream(body):
        code, b = t.code, t.body
        if len(b) >= 2 and code in (2, 6, 7, 10, 11, 14, 20, 21, 22, 32, 33, 34, 35, 36, 37, 39,
                                    46, 48, 60, 75, 83, 84, 87, 90, 91):
            cid = struct.unpack_from("<H", b)[0]
            movie.reserved_ids.add(cid)
            if code in (46, 84):
                movie.morphs.add(cid)
            elif code == 60 and len(b) >= 4:
                movie.videos[cid] = struct.unpack_from("<H", b, 2)[0]
        if code == 1:  # ShowFrame
            tl.frames.append(frame)
            frame = []
            saw_show = True
        elif code == 82:  # DoABC
            movie.has_abc = True
            frame.append(t)
        elif code == 12:  # DoAction
            movie.action_blocks.append(("%s frame %d DoAction" % (place, len(tl.frames) + 1), b))
            frame.append(t)
        elif code == 59 and len(b) >= 2:  # DoInitAction: u16 sprite id
            sid = struct.unpack_from("<H", b, 0)[0]
            movie.inits.setdefault(sid, []).append(b[2:])
            movie.action_blocks.append(("%s DoInitAction of %d" % (place, sid), b[2:]))
            frame.append(t)
        elif code == 39 and len(b) >= 4:  # DefineSprite: id, frames, tags
            sid = struct.unpack_from("<H", b, 0)[0]
            movie.sprites[sid] = _timeline(b[4:], movie, "sprite %d" % sid, version)
        elif code in (26, 70):
            try:
                _placement(t, movie, tl, place, version)
            except (DecodeError, IndexError) as e:
                movie.errors.append(("%s frame %d %s" % (place, len(tl.frames) + 1, t.name), str(e)))
            frame.append(t)
        elif code == 28 and len(b) >= 2:  # RemoveObject2
            tl.places.append((len(tl.frames) + 1, struct.unpack_from("<H", b, 0)[0], 0, None, None))
            frame.append(t)
        elif code == 5 and len(b) >= 4:  # RemoveObject (SWF 1-2)
            tl.places.append((len(tl.frames) + 1, struct.unpack_from("<H", b, 2)[0], 0, None, None))
            frame.append(t)
        elif code == 4 and len(b) >= 4:  # PlaceObject (SWF 1-2)
            r = Reader(b)
            cid, depth = r.u16(), r.u16()
            mat = read_matrix(r)
            if r.left():
                read_cxform(r, False)
            tl.places.append((len(tl.frames) + 1, depth, cid, None, mat))
            frame.append(t)
        elif code == 9 and len(b) >= 3:  # SetBackgroundColor
            if movie.bg_color < 0:
                movie.bg_color = (b[0] << 16) | (b[1] << 8) | b[2]
            frame.append(t)
        elif code == 15 and len(b) >= 3:  # StartSound
            sid, info = struct.unpack_from("<HB", b, 0)
            at = 3 + (4 if info & 1 else 0) + (4 if info & 2 else 0)
            loops = struct.unpack_from("<H", b, at)[0] if info & 4 and len(b) >= at + 2 else 1
            flags = (1 if info & 0x20 else 0) | (2 if info & 0x10 else 0)
            at += 2 if info & 4 else 0
            if info & 8 and len(b) > at:  # HasEnvelope
                levels = [struct.unpack_from("<IHH", b, p) for p in range(at + 1, min(at + 1 + 8 * b[at], len(b) - 7), 8)]
                if levels:
                    tl.levels[len(tl.sounds)] = levels
            tl.sounds.append((len(tl.frames) + 1, sid, flags, max(1, loops)))
            frame.append(t)
        elif code in (18, 45) and len(b) >= 4:  # SoundStreamHead / SoundStreamHead2
            stream_flags = b[1]
            tl.stream_codec = (stream_flags >> 4) & 0xF
            frame.append(t)
        elif code == 19 and tl.stream_codec is not None:  # SoundStreamBlock
            if tl.stream_start == 0 and len(b) > (4 if tl.stream_codec == 2 else 0):
                tl.stream_start = len(tl.frames) + 1
        elif code == 37 and len(b) >= 4:  # DefineEditText
            try:
                cid, var_name, is_html = _read_edit_text(b)
                movie.edit_vars[cid] = (var_name, is_html)
            except (DecodeError, IndexError):
                pass
            frame.append(t)
        elif code == 43 and len(b) >= 2:  # FrameLabel
            r = Reader(b)
            tl.labels[len(tl.frames) + 1] = r.cstr()
            frame.append(t)
        else:
            frame.append(t)
    if frame and not saw_show:
        tl.frames.append(frame)  # trailing tags after the last ShowFrame are not another frame
    return tl


def decompress(data, path=None):
    """The body after the 8-byte header of a FWS, CWS or ZWS movie: the one copy every tool reads a SWF with.
    A ValueError names `path` when it is given. ZWS: the 8-byte header, the compressed length (u32), the 5 LZMA
    properties bytes, then a raw LZMA1 stream. The compressed length counts the LZMA data only, not the 5 properties
    bytes (the SWF spec; Flash, FFDec and swfzip write it so). Some writers count the properties too; that length
    only runs past the end of the file, so both are read."""
    where = "" if path is None else "%s: " % path
    sig = data[:3]
    if sig == b"FWS":
        return data[8:]
    if sig == b"CWS":
        import zlib
        return zlib.decompress(data[8:])
    if sig == b"ZWS":
        import lzma
        if len(data) < 17:
            raise ValueError("%sZWS shorter than its header" % where)
        size = struct.unpack_from("<I", data, 8)[0]
        if size == 0:
            raise ValueError("%sZWS with a compressed length of 0" % where)
        props, dict_size = data[12], struct.unpack_from("<I", data, 13)[0]
        filters = [{"id": lzma.FILTER_LZMA1, "dict_size": max(dict_size, 4096),
                    "lc": props % 9, "lp": (props // 9) % 5, "pb": props // 45}]
        body = lzma.LZMADecompressor(format=lzma.FORMAT_RAW, filters=filters).decompress(data[17:17 + size])
        expected = struct.unpack_from("<I", data, 4)[0]
        if expected and len(body) + 8 != expected:
            raise ValueError("%sZWS says %d bytes, %d decompressed" % (where, expected, len(body) + 8))
        return body
    raise ValueError("%s%r is not a SWF (FWS, CWS or ZWS)" % (where, sig))


def morph_changes(timeline, morphs):
    """Yield only ratio changes and new placements. A move inherits the last ratio at that depth."""
    depths = {}
    for i, (_, depth, char, _, _) in enumerate(timeline.places):
        if char == 0:
            depths.pop(depth, None)
            continue
        old, ratio = depths.get(depth, (0, 0))
        if i not in timeline.moves:
            ratio = 0
        current = old if char == -1 else char
        next_ratio = timeline.ratios.get(i, ratio)
        depths[depth] = current, next_ratio
        if current in morphs and (char != -1 or next_ratio != ratio):
            yield i, current, next_ratio


def changing(movie):
    """the characters whose picture is the placement's ratio: morph shapes and videos (their frame)"""
    return movie.morphs | set(movie.videos)


def morph_pictures(movie, samples=None, videos=None):
    """One deterministic SWTL picture id per sampled pose, shared with the AVM1 packer.
    ADAPTATION: keep both endpoints, sample long tweens at most 16 times. The original
    character id always draws ratio zero. Never overwrite a real character or wrap a UI16.
    A video has every frame: frame n is the id base + n, a free range (videos: {id: base} is filled).
    """
    if not changing(movie):
        return {}
    used = movie.reserved_ids | {0} | set(movie.exports)
    ratios = {}
    for tl in [movie.root, *movie.sprites.values()]:
        used.update(p[2] for p in tl.places if p[2] > 0)
        for _, char, ratio in morph_changes(tl, movie.morphs):
            ratios.setdefault(char, {0}).add(ratio)
    free = (i for i in range(1, 65536) if i not in used)
    remaining = max(0, 65535 - len(used))
    result = {}
    top = max(used) + 1
    for char, frames in sorted(movie.videos.items()):
        if top + frames > 65536:
            raise ValueError("no free ids for the %d frames of video %d" % (frames, char))
        if videos is not None:
            videos[char] = top
        seen = set()
        for tl in [movie.root, *movie.sprites.values()]:
            seen.update(r for _, c, r in morph_changes(tl, {char}))
        for r in seen:
            result[char, r] = top + min(r, max(0, frames - 1))
        used.update(range(top, top + frames))
        top += frames
    remaining = max(0, 65535 - len(used))
    for char, values in sorted(ratios.items()):
        levels = sorted(values)
        count = min(16, len(levels), remaining + 1)
        if len(levels) > count:
            levels = [levels[round(i * (len(levels) - 1) / max(1, count - 1))] for i in range(count)]
        ids = {v: next(free) if v else char for v in levels}
        if samples is not None:
            samples.update((cid, (char, v)) for v, cid in ids.items())
        remaining -= count - 1
        for v in values:
            result[char, v] = ids[min(levels, key=lambda x: abs(x - v))]
    return result


def read(path):
    path = Path(path)
    data = path.read_bytes()
    if len(data) < 8:
        raise ValueError("%s: shorter than a SWF header" % path)
    version = data[3]
    body = decompress(data, path)
    w, h, at = read_rect(body, 0)
    rate = struct.unpack_from("<H", body, at)[0] / 256.0
    count = struct.unpack_from("<H", body, at + 2)[0]
    movie = Movie(str(path), version, int(w), int(h), rate, count, Timeline())
    movie.root = _timeline(body[at + 4:], movie, "root", version)
    # the top-level tags with actions of their own (buttons, exports)
    for t in tag_stream(body[at + 4:]):
        code, b = t.code, t.body
        if code == 7 and len(b) >= 2:  # DefineButton: records (no colour transform), then one action list
            r = Reader(b)
            bid = r.u16()
            while r.left() > 0:
                state = r.u8()
                if state == 0:
                    break
                r.u16(), r.u16()
                read_matrix(r)
                if state & 0x20:  # blend mode (one byte)
                    r.u8()
                # (a record with the filter-list bit (0x10): not in the games surveyed)
            block = r.take(r.left())
            movie.buttons[bid] = [(0x08, block)]  # ButtonActionCondition::OVER_DOWN_TO_OVER_UP
            movie.action_blocks.append(("button %d" % bid, block))
        elif code == 34 and len(b) >= 5:  # DefineButton2
            r = Reader(b)
            bid = r.u16()
            r.u8()  # flags
            action_offset = r.u16()
            if action_offset:  # relative to the offset field, independent of the visual records
                if action_offset < 2 or 3 + action_offset > len(b) - 4:
                    movie.errors.append(("button %d" % bid, "bad action offset %d" % action_offset))
                    continue
                r.at = 3 + action_offset
                records = []
                while r.left() >= 4:
                    length = r.u16()  # of this record, the 4 bytes of length and conditions included
                    conditions = r.u16()
                    if length == 0:  # the last record: the data goes to the end
                        records.append((conditions, r.take(r.left())))
                        break
                    if length < 4 or length - 4 > r.left():
                        movie.errors.append(("button %d" % bid, "bad action size %d" % length))
                        break
                    records.append((conditions, r.take(length - 4)))
                movie.buttons[bid] = records
                for cond, block in records:
                    movie.action_blocks.append(("button %d action 0x%X" % (bid, cond), block))
        elif code == 56:  # ExportAssets
            r = Reader(b)
            try:
                for _ in range(r.u16()):
                    cid = r.u16()  # (not movie.exports[r.u16()] = r.cstr(): the right side is read first)
                    movie.exports[cid] = r.cstr()
            except DecodeError as e:
                movie.errors.append(("ExportAssets %d bytes" % len(b), "%s: %s" % (e, b[:32].hex())))
    return movie


def is_avm1_swf(path):
    """True when the SWF has no DoABC (AS3) tags and contains AVM1 action blocks (root or sprite)."""
    try:
        data = Path(path).read_bytes()
        raw = decompress(data, str(path))
        if len(raw) < 5:
            return False
        nbits = raw[0] >> 3
        off = (5 + 4 * nbits + 7) // 8 + 4
        has_actions = False
        for t in tag_stream(raw[off:]):
            if t.code in (72, 82):  # DoABC, DoABC2
                return False
            if t.code in (12, 59):  # DoAction, DoInitAction
                has_actions = True
            elif t.code == 39 and not has_actions and len(t.body) >= 4:  # DefineSprite
                for st in tag_stream(t.body[4:]):
                    if st.code in (12, 59):
                        has_actions = True
                        break
        return has_actions
    except (OSError, ValueError, DecodeError, IndexError):
        return False
