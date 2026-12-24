"""What a movie's drawings cost on the 3DS, read from the SWF itself: its timelines are played here without a picture and what each frame
shows is counted. The code's rules (fault_rules.py) see none of it: a blur that an artist put on a clip in Flash's editor, a background of
a hundred thousand edges, a dance drawn anew in every frame.

    found = scan(path)            [Finding], for a SWF of either language (faults.py adds them to those of the code)
    python tools/as2c/fault_drawing.py THE.swf ..       the numbers themselves

Clips the code makes are counted by their own timelines: how many of them it shows at once is not known here.
"""
import re
import struct
import sys
import zlib
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path[:0] = [str(HERE), str(HERE.parent / "avm1")]
import swf  # noqa: E402
from fault_rules import Finding  # noqa: E402

SHAPES, MORPHS, TEXTS = {2, 22, 32, 83}, {46, 84}, {11, 33, 37}
JPEG, LOSSLESS = {6, 21, 35, 90}, {20, 36}
FILTER = {0: "shadow", 1: "blur", 2: "glow", 3: "bevel", 4: "gradient glow", 5: "convolution", 6: "colour matrix", 7: "gradient bevel"}
SCREEN = 400 * 240
NO_FRAMES = 4000  # a timeline is looked at so far


def picture_size(code, b):
    """(width, height) of a bitmap tag, or None"""
    if code in LOSSLESS:
        return struct.unpack_from("<HH", b, 3)
    at = {6: 2, 21: 2, 35: 6, 90: 8}[code]
    if b[at:at + 8] == b"\x89PNG\r\n\x1a\n":
        return struct.unpack_from(">II", b, at + 16)
    if b[at:at + 3] == b"GIF":
        return struct.unpack_from("<HH", b, at + 6)
    while at + 9 < len(b):  # JPEG: up to the start of its frame
        if b[at] != 0xFF:
            at += 1
            continue
        m = b[at + 1]
        if m in (0xFF, 0xD8, 0xD9, 0x01, 0) or 0xD0 <= m <= 0xD7:
            at += 2 if m != 0xFF else 1
            continue
        if 0xC0 <= m <= 0xCF and m not in (0xC4, 0xC8, 0xCC):
            h, w = struct.unpack_from(">HH", b, at + 5)
            return w, h
        at += 2 + struct.unpack_from(">H", b, at + 2)[0]
    return None


def rect(b, at):
    """a RECT -> (left, top, right, bottom) in pixels, and the byte after it"""
    r = swf.Bits(b, at)
    n = r.read(5)
    l, rt, t, bo = (r.signed(n) for _ in range(4))
    r.align()
    return (l / 20.0, t / 20.0, rt / 20.0, bo / 20.0), r.byte()


def through(box, m):
    """a box through a place's matrix"""
    if m is None or box is None:
        return box
    a, b, c, d, tx, ty = m[:6]
    xs = [a * x + c * y + tx for x in (box[0], box[2]) for y in (box[1], box[3])]
    ys = [b * x + d * y + ty for x in (box[0], box[2]) for y in (box[1], box[3])]
    return min(xs), min(ys), max(xs), max(ys)


def union(a, b):
    return b if a is None else a if b is None else (min(a[0], b[0]), min(a[1], b[1]), max(a[2], b[2]), max(a[3], b[3]))


def pixels(box):
    return 0 if box is None else max(0.0, box[2] - box[0]) * max(0.0, box[3] - box[1])


class Drawn:
    """one SWF: its characters, what each clip's frames show"""

    def __init__(self, movie):
        self.movie = movie
        self.box, self.size, self.pictures, self.kind = {}, {}, {}, {}
        self.clips = {}  # sprite id -> its Work
        self.inside = []  # SWFs in its data
        self.names = dict(movie.exports)
        for tl in [movie.root] + list(movie.sprites.values()):
            for frame in tl.frames:
                for t in frame:
                    self.tag(t.code, t.body)

    def tag(self, code, b):
        if len(b) < 6:
            return
        cid = struct.unpack_from("<H", b)[0]
        try:
            if code in SHAPES | MORPHS | TEXTS:
                self.kind[cid] = "morph" if code in MORPHS else "text" if code in TEXTS else "shape"
                self.box[cid], at = rect(b, 2)
                self.size[cid] = 0 if code in TEXTS else len(b) - at
                if code in MORPHS:
                    self.box[cid] = union(self.box[cid], rect(b, at)[0])
            elif code in JPEG | LOSSLESS:
                self.pictures[cid] = picture_size(code, b)
            elif code == 87 and b[6:9] in (b"FWS", b"CWS", b"ZWS"):
                self.inside.append(b[6:])
            elif code == 76:  # SymbolClass
                r = swf.Reader(b)
                for _ in range(r.u16()):
                    c = r.u16()
                    self.names[c] = r.cstr()
        except (struct.error, IndexError, ValueError):
            pass

    def of(self, cid, stack=()):
        """a sprite's Work (each one played once)"""
        if cid not in self.clips:
            if cid in stack or len(stack) > 40:
                return None
            self.clips[cid] = Work(self, self.movie.sprites[cid], stack + (cid,))
        return self.clips[cid]


class Work:
    """what a clip's worst frame costs, with the clips in it"""

    def __init__(self, drawn, tl, stack=()):
        self.box, self.alive = None, len(tl.frames) > 1
        self.filtered = self.still = self.edges = self.fresh = self.masks = self.objects = 0
        self.wide = 0  # pixels of all that stands in it, each at its whole size
        self.worst_filter = None  # (pixels, kinds, name of what it is on, frame)
        self.anew = 0  # bytes of outlines that come newly into a frame, of all frames
        self.frames = max(1, len(tl.frames))
        by_frame = {}
        for i, p in enumerate(tl.places):
            by_frame.setdefault(p[0], []).append((i, p))
        shown, seen = {}, set()
        for f in sorted(by_frame)[:NO_FRAMES]:
            fresh, changed = 0, set()
            for i, (_, depth, cid, _, m) in by_frame[f]:
                if cid == 0:
                    shown.pop(depth, None)
                    continue
                old = shown.get(depth)
                if cid == -1:
                    if old is None:
                        continue
                    if m is not None and old[1] is not None and tuple(m[:4]) != tuple(old[1][:4]) or i in tl.filters or i in tl.ratios:
                        changed.add(depth)
                    shown[depth] = (old[0], m if m is not None else old[1], tl.filters.get(i, old[2]), old[3], tl.blends.get(i, old[4]))
                else:
                    keep = i in tl.moves and old is not None
                    shown[depth] = (cid, m if m is not None or not keep else old[1], tl.filters.get(i, old[2] if keep else None),
                                    tl.clips.get(i), tl.blends.get(i, old[4] if keep else 0))
                    if keep:  # (one that is only put there is drawn once and kept)
                        changed.add(depth)
                    if drawn.kind.get(cid) in ("shape", "morph") and cid not in seen:
                        seen.add(cid)
                        fresh += drawn.size[cid]
            self.anew += fresh
            self.look(drawn, shown, changed, f, stack)
            self.fresh = max(self.fresh, fresh)

    def number(self, key):
        """one of LIMITS"""
        if key == "anew":
            return self.anew / self.frames if self.frames > 8 else 0
        return self.filtered if key == "filter" else getattr(self, key)

    def look(self, drawn, shown, changed, f, stack):
        filtered = still = edges = masks = objects = wide = 0
        for depth, (cid, m, filters, clip, _) in shown.items():
            inner = drawn.of(cid, stack) if cid in drawn.movie.sprites else None
            box = through(inner.box if inner else drawn.box.get(cid), m)
            self.box = union(self.box, box)
            wide += min(1 << 24, pixels(box))  # (no BitmapData is larger)
            alive = inner is not None and inner.alive or depth in changed or drawn.kind.get(cid) == "morph"
            self.alive |= inner is not None and inner.alive
            objects += 1
            if clip and alive:
                masks += 1
            if inner:
                filtered, still, edges, masks, objects = (filtered + inner.filtered, still + inner.still, edges + inner.edges,
                                                          masks + inner.masks, objects + inner.objects)
                if inner.worst_filter and (self.worst_filter is None or inner.worst_filter[0] > self.worst_filter[0]):
                    self.worst_filter = inner.worst_filter
            edges += drawn.size.get(cid, 0)
            heavy = [x for x in filters or () if x[0] != 6]
            if heavy:
                n = pixels(box)
                if alive:
                    filtered += n
                    if self.worst_filter is None or n > self.worst_filter[0]:
                        self.worst_filter = (n, "+".join(FILTER.get(x[0], "?") for x in heavy), drawn.names.get(cid, "character %d" % cid), f)
                else:
                    still += n
        self.filtered, self.still, self.edges = max(self.filtered, filtered), max(self.still, still), max(self.edges, edges)
        self.masks, self.objects, self.wide = max(self.masks, masks), max(self.objects, objects), max(self.wide, wide)


def movies(path, depth=0):
    """-> [(name, Drawn)] of the SWF and of those in its data"""
    path = Path(path)
    d = Drawn(swf.read(path))
    out = [(path.name, d)]
    if depth < 2:
        for i, data in enumerate(d.inside):
            import tempfile
            with tempfile.TemporaryDirectory() as tmp:
                f = Path(tmp) / ("%s#%d" % (path.name, i))
                f.write_bytes(data)
                try:
                    out += movies(f, depth + 1)
                except (ValueError, struct.error, IndexError, zlib.error, swf.DecodeError):
                    pass
    return out


def clips(d):
    """-> [(name, Work)]: the stage's timeline, and every sprite"""
    out = [("the stage", Work(d, d.movie.root))]
    for cid in d.movie.sprites:
        out.append((d.names.get(cid, "sprite %d" % cid), d.of(cid)))
    return [(n, w) for n, w in out if w is not None]


def numbers(path):
    """the movie as a few numbers, the worst of all its clips: for the table that the limits are taken from"""
    all_of = [(n, w, d) for _, d in movies(path) for n, w in clips(d)]
    pics = [s for _, d in movies(path) for s in d.pictures.values() if s]
    out = {key: max(((w.number(key), n) for n, w, _ in all_of), default=(0, ""), key=lambda x: x[0]) for key in LIMITS}
    out["pictures"] = (sum(w * h for w, h in pics), "%d" % len(pics))
    return out


# what -> (area, cause, "look at it" from, "it will be slow" from, the text). The limits: 23 games beside their speed in Azahar at 64 MB
# (2026-12-23). Of the eight slowest (20 ms of a frame and more, and SM63) seven are above one of the upper ones or just under it
LIMITS = {
    "filter": ("speed", "filter drawn again", 150e3, 1e6, "%.0f screens of filters are drawn anew in a frame, the largest: %s"),
    "still": ("memory", "still filters", 1e6, 1e9, "%.0f screens of filters are kept as pictures at once"),
    "edges": ("speed", "outlines", 150e3, 500e3, "%.0f KB of outlines on the screen at once"),
    "fresh": ("long frames", "new outlines", 40e3, 150e3, "%.0f KB of outlines come into one frame: all are cut into triangles there"),
    "anew": ("speed", "drawn frame by frame", 2e3, 8e3, "%.0f KB of new outlines in every frame, in the mean of the clip"),
    "masks": ("speed", "masks", 12, 32, "%d masks over what moves at once"),
    "objects": ("speed", "many objects", 1500, 1e9, "%d objects shown at once"),
}
UNIT = {"filter": SCREEN, "still": SCREEN, "edges": 1024, "fresh": 1024, "anew": 1024}
PICTURES = 8 << 20  # pixels of all pictures: they do not fit beside a game even at a byte each


def sound_parts(info, as3):
    """what of a SOUNDINFO's flags is not carried over (the envelope: told for AS3; for AVM1 it is work of its own, tools/avm1)"""
    return [name for bit, name in ((1, "an in point"), (2, "an out point"), (8 if as3 else 0, "an envelope")) if info & bit]


def left_out(d):
    """what the SWF holds and nothing here plays or draws, each once with how often it is there: it was only missed when somebody saw
    the game. A kind that the engine learns goes from this list -> [(cause, text)]"""
    grids, fonts, imports, cut, starts, streams = [], [], [], {}, 0, 0
    for tl in [d.movie.root] + list(d.movie.sprites.values()):
        streams += tl.stream_start > 0 and tl.stream_codec != 2
        for frame in tl.frames:
            for t in frame:
                b = t.body
                if t.code == 78 and len(b) >= 2:
                    grids.append(struct.unpack_from("<H", b)[0])
                elif t.code == 91 and len(b) >= 2:
                    fonts.append(struct.unpack_from("<H", b)[0])
                elif t.code in (57, 71):
                    imports.append(b.split(b"\0")[0].decode("utf-8", "replace"))
                elif t.code == 89:
                    starts += 1
                elif t.code == 15 and len(b) >= 3:
                    for part in sound_parts(b[2], d.movie.has_abc):
                        cut[part] = cut.get(part, 0) + 1
    name = lambda cid: d.names.get(cid, "character %d" % cid)
    out = []
    if grids:
        out.append(("9-slice scaling", "%d symbols have a scaling grid and are stretched whole, corners too: %s" % (len(grids), ", ".join(map(name, grids[:3])))))
    if imports:
        out.append(("symbols of another SWF", "%d imports are not loaded, from: %s" % (len(imports), ", ".join(sorted(set(imports))[:3]))))
    if streams:
        out.append(("sound of a timeline", "%d timelines have a streamed sound that is not MP3: it is not heard" % streams))
    if starts:
        out.append(("sound of a frame", "%d frames start a sound by its class (StartSound2): it is not heard" % starts))
    if cut:
        out.append(("sound of a frame", "played whole and at its own loudness, without %s" % ", ".join("%s (%d)" % x for x in sorted(cut.items()))))
    if fonts:
        out.append(("font not read", "%d fonts are of the new text engine's kind (DefineFont4)" % len(fonts)))
    return out


def scan(path):
    """-> [Finding]: of each cause the worst clip"""
    out, pictures, count = [], 0, 0
    all_of = []
    for file, d in movies(path):
        all_of += [(file, n, w) for n, w in clips(d)]
        out += [Finding("not like Flash", 2, 1.0, cause, text, file, 0, "", []) for cause, text in left_out(d)]
        sizes = [s for s in d.pictures.values() if s]
        pictures, count = pictures + sum(w * h for w, h in sizes), count + len(sizes)
    for key, (area, cause, look, slow, text) in LIMITS.items():
        value = lambda w: w.number(key)
        over = sorted(((value(w), file, n, w) for file, n, w in all_of if value(w) >= look), key=lambda x: -x[0])
        if not over:
            continue
        # the clip itself, not what it stands in: the one with the least in it of those that have about all of it
        v, file, name, w = min((x for x in over if x[0] >= 0.9 * over[0][0]), key=lambda x: x[3].objects)
        shown = [v / UNIT.get(key, 1)]
        if key == "filter":
            n, kinds, on, frame = max((x[3].worst_filter for x in over if x[3].worst_filter), key=lambda x: x[0])
            shown.append("%s on %s, %.0f screens (frame %d)" % (kinds, on, n / SCREEN, frame))
        said = "%s: %s%s" % (name, text % tuple(shown), " (%d clips have it)" % len(over) if len(over) > 1 else "")
        out.append(Finding(area, 3 if v >= slow else 2, v / look, cause, said, file, 0, "", []))
    if pictures >= PICTURES:
        out.append(Finding("memory", 2, pictures / PICTURES, "pictures", "%d pictures of %.0f million pixels together" % (count, pictures / 1e6), Path(path).name, 0, "", []))
    return out


def widest(paths):
    """the pixels of all that stands in one clip, of the clip with the most: a level's scenery (fault_rules.py made_at_once)"""
    most = 0
    for p in paths:
        try:
            most = max([most] + [w.wide for _, d in movies(p) for _, w in clips(d)])
        except (ValueError, struct.error, IndexError, zlib.error, swf.DecodeError, RecursionError, OSError):
            pass
    return most


def scan_all(paths):
    """scan() of each; one that cannot be read says nothing"""
    out = []
    for p in paths:
        try:
            out += scan(p)
        except (ValueError, struct.error, IndexError, zlib.error, swf.DecodeError, RecursionError) as e:
            out.append(Finding("speed", 1, 0.0, "drawings not read", "%s: %s" % (type(e).__name__, e), Path(p).name, 0, "", []))
    return out


def main():
    sys.stdout.reconfigure(errors="replace")
    for p in sys.argv[1:]:
        print(re.sub(r"\.swf$", "", Path(p).name))
        for k, (v, n) in numbers(p).items():
            print("   %-9s %12d  %s" % (k, v, n))


if __name__ == "__main__":
    main()
