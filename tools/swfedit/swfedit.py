#!/usr/bin/env python3
"""Read, edit and write a SWF without the Free Flash Decompiler (FFDec):

    python tools/swfedit/swfedit.py INPUT.swf -o OUTPUT.swf [operations...]

tools/avm1/swf.py walks the tags (tag_stream) and reads the RECT; this file
adds the rest of the header, the writer and the edits. A tag that is not
changed is written back with its input bytes, so an unmodified FWS comes out
byte for byte the same. The background color is the SetBackgroundColor tag
(9), as the SWF format has it (there is no color in the fixed header).
"""
import argparse
import lzma
import struct
import sys
import zlib
from dataclasses import dataclass
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "avm1"))

import swf  # noqa: E402
from swf import read_rect, tag_stream  # noqa: E402

# avm1/swf.py names the tags the AS2 line cares about; these are the rest a
# writer meets (the SWF spec's names).
MORE_TAG_NAMES = {
    2: "DefineShape", 3: "FreeCharacter", 6: "DefineBits", 8: "JPEGTables",
    9: "SetBackgroundColor", 10: "DefineFont", 11: "DefineText",
    13: "DefineFontInfo", 14: "DefineSound", 15: "StartSound",
    17: "DefineButtonSound", 18: "SoundStreamHead", 19: "SoundStreamBlock",
    20: "DefineBitsLossless", 21: "DefineBitsJPEG2", 22: "DefineShape2",
    23: "DefineButtonCxform", 24: "Protect", 25: "PathsArePostScript",
    32: "DefineShape3", 33: "DefineText2",
    34: "DefineButton2", 35: "DefineBitsJPEG3", 36: "DefineBitsLossless2",
    37: "DefineEditText", 39: "DefineSprite", 41: "ProductInfo",
    45: "SoundStreamHead2", 46: "DefineMorphShape", 48: "DefineFont2",
    57: "ImportAssets", 58: "EnableDebugger", 60: "DefineVideoStream",
    61: "VideoFrame", 62: "DefineFontInfo2", 63: "DebugID",
    64: "EnableDebugger2", 65: "ScriptLimits", 66: "SetTabIndex",
    69: "FileAttributes", 71: "ImportAssets2", 72: "DoABCDeprecated",
    73: "DefineFontAlignZones", 74: "CSMTextSettings", 75: "DefineFont3",
    77: "Metadata", 78: "DefineScalingGrid", 83: "DefineShape4",
    84: "DefineMorphShape2", 86: "DefineSceneAndFrameLabelData",
    87: "DefineBinaryData", 88: "DefineFontName", 89: "StartSound2",
    90: "DefineBitsJPEG4", 91: "DefineFont4",
}
TAG_NAMES = {**swf.TAG_NAMES, **MORE_TAG_NAMES}

# tags whose body starts with the character id (u16)
CHARACTER_TAGS = frozenset({
    2, 6, 7, 10, 11, 13, 14, 17, 20, 21, 22, 23, 32, 33, 34, 35, 36, 37, 39,
    46, 48, 60, 62, 73, 74, 75, 83, 84, 87, 88, 90, 91,
})
IMAGE_TAGS = frozenset({6, 20, 21, 36})  # DefineBits, JPEG2, Lossless, Lossless2
BINARY_TAG = 87
EXPORT_TAGS = frozenset({56, 76})  # ExportAssets, SymbolClass
BACKGROUND_TAG = 9
SPRITE_TAG = 39

ZWS_PROPS = 0x5D  # lc 3, lp 0, pb 2
ZWS_DICT = 1 << 23


class EditError(Exception):
    """an operation that cannot be done (a missing id, a wrong tag kind...)"""


@dataclass
class EditTag:
    code: int
    body: bytes
    raw: bytes | None = None  # the input bytes (header + body) while unchanged


@dataclass
class Movie:
    path: Path
    signature: bytes  # FWS, CWS or ZWS
    version: int
    rect: bytes  # the RECT bytes as read (kept exactly)
    width: float
    height: float
    frame_rate: int  # the u16 as it is (8.8 fixed point)
    frame_count: int
    tags: list
    tail: bytes = b""  # bytes after the End tag


@dataclass
class Stats:
    tags: int = 0      # character tags removed
    exports: int = 0   # ExportAssets / SymbolClass entries removed
    replaced: int = 0


def tag_name(code):
    return TAG_NAMES.get(code, "Tag%d" % code)


def character_id(code, body):
    """The character id of a definition tag, or None."""
    if code in CHARACTER_TAGS and len(body) >= 2:
        return struct.unpack_from("<H", body, 0)[0]
    return None


# --- reading -------------------------------------------------------------------

def decompress(data, path="input"):
    """The body after the 8-byte header of a FWS, CWS or ZWS movie."""
    sig = data[:3]
    if sig == b"FWS":
        return data[8:]
    if sig == b"CWS":
        return zlib.decompress(data[8:])
    if sig == b"ZWS":
        # ZWS: header, compressed length (u32), 5 LZMA properties, raw LZMA1.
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
        return body
    raise ValueError("%s: %r is not a SWF (FWS, CWS or ZWS)" % (path, sig))


def read_tags(stream, where="tag stream"):
    """-> ([EditTag], the bytes after the End tag).

    tag_stream gives each tag's body offset, so the header of a tag starts
    where the one before it ended: the raw span keeps the input encoding
    (long header or not) for an unchanged tag.
    """
    tags = []
    prev = 0
    for t in tag_stream(stream):
        tags.append(EditTag(t.code, t.body, stream[prev:t.offset + len(t.body)]))
        prev = t.offset + len(t.body)
        if t.code == 0:
            return tags, stream[prev:]
    raise ValueError("%s: no End tag (truncated or not a tag stream)" % where)


def read(path):
    path = Path(path)
    data = path.read_bytes()
    if len(data) < 8:
        raise ValueError("%s: shorter than a SWF header" % path)
    signature, version = data[:3], data[3]
    body = decompress(data, path)
    try:
        width, height, at = read_rect(body, 0)
    except IndexError:
        raise ValueError("%s: the header RECT is truncated" % path)
    if at + 4 > len(body):
        raise ValueError("%s: header ends before the frame rate" % path)
    rate, count = struct.unpack_from("<HH", body, at)
    tags, tail = read_tags(body[at + 4:], str(path))
    return Movie(path, signature, version, body[:at], width, height, rate, count, tags, tail)


# --- writing -------------------------------------------------------------------

def encode_tag(code, body):
    """One tag with its length field (the long header when 63 bytes or more)."""
    if len(body) < 63:
        return struct.pack("<H", code << 6 | len(body)) + body
    return struct.pack("<HI", code << 6 | 63, len(body)) + body


def encode_tags(tags, tail=b""):
    """The tag stream, ending with the End tag (0) and then the input's tail."""
    out = bytearray()
    for t in tags:
        out += t.raw if t.raw is not None else encode_tag(t.code, t.body)
        if t.code == 0:
            return bytes(out) + tail
    out += encode_tag(0, b"")
    return bytes(out) + tail


def body_bytes(movie):
    """The movie after the 8-byte header: RECT, frame rate, frame count, tags."""
    return (movie.rect + struct.pack("<HH", movie.frame_rate, movie.frame_count)
            + encode_tags(movie.tags, movie.tail))


def compress(body, kind, version):
    """The whole file (8-byte header + body) in fws, cws or zws."""
    length = len(body) + 8
    if kind == "fws":
        return b"FWS" + bytes([version]) + struct.pack("<I", length) + body
    if kind == "cws":
        return b"CWS" + bytes([version]) + struct.pack("<I", length) + zlib.compress(body)
    if kind == "zws":
        raw = lzma.compress(body, format=lzma.FORMAT_RAW,
                            filters=[{"id": lzma.FILTER_LZMA1, "dict_size": ZWS_DICT,
                                      "lc": 3, "lp": 0, "pb": 2}])
        props = bytes([ZWS_PROPS]) + struct.pack("<I", ZWS_DICT)
        return (b"ZWS" + bytes([version]) + struct.pack("<I", length)
                + struct.pack("<I", len(props) + len(raw)) + props + raw)
    raise ValueError("unknown compression %r" % kind)


def output_kind(movie, choice):
    """fws, cws or zws: the input's own when --compress is not given."""
    if choice is None:
        return {b"FWS": "fws", b"CWS": "cws", b"ZWS": "zws"}[movie.signature]
    return "fws" if choice == "none" else choice


def save(movie, path, kind):
    """Write the movie and check that the tag stream reads back as edited."""
    data = compress(body_bytes(movie), kind, movie.version)
    again, _tail = read_tags(decompress(data, path)[len(movie.rect) + 4:], "written file")
    if [(t.code, t.body) for t in again] != [(t.code, t.body) for t in movie.tags]:
        raise RuntimeError("the written tag stream does not match the edited one")
    Path(path).write_bytes(data)
    return data


# --- operations ------------------------------------------------------------------

def filter_exports(body, cid):
    """(the ExportAssets/SymbolClass body without cid's entries, how many went),
    None when nothing changed; an empty body when no entry is left."""
    if len(body) < 2:
        raise EditError("an export tag is shorter than its entry count")
    count = struct.unpack_from("<H", body, 0)[0]
    p = 2
    kept = []
    for _ in range(count):
        if p + 2 > len(body):
            raise EditError("an export tag says %d entries, the body ends early" % count)
        eid = struct.unpack_from("<H", body, p)[0]
        p += 2
        end = body.find(b"\0", p)
        if end < 0:
            raise EditError("an export name is not terminated")
        if eid != cid:
            kept.append(body[p - 2:end + 1])
        p = end + 1
    if len(kept) == count:
        return None
    if not kept:
        return b"", count
    return struct.pack("<H", len(kept)) + b"".join(kept), count - len(kept)


def remove_id(tags, cid, stats):
    """Every tag of character cid (inside sprites too) and its export entries."""
    out = []
    for t in tags:
        if character_id(t.code, t.body) == cid:
            stats.tags += 1
            continue
        if t.code == SPRITE_TAG and len(t.body) >= 4:
            try:
                inner, tail = read_tags(t.body[4:], "sprite")
            except ValueError:
                inner = None
            if inner is not None:
                before = stats.tags + stats.exports
                new_inner = remove_id(inner, cid, stats)
                if stats.tags + stats.exports != before:
                    t.body = t.body[:4] + encode_tags(new_inner, tail)
                    t.raw = None
        elif t.code in EXPORT_TAGS:
            filtered = filter_exports(t.body, cid)
            if filtered is not None:
                new_body, n = filtered
                stats.exports += n
                if new_body:
                    t.body, t.raw = new_body, None
                else:
                    continue
        out.append(t)
    return out


def replace_in_tags(tags, match):
    """Give every tag (inside sprites too) to match; a returned body replaces
    it. -> how many changed."""
    changed = 0
    for t in tags:
        body = match(t)
        if body is not None:
            t.body, t.raw = body, None
            changed += 1
        if t.code == SPRITE_TAG and len(t.body) >= 4:
            try:
                inner, tail = read_tags(t.body[4:], "sprite")
            except ValueError:
                continue
            n = replace_in_tags(inner, match)
            if n:
                t.body = t.body[:4] + encode_tags(inner, tail)
                t.raw = None
                changed += n
    return changed


def replace_binary(tags, cid, data):
    """DefineBinaryData cid's payload (its id and reserved u32 stay)."""
    def match(t):
        if t.code != BINARY_TAG or character_id(t.code, t.body) != cid:
            return None
        if len(t.body) < 6:
            raise EditError("DefineBinaryData id %d is shorter than its id and reserved field" % cid)
        return t.body[:2] + t.body[2:6] + data

    n = replace_in_tags(tags, match)
    if not n:
        raise EditError("no DefineBinaryData with id %d" % cid)
    return n


def zlib_at(data, at):
    return (len(data) > at + 1 and data[at] & 0x0F == 8
            and ((data[at] << 8) | data[at + 1]) % 31 == 0)


def payload_note(code, data):
    """Why FILE does not look like the tag's payload, or None."""
    head = data[:8].hex() or "(empty)"
    if code == 6:  # DefineBits: a JPEG
        if data[:2] != b"\xff\xd8":
            return "DefineBits holds a JPEG; the file starts with %s" % head
    elif code == 21:  # DefineBitsJPEG2: JPEG, PNG or GIF
        if not (data[:2] == b"\xff\xd8" or data[:8] == b"\x89PNG\r\n\x1a\n" or data[:3] == b"GIF"):
            return "DefineBitsJPEG2 holds a JPEG, PNG or GIF; the file starts with %s" % head
    else:  # DefineBitsLossless(2): format, size, [palette size], zlib data
        if not any(zlib_at(data, at) for at in range(5, 8)):
            return ("DefineBitsLossless(2) holds a format, a size and a zlib stream;"
                    " no zlib header at 5..7 (starts with %s)" % head)
    return None


def replace_image(tags, cid, data):
    """The payload of DefineBits / JPEG2 / Lossless(2) cid (the id stays)."""
    def match(t):
        if t.code not in IMAGE_TAGS or character_id(t.code, t.body) != cid:
            return None
        note = payload_note(t.code, data)
        if note:
            print("swfedit: warning: id %d: %s" % (cid, note), file=sys.stderr)
        return t.body[:2] + data

    n = replace_in_tags(tags, match)
    if not n:
        raise EditError("no DefineBits / DefineBitsJPEG2 / DefineBitsLossless(2) with id %d" % cid)
    return n


def set_background(tags, rgb):
    """Set the SetBackgroundColor tag, or put one first when there is none."""
    for t in tags:
        if t.code == BACKGROUND_TAG:
            t.body, t.raw = rgb, None
            return
    tags.insert(0, EditTag(BACKGROUND_TAG, rgb))


def parse_color(text):
    s = text.strip().lstrip("#")
    if len(s) != 6:
        raise EditError("background %r is not RRGGBB" % text)
    try:
        return bytes.fromhex(s)
    except ValueError:
        raise EditError("background %r is not RRGGBB" % text)


def parse_id(text):
    try:
        return int(text)
    except ValueError:
        raise EditError("%r is not a character id" % text)


def apply_operations(movie, args):
    stats = Stats()
    for cid in args.remove_id:
        before = stats.tags + stats.exports
        movie.tags = remove_id(movie.tags, cid, stats)
        if stats.tags + stats.exports == before:
            raise EditError("id %d is not in the movie" % cid)
    for cid, file in args.replace_binary:
        stats.replaced += replace_binary(movie.tags, parse_id(cid), Path(file).read_bytes())
    for cid, file in args.replace_image:
        stats.replaced += replace_image(movie.tags, parse_id(cid), Path(file).read_bytes())
    if args.set_background is not None:
        set_background(movie.tags, parse_color(args.set_background))
    if args.set_version is not None:
        if not 0 <= args.set_version <= 255:
            raise EditError("version %d is not 0..255" % args.set_version)
        movie.version = args.set_version
    return stats


# --- listing ---------------------------------------------------------------------

def walk(tags, depth=0):
    """Every tag, and of a DefineSprite its tags, as (EditTag, depth)."""
    for t in tags:
        yield t, depth
        if t.code == SPRITE_TAG and len(t.body) >= 4:
            try:
                inner, _tail = read_tags(t.body[4:], "sprite")
            except ValueError:
                continue
            yield from walk(inner, depth + 1)


def list_movie(movie):
    print("%s %d, %gx%g, %g fps, %d frame(s), %d tags" % (
        movie.signature.decode(), movie.version, movie.width, movie.height,
        movie.frame_rate / 256.0, movie.frame_count, len(movie.tags)))
    for t, depth in walk(movie.tags):
        cid = character_id(t.code, t.body)
        print("%s%d %s%s, %d bytes" % (
            "  " * depth, t.code, tag_name(t.code),
            "" if cid is None else " id %d" % cid, len(t.body)))


# --- the command -----------------------------------------------------------------

def main(argv=None):
    ap = argparse.ArgumentParser(description="Read, edit and write a SWF (FWS, CWS or ZWS).")
    ap.add_argument("input", type=Path, help="the SWF to read")
    ap.add_argument("-o", "--output", type=Path, help="the SWF to write")
    ap.add_argument("--remove-id", type=int, action="append", default=[], metavar="N",
                    help="remove every tag of character N and its export entries")
    ap.add_argument("--replace-binary", nargs=2, action="append", default=[], metavar=("ID", "FILE"),
                    help="replace DefineBinaryData ID's payload with FILE")
    ap.add_argument("--replace-image", nargs=2, action="append", default=[], metavar=("ID", "FILE"),
                    help="replace DefineBits/JPEG2/Lossless(2) ID's payload with FILE")
    ap.add_argument("--set-background", metavar="RRGGBB", help="set the background color")
    ap.add_argument("--set-version", type=int, metavar="N", help="set the SWF version byte")
    ap.add_argument("--compress", choices=["fws", "cws", "zws", "none"],
                    help="the output compression (default: the input's; none = fws)")
    ap.add_argument("--list", action="store_true", help="list the tags and write nothing")
    args = ap.parse_args(argv)

    try:
        movie = read(args.input)
        in_count = len(movie.tags)
        stats = apply_operations(movie, args)
        if args.list:
            list_movie(movie)
            return 0
        if args.output is None:
            print("swfedit: error: give -o OUTPUT.swf (or --list)", file=sys.stderr)
            return 1
        kind = output_kind(movie, args.compress)
        data = save(movie, args.output, kind)
    except (EditError, OSError, ValueError, struct.error, zlib.error, lzma.LZMAError) as e:
        print("swfedit: error: %s" % e, file=sys.stderr)
        return 1

    if stats.tags or stats.exports:
        print("removed %d tag(s), %d export entry(ies)" % (stats.tags, stats.exports))
    if stats.replaced:
        print("replaced %d payload(s)" % stats.replaced)
    print("tags: %d -> %d" % (in_count, len(movie.tags)))
    print("wrote %s (%s, %d bytes)" % (args.output, kind.upper(), len(data)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
