#!/usr/bin/env python3
"""The timeline of a SWF for the game's own program: what its sprites, buttons and text fields are made of.

    python tools/swftimeline/export_timeline.py INPUT.swf OUTDIR

OUTDIR/timeline.bin holds every character the root timeline or a SymbolClass sprite reaches; OUTDIR/<id>.argb is
the picture of a shape, a placed bitmap or a static text. tools/port.py assets runs it for port.json "timeline";
the program reads it with flash.display.SwfTimeline (tools/as2c/lib). The format is in README.md here.

Stdlib only; the SWF is read with tools/swfdraw and tools/swffont.
"""
import collections
import concurrent.futures
import dataclasses
import hashlib
import json
import math
import os
import re
import struct
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
for folder in ("swfdraw", "swffont", "avm1", "as2c"):
    sys.path.insert(0, str(HERE.parent / folder))

from dataclasses import replace  # noqa: E402
import swf as swf_reader  # noqa: E402
import morph  # noqa: E402
import display  # noqa: E402
import draw  # noqa: E402
import movie  # noqa: E402
import output  # noqa: E402
import raster  # noqa: E402
import shape as shapes  # noqa: E402
import video  # noqa: E402
from export_fonts import parse_font_tag  # noqa: E402
from parse import section_name  # noqa: E402
from swf import tag_stream  # noqa: E402
from swfread import Cursor, apply, read_matrix, read_rect  # noqa: E402

MAGIC = b"SWTL"
VERSION = 2  # 2: a sprite's frame holds what it changed (frames()); 1 held every placement of every frame
NOTHING, PICTURE, SPRITE, BUTTON, EDITTEXT, TILED, VIDEO = range(7)
# a picture's last byte: what Flash made of the character (StaticText, MorphShape), or FORM_HIT: a shape that is never seen and
# is there for the mouse, its picture only says where it is
FORM_SHAPE, FORM_TEXT, FORM_MORPH, FORM_HIT = 0, 1, 2, 3
# or FORM_AREA, also after a paged picture's cells: where the pointer is on the shape, when its picture does not say it (hit_area)
FORM_AREA = 4
AREA_SIDE = 256  # at most so many cells wide or high
FONT_TAGS = (10, 48, 75)
HALF_AREA = 96 * 1024  # prefilter large stage pictures before their first upload
LARGE_AREA = 1024 * 512  # any export: larger ones are tiles too, as is a side over 1024, which no texture of the console has
# (Monster Evolution's grounds are 5400x1687: 9 MB in one block, and 40 MB read in one frame, 2026-12-22)
TILE_AREA = 256 * 256  # compact: a larger picture is tiles, so no block is over 256 KB (at 64 MB Lume had 12 MB free and no 440 KB hole)
MAX_SCALE = 3.0  # a picture is drawn at the largest scale it is placed with, at least 1, at most this (a small shape: closeup_scale)
SCREEN_AREA = 256 * 256  # ADAPTATION: a picture of more pixels has only those the 3DS's screen can show (screen_scale)


class TimelineError(ValueError):
    pass


def field_name(name, renamed=None):
    """the property an instance name is bound to: as the translator names it (parse.py section_name), or as
    tools/as3export wrote it in the sources (renamed: its names.json, symbols.new_names)"""
    if renamed and name in renamed:
        return renamed[name]
    return name if re.fullmatch(r"[A-Za-z_$][\w$]*", name) else section_name(name)


def utf(text):
    """as ByteArray.readUTF takes it"""
    data = text.encode("utf-8")
    if len(data) > 0xFFFF:  # cut at a character's start: half a character is not UTF-8
        data = data[:0xFFFF].decode("utf-8", "ignore").encode("utf-8")
    return struct.pack(">H", len(data)) + data


def scene_list(body):
    """[(first frame, name)] of a DefineSceneAndFrameLabelData, frames counted from 1; what is cut short is left out"""
    at, out = 0, []

    def number():  # EncodedU32: 7 bits a byte, the low ones first
        nonlocal at
        value = shift = 0
        while True:
            b = body[at]
            at += 1
            value |= (b & 0x7F) << shift
            shift += 7
            if b < 0x80 or shift > 28:
                return value
    try:
        for _ in range(number()):
            first = number()
            end = body.index(b"\0", at)
            out.append((first + 1, body[at:end].decode("utf-8", "replace")))
            at = end + 1
    except (IndexError, ValueError):
        pass
    return sorted(out, key=lambda s: s[0])


def sound_info(body, at):
    """a SOUNDINFO of a tag's body -> ((flags, loops), the byte after it): flags 1 stop the sound, 2 not while it is
    playing (SyncStop, SyncNoMultiple); loops: how often it plays (1: once)"""
    info = body[at]
    at += 1 + (4 if info & 1 else 0) + (4 if info & 2 else 0)
    loops = 1
    if info & 4:
        loops = struct.unpack_from("<H", body, at)[0] if len(body) >= at + 2 else 1
        at += 2
    if info & 8 and at < len(body):  # the envelope: its points, 8 bytes each
        at += 1 + 8 * body[at]
    return ((1 if info & 0x20 else 0) | (2 if info & 0x10 else 0), max(1, loops)), at


def button_sounds(body):
    """a DefineButtonSound -> (the button's id, [(sound id, flags, loops) or None] for the pointer leaving the button,
    coming onto it, pressing it and letting it go on it); what is cut short is left out"""
    bid, at, out = struct.unpack_from("<H", body, 0)[0], 2, [None] * 4
    for i in range(4):
        if at + 2 > len(body):
            break
        sid = struct.unpack_from("<H", body, at)[0]
        at += 2
        if sid:
            if at >= len(body):
                break
            how, at = sound_info(body, at)
            out[i] = (sid, *how)
    return bid, out


class Swf:
    def __init__(self, path, pictures=True):
        self.path = path
        self.m = movie.read_movie(path, pictures)
        self.samples = {cid: (cid, 0) for cid in self.m.morphshapes}
        self.videos = {}   # id -> video.swfvideo.Stream
        self.video_ids = {}  # id -> the id of its frame 0; frame n is n after it
        self.jumps = {}    # video id -> the frames shown that do not follow the one before
        self.fonts = {}   # id -> export_fonts.Font
        self.texts = {}   # id -> (code, body) of DefineText / DefineText2
        self.edits = {}   # id -> body of DefineEditText
        self.classes = {}  # id -> SymbolClass name
        self.exports = {}  # id -> ExportAssets name
        self.scenes = []   # (first frame, name) of the main timeline's scenes: DefineSceneAndFrameLabelData
        self.sounds = {}   # id -> (format, rate, is16, channels, sample_count, raw) of DefineSound
        self.button_sounds = {}  # button id -> button_sounds() of its DefineButtonSound
        self.errors = []   # malformed tags read past: export() warns about each
        self.placing = {}  # placements that could not be read (states): the same, at the end
        data = Path(path).read_bytes()
        body = movie.decompress(data)
        c = Cursor(body)
        read_rect(c)
        self.rate = c.u16() / 256.0
        c.u16()
        self._read_videos(body[c.pos >> 3:])
        self.poses = {}
        if self.samples or self.videos:
            reader = swf_reader.read(path)
            self.poses = swf_reader.morph_pictures(reader, self.samples, self.video_ids)
            for tl in [reader.root, *reader.sprites.values()] if self.videos else []:
                last = {}
                for i, vid, ratio in swf_reader.morph_changes(tl, set(self.videos)):
                    depth = tl.places[i][1]
                    if last.get(depth) != (vid, ratio - 1):
                        self.jumps.setdefault(vid, set()).add(ratio)
                    last[depth] = vid, ratio
        for t in tag_stream(body[c.pos >> 3:]):
            if t.code in FONT_TAGS:
                font = parse_font_tag(t.code, t.body)
                self.fonts[font.id] = font
            elif t.code in (13, 62):
                font_info(self.fonts, t.code, t.body)
            elif t.code in (11, 33, 37) and len(t.body) < 2:
                self.errors.append("tag %d of %d bytes has no character id: left out" % (t.code, len(t.body)))
            elif t.code in (11, 33):
                self.texts[struct.unpack_from("<H", t.body, 0)[0]] = (t.code, t.body)
            elif t.code == 37:
                self.edits[struct.unpack_from("<H", t.body, 0)[0]] = t.body
            elif t.code == 86:
                self.scenes = scene_list(t.body)
            elif t.code == 14 and len(t.body) >= 7:  # DefineSound: id, format (4 bits) rate (2) 16 bit (1) stereo (1), samples
                sid, how, scount = struct.unpack_from("<HBI", t.body, 0)
                rate = (5512, 11025, 22050, 44100)[(how >> 2) & 3]
                is16 = bool((how >> 1) & 1)
                channels = 2 if (how & 1) else 1
                self.sounds[sid] = (how >> 4, rate, is16, channels, scount, t.body[7:])
            elif t.code == 17 and len(t.body) >= 2:
                bid, heard = button_sounds(t.body)
                self.button_sounds[bid] = heard
            elif t.code in (56, 76):  # ExportAssets / SymbolClass: a cut tag keeps the names read before the cut
                names = self.exports if t.code == 56 else self.classes
                cur = Cursor(t.body)
                try:
                    for _ in range(cur.u16()):
                        cid = cur.u16()
                        names[cid] = cur.cstr()
                except EOFError as e:
                    self.errors.append("tag %d is cut short (%s): the names after it are left out" % (t.code, e))

    def _read_videos(self, body):
        """the streams, then their frames, which can lie inside sprites"""
        frames = []
        for t in tag_stream(body):
            if t.code == 60 and len(t.body) >= 10:
                s = video.swfvideo.read_stream(t.body)
                self.videos[s.cid] = s
            elif t.code == 61:
                frames.append(t.body)
            elif t.code == 39 and len(t.body) >= 4:
                frames += [u.body for u in tag_stream(t.body[4:]) if u.code == 61]
        for b in frames if self.videos else ():
            if len(b) >= 4:
                sid, num, packet = video.swfvideo.read_frame(b)
                if sid in self.videos:
                    video.swfvideo.add_frame(self.videos[sid], num, packet)

    # ---- timelines

    def frames_of(self, char):
        return self.m.root if char == 0 else self.m.sprites[char]

    def states(self, char):
        """[[display.Placed]]: the display list of each frame of a sprite (0: the root)"""
        errors = []
        for items in display.states(self.frames_of(char), errors):
            if self.poses:
                items = [replace(it, char=self.poses.get((it.char, it.ratio or 0), it.char))
                         if it.char in self.m.morphshapes or it.char in self.videos else it for it in items]
            yield items
        self.placing.update(("sprite %d %s" % (char, e), None) for e in errors)

    def labels(self, char):
        out = []
        for n, tags in enumerate(self.frames_of(char), 1):
            for t in tags:
                if t.code == 43:
                    out.append((n, t.body.split(b"\0")[0].decode("utf-8", "replace")))
        return out

    def sound_events(self, char):
        """[(frame, sound id, flags, loops)] the StartSound tags of a sprite's frames (sound_info)"""
        out = []
        for n, tags in enumerate(self.frames_of(char), 1):
            for t in tags:
                if t.code != 15 or len(t.body) < 3:
                    continue
                out.append((n, struct.unpack_from("<H", t.body, 0)[0], *sound_info(t.body, 2)[0]))
        return out

    def stream(self, char):
        """(first frame, MP3 data) of the sound streamed by a sprite's frames (SoundStreamBlock), or None"""
        codec, first, chunks = None, 0, []
        for n, tags in enumerate(self.frames_of(char), 1):
            for t in tags:
                if t.code in (18, 45) and len(t.body) >= 4:
                    codec = (t.body[1] >> 4) & 0xF
                elif t.code == 19 and codec == 2 and len(t.body) > 4:
                    first = first or n
                    chunks.append(t.body[4:])
        return (first, b"".join(chunks)) if chunks else None


    def button_states(self, char):
        """[up, over, down, hit]: each the [display.Placed] of that state"""
        out = []
        for bit in (1, 2, 4, 8):
            looks = self.m.button_looks.get(char, {})
            recs = sorted(((*r, *looks.get(i, ((), 0))) for i, r in enumerate(self.m.buttons[char]) if r[0] & bit), key=lambda r: r[2])
            over = self.m.button_cx.get(char, display.IDENTITY_CX)  # DefineButtonCxform
            out.append([display.Placed(ch, depth, matrix, display.combine_cx(over, cx), placed_frame=1, filters=filters, blend=blend)
                        for _s, ch, depth, matrix, cx, filters, blend in recs])
        return out

    # ---- what is reached, and how large

    def linked(self):
        """the characters the code can make by itself: `new Symbol()`, attachMovie"""
        return [cid for cid in self.m.exports if cid in self.m.sprites or cid in self.m.buttons]

    def cameras(self):
        """the sprites whose code makes their parent larger until they fill the stage: the virtual camera of drawn films, a frame of
        the stage's size that lies over the scene, not seen. No placement says how large the scene becomes: The Prowlies at the River
        is seen at 4.9 times its size, from pictures made for once (2026-12-25)"""
        out = set()
        for cid, frames_ in self.m.sprites.items():
            code = b"".join(t.body for tags in frames_ for t in tags if t.code == 12)
            if all(name + b"\0" in code for name in (b"_parent", b"_visible")) and (b"_xscale\0" in code or b"matrix\0" in code):
                out.add(cid)
        named = {name: cid for cid, name in self.classes.items() if cid in self.m.sprites}
        if named:
            sys.path.insert(0, str(HERE.parent / "abcdump"))
            import abcdump
            for block in abcdump.abc_blocks(self.path):
                if block.error:
                    continue
                try:
                    abc = abcdump.parse(block.data)
                except Exception:  # (a block that cannot be read: its classes are no cameras)
                    continue
                for i, inst in enumerate(abc.instances):
                    cid = named.get(abc.multiname(inst.name).replace("::", "."))
                    if cid is None:
                        continue
                    said = set()
                    for m in [inst.init] + [t.method for t in inst.traits if t.method is not None]:
                        body = abc.methods[m].body
                        for ins in abcdump.disassemble(abc.bodies[body].code)[0] if body is not None else ():
                            said.update(abc.multiname(v).split("::")[-1] for k, v in ins.operands if k == "multiname")
                    if {"parent", "visible"} <= said and ({"matrix", "invert"} <= said or "scaleX" in said):
                        out.add(cid)
        return out

    def reach(self):
        """{character id: the largest scale it is placed with} from the root, the linked sprites and the linked buttons"""
        best, self.places = {}, {}
        cameras = self.cameras()
        todo = [(0, 1.0)] + [(cid, 1.0) for cid in self.linked()]
        while todo:
            char, scale = todo.pop()
            if char in best and scale <= best[char] * 1.01:
                continue
            best[char] = max(scale, best.get(char, 0.0))
            if char == 0 or char in self.m.sprites:
                lists = self.states(char)
            elif char in self.m.buttons:
                lists = self.button_states(char)
            else:
                continue
            largest = {}
            for items in lists:
                near = 1.0  # how much larger a camera among them makes them all
                for it in items if cameras else ():
                    if it.char in cameras:
                        near = max(near, 1 / max(0.02, math.hypot(*it.matrix[:2])))
                for it in items:
                    a, b, c, d = it.matrix[:4]
                    size = min(64.0, scale * near * max(math.hypot(a, b), math.hypot(c, d)))
                    if it.char not in largest or size > largest[it.char]:
                        largest[it.char] = size
                    self.places.setdefault(char, set()).add((it.char, bool(it.clip_depth)))
            todo.extend(largest.items())
        return best

    def only_masks(self):
        """after reach(): the characters that are placed as a mask or inside one, and nowhere else"""
        seen, todo = set(), [0] + self.linked()
        while todo:
            char = todo.pop()
            if char not in seen:
                seen.add(char)
                todo.extend(c for c, masks in self.places.get(char, ()) if not masks)
        return {c for placed in self.places.values() for c, _masks in placed} - seen


# ---- pictures

def shape_picture(swf, char, scale, ss=4):
    """-> (x, y, width, height, RGBA) of a shape or bitmap: x, y its top left corner in the character's space"""
    m = swf.m
    if char in m.shapes:
        x0, _x1, y0, _y1 = m.shapes[char].bounds
        x, y = x0 / 20.0, y0 / 20.0
    else:
        x = y = 0.0
    w, h, rgba = draw.render(m, char, 0, scale, ss=ss)
    return x, y, w, h, rgba


def only_for_the_mouse(shape):
    """the shape with full colours when all its fills are painted with alpha 0 (Flash shows nothing, but the pointer is on
    it), else None"""
    paints = [p for path in shape.paths for p in (path.fill, path.line) if p is not None]
    if not any(path.fill for path in shape.paths) or any(p.kind != "solid" or p.color[3] for p in paints):
        return None
    full = lambda p: p and dataclasses.replace(p, color=(*p.color[:3], 255))
    return dataclasses.replace(shape, paths=[dataclasses.replace(p, fill=full(p.fill), line=full(p.line)) for p in shape.paths])


def all_filled(shape):
    solid = lambda p: p and shapes.Paint("solid")
    return dataclasses.replace(shape, paths=[dataclasses.replace(p, fill=solid(p.fill), line=solid(p.line)) for p in shape.paths])


def box_of(shape):
    """the upright rectangle that all a shape's fills are, in pixels -> f32 left, top, right, bottom, else b"". What a mask of it cuts
    (Flash: neither a colour nor a line counts there): its picture tells it only at some scales, by its edges"""
    filled = [path for path in shape.paths if path.fill is not None]
    if len(filled) != 1 or len(filled[0].contours) != 1:
        return b""
    points = [tuple(p) for p in filled[0].contours[0]]
    if len(points) > 1 and points[0] == points[-1]:
        points.pop()
    # (a point in the middle of a side is none of its corners)
    corners = [p for i, p in enumerate(points) for a, b in [(points[i - 1], points[(i + 1) % len(points)])]
               if not (a[0] == p[0] == b[0] or a[1] == p[1] == b[1])]
    xs, ys = {x for x, _ in corners}, {y for _, y in corners}
    if len(corners) != 4 or len(set(corners)) != 4 or len(xs) != 2 or len(ys) != 2 or corners[0][0] == corners[2][0] or corners[0][1] == corners[2][1]:
        return b""
    return struct.pack(">4f", min(xs) / 20, min(ys) / 20, max(xs) / 20, max(ys) / 20)


def hit_area(shape, bitmaps, scale):
    """FORM_AREA and where the shape is filled, or b"" when that is where its picture has a pixel. Flash's pointer and
    hitTestPoint(shapeFlag = true) ask whether a point is in a fill, whatever its colour: the clear parts of a bitmap or a
    gradient count. -> f32 cells a pixel, u16 cells across and down, u8 1: all of them, or 0 and a bit for each"""
    def clear(paint):
        if paint is None:
            return False
        if paint.kind == "bitmap":
            bitmap = bitmaps.get(paint.bitmap)
            return bitmap is not None and 0 in bitmap.rgba[3::4]
        if paint.gradient is not None:
            return any(stop[4] == 0 for stop in paint.gradient.stops)
        return paint.color[3] == 0
    if not any(clear(p) for path in shape.paths for p in (path.fill, path.line)):
        return b""
    x0, x1, y0, y1 = shape.bounds
    side = max(1, x1 - x0, y1 - y0) / 20
    scale = min(1.0, scale, AREA_SIDE / side)
    filled = all_filled(shape)

    class Only:
        shapes = {shape.id: filled}
    w, h, rgba = draw.render(Only, shape.id, 0, scale, ss=1)
    alpha = rgba[3::4]
    inner = [alpha[y * w + 1:(y + 1) * w - 1] for y in range(1, h - 1)] or [alpha]  # (a border cell can be cut)
    head = struct.pack(">BfHH", FORM_AREA, scale, w, h)
    if all(0 not in row for row in inner):
        return head + b"\x01"
    return head + b"\x00" + alpha_mask_bytes(rgba)


def flatten(commands, matrix, factor, origin):
    """a glyph's path commands -> closed polygons in twips, placed: point * factor + origin, then the text matrix"""
    ox, oy = origin

    def at(x, y):
        return apply(matrix, ox + x * factor, oy + y * factor)

    polys, cur, last = [], [], (0, 0)
    for c in commands:
        if c[0] == "M":
            if len(cur) > 2:
                polys.append(cur)
            cur = [at(c[1], c[2])]
            last = (c[1], c[2])
        elif c[0] == "L":
            cur.append(at(c[1], c[2]))
            last = (c[1], c[2])
        elif c[0] == "Q":
            for i in range(1, 7):
                t = i / 6.0
                u = 1 - t
                cur.append(at(u * u * last[0] + 2 * u * t * c[1] + t * t * c[3],
                              u * u * last[1] + 2 * u * t * c[2] + t * t * c[4]))
            last = (c[3], c[4])
    if len(cur) > 2:
        polys.append(cur)
    return polys


def read_text(swf, char):
    """DefineText(2) -> (bounds in twips (xmin, xmax, ymin, ymax), [(polygons in twips, RGBA)])"""
    code, body = swf.texts[char]
    c = Cursor(body)
    c.u16()
    bounds = read_rect(c)
    c.align()
    matrix = read_matrix(c)
    c.align()
    glyph_bits, advance_bits = c.u8(), c.u8()
    font, colour, x, y, height = None, (0, 0, 0, 255), 0.0, 0.0, 0.0
    out = []
    while True:
        flags = c.u8()
        if flags == 0:
            break
        font_id = c.u16() if flags & 0x08 else None
        if flags & 0x04:
            rgb = tuple(c.take(4 if code == 33 else 3))
            colour = rgb if code == 33 else rgb + (255,)
        if flags & 0x01:
            x = float(signed16(c.u16()))
        if flags & 0x02:
            y = float(signed16(c.u16()))
        if flags & 0x08:
            height = float(c.u16())
            font = swf.fonts.get(font_id)
        polys = []
        for _ in range(c.u8()):
            index = c.bits(glyph_bits)
            advance = c.signed(advance_bits)
            if font is not None and font.em and index < len(font.glyphs):
                polys += flatten(font.glyphs[index].commands, matrix, height / font.em, (x, y))
            x += advance
        c.align()
        if polys:
            out.append((polys, colour))
    return bounds, out


def signed16(v):
    return v - 0x10000 if v & 0x8000 else v


def font_info(fonts, code, body):
    """DefineFontInfo (13) or DefineFontInfo2 (62): the character code of each glyph of a DefineFont
    (DefineFont2 and 3 hold their own codes)"""
    if len(body) < 4:
        return
    font = fonts.get(struct.unpack_from("<H", body, 0)[0])
    at = 3 + body[2]  # past the name
    if font is None or at >= len(body):
        return
    wide = body[at] & 0x01
    at += 2 if code == 62 else 1  # DefineFontInfo2: a language code after the flags
    if len(body) - at < len(font.glyphs) * (2 if wide else 1):
        return
    for glyph in font.glyphs:
        glyph.code = struct.unpack_from("<H", body, at)[0] if wide else body[at]
        at += 2 if wide else 1


def text_string(swf, char):
    """the characters of a static text (StaticText.text), as its fonts' code tables give them"""
    code, body = swf.texts[char]
    c = Cursor(body)
    c.u16()
    read_rect(c)
    c.align()
    read_matrix(c)
    c.align()
    glyph_bits, advance_bits = c.u8(), c.u8()
    font, out = None, []
    while True:
        flags = c.u8()
        if flags == 0:
            break
        font_id = c.u16() if flags & 0x08 else None
        if flags & 0x04:
            c.take(4 if code == 33 else 3)
        if flags & 0x01:
            c.u16()
        if flags & 0x02:
            if out:
                out.append("\n")  # a record on a new line
            c.u16()
        if flags & 0x08:
            c.u16()
            font = swf.fonts.get(font_id)
        for _ in range(c.u8()):
            index = c.bits(glyph_bits)
            c.signed(advance_bits)
            g = font.glyphs[index] if font is not None and index < len(font.glyphs) else None
            if g is not None and g.code:
                out.append(chr(g.code))
        c.align()
    return "".join(out)


def text_picture(swf, char, scale):
    """-> (x, y, width, height, RGBA) of a static text, or None when it has nothing to draw"""
    (xmin, xmax, ymin, ymax), runs = read_text(swf, char)
    s = scale / 20.0
    w, h = int(math.ceil((xmax - xmin) * s - 1e-9)), int(math.ceil((ymax - ymin) * s - 1e-9))
    if not runs or w < 1 or h < 1:
        return None
    layers = [raster.Layer([[((px - xmin) * s, (py - ymin) * s) for px, py in poly] for poly in polys],
                           raster.Solid(colour), nonzero=False)
              for polys, colour in runs]
    return xmin / 20.0, ymin / 20.0, w, h, raster.render(w, h, layers, ss=4)


# ---- records

def edit_record(swf, char):
    """DefineEditText as the program takes it (README.md type 4)"""
    c = Cursor(swf.edits[char])
    c.u16()
    xmin, xmax, ymin, ymax = read_rect(c)
    c.align()
    flags, more = c.u8(), c.u8()
    font_id = c.u16() if flags & 0x01 else None
    if more & 0x80:
        c.cstr()  # a font class
    height = c.u16() if (flags & 0x01 or more & 0x80) else 240
    colour = (0, 0, 0, 255)
    if flags & 0x04:
        colour = tuple(c.take(4))
    if flags & 0x02:
        c.u16()  # max length
    align, leading = 0, 0
    if more & 0x20:
        align = c.u8()
        c.u16()
        c.u16()
        c.u16()
        leading = signed16(c.u16())
    c.cstr()  # the variable name
    text = c.cstr() if flags & 0x80 else ""
    font = swf.fonts.get(font_id)
    bits = 0
    for bit, on in ((1, flags & 0x20), (2, flags & 0x40), (4, flags & 0x10), (8, not more & 0x10), (16, more & 0x02),
                    (32, more & 0x01), (64, more & 0x08), (128, font is not None and font.flags.get("bold")),
                    (256, font is not None and font.flags.get("italic")), (512, flags & 0x08)):
        if on:
            bits |= bit
    r, g, b, a = colour
    return (struct.pack(">4f", xmin / 20.0, ymin / 20.0, (xmax - xmin) / 20.0, (ymax - ymin) / 20.0)
            + utf(font.name.rstrip("\0") if font is not None else "")
            + struct.pack(">fIBHf", height / 20.0, (a << 24) | (r << 16) | (g << 8) | b, align, bits, leading / 20.0)
            + utf(text))


def entries(items, base=0, renamed=None):
    """[display.Placed] -> the records of one frame or button state; base: added to every character id (bases);
    renamed: field_name"""
    out = struct.pack(">H", len(items))
    for it in items:
        a, b, c, d, tx, ty = it.matrix
        rm, gm, bm, am, ra, ga, ba, aa = it.cxform
        plain = (rm, gm, bm, am) == (1, 1, 1, 1) and (ra, ga, ba, aa) == (0, 0, 0, 0)
        flags = (0 if plain else 1) | (2 if it.name else 0) | (4 if it.clip_depth else 0) | (8 if it.blend > 1 else 0) | (0 if it.visible else 16) | (32 if it.filters else 0)
        out += struct.pack(">3H6fB", it.depth, it.char + base, it.placed_frame, a, b, c, d, tx / 20.0, ty / 20.0, flags)
        if flags & 1:
            out += struct.pack(">8f", rm, gm, bm, am, ra, ga, ba, aa)
        if flags & 2:
            out += utf(it.name) + utf(field_name(it.name, renamed))
        if flags & 4:
            out += struct.pack(">H", it.clip_depth)
        if flags & 8:
            out += struct.pack(">B", it.blend)
        if flags & 32:
            out += filter_record(it.filters)
    return out


def filter_record(filters):
    """[swf.Filter] as the program takes them (README.md, flags & 32)"""
    out = struct.pack(">B", len(filters))
    for f in filters:
        out += struct.pack(">5B", f.kind, f.quality, f.flags, len(f.colors), len(f.numbers))
        out += b"".join(struct.pack(">IfB", rgb, alpha, ratio) for rgb, alpha, ratio in f.colors)
        out += struct.pack(">%df" % len(f.numbers), *f.numbers)
    return out


def _same(a, b):
    """two placements of one depth that the program need not tell apart"""
    return (a.char, a.placed_frame, tuple(a.matrix), tuple(a.cxform), a.name, a.clip_depth, a.blend, a.visible, a.filters) == \
           (b.char, b.placed_frame, tuple(b.matrix), tuple(b.cxform), b.name, b.clip_depth, b.blend, b.visible, b.filters)


def frames(states, base=0, renamed=None):
    """a sprite's frames, each as what it places or changes since the frame before (the first: everything), then
    the depths it takes away: u16 count, entries, u16 count, u16 depths. Written whole, GROW CUBE's cube (1029
    frames of up to 820 placements, 2621 of them new or moved) was 835 000 places and 38 MB in the program."""
    out, before = [], {}
    for items in states:
        now = {it.depth: it for it in items}
        changed = [it for it in items if it.depth not in before or
                   (before[it.depth] is not it and not _same(before[it.depth], it))]
        taken = sorted(d for d in before if d not in now)
        out.append(entries(changed, base, renamed) + struct.pack(">H", len(taken)) + b"".join(struct.pack(">H", d) for d in taken))
        before = now
    return out


STREAM = 4  # a sound event's flag: the timeline's own streamed sound, `stream_<timeline id>.mp3`, begins on this frame
RAW_NATIVE, ADPCM, MP3, RAW_LE = 0, 1, 2, 3  # DefineSound format numbers (format 0 and 3 are little-endian here)
_ADPCM_STEPS = (
    7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66,
    73, 80, 88, 97, 107, 118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449,
    494, 544, 598, 658, 724, 796, 876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272,
    2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493,
    10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767,
)
_ADPCM_INDEX_TABLES = {
    2: (-1, 2),
    3: (-1, -1, 2, 4),
    4: (-1, -1, -1, -1, 2, 4, 6, 8),
    5: (-1, -1, -1, -1, -1, -1, -1, -1, 1, 2, 4, 6, 8, 10, 13, 16),
}


def wav_bytes(pcm, rate, channels, bits=16):
    """Wrap raw PCM frames in a standard 44-byte RIFF/WAVE header."""
    # the header holds the rate and the byte rate (rate * bytes per frame) as 32-bit fields
    if channels not in (1, 2) or bits not in (8, 16) or not 0 < rate * channels * (bits // 8) <= 0xFFFFFFFF:
        raise ValueError("a WAV of %r channels, %r bits, %r Hz is not written" % (channels, bits, rate))
    block_align = channels * (bits // 8)
    byte_rate = rate * block_align
    riff_size = 36 + len(pcm)
    return (b"RIFF" + struct.pack("<I", riff_size) + b"WAVEfmt "
            + struct.pack("<IHHIIHH", 16, 1, channels, rate, byte_rate, block_align, bits)
            + b"data" + struct.pack("<I", len(pcm)) + pcm)


def decode_swf_adpcm(data, channels, sample_count):
    """Decode SWF SoundADPCMSoundData (2..5 bit IMA ADPCM, 4096-sample blocks) -> 16-bit LE PCM."""
    if not data or channels not in (1, 2) or sample_count <= 0:
        return b""
    total_bits = len(data) * 8
    bit_pos = 0

    def read_bits(n):
        nonlocal bit_pos
        if bit_pos + n > total_bits:
            return None
        val = 0
        rem = n
        while rem > 0:
            byte_off = bit_pos >> 3
            shift = bit_pos & 7
            take = min(rem, 8 - shift)
            chunk = (data[byte_off] >> (8 - shift - take)) & ((1 << take) - 1)
            val = (val << take) | chunk
            bit_pos += take
            rem -= take
        return val

    cs = read_bits(2)
    if cs is None:
        return b""
    n_bits = cs + 2
    idx_table = _ADPCM_INDEX_TABLES[n_bits]
    sign_mask = 1 << (n_bits - 1)
    mag_mask = sign_mask - 1
    out = bytearray()
    produced = 0
    while produced < sample_count:
        samples = [0] * channels
        indices = [0] * channels
        ok = True
        for ch in range(channels):
            s = read_bits(16)
            idx = read_bits(6)
            if s is None or idx is None:
                ok = False
                break
            if s >= 32768:
                s -= 65536
            samples[ch] = s
            indices[ch] = min(88, idx)
        if not ok:
            break
        for ch in range(channels):
            out.extend(struct.pack("<h", samples[ch]))
        produced += 1
        for _ in range(4095):
            if produced >= sample_count:
                break
            done = False
            for ch in range(channels):
                code = read_bits(n_bits)
                if code is None:
                    done = True
                    break
                step = _ADPCM_STEPS[indices[ch]]
                delta = code & mag_mask
                diff = step >> (n_bits - 1)
                for bit in range(n_bits - 1):
                    if delta & (1 << bit):
                        diff += step >> (n_bits - 2 - bit)
                s = samples[ch] - diff if (code & sign_mask) else samples[ch] + diff
                if s > 32767:
                    s = 32767
                elif s < -32768:
                    s = -32768
                samples[ch] = s
                indices[ch] = max(0, min(88, indices[ch] + idx_table[delta]))
            if done:
                break
            for ch in range(channels):
                out.extend(struct.pack("<h", samples[ch]))
            produced += 1
    return bytes(out)


def sound_events(swf, char, used, warn, base=0):
    """a sprite's StartSound events as the file has them: u16 count, then u16 frame, u16 sound, u8 flags, u16 loops.
    Supports MP3, ADPCM, and PCM; the numbers of those used are added to `used`."""
    events = []
    for frame, sid, flags, loops in swf.sound_events(char):
        if not carried(swf, sid, used, warn):
            continue
        events.append(struct.pack(">HHBH", frame, sid + base, flags, min(loops, 0xFFFF)))
    stream = swf.stream(char)
    if stream is not None:
        events.append(struct.pack(">HHBH", stream[0], char + base, STREAM, 1))
    return struct.pack(">H", len(events)) + b"".join(events)


def carried(swf, sid, used, warn):
    """is this sound one the game can play? Then it is added to `used`"""
    if sid not in swf.sounds:
        return False  # a sound the SWF does not define
    fmt = swf.sounds[sid][0]
    if fmt not in (RAW_NATIVE, ADPCM, MP3, RAW_LE):
        warn("  [warn] timeline: sound %d codec (%d) is not carried over" % (sid, fmt))
        return False
    used.add(sid)
    return True


def button_sound_record(swf, char, used, warn, base=0):
    """a button's sounds as the file has them: four times u16 sound (0: none), u8 flags, u16 loops; b"" without any"""
    heard = [s if s is not None and carried(swf, s[0], used, warn) else None for s in swf.button_sounds.get(char, ())]
    if not any(heard):
        return b""
    return b"".join(struct.pack(">HBH", s[0] + base, s[1], min(s[2], 0xFFFF)) if s else bytes(5) for s in heard)


def alpha_mask_bytes(rgba):
    """Pack alpha != 0 as 1 bit per pixel, contiguous across rows, LSB first (matches NativePicture_alphaMask)."""
    if len(rgba) % 4 != 0:
        raise ValueError("alpha_mask_bytes: %d bytes is not RGBA-aligned" % len(rgba))
    alpha = rgba[3::4]
    n = len(alpha)
    out = bytearray((n + 7) // 8)
    for i in range(0, n, 8):
        byte = 0
        for j in range(min(8, n - i)):
            if alpha[i + j]:
                byte |= 1 << j
        out[i >> 3] = byte
    return bytes(out)


def half_rgba(w, h, rgba):
    """TileTexels_mean, including its repeated last row and column and straight alpha."""
    sw, sh = (w + 1) // 2, (h + 1) // 2
    np = output.np
    if np is not None:
        pixels = np.frombuffer(rgba, dtype=np.uint8).reshape(h, w, 4)
        if w % 2 or h % 2:
            pixels = np.pad(pixels, ((0, h % 2), (0, w % 2), (0, 0)), mode="edge")
        block = pixels.reshape(sh, 2, sw, 2, 4).astype(np.uint32)
        alpha = block[..., 3:]
        total = alpha.sum((1, 3), dtype=np.uint32)
        rgb = (alpha * block[..., :3]).sum((1, 3), dtype=np.uint32)
        pic = np.empty((sh, sw, 4), dtype=np.uint8)
        pic[..., :3] = (rgb + total // 2) // np.maximum(1, total)
        pic[..., 3:] = (total + 2) // 4
        return sw, sh, pic.tobytes()
    pic = bytearray()
    for y in range(0, h, 2):
        for x in range(0, w, 2):
            i = (y * w + x) * 4
            dx, dy = 4 if x + 1 < w else 0, w * 4 if y + 1 < h else 0
            group = (i, i + dx, i + dy, i + dx + dy)
            total = sum(rgba[j + 3] for j in group)
            for c in range(3):
                pic.append((sum(rgba[j + c] * rgba[j + 3] for j in group) + total // 2) // max(1, total))
            pic.append((total + 2) // 4)
    return sw, sh, bytes(pic)


def quarter_rgba(w, h, rgba):
    """Two alpha-weighted box reductions. Pad to a full group of four so the
    placement stays at the original top left with exactly four times the scale."""
    from PIL import Image
    src = Image.frombytes("RGBA", (w, h), bytes(rgba))
    if (w | h) & 3:
        padded = Image.new("RGBA", ((w + 3) & ~3, (h + 3) & ~3))
        padded.paste(src)
        src = padded
    for _ in range(2):
        src = src.resize((src.width // 2, src.height // 2), Image.Resampling.BOX)
    return src.width, src.height, src.tobytes()


def tile_region(w, h, rgba):
    """Keep only the painted part of a page. None represents a transparent page."""
    if w <= 0 or h <= 0 or len(rgba) != w * h * 4:
        raise ValueError("tile_region: %r x %r with %d bytes" % (w, h, len(rgba)))
    alpha = rgba[3::4]
    used = alpha.strip(b"\0")
    if not used:
        return None
    top = (len(alpha) - len(alpha.lstrip(b"\0"))) // w
    bottom = (len(alpha.rstrip(b"\0")) - 1) // w + 1
    left, right = w, 0
    for y in range(top, bottom):
        row = alpha[y * w:(y + 1) * w]
        left = min(left, w - len(row.lstrip(b"\0")))
        right = max(right, len(row.rstrip(b"\0")))
    # A transparent border keeps the filtered edge from bleeding into adjacent pixels.
    left, top = max(0, left - 1), max(0, top - 1)
    right, bottom = min(w, right + 1), min(h, bottom + 1)
    pixels = b"".join(rgba[(y * w + left) * 4:(y * w + right) * 4] for y in range(top, bottom))
    return left, top, right - left, bottom - top, pixels


def last_id(swf):
    """the highest character id of a SWF, with those of the morph poses and video frames that are given ids of their own"""
    m = swf.m
    videos = [base + swf.videos[cid].declared for cid, base in swf.video_ids.items()]
    return max([0, *swf.reach(), *swf.samples, *m.shapes, *m.sprites, *m.bitmaps, *m.buttons, *swf.sounds, *swf.classes,
                *swf.edits, *swf.texts, *swf.fonts, *videos])


def bases(paths):
    """The SWFs a game embeds in its code and loads with Loader.loadBytes share timeline.bin with the game's own (paths[0]):
    [(path, what is added to its character ids)]. The document of each is the character `base`."""
    out, at = [], 0
    for path in paths:
        out.append((Path(path), at))
        at += last_id(Swf(path)) + 1
    if at > 0xFFFF:
        raise ValueError("%d characters in the game's SWFs together: at most 65535" % at)
    return out


STUB_TAG = 1022  # a tag number no SWF has


def stub(swf_path, base):
    """What stands in the game's files for an embedded SWF that was translated with it: a SWF of the same header (version, stage,
    frame rate, frame count) whose one tag says which character its document is (Loader.as loadBytes)"""
    raw = Path(swf_path).read_bytes()
    body = movie.decompress(raw)
    c = Cursor(body)
    read_rect(c)
    c.u16()
    c.u16()
    rest = body[:c.pos >> 3] + struct.pack("<H2s", STUB_TAG << 6 | 4, b"FP") + struct.pack(">H", base) + bytes(2)
    return b"FWS" + raw[3:4] + struct.pack("<I", 8 + len(rest)) + rest


def screen_scale(swf, char, scale, reached, fit):
    """the scale of a picture that is larger than SCREEN_AREA at `scale`: the largest it is placed with (`reached`; at least
    half, the code may enlarge it) times `fit`, the pixels of the screen for one of the stage.
    Alter's ground, 2024x1446 pixels, is placed at 0.75 on a stage of 700x500: 12 MB for 230 thousand pixels seen"""
    if char in swf.m.shapes:
        left, right, top, bottom = swf.m.shapes[char].bounds
        area = (right - left) * (bottom - top) / 400.0
    else:
        area = swf.m.bitmaps[char].width * swf.m.bitmaps[char].height
    if area * scale * scale <= SCREEN_AREA:
        return scale
    return min(scale, max(0.5, reached) * fit)


def closeup_scale(swf, char, scale, reached, fit):
    """the scale of a small shape that is placed far larger than MAX_SCALE: the pixels the screen shows of it, not over SCREEN_AREA (nor 512 wide).
    A face of 15 pixels at 25 times its size filled the screen from 45 of them ("The Prowlies at the River", 2026-12-25).
    A bitmap has no more detail than its own pixels"""
    shape = swf.m.shapes.get(char)
    if shape is None or reached * fit <= scale or any(p is not None and p.kind == "bitmap" for path in shape.paths for p in (path.fill, path.line)):
        return scale
    left, right, top, bottom = shape.bounds
    area = (right - left) * (bottom - top) / 400.0
    return max(scale, min(reached * fit, math.sqrt(SCREEN_AREA / max(1e-9, area)), 10240 / max(1, right - left, bottom - top)))


def drawable(swf, char, scale):
    """ADAPTATION: the scale at which tools/swfdraw still draws it: a backdrop placed far larger than the stage would be 10554x15382
    pixels, and was left out (the film "Prowlies at the River")"""
    if char in swf.m.shapes:
        left, right, top, bottom = swf.m.shapes[char].bounds
        w, h = (right - left) / 20.0, (bottom - top) / 20.0
    else:
        w, h = swf.m.bitmaps[char].width, swf.m.bitmaps[char].height
    # (w s + 1) (h s + 1) = MAX_PIXELS: a pixel begun is a whole one
    a, b = max(1e-9, w * h), w + h
    return min(scale, (draw.MAX_SIDE - 1) / max(1.0, w, h), (math.sqrt(b * b + 4 * a * (draw.MAX_PIXELS - 1)) - b) / (2 * a))


def _key(*what):
    """the tools and what they are asked: another key, another result"""
    h = hashlib.sha256(repr(what).encode())
    for folder in ("swftimeline", "swfdraw", "swffont", "swfexport", "video", "."):
        for f in sorted((HERE.parent / folder).glob("*.py")) if folder != "." else [HERE.parent / "argb_squares.py", HERE.parent / "avm1" / "swf.py"]:
            if not f.name.startswith("test_"):
                h.update(f.name.encode() + f.read_bytes())
    return h


def export_once(book, swf_path, out_dir, warn=print, sounds_dir=None, more=(), **how):
    """export(), or nothing when the SWFs, the tools and the answers are those of the last time and its files are all there.
    book: the file that remembers"""
    book = Path(book)
    h = _key(str(out_dir), str(sounds_dir), [base for _path, base in more], sorted((k, repr(sorted(v)) if isinstance(v, (set, frozenset)) else repr(v)) for k, v in how.items()))
    for path in [swf_path, *(path for path, _base in more)]:
        h.update(Path(path).read_bytes())
    key = h.hexdigest()

    def files():
        out = {}
        for folder in [out_dir] + ([sounds_dir] if sounds_dir is not None else []):
            out.update((str(f), hashlib.sha256(f.read_bytes()).hexdigest()) for f in sorted(Path(folder).glob("*"))
                       if f.is_file() and (folder is out_dir or re.fullmatch(r"(stream_)?\d+\.(mp3|wav)", f.name)))
        return out
    try:
        last = json.loads(book.read_text(encoding="utf-8"))
    except (OSError, ValueError):
        last = {}
    if last.get("key") == key and last.get("files") == files():
        for line in last["said"]:
            warn(line)
        return last["count"]
    said = []

    def tell(line):
        said.append(line)
        warn(line)
    count = export(swf_path, out_dir, tell, sounds_dir, more=more, **how)
    book.parent.mkdir(parents=True, exist_ok=True)
    book.write_text(json.dumps({"key": key, "count": count, "said": said, "files": files()}), encoding="utf-8")
    return count


def export(swf_path, out_dir, warn=print, sounds_dir=None, compact=False, whole=(), more=(), renamed=None, screen=(400, 240)):
    """writes out_dir/timeline.bin and its pictures; -> {"sprites": n, "pictures": n, ...}. With sounds_dir the
    MP3 of every sound a frame starts is written there as <sound id>.mp3 (tools/port.py makes them .dsp).
    whole: the characters that stay one picture in a compact export (a language has its own copy of them).
    more: [(path, base)] the SWFs embedded in the game's code (bases)
    renamed: {base: {a name in that SWF: its name in the sources}} (field_name)
    screen: the pixels the stage is shown in (screen_scale)"""
    out_dir = Path(out_dir)
    out_dir.mkdir(parents=True, exist_ok=True)
    written = set()  # the names of this run's pictures and videos
    records, count = [], {"sprites": 0, "buttons": 0, "texts": 0, "pictures": 0, "skipped": 0, "sounds": 0}
    stage = None
    for path, base in [(swf_path, 0), *more]:
        size = export_movie(path, base, out_dir, records, count, written, warn, sounds_dir, compact, whole,
                            (renamed or {}).get(base), screen, stage)
        stage = stage or size
    # what an earlier run wrote and this one did not (a picture that is tiles now) goes: it stayed in the game's package
    for old in out_dir.iterdir():
        if old.name not in written and re.fullmatch(r"\d+(_\d+)?\.(argb|mask|vid)|\d+_h(_\d+)?\.argb", old.name):
            old.unlink()
    (out_dir / "timeline.bin").write_bytes(MAGIC + struct.pack(">BHHH", VERSION, *stage, len(records)) + b"".join(records))
    return count


def prepared(swf_path, base, out_dir, compact, whole, renamed, screen, stage):
    """a SWF read, and what character() needs of it"""
    swf = Swf(swf_path)
    m = swf.m
    reached = swf.reach()
    # Materialize only the pose being rasterized. A move retains the original sprite and transform.
    poses = swf.samples
    for cid, (char, _) in poses.items():
        if cid in reached:
            reached.setdefault(char, reached[cid])
    # a video's frames are ids of their own in the timelines: one record says which
    for cid, first in swf.video_ids.items():
        shown = [k for k in reached if first <= k < first + swf.videos[cid].declared]
        if shown:
            reached[cid] = 1.0
        for k in shown:
            del reached[k]
    # a vector mask is all or nothing in Flash: where it is filled, whatever its colour. The renderer uses its picture's alpha
    for char in swf.only_masks():
        if char in m.shapes:
            m.shapes[char] = all_filled(m.shapes[char])
    shown_in = stage or (m.width, m.height)
    # (the whole stage is seen: platform/flash/flash_port.c Flash_fit. The larger of the two gave Waterlollies, 720x595, twice the pixels)
    fit = min(screen[0] / max(1, shown_in[0]), screen[1] / max(1, shown_in[1]))
    return swf, reached, fit, base, Path(out_dir), compact, whole, renamed


def character(job, char):
    """one character: its files are written -> (its record, {what it is: 1}, names of the files, sounds that it starts, warnings)"""
    swf, reached, fit, base, out_dir, compact, whole, renamed = job
    m, poses = swf.m, swf.samples
    count, written, used, said = collections.Counter(), set(), set(), []
    warn = said.append
    cid = char + base  # its number in the game's files
    kind, data = NOTHING, b""
    # ADAPTATION: large AVM1 libraries can opt into smaller textures for the handheld.
    scale = 1.0 if compact else min(MAX_SCALE, max(1.0, reached[char]))
    try:
        if char == 0 or char in m.sprites:
            labels = swf.labels(char)
            changes = frames(swf.states(char), base, renamed) or frames([[]])
            data = struct.pack(">HH", len(changes), len(labels))
            data += b"".join(struct.pack(">H", n) + utf(name) for n, name in labels)
            data += b"".join(changes)
            data += sound_events(swf, char, used, warn, base)
            if char == 0:
                scenes = [s for s in swf.scenes if s[0] <= len(changes)]
                if len(scenes) > 1 and scenes[0][0] == 1:
                    data += struct.pack(">H", len(scenes)) + b"".join(struct.pack(">H", n) + utf(name) for n, name in scenes)
            kind = SPRITE
            count["sprites"] += 1
        elif char in m.buttons:
            data = b"".join(entries(items, base, renamed) for items in swf.button_states(char))
            data += button_sound_record(swf, char, used, warn, base)
            kind = BUTTON
            count["buttons"] += 1
        elif char in swf.videos:
            stream = swf.videos[char]
            written.add("%d.vid" % cid)
            (out_dir / ("%d.vid" % cid)).write_bytes(
                video.convert(stream, swf.rate, (m.width, m.height), sorted(swf.jumps.get(char, ()))))
            data = struct.pack(">4H", swf.video_ids[char] + base, stream.declared, stream.width, stream.height)
            kind = VIDEO
            count["videos"] = count.get("videos", 0) + 1
        elif char in swf.edits:
            data = edit_record(swf, char)
            kind = EDITTEXT
            count["texts"] += 1
        else:
            picture, form = None, b""
            if char in swf.texts:
                picture = text_picture(swf, char, scale)
                form = struct.pack(">B", FORM_TEXT) + utf(text_string(swf, char))
            elif char in poses:
                form = struct.pack(">B", FORM_MORPH)
                source, ratio = poses[char]
                shape = morph.interpolate(*m.morphshapes[source], ratio)
                x0, x1, y0, y1 = shape.bounds
                if compact:
                    # ADAPTATION: bound the 3DS texture and storage cost of a whole sequence.
                    scale = min(scale, 384 / max(1, (x1 - x0) / 20, (y1 - y0) / 20),
                                math.sqrt(16384 / max(1, (x1 - x0) * (y1 - y0) / 400)))
                m.shapes[char] = shape
                try:
                    picture = shape_picture(swf, char, scale, 1 if compact else 4)
                finally:
                    del m.shapes[char]
            elif char in m.shapes and only_for_the_mouse(m.shapes[char]):
                form = struct.pack(">B", FORM_HIT)
                shape = m.shapes[char]
                x0, x1, y0, y1 = shape.bounds
                scale = min(1.0, 512 / max(1, (x1 - x0) / 20, (y1 - y0) / 20))
                m.shapes[char] = only_for_the_mouse(shape)
                try:
                    picture = shape_picture(swf, char, scale, 1)
                finally:
                    m.shapes[char] = shape
            elif char in m.shapes or char in m.bitmaps:
                if compact:
                    # ADAPTATION: large scenery is paged, with a cap on export
                    # size for extreme SWF bounds. Keep the same scale on both axes.
                    if char in m.shapes:
                        left, right, top, bottom = m.shapes[char].bounds
                        width, height = (right - left) / 20.0, (bottom - top) / 20.0
                    else:
                        bitmap = m.bitmaps[char]
                        width, height = bitmap.width, bitmap.height
                    scale = min(1.0, 3072 / max(1, width, height),
                                math.sqrt(2097152 / max(1, width * height)))
                elif cid not in whole:
                    scale = closeup_scale(swf, char, screen_scale(swf, char, scale, reached[char], fit), reached[char], fit)
                scale = drawable(swf, char, scale)
                picture = shape_picture(swf, char, scale, 1 if compact else 4)
                if char in m.shapes:
                    form = hit_area(m.shapes[char], m.bitmaps, scale)
                    box = box_of(m.shapes[char])
                    form = (form or struct.pack(">B", FORM_SHAPE)) + box if box else form
                elif 0 in picture[4][3::4]:  # a placed bitmap: Flash makes a filled rectangle of it
                    form = struct.pack(">BfHHB", FORM_AREA, scale, picture[2], picture[3], 1)
            else:
                raise TimelineError(m.unsupported.get(char, "not in the SWF"))
            if picture is not None:
                x, y, w, h, rgba = picture
                data = struct.pack(">3f", x, y, scale)
                large = (w > 512 or h > 512 or w * h > TILE_AREA) if compact else (w > 1024 or h > 1024 or w * h > LARGE_AREA)
                if large and cid not in whole and form != struct.pack(">B", FORM_HIT):
                    kind = TILED
                    data += struct.pack(">HH", w, h)
                    regions = bytearray()
                    index = 0
                    for row in range(0, h, 256):
                        th = min(256, h - row)
                        for col in range(0, w, 256):
                            tw = min(256, w - col)
                            tile = b"".join(rgba[a:a + tw * 4] for a in
                                            range((row * w + col) * 4, ((row + th) * w + col) * 4, w * 4))
                            region = tile_region(tw, th, tile)
                            mask_dst = out_dir / ("%d_%d.mask" % (cid, index))
                            if region is None:
                                regions.extend(bytes(6))
                                if mask_dst.exists():
                                    mask_dst.unlink()
                            else:
                                dx, dy, rw, rh, pixels = region
                                regions.extend(struct.pack(">BBHH", dx, dy, rw, rh))
                                dst = out_dir / ("%d_%d.argb" % (cid, index))
                                dst.write_bytes(output.argb_bytes(rw, rh, pixels))
                                written.update((dst.name, mask_dst.name))
                                mask_dst.write_bytes(alpha_mask_bytes(pixels))
                            index += 1
                    # The original pages are still used for detail, masks and pixel access.
                    # Keep the overview within one hardware texture and skip sparse maps.
                    # Empty cells have no original page to reduce. Charging their entire area
                    # forced the GPU to resample many occupied pages on the same zoom frame.
                    occupied = sum(regions[i:i + 2] != bytes(2) for i in range(2, len(regions), 6))
                    page_pixels = min(w * h, occupied * 256 * 256)
                    if (w * h >= 4 * TILE_AREA and max(w, h) <= 4096 and page_pixels <= 6 * 1024 * 1024
                            and occupied >= max(8, index // 2)):
                        small = out_dir / ("%d.argb" % cid)
                        quarter = quarter_rgba(w, h, rgba)
                        small.write_bytes(output.argb_bytes(*quarter))
                        written.add(small.name)
                        flags = 128 | 32
                        # A zoom would otherwise switch from the overview to many full
                        # pages in one frame. Four adjacent cells share a half-scale page.
                        page = 0
                        for y in range(0, h, 512):
                            bh = min(512, h - y)
                            for x in range(0, w, 512):
                                bw = min(512, w - x)
                                block = b"".join(rgba[a:a + bw * 4] for a in
                                                 range((y * w + x) * 4, ((y + bh) * w + x) * 4, w * 4))
                                dst = out_dir / ("%d_h_%d.argb" % (cid, page))
                                dst.write_bytes(output.argb_bytes(*half_rgba(bw, bh, block)))
                                written.add(dst.name)
                                page += 1
                        if quarter[0] * quarter[1] >= HALF_AREA:
                            companion = out_dir / ("%d_h.argb" % cid)
                            companion.write_bytes(output.argb_bytes(*half_rgba(*quarter)))
                            written.add(companion.name)
                            flags |= 64
                        form = bytes([(form[0] if form else FORM_SHAPE) | flags]) + form[1:]
                    data += regions + form
                else:
                    written.add("%d.argb" % cid)
                    (out_dir / ("%d.argb" % cid)).write_bytes(output.argb_bytes(w, h, rgba))
                    kind = PICTURE
                    if (HALF_AREA <= w * h <= LARGE_AREA and max(w, h) <= 1024 and cid not in whole
                            and (not form or form[0] in (FORM_SHAPE, FORM_AREA, FORM_MORPH))):
                        small = out_dir / ("%d_h.argb" % cid)
                        small.write_bytes(output.argb_bytes(*half_rgba(w, h, rgba)))
                        written.add(small.name)
                        form = struct.pack(">BHH", (form[0] if form else FORM_SHAPE) | 128, w, h) + form[1:]
                    data += form
                count["pictures"] += 1
    except MemoryError:  # (not the character's fault: export_movie makes it again)
        raise
    except Exception as e:  # one character that cannot be read does not stop the rest
        warn("  [warn] timeline: character %d is left out: %s" % (char, e))
        count["skipped"] += 1
        kind, data = NOTHING, b""
    return struct.pack(">HBI", cid, kind, len(data)) + data, count, written, used, said


_job = None  # a worker process's own prepared()


def _worker(*how):
    global _job
    _job = prepared(*how)


def _worker_character(char):
    try:
        return character(_job, char)
    except MemoryError:
        return None


PICTURES_AT_ONCE = 48  # fewer: not worth the processes, each of them reads the SWF


def jobs_at_once():
    return min(8, int(os.environ.get("PORT_JOBS") or os.cpu_count() or 1))


def export_movie(swf_path, base, out_dir, records, count, written, warn, sounds_dir, compact, whole, renamed, screen, stage):
    """one SWF's characters, `base` added to their ids -> its stage's (width, height). stage: the first SWF's, None for it"""
    how = (str(swf_path), base, str(out_dir), compact, set(whole), renamed, screen, stage)
    job = prepared(*how)
    swf, reached = job[:2]
    m = swf.m
    for error in swf.errors:
        warn("  [warn] timeline: %s" % error)
    used = set()
    chars = sorted(reached)
    drawn = sum(1 for char in chars if char in m.shapes or char in swf.samples or char in swf.texts)
    # (a process started from a program without a main module of its own, `python -c`, cannot start the others)
    if drawn >= PICTURES_AT_ONCE and jobs_at_once() > 1:
        with concurrent.futures.ProcessPoolExecutor(jobs_at_once(), initializer=_worker, initargs=how) as pool:
            done = list(pool.map(_worker_character, chars, chunksize=4))
        # what found no memory beside the others: alone. (Twelve pictures of a film were left out with an empty warning, three
        # games being converted at once, 2026-12-24.) No memory here too: the step fails, no picture is lost without a word
        done = [d or character(job, char) for d, char in zip(done, chars)]
    else:
        done = [character(job, char) for char in chars]
    for record, of, names, sounds, said in done:
        records.append(record)
        for k, n in of.items():
            count[k] = count.get(k, 0) + n
        written |= names
        used |= sounds
        for line in said:
            warn(line)
    # the header's RECT can be odd: xmax below xmin, as some hand-made SWFs have it (SWFRecomp-CC's
    # *_type1_args tests), gives a negative width. The runtime does not read these two numbers
    # (SwfTimeline.load), so they are only kept in range.
    width, height = (max(0, min(0xFFFF, v)) for v in (m.width, m.height))
    if (width, height) != (m.width, m.height):
        warn("  [warn] timeline: the stage in the SWF header is %d x %d pixels: written as %d x %d"
             % (m.width, m.height, width, height))
    all_sounds = sorted(
        used
        | {cid for cid in swf.exports if cid in swf.sounds}
        | {cid for cid in swf.classes if cid in swf.sounds}
    )
    if sounds_dir is not None and all_sounds:
        sounds_dir = Path(sounds_dir)
        sounds_dir.mkdir(parents=True, exist_ok=True)
        for sid in all_sounds:
            fmt, rate, is16, channels, scount, raw = swf.sounds[sid]
            if fmt == MP3:
                ext = "mp3"
                data = raw[2:]  # after the 2 bytes of seek samples
            elif fmt == ADPCM:
                ext = "wav"
                pcm = decode_swf_adpcm(raw, channels, scount)
                data = wav_bytes(pcm, rate, channels, 16)
            elif fmt in (RAW_NATIVE, RAW_LE):
                ext = "wav"
                bits = 16 if is16 else 8
                # Format 0 is host-endian (little-endian on the PC/3DS) and format 3 is little-endian.
                data = wav_bytes(raw, rate, channels, bits)
            else:
                continue
            target = sounds_dir / ("%d.%s" % (sid + base, ext))
            if not target.exists() or target.read_bytes() != data:  # a file that did not change keeps its time:
                target.write_bytes(data)                           # port.py makes the .dsp only of a newer one
    if sounds_dir is not None:
        sounds_dir = Path(sounds_dir)
        sounds_dir.mkdir(parents=True, exist_ok=True)
        for tid in [0] + sorted(m.sprites):
            stream = swf.stream(tid)
            if stream is not None:
                stream_data = stream[1]
                target = sounds_dir / ("stream_%d.mp3" % (tid + base))
                if not target.exists() or target.read_bytes() != stream_data:
                    target.write_bytes(stream_data)
    count["sounds"] += len(all_sounds)
    for error in list(swf.placing)[:20]:
        warn("  [warn] timeline: %s" % error)
    return width, height


def main(argv):
    if len(argv) != 2:
        print(__doc__, file=sys.stderr)
        return 2
    count = export(argv[0], argv[1])
    print("timeline: %(sprites)d sprites, %(buttons)d buttons, %(texts)d text fields, %(pictures)d pictures, "
          "%(skipped)d left out" % count)
    return 0  # (no sounds_dir here: tools/port.py assets makes the sounds)


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
