#!/usr/bin/env python3
"""Font extraction from a SWF: the glyph outlines of DefineFont / DefineFont2 /
DefineFont3 as SVG paths and JSON, and the raw CFF data of DefineFont4.

    python tools/swffont/export_fonts.py INPUT.swf OUTDIR [--id N] [--format svg|json|both]

The SWF is read with tools/avm1/swf.py (FWS, CWS or ZWS). A glyph is a SHAPE record:
fill style 1 is implied and there are no style arrays, so only the move-to and
the edge records matter. Coordinates stay in the font's own EM square: 1024 for
DefineFont and DefineFont2, 20480 for DefineFont3 (its SHAPE coordinates are 20
times finer, SWF spec 19). y points down and the baseline is y = 0, so the
commands are SVG path data as they are.

Outputs in OUTDIR:
  summary.json    every font: name, glyph count, code table, layout
  font_<id>.json  per glyph: code, advance, bounds, path commands (json formats)
  font_<id>.svg   the glyphs in a row on the baseline (svg formats)
  font_<id>.cff   the CFF data of DefineFont4, not parsed
"""
from __future__ import annotations

import argparse
import json
import struct
import sys
from dataclasses import dataclass, field
from pathlib import Path
from xml.sax.saxutils import escape

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "avm1"))

from swf import read as read_swf  # noqa: E402

FONT_TAGS = {10: "DefineFont", 48: "DefineFont2", 75: "DefineFont3", 91: "DefineFont4"}
# the EM square of each tag, in its own units: DefineFont3 is 20 times finer
EM = {10: 1024, 48: 1024, 75: 20480}


class FontError(Exception):
    """a broken font or glyph: reported in the output, never fatal"""


class Reader:
    """a bounded byte reader: a read past the end is a FontError"""

    def __init__(self, data, at=0):
        self.data = data
        self.at = at

    def left(self):
        return len(self.data) - self.at

    def take(self, n):
        if n < 0 or self.at + n > len(self.data):
            raise FontError("wanted %d bytes at %d, %d left" % (n, self.at, self.left()))
        b = self.data[self.at:self.at + n]
        self.at += n
        return b

    def u8(self):
        return self.take(1)[0]

    def u16(self):
        return struct.unpack("<H", self.take(2))[0]

    def i16(self):
        return struct.unpack("<h", self.take(2))[0]

    def u32(self):
        return struct.unpack("<I", self.take(4))[0]


class Bits:
    """MSB-first bits over a tag body, from a byte offset, up to an end byte"""

    def __init__(self, data, at=0, end=None):
        self.data = data
        self.pos = at * 8
        self.limit = (len(data) if end is None else min(end, len(data))) * 8

    def read(self, n):
        if n < 0 or self.pos + n > self.limit:
            raise FontError("wanted %d bits at %d, %d left" % (n, self.pos, self.limit - self.pos))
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


@dataclass
class Glyph:
    index: int
    code: int = None          # from the code table (DefineFont has none)
    advance: int = None       # from the layout advance table
    bounds: dict = None       # from the layout bounds table (RECT)
    commands: list = field(default_factory=list)  # ("M", x, y) / ("L", x, y) / ("Q", cx, cy, x, y) / ("Z",)
    error: str = None


@dataclass
class Font:
    id: int
    tag: int
    name: str = ""
    em: int = None           # the EM square in its own units (outline fonts only)
    flags: dict = field(default_factory=dict)
    language: int = None
    glyphs: list = field(default_factory=list)
    layout: dict = None       # ascent, descent, leading, advances, bounds, kerning
    errors: list = field(default_factory=list)
    cff: bytes = None         # DefineFont4 only


def read_rect(r):
    """a RECT at r.at, byte-aligned at its end"""
    b = Bits(r.data, r.at)
    n = b.read(5)
    rect = {
        "xmin": b.signed(n),
        "xmax": b.signed(n),
        "ymin": b.signed(n),
        "ymax": b.signed(n),
    }
    b.align()
    r.at = b.pos >> 3
    return rect


def read_glyph_shape(data, at, end=None):
    """the path commands of a glyph SHAPE: fill style 1 is implied, no lines.

    end bounds the glyph to its own region of the tag (an empty region is an
    empty glyph, as a space is)."""
    if end is not None:
        if at == end:
            return []
        if at > end:
            raise FontError("glyph at %d after its end %d" % (at, end))
    b = Bits(data, at, end)
    fill_bits = b.read(4)
    line_bits = b.read(4)
    commands = []
    x = y = 0
    open_subpath = False
    while True:
        if b.read(1):  # an edge record
            straight = b.read(1)
            n = b.read(4) + 2
            if straight:
                if b.read(1):  # a general line
                    x += b.signed(n)
                    y += b.signed(n)
                elif b.read(1):  # vertical
                    y += b.signed(n)
                else:  # horizontal
                    x += b.signed(n)
                commands.append(("L", x, y))
            else:  # a quadratic curve: control point, then anchor
                cx, cy = x + b.signed(n), y + b.signed(n)
                x, y = cx + b.signed(n), cy + b.signed(n)
                commands.append(("Q", cx, cy, x, y))
        else:  # a style change record
            new_styles = b.read(1)
            line_style = b.read(1)
            fill1 = b.read(1)
            fill0 = b.read(1)
            move = b.read(1)
            if move:
                # absolute from the shape's origin, despite the MoveDelta name
                # (the edges are the only relative deltas)
                n = b.read(5)
                x = b.signed(n)
                y = b.signed(n)
                if open_subpath:
                    commands.append(("Z",))
                commands.append(("M", x, y))
                open_subpath = True
            if fill0:
                b.read(fill_bits)
            if fill1:
                b.read(fill_bits)
            if line_style:
                b.read(line_bits)
            if new_styles:
                raise FontError("new styles inside a glyph")
            if not (new_styles or line_style or fill1 or fill0 or move):
                break  # EndShapeRecord
    if open_subpath:
        commands.append(("Z",))
    return commands


def svg_path(commands):
    """the SVG d attribute: "M x y L x y Q cx cy x y Z ..."""
    parts = []
    for c in commands:
        if c[0] == "Z":
            parts.append("Z")
        else:
            parts.append(c[0] + " " + " ".join(str(v) for v in c[1:]))
    return " ".join(parts)


def path_bounds(commands):
    """the box of every point and control point (not the tight curve bounds)"""
    xs, ys = [], []
    for c in commands:
        if c[0] == "Z":
            continue
        for i in range(1, len(c), 2):
            xs.append(c[i])
            ys.append(c[i + 1])
    if not xs:
        return None
    return {"xmin": min(xs), "xmax": max(xs), "ymin": min(ys), "ymax": max(ys)}


def _glyph_region(offsets, i, table, shape_end):
    """the absolute (start, end) of glyph i; offsets are from `table`"""
    start = table + offsets[i]
    if shape_end is not None and start > shape_end:  # the shapes end where the code table starts
        raise FontError("offset %d starts past the code table" % offsets[i])
    if i + 1 < len(offsets):
        if offsets[i + 1] < offsets[i]:
            raise FontError("offset %d is before %d" % (offsets[i + 1], offsets[i]))
        end = table + offsets[i + 1]
        return start, end if shape_end is None else min(end, shape_end)
    if shape_end is not None:
        return start, shape_end
    return start, None  # bounded by the tag body


def _glyphs(body, table, offsets, shape_end=None):
    glyphs = []
    for i, _off in enumerate(offsets):
        glyph = Glyph(i)
        try:
            start, end = _glyph_region(offsets, i, table, shape_end)
            glyph.commands = read_glyph_shape(body, start, end)
        except FontError as e:
            glyph.error = str(e)
        glyphs.append(glyph)
    return glyphs


def parse_define_font(body):
    """DefineFont (10): an offset table and shapes, no name, code table or layout"""
    r = Reader(body)
    font = Font(0, 10, em=EM[10])
    try:
        font.id = r.u16()
    except FontError as e:
        font.errors.append("header: %s" % e)
        return font
    table = r.at
    try:
        first = r.u16()
        if first % 2:
            raise FontError("first offset %d is odd: no glyph count" % first)
        count = first // 2
        offsets = ([first] + [r.u16() for _ in range(count - 1)]) if count else []
    except FontError as e:
        font.errors.append("offset table: %s" % e)
        return font
    font.glyphs = _glyphs(body, table, offsets)
    return font


def _layout(r, count):
    lay = {
        "ascent": r.u16(),
        "descent": r.u16(),
        "leading": r.i16(),
        # 16 bits: a large one is a wide glyph, not a negative one (Submachine's "#": 34540 of 20480 to the em); only the last
        # eighth, more than 2.8 em, is taken as a small negative advance
        "advances": [a - 0x10000 if a >= 0xE000 else a for a in (r.u16() for _ in range(count))],
        "bounds": [read_rect(r) for _ in range(count)],
        "kerning": [],
    }
    for _ in range(r.u16()):
        lay["kerning"].append({"left": r.u16(), "right": r.u16(), "adjustment": r.i16()})
    return lay


def parse_define_font2(body, tag):
    """DefineFont2 (48) and DefineFont3 (75): the same fields, 20x the units"""
    r = Reader(body)
    font = Font(0, tag, em=EM[tag])
    try:
        font.id = r.u16()
        bits = r.u8()
        font.flags = {
            "layout": bool(bits & 0x80),
            "shiftJIS": bool(bits & 0x40),
            "smallText": bool(bits & 0x20),
            "ansi": bool(bits & 0x10),
            "wideOffsets": bool(bits & 0x08),
            "wideCodes": bool(bits & 0x04),
            "italic": bool(bits & 0x02),
            "bold": bool(bits & 0x01),
        }
        font.language = r.u8()
        name = r.take(r.u8())
        enc = "shift_jis" if font.flags["shiftJIS"] else "utf-8"
        font.name = name.split(b"\0")[0].decode(enc, "replace")
        count = r.u16()
    except FontError as e:
        font.errors.append("header: %s" % e)
        return font
    table = r.at
    try:
        wide = font.flags["wideOffsets"]
        offsets = [r.u32() if wide else r.u16() for _ in range(count)]
        code_offset = r.u32() if wide else r.u16()
    except FontError as e:
        font.errors.append("offset table: %s" % e)
        return font
    font.glyphs = _glyphs(body, table, offsets, table + code_offset)
    # the code table, then the layout tables after it
    wide_codes = font.flags["wideCodes"] or tag == 75
    code_size = 2 if wide_codes else 1
    try:
        cr = Reader(body, table + code_offset)
        for glyph in font.glyphs:
            glyph.code = cr.u16() if wide_codes else cr.u8()
    except FontError as e:
        font.errors.append("code table: %s" % e)
    r.at = table + code_offset + count * code_size
    if font.flags["layout"]:
        try:
            lay = _layout(r, count)
        except FontError as e:
            font.errors.append("layout: %s" % e)
        else:
            font.layout = lay
            for glyph, advance, bounds in zip(font.glyphs, lay["advances"], lay["bounds"]):
                glyph.advance = advance
                glyph.bounds = bounds
    return font


def parse_define_font4(body):
    """DefineFont4 (91): id, flags, name, then the CFF data to the tag's end"""
    r = Reader(body)
    font = Font(0, 91)
    try:
        font.id = r.u16()
        bits = r.u8()
    except FontError as e:
        font.errors.append("header: %s" % e)
        return font
    font.flags = {
        "reserved": bits >> 3,
        "hasFontData": bool(bits & 0x04),
        "italic": bool(bits & 0x02),
        "bold": bool(bits & 0x01),
    }
    rest = r.data[r.at:]
    nul = rest.find(b"\0")
    if nul < 0:
        font.name = rest.decode("utf-8", "replace")
        return font
    font.name = rest[:nul].decode("utf-8", "replace")
    if font.flags["hasFontData"]:
        font.cff = rest[nul + 1:]
        if not font.cff:
            font.cff = None
    return font


def parse_font_tag(code, body):
    if code == 10:
        return parse_define_font(body)
    if code in (48, 75):
        return parse_define_font2(body, code)
    if code == 91:
        return parse_define_font4(body)
    raise FontError("tag %d is not a font" % code)


def movie_tags(movie):
    """every tag of the movie: the root timeline and the sprite timelines"""
    for timeline in [movie.root] + list(movie.sprites.values()):
        for frame in timeline.frames:
            for tag in frame:
                yield tag


def layout_summary(font):
    if not font.layout:
        return None
    return {
        "ascent": font.layout["ascent"],
        "descent": font.layout["descent"],
        "leading": font.layout["leading"],
        "kerning_count": len(font.layout["kerning"]),
    }


def summary_entry(font):
    entry = {
        "id": font.id,
        "tag": font.tag,
        "tag_name": FONT_TAGS[font.tag],
        "name": font.name,
        "em": font.em,
        "glyph_count": len(font.glyphs),
        "code_table": [g.code for g in font.glyphs if g.code is not None],
    }
    if font.tag == 91:
        entry["cff_bytes"] = len(font.cff or b"")
        entry["note"] = "raw CFF data dumped, not parsed"
    else:
        entry["layout"] = layout_summary(font)
    if font.errors:
        entry["errors"] = font.errors
    return entry


def font_json(font):
    return {
        "id": font.id,
        "tag": font.tag,
        "tag_name": FONT_TAGS[font.tag],
        "name": font.name,
        "em": font.em,
        "flags": font.flags,
        "language": font.language,
        "glyph_count": len(font.glyphs),
        "code_table": [g.code for g in font.glyphs if g.code is not None],
        "layout": font.layout,
        "glyphs": [
            {
                "index": g.index,
                "code": g.code,
                "advance": g.advance,
                "bounds": g.bounds,
                "path_bounds": path_bounds(g.commands),
                "path": [list(c) for c in g.commands],
                "svg": svg_path(g.commands),
                "error": g.error,
            }
            for g in font.glyphs
        ],
        "errors": font.errors,
    }


def font_svg(font):
    """all glyphs in a row on the baseline, each advanced by its advance (or em/2)"""
    placed = []
    x = 0
    for glyph in font.glyphs:
        if glyph.commands:
            placed.append((x, glyph))
        x += glyph.advance if glyph.advance is not None else font.em // 2
    boxes = [(px, path_bounds(g.commands)) for px, g in placed]
    boxes = [(px, b) for px, b in boxes if b]
    if boxes:
        x0 = min(px + b["xmin"] for px, b in boxes)
        x1 = max(px + b["xmax"] for px, b in boxes)
        y0 = min(b["ymin"] for _, b in boxes)
        y1 = max(b["ymax"] for _, b in boxes)
    else:
        x0, y0, x1, y1 = 0, 0, font.em, font.em
    pad = max(1, font.em // 20)
    title = "Font %d %s" % (font.id, font.name)
    out = [
        '<?xml version="1.0" encoding="UTF-8"?>',
        '<svg xmlns="http://www.w3.org/2000/svg" viewBox="%d %d %d %d">'
        % (x0 - pad, y0 - pad, max(1, x1 - x0 + 2 * pad), max(1, y1 - y0 + 2 * pad)),
        "<title>%s</title>" % escape(title),
    ]
    for px, glyph in placed:
        out.append(
            '<g id="glyph%d" data-code="%d" transform="translate(%d,0)">'
            % (glyph.index, glyph.code or 0, px)
        )
        out.append('<path d="%s"/>' % svg_path(glyph.commands))
        out.append("</g>")
    out.append("</svg>")
    return "\n".join(out) + "\n"


def write_outputs(fonts, outdir, fmt="both", source=""):
    """the SVG/JSON/CFF files and summary.json: -> the written paths"""
    outdir = Path(outdir)
    outdir.mkdir(parents=True, exist_ok=True)
    summary = {"source": source, "fonts": []}
    files = []
    used = {}
    for font in fonts:
        n = used.get(font.id, 0)
        used[font.id] = n + 1
        stem = "font_%d" % font.id if n == 0 else "font_%d_%d" % (font.id, n + 1)
        entry = summary_entry(font)
        if font.cff is not None:
            path = outdir / (stem + ".cff")
            path.write_bytes(font.cff)
            entry["cff"] = path.name
            files.append(path)
        if fmt in ("json", "both"):
            path = outdir / (stem + ".json")
            path.write_text(json.dumps(font_json(font), indent=2), encoding="utf-8")
            entry["json"] = path.name
            files.append(path)
        if fmt in ("svg", "both") and any(g.commands for g in font.glyphs):
            path = outdir / (stem + ".svg")
            path.write_text(font_svg(font), encoding="utf-8")
            entry["svg"] = path.name
            files.append(path)
        summary["fonts"].append(entry)
    path = outdir / "summary.json"
    path.write_text(json.dumps(summary, indent=2), encoding="utf-8")
    files.append(path)
    return files


def describe(font):
    """one line for the console, with an example glyph path"""
    if font.tag == 91:
        return "font %d DefineFont4 %r: CFF %d bytes" % (font.id, font.name, len(font.cff or b""))
    line = "font %d %s %r: %d glyphs, em %d" % (
        font.id, FONT_TAGS[font.tag], font.name, len(font.glyphs), font.em)
    if font.layout:
        line += ", ascent %d descent %d leading %d" % (
            font.layout["ascent"], font.layout["descent"], font.layout["leading"])
    example = next((g for g in font.glyphs if g.commands), None)
    if example is not None:
        d = svg_path(example.commands)
        if len(d) > 120:
            d = d[:117] + "..."
        line += "\n  glyph %d code %s: %s" % (
            example.index, "U+%04X" % example.code if example.code is not None else "-", d)
    return line


def main(argv=None):
    ap = argparse.ArgumentParser(description="Extract fonts from a SWF.")
    ap.add_argument("input", help="the .swf file")
    ap.add_argument("outdir", help="where the SVG/JSON/CFF files go")
    ap.add_argument("--id", type=int, help="only this font character id")
    ap.add_argument("--format", choices=("svg", "json", "both"), default="both",
                    help="what to write (default: both)")
    args = ap.parse_args(argv)
    try:
        movie = read_swf(args.input)
    except (OSError, ValueError) as e:
        print("error: %s" % e, file=sys.stderr)
        return 1
    for where, why in movie.errors:
        print("warning: %s: %s" % (where, why), file=sys.stderr)
    fonts = []
    for tag in movie_tags(movie):
        if tag.code not in FONT_TAGS:
            continue
        try:
            font = parse_font_tag(tag.code, tag.body)
        except FontError as e:
            print("warning: tag %d at %d: %s" % (tag.code, tag.offset, e), file=sys.stderr)
            continue
        if args.id is None or font.id == args.id:
            fonts.append(font)
    if args.id is not None and not fonts:
        print("no font with id %d" % args.id, file=sys.stderr)
        return 1
    write_outputs(fonts, args.outdir, args.format, source=str(args.input))
    for font in fonts:
        print(describe(font))
        for error in font.errors:
            print("  warning: %s" % error)
    print("%d font(s) -> %s" % (len(fonts), args.outdir))
    return 0


if __name__ == "__main__":
    sys.exit(main())
