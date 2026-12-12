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
import struct
from dataclasses import dataclass, field
from pathlib import Path

from bytecode import DecodeError, Reader, decode_block, walk

TAG_NAMES = {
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
    opacity: dict = field(default_factory=dict)  # place index -> alpha multiplier in 8.8 format
    events: dict = field(default_factory=dict)  # place index -> [(flags, key or 0, action bytes)]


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
            byte = self.data[self.pos >> 3]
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
    r.at = b.byte()
    return (a, bb, cc, d, tx, ty)


def read_cxform(r, alpha):
    """Read CXFORM and preserve the alpha multiplier for the display bridge."""
    b = Bits(r.data, r.at)
    add, mult = b.read(1), b.read(1)
    n = b.read(4)
    opacity = 256
    if mult:
        for i in range(4 if alpha else 3):
            value = b.signed(n)
            if i == 3:
                opacity = value
    if add:
        for _ in range(4 if alpha else 3):
            b.signed(n)
    b.align()
    r.at = b.byte()
    return opacity


def read_rect(data, at):
    """(width, height) of a RECT header, and the byte after it"""
    b = Bits(data, at)
    n = b.read(5)
    x0, x1 = b.signed(n), b.signed(n)
    y0, y1 = b.signed(n), b.signed(n)
    b.align()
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


def skip_filters(r):
    """Skip a FILTERLIST, keeping the reader at the next placement or button field."""
    fixed = {0: 23, 1: 9, 2: 15, 3: 27, 6: 80}  # shadow, blur, glow, bevel, color matrix
    for _ in range(r.u8()):
        kind = r.u8()
        if kind in fixed:
            r.take(fixed[kind])
        elif kind in (4, 7):  # gradient glow / bevel: RGBA and ratio per stop
            r.take(5 * r.u8() + 19)
        elif kind == 5:  # convolution: divisor, bias, kernel, default RGBA, flags
            r.take(13 + 4 * r.u8() * r.u8())
        else:
            raise DecodeError("unknown filter %d" % kind)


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
    opacity = read_cxform(r, True) if f & 8 else None
    if f & 0x10:
        r.u16()  # ratio
    name = r.cstr() if f & 0x20 else None
    if f & 0x40:
        r.u16()  # clip depth
    frame = len(tl.frames) + 1
    index = len(tl.places)
    if cid >= 0 or f & 1:
        tl.places.append((frame, depth, cid, name, mat))
        if opacity is not None:
            tl.opacity[index] = opacity
    if not f & 0x80:
        return
    if f & 0x0100:
        skip_filters(r)
    for flag in (0x0200, 0x0400, 0x2000):  # blend, cache, visible
        if f & flag:
            r.u8()
    if f & 0x4000:
        r.take(4)  # background
    records = _clip_actions(r, version)
    if index < len(tl.places):
        tl.events[index] = records
    where = "%s frame %d depth %d%s" % (place, frame, depth, "" if name is None else " " + name)
    for flags, key, block in records:
        movie.action_blocks.append(("%s clip event 0x%X" % (where, flags), block))


def _timeline(body, movie, place, version):
    tl = Timeline()
    frame = []
    for t in tag_stream(body):
        code, b = t.code, t.body
        if code == 1:  # ShowFrame
            tl.frames.append(frame)
            frame = []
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
        elif code == 43 and len(b) >= 2:  # FrameLabel
            r = Reader(b)
            tl.labels[len(tl.frames) + 1] = r.cstr()
            frame.append(t)
        else:
            frame.append(t)
    if frame:
        tl.frames.append(frame)
    return tl


def read(path):
    path = Path(path)
    data = path.read_bytes()
    if len(data) < 8:
        raise ValueError("%s: shorter than a SWF header" % path)
    sig, version = data[:3], data[3]
    if sig == b"CWS":
        import zlib
        body = zlib.decompress(data[8:])
    elif sig == b"FWS":
        body = data[8:]
    elif sig == b"ZWS":
        # the 8-byte header, the compressed length (u32), the 5 LZMA properties
        # bytes, then a raw LZMA1 stream (as swfexport.decompress)
        import lzma
        if len(data) < 17:
            raise ValueError("%s: ZWS shorter than its header" % path)
        size = struct.unpack_from("<I", data, 8)[0]
        stream = data[12:12 + size]
        if len(stream) < 5:
            raise ValueError("%s: ZWS with a compressed length of %d" % (path, size))
        props, dict_size = stream[0], struct.unpack_from("<I", stream, 1)[0]
        filters = [{"id": lzma.FILTER_LZMA1, "dict_size": max(dict_size, 4096),
                    "lc": props % 9, "lp": (props // 9) % 5, "pb": props // 45}]
        body = lzma.LZMADecompressor(format=lzma.FORMAT_RAW, filters=filters).decompress(stream[5:])
        expected = struct.unpack_from("<I", data, 4)[0]
        if expected and len(body) + 8 != expected:
            raise ValueError("%s: ZWS says %d bytes, %d decompressed" % (path, expected, len(body) + 8))
    else:
        raise ValueError("%s: %r is not read (compressed SWF: FWS, CWS or ZWS)" % (path, sig))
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
