"""A TrueType file from a SWF font (DefineFont2 / DefineFont3), as FFDec's `-exportembed` writes one.

port.py draws a game's fonts with PIL (FreeType): it needs the outlines, the character map, the advances and the
family name (the font's own name in the SWF, which the text fields ask for). Both formats keep outlines as
quadratic curves, so the glyphs go over point for point; only the y axis turns (down in a SWF, up in TrueType).

The units: a DefineFont3 EM is 20480 (1024 in twips), a DefineFont2 EM 1024; the file has 1024 units an EM, as
FFDec's has. Glyph 0 is an empty .notdef, the SWF's glyphs follow it. Tables: head, hhea, maxp, OS/2, hmtx, cmap
(format 4), loca, glyf, name, post (format 3, no glyph names).
"""
import math
import struct

from export_fonts import parse_define_font2

UNITS = 1024
LINE_GAP = 170          # FFDec's files all have it


def from_define_font(code, body):
    """the .ttf bytes of a DefineFont2 (48) / DefineFont3 (75) tag body"""
    font = parse_define_font2(body, code)
    if font.errors:
        raise ValueError("; ".join(font.errors))
    scale = UNITS / float(font.em)
    # (contours, advance): FFDec's first three glyphs, then the SWF's: .notdef (a hollow box: a missing character
    # shows as one), .null, and an empty one 512 wide
    box = [[(0, 683, True), (0, 0, True), (438, 0, True), (438, 683, True)],
           [(365, 610, True), (365, 73, True), (73, 73, True), (73, 610, True)]]
    glyphs = [(box, 512), ([], 0), ([], 512)]
    first = len(glyphs)
    for g in font.glyphs:
        contours = to_contours(g.commands, scale)
        if g.advance is not None:
            adv = int(round(g.advance * scale))
        else:
            # no layout table: the outline's width and 100 units, a half rounded up (FFDec's advances: Snailiad's
            # '1' 372.35 + 100 = 472, Fear Less!'s '|' 111.5 + 100 = 212)
            xs = [v for c in g.commands for v in c[1::2]]
            width = (max(xs) - min(xs)) * scale if xs else 0
            adv = math.floor(width + 100 + 0.5)
        glyphs.append((contours, adv))
    codes = {}
    for k, g in enumerate(font.glyphs, first):
        if g.code is not None and 0 <= g.code < 0xFFFF and g.code not in codes:
            codes[g.code] = k
    # A font without a space glyph: FFDec's file maps no U+0020, so FreeType (PIL) draws a text field's spaces as
    # .notdef, the hollow box. The space goes to glyph 2, FFDec's own empty glyph 512 wide; no glyph is added.
    codes.setdefault(0x20, 2)
    if font.layout:
        ascent = int(font.layout["ascent"] * scale)
        descent = int(font.layout["descent"] * scale)
    else:
        ascent, descent = 683, 171          # FFDec's numbers for a font without layout
    # the name is always "Regular" (PIL finds the font by family); the weight and style bits follow the SWF flags
    return build(font.name or "font", glyphs, codes, ascent, descent, font.flags.get("bold"),
                 font.flags.get("italic"))


def to_contours(commands, scale):
    """SWF path commands -> [[(x, y, on_curve)]] in TrueType units (y up)"""
    contours, cur = [], None

    def pt(x, y, on):
        # rounded up on the SWF's own axes, then y turns: FFDec's points, unit for unit (Snailplanes' 102.4 is
        # 103 there, LevelUp's Verdana 740.5 is 741)
        cur.append((math.ceil(x * scale), -math.ceil(y * scale), on))
    for c in commands:
        if c[0] == "M":
            if cur:
                contours.append(cur)
            cur = []
            pt(c[1], c[2], True)
        elif c[0] == "L":
            if cur is None:
                cur = []
            pt(c[1], c[2], True)
        elif c[0] == "Q":
            if cur is None:
                cur = []
            pt(c[1], c[2], False)
            pt(c[3], c[4], True)
        elif c[0] == "Z":
            if cur:
                contours.append(cur)
            cur = None
    if cur:
        contours.append(cur)
    # FFDec writes the path backwards: the contours in reverse order, each one's points reversed, the closing point
    # kept. FreeType's hinter reads the direction, so the other way round text 16 px high lands a pixel apart
    return [c[::-1] for c in reversed(contours) if len(c) >= 2]


def glyph_data(contours):
    if not contours:
        return b"", (0, 0, 0, 0)
    pts = [p for c in contours for p in c]
    xs, ys = [p[0] for p in pts], [p[1] for p in pts]
    box = (min(xs), min(ys), max(xs), max(ys))
    out = struct.pack(">hhhhh", len(contours), *box)
    end = -1
    for c in contours:
        end += len(c)
        out += struct.pack(">H", end)
    out += struct.pack(">H", 0)                     # no instructions
    out += bytes(1 if on else 0 for _x, _y, on in pts)
    px = py = 0
    xd, yd = b"", b""
    for x, y, _on in pts:
        xd += struct.pack(">h", clamp(x - px))
        yd += struct.pack(">h", clamp(y - py))
        px, py = x, y
    out += xd + yd
    if len(out) % 2:
        out += b"\0"
    return out, box


def clamp(v):
    return max(-32768, min(32767, v))


def checksum(data):
    data += b"\0" * (-len(data) % 4)
    return sum(struct.unpack(">%dI" % (len(data) // 4), data)) & 0xFFFFFFFF


def build(name, glyphs, codes, ascent, descent, bold=False, italic=False):
    n = len(glyphs)
    glyf, loca, boxes = b"", [0], []
    for contours, _adv in glyphs:
        data, box = glyph_data(contours)
        glyf += data
        loca.append(len(glyf))
        boxes.append(box if contours else None)
    real = [b for b in boxes if b]
    fbox = (min(b[0] for b in real), min(b[1] for b in real), max(b[2] for b in real),
            max(b[3] for b in real)) if real else (0, 0, 0, 0)
    max_pts = max((sum(len(c) for c in cs) for cs, _a in glyphs), default=0)
    max_cont = max((len(cs) for cs, _a in glyphs), default=0)
    advances = [a for _c, a in glyphs]
    style = (1 if bold else 0) | (2 if italic else 0)
    when = 3029529600       # 2000-01-01 in seconds since 1904: the same bytes on every export
    tables = {}
    tables["head"] = struct.pack(">IIIIHHqqhhhhHHhhh", 0x00010000, 0x00010000, 0, 0x5F0F3CF5, 0x0007, UNITS,
                                 when, when, *fbox, style, 11, 2, 0, 0)
    # the line metrics as FFDec's: hhea and the Windows ones from the outlines' box, the typographic ones from the
    # SWF layout (at most an EM); PIL places text by the hhea ascender
    typo_ascent = min(ascent, UNITS)
    typo_descent = descent
    ascent, descent = fbox[3], -fbox[1]
    tables["hhea"] = struct.pack(">IhhhHhhhhhhhhhhhH", 0x00010000, ascent, -descent, LINE_GAP, max(advances or [0]),
                                 min((b[0] for b in real), default=0), 0, max((b[2] for b in real), default=0),
                                 1, 0, 0, 0, 0, 0, 0, 0, n)
    tables["maxp"] = struct.pack(">IHHHHHHHHHHHHHH", 0x00010000, n, max_pts, max_cont, 0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0)
    # a negative advance (SI16 in the SWF) counts as 0, as in hmtx and hdmx
    avg = int(sum(max(0, a) for a in advances) / max(1, len(advances)))
    first = min(codes) if codes else 0x20
    last = max(codes) if codes else 0x20
    # OS/2 version 1: widths, weight, sub/superscript and strikeout, panose, ranges, vendor, selection, the
    # character range, the typographic and Windows metrics, code pages
    tables["OS/2"] = struct.pack(">HhHHH" + "h" * 11 + "10sIIII4sHHHhhhHHII",
                                 1, avg, 700 if bold else 400, 5, 0,
                                 UNITS // 2, UNITS // 2, 0, UNITS // 7, UNITS // 2, UNITS // 2, 0, UNITS // 2,
                                 UNITS // 20, UNITS // 4, 0,
                                 b"\0" * 10, 1, 0, 0, 0, b"FFP ",
                                 (0x01 if italic else 0) | (0x20 if bold else 0) | (0x40 if not style else 0),
                                 min(first, 0xFFFF), min(last, 0xFFFF), typo_ascent, -typo_descent, LINE_GAP,
                                 max(0, ascent), max(0, descent), 1, 0)
    hmtx = b""
    for (contours, adv), box in zip(glyphs, boxes):
        hmtx += struct.pack(">Hh", max(0, adv), box[0] if box else 0)
    tables["hmtx"] = hmtx
    tables["hdmx"] = hdmx(advances)
    tables["cmap"] = cmap4(codes)
    use_long = loca[-1] > 0x1FFFE
    tables["loca"] = b"".join(struct.pack(">I" if use_long else ">H", x if use_long else x // 2) for x in loca)
    if use_long:
        tables["head"] = tables["head"][:50] + struct.pack(">h", 1) + tables["head"][52:]
    tables["glyf"] = glyf
    tables["name"] = name_table(name, "Regular")
    tables["post"] = struct.pack(">IIhhIIIII", 0x00030000, 0, -UNITS // 10, UNITS // 20, 0, 0, 0, 0, 0)
    return assemble(tables)


# the sizes of FFDec's hdmx table: FreeType takes a glyph's pixel advance from it at these sizes, so without it
# text 16 or 24 pixels high is laid out a pixel apart from FFDec's file
HDMX_SIZES = (11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 27, 29, 32, 33, 37, 42, 46, 50, 54, 58, 67, 75,
              83, 92, 100)


def hdmx(advances):
    """pixel advances, round(advance * size / em): FFDec's widths (all 52635 of the six games' fonts, 2026-12-10)"""
    size = 2 + len(advances)
    size += -size % 4
    out = struct.pack(">HhI", 0, len(HDMX_SIZES), size)
    for ppem in HDMX_SIZES:
        # a negative advance (the SWF stores SI16) is 0 here, as in hmtx
        widths = [min(255, max(0, math.floor(a * ppem / float(UNITS) + 0.5))) for a in advances]
        rec = struct.pack(">BB", ppem, max(widths or [0])) + bytes(widths)
        out += rec + b"\0" * (size - len(rec))
    return out


def cmap4(codes):
    items = sorted(codes.items())
    segs = [(c, c, g - c) for c, g in items] + [(0xFFFF, 0xFFFF, 1)]
    count = len(segs)
    search = 1
    while search * 2 <= count:
        search *= 2
    sub = struct.pack(">HHHHHHH", 4, 0, 0, count * 2, search * 2, search.bit_length() - 1, count * 2 - search * 2)
    sub += b"".join(struct.pack(">H", e) for _s, e, _d in segs) + b"\0\0"
    sub += b"".join(struct.pack(">H", s) for s, _e, _d in segs)
    sub += b"".join(struct.pack(">H", d & 0xFFFF) for _s, _e, d in segs)
    sub += b"\0\0" * count
    sub = sub[:2] + struct.pack(">H", len(sub)) + sub[4:]
    return struct.pack(">HHHHI", 0, 1, 3, 1, 12) + sub


def name_table(family, sub):
    ps = "".join(ch for ch in family if ch.isalnum() or ch in "-_") or "font"
    records = [(1, family), (2, sub), (3, "%s %s" % (family, sub)), (4, family if sub == "Regular" else
               "%s %s" % (family, sub)), (6, ps)]
    strings, recs = b"", b""
    for nid, text in records:
        data = text.encode("utf-16-be")
        recs += struct.pack(">HHHHHH", 3, 1, 0x409, nid, len(data), len(strings))
        strings += data
    return struct.pack(">HHH", 0, len(records), 6 + 12 * len(records)) + recs + strings


def assemble(tables):
    tags = sorted(tables)
    n = len(tags)
    search = 1
    while search * 2 <= n:
        search *= 2
    head = struct.pack(">IHHHH", 0x00010000, n, search * 16, search.bit_length() - 1, n * 16 - search * 16)
    offset = 12 + 16 * n
    directory, body = b"", b""
    for tag in tags:
        data = tables[tag]
        directory += struct.pack(">4sIII", tag.encode("latin-1"), checksum(data), offset + len(body), len(data))
        body += data + b"\0" * (-len(data) % 4)
    out = bytearray(head + directory + body)
    # head.checkSumAdjustment: the whole file sums to 0xB1B0AFBA
    pos = 12 + 16 * n
    for tag in tags:
        if tag == "head":
            break
        pos += len(tables[tag]) + (-len(tables[tag]) % 4)
    total = checksum(bytes(out))
    struct.pack_into(">I", out, pos + 8, (0xB1B0AFBA - total) & 0xFFFFFFFF)
    return bytes(out)
