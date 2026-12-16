#!/usr/bin/env python3
"""The SWF inside a Flash projector (a game sold as one .exe, such as Lume), without running it:

    python tools/projector/extract_swf.py GAME.exe OUT.swf [--fws]
    python tools/projector/extract_swf.py GAME.exe --list

A projector is the Flash Player with the game's SWF after it. Adobe's Windows projectors end
with eight bytes: 0xFA123456 and the SWF's length (both little endian); the classic Mac ones
(a PEF file that starts with "Joy!") end with the length and then 0xFA123456 (both big
endian). The SWF is the bytes just before them. That is read first. A wrapper that is not Adobe's (or a file cut short)
has no such end: then the file is searched for every FWS or CWS header whose movie reads
whole (a CWS inflates to exactly the length its header says, the tags run to an End tag at
the end of the body), and the largest is taken: the player itself holds small SWFs of its
own. --list prints every one found.

The SWF is written as it is in the file (FWS, CWS or ZWS); --fws writes it uncompressed.
Nothing in the file is run. Python 3 standard library only.
"""
import argparse
import hashlib
import lzma
import struct
import sys
import zlib
from pathlib import Path

MAGIC = 0xFA123456
MAX_SIZE = 512 << 20  # the largest movie taken: a header saying more is not a SWF


class Found:
    def __init__(self, offset, data, body, how):
        self.offset = offset
        self.data = data  # the SWF's bytes, as they are in the file
        self.body = body  # after the 8-byte header, uncompressed
        self.how = how  # "trailer" or "search"

    @property
    def signature(self):
        return self.data[:3].decode("ascii")

    @property
    def version(self):
        return self.data[3]

    def fws(self):
        return b"FWS" + self.data[3:4] + struct.pack("<I", len(self.body) + 8) + self.body

    def summary(self):
        width, height, rate, frames = header_values(self.body)
        return {"offset": self.offset, "bytes": len(self.data), "signature": self.signature, "version": self.version,
                "found_by": self.how, "stage": [width, height], "frame_rate": rate, "frames": frames,
                "sha256": hashlib.sha256(self.data).hexdigest()}


def header_values(body):
    """(width, height in pixels, frame rate, frame count) of a movie body; raises when too short."""
    n = body[0] >> 3
    bits = 5 + 4 * n
    end = (bits + 7) // 8
    if len(body) < end + 4:
        raise ValueError("shorter than its header")
    v = int.from_bytes(body[:end], "big") >> (end * 8 - bits)
    mask = (1 << n) - 1

    def field(i):  # the i-th of xmin, xmax, ymin, ymax, signed n bits
        x = (v >> (n * (3 - i))) & mask
        return x - (1 << n) if n and x >> (n - 1) else x

    rate, frames = struct.unpack_from("<HH", body, end)
    return (field(1) - field(0)) / 20.0, (field(3) - field(2)) / 20.0, rate / 256.0, frames


def tags_end(body):
    """Does the tag stream of the movie body run to an End tag at its end (only zero bytes may follow)?"""
    try:
        width, height, _rate, _frames = header_values(body)
    except (ValueError, IndexError, struct.error):
        return False
    if not (0 < width <= 20000 and 0 < height <= 20000):
        return False
    n = body[0] >> 3
    p = (5 + 4 * n + 7) // 8 + 4
    while p + 2 <= len(body):
        code_len = struct.unpack_from("<H", body, p)[0]
        p += 2
        size = code_len & 63
        if size == 63:
            if p + 4 > len(body):
                return False
            size = struct.unpack_from("<I", body, p)[0]
            p += 4
        if p + size > len(body):
            return False
        p += size
        if code_len >> 6 == 0:
            return not body[p:].strip(b"\0")
    return False


def read_at(data, pos, length=None):
    """The SWF that starts at pos, as Found, or None when no whole movie is there. length: the trailer's."""
    sig = data[pos:pos + 3]
    if sig not in (b"FWS", b"CWS", b"ZWS") or len(data) < pos + 8:
        return None
    version = data[pos + 3]
    size = struct.unpack_from("<I", data, pos + 4)[0]
    if not (1 <= version <= 60 and 21 <= size <= MAX_SIZE):
        return None
    end = len(data) if length is None else pos + length
    view = memoryview(data)  # no copy of the rest of the file for each place tried
    if sig == b"FWS":
        if pos + size > end:
            return None
        body = data[pos + 8:pos + size]
        used = size
    elif sig == b"CWS":
        d = zlib.decompressobj()
        try:
            body = d.decompress(view[pos + 8:end], size - 8)
        except zlib.error:
            return None
        if not d.eof or len(body) != size - 8:
            return None
        used = end - pos - len(d.unused_data)
    else:
        # ZWS: the compressed length (u32), 5 LZMA properties bytes, raw LZMA1 data. Writers disagree on what
        # the compressed length counts, so the movie's own end is only known from a trailer.
        if length is None or len(data) < pos + 17:
            return None
        props, dict_size = data[pos + 12], struct.unpack_from("<I", data, pos + 13)[0]
        if props >= 9 * 5 * 5:
            return None
        filters = [{"id": lzma.FILTER_LZMA1, "dict_size": max(dict_size, 4096),
                    "lc": props % 9, "lp": (props // 9) % 5, "pb": props // 45}]
        try:
            body = lzma.LZMADecompressor(format=lzma.FORMAT_RAW, filters=filters).decompress(
                view[pos + 17:end], size - 8)
        except lzma.LZMAError:
            return None
        if len(body) != size - 8:
            return None
        used = length
    if length is not None and used != length:
        return None
    if not tags_end(body):
        return None
    return Found(pos, data[pos:pos + used], body, "trailer" if length is not None else "search")


def from_trailer(data):
    """The SWF an Adobe projector's last eight bytes point to, or None: magic, length little endian
    (Windows) or length, magic big endian (classic Mac)."""
    if len(data) < 16:
        return None
    body = data[:len(data) - 8]
    for magic, length in (struct.unpack_from("<II", data, len(data) - 8),
                          struct.unpack_from(">II", data, len(data) - 8)[::-1]):
        start = len(body) - length
        if magic == MAGIC and start >= 0:
            found = read_at(body, start, length)
            if found is not None:
                return found
    return None


def search(data):
    """Every whole FWS or CWS movie in the file, in the order of their offsets."""
    found = []
    for sig in (b"FWS", b"CWS"):
        pos = data.find(sig)
        while pos >= 0:
            f = read_at(data, pos)
            if f is not None:
                found.append(f)
            pos = data.find(sig, pos + 1)
    found.sort(key=lambda f: f.offset)
    # a movie inside a larger one (a SWF that embeds an uncompressed SWF) is not a candidate of its own
    outer = [f for f in found if not any(g is not f and g.offset < f.offset < g.offset + len(g.data) for g in found)]
    return outer


def find(data):
    """-> (the game's SWF or None, every SWF found)."""
    trailer = from_trailer(data)
    others = search(data)
    if trailer is not None:
        return trailer, [trailer] + [f for f in others if f.offset != trailer.offset]
    if not others:
        return None, []
    return max(others, key=lambda f: len(f.body)), others


def main(argv=None):
    ap = argparse.ArgumentParser(description="The SWF inside a Flash projector (.exe or another wrapper).")
    ap.add_argument("projector", type=Path, help="the projector file")
    ap.add_argument("out", type=Path, nargs="?", help="where to write the SWF")
    ap.add_argument("--fws", action="store_true", help="write the SWF uncompressed (FWS)")
    ap.add_argument("--list", action="store_true", help="print every SWF found, write nothing")
    args = ap.parse_args(argv)
    if not args.list and args.out is None:
        ap.error("give OUT.swf, or --list")
    data = args.projector.read_bytes()
    best, every = find(data)
    if args.list:
        for f in every:
            s = f.summary()
            print("%s at %d: %s version %d, %d bytes, %gx%g, %g fps, %d frames%s" % (
                s["found_by"], s["offset"], s["signature"], s["version"], s["bytes"], s["stage"][0], s["stage"][1],
                s["frame_rate"], s["frames"], "  <- the game" if f is best else ""))
        return 0 if every else 1
    if best is None:
        print("%s: no SWF found (no projector trailer, no whole FWS or CWS movie)" % args.projector, file=sys.stderr)
        return 1
    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_bytes(best.fws() if args.fws else best.data)
    s = best.summary()
    print("%s: %s version %d at %d (%s), %d bytes, %gx%g, %g fps, %d frames -> %s" % (
        args.projector, s["signature"], s["version"], s["offset"], s["found_by"], s["bytes"], s["stage"][0],
        s["stage"][1], s["frame_rate"], s["frames"], args.out))
    if len(every) > 1:
        print("  %d other SWFs in the file (--list)" % (len(every) - 1))
    return 0


if __name__ == "__main__":
    sys.exit(main())
