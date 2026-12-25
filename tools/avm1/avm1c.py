#!/usr/bin/env python3
"""Packs an AS2 (AVM1) movie's timelines into C data for the AVM1 player of
as3/avm1.c:

    python tools/avm1/avm1c.py <movie.swf> --out <movie.c> [--symbols]
    python tools/avm1/avm1c.py <child.swf> --out <file.c> --load N URL FOLDER   a SWF the game loads (Avm1Load)
    python tools/avm1/avm1c.py <movie.swf> --verify   check packing without writing C
    python tools/avm1/avm1c.py --check          tests itself on a small SWF it writes

Writes one Avm1ClipData per timeline (the root, id 0, and every DefineSprite):
its frame scripts (DoAction blocks, in frame order), the frame labels and, with
--symbols, the exported names (Avm1Symbol). Includes DoInitAction, button and placement events. The generated file includes "avm1.h".
"""
import argparse
import dataclasses
from collections import Counter
import math
import re
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import swf  # noqa: E402


def frames_of(timeline):
    """the frame lists, without the trailing pseudo-frame of the End tag"""
    frames = list(timeline.frames)
    if frames and frames[-1] and all(t.code == 0 for t in frames[-1]):
        frames.pop()
    return frames


def pack(timeline, inits=None):
    """-> (blocks, lengths, frameFirst, labels) of one timeline. inits: a list that gets, per block, the sprite a
    DoInitAction block initialises or -1 for a DoAction. A frame's DoInitAction blocks come before its DoAction
    blocks, as Flash runs them (as3/avm1.h Avm1ClipData.blockInit)."""
    frames = frames_of(timeline)
    blocks, lengths, first, labels = [], [], [0], []
    for frame in frames:
        for t in frame:
            if t.code == 59 and inits is not None and len(t.body) >= 2:  # DoInitAction: u16 sprite id
                blocks.append(t.body[2:])
                lengths.append(len(t.body) - 2)
                inits.append(struct.unpack_from("<H", t.body, 0)[0])
        for t in frame:
            if t.code == 12:  # DoAction
                blocks.append(t.body)
                lengths.append(len(t.body))
                if inits is not None:
                    inits.append(-1)
        first.append(len(blocks))
        labels.append(timeline.labels.get(len(first) - 1))
    return blocks, lengths, first, labels


def cstr(s):
    if s is None:
        return "NULL"
    return '"' + "".join(chr(b) if 32 <= b < 127 and b not in (34, 63, 92)
                          else "\\%03o" % b for b in s.encode("utf-8")) + '"'


def _cfloat(v):
    if not math.isfinite(v) or v == 0.0:
        return "0.0f"
    s = "%.9g" % v
    if "." not in s and "e" not in s and "E" not in s:
        s += ".0"
    return s + "f"


def place_text(pl, records, label, emit, out, opacity, blend=0, clip_depth=0, filters=None, cxform=None, picture=0, tables=None):
    f, d, i, n, mat = pl
    x, y, sx, sy, angle = 0, 0, 1, 1, 0
    has_skew = False
    ma, mb, mc, md = 1, 0, 0, 1
    if mat is not None:
        a, b, c, e, x, y = mat
        if abs(b) < 1e-6 and abs(c) < 1e-6:
            sx, sy, angle = a, e, 0.0
        else:
            sx, sy = math.hypot(a, b), math.hypot(c, e)
            if a * e - b * c < 0:
                sy = -sy
            angle = math.degrees(math.atan2(b, a) if sx else math.atan2(-c, e))
            if abs(a * c + b * e) > 1e-4:
                has_skew = True
                ma, mb, mc, md = a, b, c, e
    if records:
        rows = []
        for j, (flags, key, block) in enumerate(records):
            code = emit("%s_%d" % (label, j), block)
            rows.append("{%d, %d, %s, %d}" % (flags, key, code, len(block)))
        out.append("static const Avm1Event %s[] = {%s};" % (label, ", ".join(rows)))
    flt_label = "NULL"
    filters_key = None if filters is None else tuple(filters)
    if filters is not None and tables is not None and filters_key in tables:
        flt_label = tables[filters_key]
    elif filters is not None:
        flt_label = "flt_" + label
        if tables is not None:
            tables[filters_key] = flt_label
        frows = []
        for fi, one in enumerate(filters):  # (its colours, three numbers each, then its numbers: SwfFilter.make)
            values = [float(v) for c in one.colors for v in c] + [float(v) for v in one.numbers]
            out.append("static const float %s_%d[] = {%s};" % (flt_label, fi, ", ".join(_cfloat(v) for v in values)))
            frows.append("{%d, %d, %d, %d, %d, %s_%d}" % (one.kind, one.quality, one.flags, len(one.colors), len(one.numbers), flt_label, fi))
        out.append("static const Avm1Filter %s[] = {%s};" % (flt_label, ", ".join(frows) or "{0}"))  # none, but a list: the move takes the filters away
    return "{%d, %d, %d, %s, %.12g, %.12g, %.12g, %.12g, %.12g, %d, %s, %d, %d, %d, %d, %d, %.12g, %.12g, %.12g, %.12g, %s, %d, %d, %s}" % (
        f, d, i, cstr(n), x, y, sx, sy, angle, mat is not None, label if records else "NULL", len(records),
        0 if opacity is None else 1 + max(0, opacity), blend, clip_depth, int(has_skew), ma, mb, mc, md,
        flt_label, len(filters or ()), picture, cxform if cxform else "NULL")


def coloured_places(places, cxforms):
    """the places whose colour transform has to be set: those with a colour, and the one that gives a coloured
    depth its own colours back (left out, a clip stayed tinted after its colour tween)"""
    out, tinted = set(), set()
    placed = {}  # depth -> the place of its character
    for j, (_frame, depth, char, *_rest) in enumerate(places):
        if char != -1:
            placed[depth] = j
        cx = cxforms.get(j)
        if cx is None:
            continue
        plain = tuple(cx[:3]) == (1, 1, 1) and not any(cx[4:8])
        if not plain:
            tinted.add(depth)
            if placed.get(depth, j) in cxforms:
                out.add(placed.get(depth, j))
        elif depth not in tinted:
            continue
        else:
            tinted.discard(depth)
        out.add(j)
    return out


PLAIN = {"opacity": 256, "cxforms": (1.0, 1.0, 1.0, 1.0, 0.0, 0.0, 0.0, 0.0), "blends": 1, "filters": []}


def complete(timeline):
    """the timeline with every new character's place whole: one that takes a depth over keeps what its tag does not say
    (matrix, colour, filters, blend mode, mask) of the one before, as Flash does. So a jump can skip the ones between.
    A place whose later moves change its look says the plain look itself: a clip that loops back to it keeps the object"""
    kinds = ("opacity", "cxforms", "blends", "clips", "filters")
    out = dataclasses.replace(timeline, places=list(timeline.places), **{k: dict(getattr(timeline, k)) for k in kinds})
    now = {}  # depth -> [matrix, {kind: value}, the place of its character]
    for i, (frame, depth, char, name, matrix) in enumerate(timeline.places):
        if char == 0:
            now.pop(depth, None)
            continue
        if char == -1 and depth not in now:
            continue
        mat, look, placed = now.setdefault(depth, [None, {}, i])
        now[depth][0] = mat = mat if matrix is None else matrix
        for kind in kinds:
            if i in getattr(timeline, kind):
                look[kind] = getattr(timeline, kind)[i]
                if char == -1 and kind in PLAIN:
                    getattr(out, kind).setdefault(placed, PLAIN[kind])
        if char > 0:
            now[depth][2] = i
            out.places[i] = (frame, depth, char, name, mat)
            for kind in kinds:
                getattr(out, kind).pop(i, None)
                if kind in look and not (kind == "blends" and look[kind] < 2) and look[kind] != []:
                    getattr(out, kind)[i] = look[kind]
    return out


def bytes_array(name, data):
    lines = ["static const unsigned char %s[] = {" % name]
    for i in range(0, len(data), 16):
        lines.append("\t" + ", ".join(str(b) for b in data[i:i + 16]) + ("," if i + 16 < len(data) else ""))
    if not data:
        lines.append("\t0")
    lines.append("};")
    return lines


def check():
    """--check: a small SWF written here is packed and the C text checked"""
    import subprocess
    import tempfile

    sys.path.insert(0, str(Path(__file__).resolve().parent))
    import assemble

    d = Path(tempfile.mkdtemp(dir=Path(__file__).resolve().parent / "build"))
    code = assemble.push("hi") + assemble.op("trace")
    assemble.write(d / "m.swf", code)
    movie = swf.read(d / "m.swf")
    blocks, lengths, first, labels = pack(movie.root)
    assert blocks and blocks[0][:len(code)] == code and blocks[0][-1] == 0, "the packed block is not the DoAction"
    assert first[-1] == len(blocks) and lengths[0] == len(blocks[0]), (first, lengths)
    r = subprocess.run([sys.executable, str(Path(__file__).resolve()), str(d / "m.swf"), "--out", str(d / "m.c")],
                       capture_output=True, text=True)
    assert r.returncode == 0, r.stderr
    text = (d / "m.c").read_text(encoding="utf-8")
    assert "avm1_clipCount = 1;" in text and "code_0_0[]" in text, text[:300]
    assert "avm1_swfVersion = 8;" in text and "Avm1_as1Num" not in text, "a SWF 8 movie keeps the AS3 conversions"
    old = (d / "m.swf").read_bytes()
    (d / "m6.swf").write_bytes(old[:3] + bytes([6]) + old[4:])
    r = subprocess.run([sys.executable, str(Path(__file__).resolve()), str(d / "m6.swf"), "--native", "--out", str(d / "m6.c")],
                       capture_output=True, text=True)
    assert r.returncode == 0, r.stderr
    six = (d / "m6.c").read_text(encoding="utf-8").splitlines()
    at = six.index('#include "avm1.h"')
    assert six[at + 2] == "#define any_to_num(a) Avm1_as1Num(a)" and "const int avm1_swfVersion = 6;" in six, six[:12]
    r = subprocess.run([sys.executable, str(Path(__file__).resolve()), str(d / "m.swf"), "--load", "2", "a/m.swf", "_swf/movies/m/",
                        "--out", str(d / "m2.c")], capture_output=True, text=True)
    assert r.returncode == 0, r.stderr
    child = (d / "m2.c").read_text(encoding="utf-8")
    assert 'const Avm1Load avm1_load_2 = {"a/m.swf", "_swf/movies/m/", 2, load_clips,' in child, child[-400:]
    assert not re.search(r"^const (?!Avm1Load)", child, re.M), "a loaded SWF's tables are private to their file"
    print("avm1c: ok (%d bytes of C)" % len(text))
    return 0


# SWF 6 and older convert undefined, null and texts as Flash Player 6 did (as3/avm1.h Avm1_as1Num). The compiled
# bodies and sequences call the AS3 conversions, so a SWF 6 movie's C maps those names to the AVM1 ones, which
# check Avm1_swfVersion at run time.
AS1_CONVERSIONS = [
    "/* SWF %d: the AVM1 conversions of SWF 6 and older (as3/avm1.h) */",
    "#define any_to_num(a) Avm1_as1Num(a)",
    "#define any_to_bool(a) Avm1_as1Bool(a)",
    "#define any_String(a) Avm1_as1Str(a)",
    "#define any_add(a, b) Avm1_as1Add(a, b)",
]


def as1_conversions(lines, version):
    """the lines of one C file, with AS1_CONVERSIONS after its avm1.h include when the movie is SWF 6 or older"""
    if not 0 < version < 7:
        return lines
    at = lines.index('#include "avm1.h"') + 1
    return lines[:at] + [AS1_CONVERSIONS[0] % version] + AS1_CONVERSIONS[1:] + lines[at:]


def player_names():
    """the names the player itself knows (onEnterFrame, _x, getBytesLoaded...): the texts in its C"""
    names = set()
    for f in sorted((Path(__file__).resolve().parents[2] / "as3").glob("avm1*")):
        if f.suffix in (".c", ".inc"):
            names.update(re.findall(r'"([A-Za-z_$][\w$]*)"', f.read_text(encoding="utf-8", errors="replace")))
    return names


def names_in(movie):
    """the names a movie's code and its placements can mean: every text its actions push, its functions and their parameters, its clips"""
    names = set(movie.pushed_strings())
    for actions in movie.decode()[0].values():
        for a in swf.walk(actions):
            names.add(a.parsed.get("name"))
            names.update(p if isinstance(p, str) else p[1] for p in a.parsed.get("params", []))
    for timeline in (movie.root, *movie.sprites.values()):
        names.update(p[4] for p in timeline.places)
    names.update(name for name, _html in movie.edit_vars.values())
    parts = {part for n in names if isinstance(n, str) for part in re.split(r"[./]", n)}  # (a.b.c is a path)
    return {n for n in parts if re.fullmatch(r"[A-Za-z_$][\w$]*", n)}


def spellings(movies, known):
    """[(name, other spelling, is the player's name, the other one is)], sorted: the names that SWF 6 or older movies spell in more than one letter
    case, or unlike the player (as3/avm1.h Avm1Spelling). Nothing when all the movies are newer: there the case counts."""
    if not any(0 < m.version < 7 for m in movies):
        return []
    groups = {}
    for n in set().union(*(names_in(m) for m in movies)):
        groups.setdefault(n.lower(), set()).add(n)
    for n in known:
        if n.lower() in groups:
            groups[n.lower()].add(n)
    rows = [(n, o, n in known, o in known) for g in groups.values() for n in g for o in g if n != o]
    return sorted(rows, key=lambda r: (r[0].encode("utf-8"), not r[3], r[1]))


def as_load(lines, number, url, folder, size):
    """the tables of a SWF the game loads (port.json "translated": {"movies"}): the same ones, each private to its file, and
    one Avm1Load that names them. The code stays bytes, which the interpreter runs."""
    own = {"avm1_" + n: "load_" + n for n in ("clips", "symbols", "buttons", "textVars")}
    out, counts = [], {}  # (the counts as numbers: a const int is no constant in C, MSVC refuses it in the table)
    for line in lines:
        name = re.match(r"const \w+ (\w+)", line)
        count = re.match(r"const int avm1_(\w+)Count = (\d+);", line)
        if count is not None:
            counts[count.group(1)] = int(count.group(2))
        elif name is None:
            out.append(line)
        elif name.group(1) in own:  # (the others are the game's own: its version, rate, colour)
            out.append("static " + line.replace(name.group(1), own[name.group(1)], 1))
    return out + ["const Avm1Load avm1_load_%d = {%s, %s, %d, load_clips, %d, load_symbols, %d," % (
        number, cstr(url), cstr(folder), number, counts["clip"], counts["symbol"]),
        "\tload_buttons, %d, load_textVars, %d, %d};" % (counts["button"], counts["textVar"], size)]


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("movie", nargs="?")
    output = ap.add_mutually_exclusive_group()
    output.add_argument("--out")
    output.add_argument("--verify", action="store_true", help="check that every action block is packed exactly once per use")
    ap.add_argument("--native", action="store_true", help="compile whole bodies and fallback C sequences with AS2C")
    ap.add_argument("--split", type=int, default=0, help="split AOT body C functions into shard files of N bodies")
    ap.add_argument("--symbols", action="store_true", help="also the exported names")
    ap.add_argument("--load", nargs=3, metavar=("N", "URL", "FOLDER"),
                    help="write it as the SWF number N that the game loads from URL, with its pictures and sounds in FOLDER (Avm1Load)")
    ap.add_argument("--loads", nargs="*", default=[], metavar="SWF", help="the SWFs the game loads: names spelled in two ways are looked for in them too")
    ap.add_argument("--check", action="store_true", help="test itself on a small SWF it writes")
    a = ap.parse_args()
    if a.check:
        (Path(__file__).resolve().parent / "build").mkdir(exist_ok=True)
        return check()
    if a.movie is None or (a.out is None and not a.verify):
        ap.error("a movie with --out or --verify (or --check)")
    if a.load and a.native:
        ap.error("--load writes no compiled code: not with --native")
    if a.load:
        a.symbols = True
    movie = swf.read(a.movie)
    poses = swf.morph_pictures(movie)

    if movie.errors:
        for where, message in movie.errors[:10]:
            print("%s: %s" % (where, message), file=sys.stderr)
        return 1
    timelines = [(0, movie.root)] + sorted(movie.sprites.items())
    out = ["/* generated by tools/avm1/avm1c.py from %s: do not edit */" % Path(a.movie).name,
           '#include "avm1.h"', ""]
    entries = []
    unique = {}
    packed = Counter()

    offset = 0

    def emit(name, block):
        nonlocal offset
        # Identical code is immutable. Placements keep their own scope and event flags.
        packed[block] += 1
        if block not in unique:
            unique[block] = name
            if a.native:
                out.append("#define %s (avm1_source + %d)" % (name, offset))
                offset += len(block)
            else:
                out.extend(bytes_array(name, block))
        return unique[block]

    tables = {}  # a colour transform or a filter list -> its C name: many places have the same one
    for tid, timeline in timelines:
        block_inits = []  # per block: the sprite a DoInitAction initialises, -1 for a DoAction
        blocks, lengths, first, labels = pack(timeline, block_inits)
        whole = complete(timeline)
        places = whole.places
        sounds = timeline.sounds
        stream_start = timeline.stream_start
        if not blocks and len(first) <= 1 and not places and not sounds and stream_start <= 0:
            continue  # nothing to run
        codes = []
        for i, block in enumerate(blocks):
            name = "code_%d_%d" % (tid, i)
            codes.append(emit(name, block))
        has_inits = any(sid >= 0 for sid in block_inits)
        out.append("static const unsigned char *const codes_%d[] = {%s};" % (tid, ", ".join(codes) or "NULL"))
        out.append("static const uint32_t lengths_%d[] = {%s};" % (tid, ", ".join(str(n) for n in lengths) or "0"))
        out.append("static const int32_t first_%d[] = {%s};" % (tid, ", ".join(str(n) for n in first)))
        out.append("static const char *const labels_%d[] = {%s};" % (tid, ", ".join(cstr(l) for l in labels) or "NULL"))
        if places:
            coloured = coloured_places(places, whole.cxforms)
            pictures = {j: poses[char, ratio] for j, char, ratio in swf.morph_changes(timeline, swf.changing(movie))} if poses else {}
            rows = []
            for j, pl in enumerate(places):
                cx_label = None
                if j in coloured:
                    cx = tuple(whole.cxforms[j])
                    cx_label = tables.get(cx)
                    if cx_label is None:
                        cx_label = tables[cx] = "cx_%d_%d" % (tid, j)
                        out.append("static const float %s[8] = {%s};" % (cx_label, ", ".join(_cfloat(v) for v in cx)))
                rows.append(place_text(pl, timeline.events.get(j, ()), "events_%d_%d" % (tid, j), emit, out,
                                       whole.opacity.get(j), blend=whole.blends.get(j, 0), clip_depth=whole.clips.get(j, 0),
                                       filters=whole.filters.get(j), cxform=cx_label,
                                       picture=pictures.get(j, 0), tables=tables))
            out.append("static const Avm1Place places_%d[] = {\n\t%s\n};" % (tid, ",\n\t".join(rows)))
        if sounds:
            srows = []
            for i, event in enumerate(sounds):
                levels = timeline.levels.get(i)
                if levels:
                    out.append("static const uint32_t levels_%d_%d[][3] = {%s};" % (tid, i, ", ".join("{%d, %d, %d}" % p for p in levels)))
                srows.append("{%d, %d, %d, %d%s}" % (*event, ", levels_%d_%d, %d" % (tid, i, len(levels)) if levels else ""))
            srows = ", ".join(srows)
            out.append("static const Avm1SoundEvent sounds_%d[] = {%s};" % (tid, srows))
        if has_inits:
            # a DoInitAction runs in the frame of this timeline that holds it (as3/avm1.h Avm1ClipData.blockInit)
            out.append("static const int32_t blockinit_%d[] = {%s};" % (tid, ", ".join(str(n) for n in block_inits)))
        out.append("")
        entries.append("\t{%d, %d, first_%d, codes_%d, lengths_%d, labels_%d, %s, %d, NULL, NULL, 0, %s, %d, %d, %s}," % (
            tid, len(first) - 1, tid, tid, tid, tid, "places_%d" % tid if places else "NULL", len(places),
            "sounds_%d" % tid if sounds else "NULL", len(sounds), stream_start,
            "blockinit_%d" % tid if has_inits else "NULL"))
    out += ["const Avm1ClipData avm1_clips[] = {"] + entries + ["};", "const int avm1_clipCount = %d;" % len(entries), ""]
    if a.symbols:
        syms = sorted(movie.exports.items(), key=lambda kv: kv[1])
        rows = ", ".join("{%s, %d}" % (cstr(n), i) for i, n in syms)
        out.append("const Avm1Symbol avm1_symbols[] = {%s};" % (rows or "{NULL, 0}"))
        out.append("const int avm1_symbolCount = %d;" % len(syms))
    if movie.buttons:
        for bid, records in sorted(movie.buttons.items()):
            out.append("static const uint16_t btncond_%d[] = {%s};" % (
                bid, ", ".join("0x%X" % c for c, _ in records)))
            names = []
            for i, (_c, block) in enumerate(records):
                name = "btncode_%d_%d" % (bid, i)
                names.append(emit(name, block))
            out.append("static const unsigned char *const btncodes_%d[] = {%s};" % (bid, ", ".join(names)))
            out.append("static const uint32_t btnlengths_%d[] = {%s};" % (
                bid, ", ".join(str(len(b)) for _c, b in records)))
        out.append("const Avm1ButtonData avm1_buttons[] = {%s};" % ", ".join(
            "{%d, %d, btncond_%d, btncodes_%d, btnlengths_%d}" % (bid, len(records), bid, bid, bid)
            for bid, records in sorted(movie.buttons.items())))
        out.append("const int avm1_buttonCount = %d;" % len(movie.buttons))
    else:
        out.append("const Avm1ButtonData avm1_buttons[] = {{0}};")
        out.append("const int avm1_buttonCount = 0;")
    tvars = sorted(movie.edit_vars.items())
    if tvars:
        trows = ", ".join("{%d, %s, %s}" % (cid, cstr(vn), "true" if ih else "false") for cid, (vn, ih) in tvars)
        out.append("const Avm1TextVar avm1_textVars[] = {%s};" % trows)
        out.append("const int avm1_textVarCount = %d;" % len(tvars))
    else:
        out.append("const Avm1TextVar avm1_textVars[] = {{0, NULL, false}};")
        out.append("const int avm1_textVarCount = 0;")
    out.append("const uint32_t avm1_movieBytes = %d;" % Path(a.movie).stat().st_size)
    out.append("const int avm1_swfVersion = %d;" % movie.version)
    movies = [movie, *map(swf.read, a.loads)] if a.out and not a.load else []
    rows = spellings(movies, player_names())
    out.append("const Avm1Spelling avm1_spellings[] = {%s};" % (", ".join(
        "{%s, %s, %s, %s}" % (cstr(n), cstr(o), str(k).lower(), str(ok).lower()) for n, o, k, ok in rows) or "{NULL, NULL, false, false}"))
    out.append("const int avm1_spellingCount = %d;" % len(rows))
    out.append("const bool avm1_anyCase = %s;" % str(any(0 < m.version < 7 for m in movies)).lower())
    out.append("const double avm1_movieRate = %r;" % movie.frame_rate)
    out.append("const int32_t avm1_bgColor = %d;" % movie.bg_color)
    expected = Counter(block for _, block in movie.action_blocks)
    if packed != expected:
        print("action block mismatch: %d missing, %d extra" % (
            sum((expected - packed).values()), sum((packed - expected).values())), file=sys.stderr)
        return 1
    shards = []
    if a.native:
        sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "as2c"))
        from emit_avm1 import compile_movie_split
        body_lines, shards = compile_movie_split(unique, bytes_array, split=a.split if a.out else 0)
        out[3:3] = body_lines
    if a.load:
        out = as_load(out, int(a.load[0]), a.load[1], a.load[2], Path(a.movie).stat().st_size)
    if a.out:
        out_path = Path(a.out)
        out_path.parent.mkdir(parents=True, exist_ok=True)
        for stale in out_path.parent.glob(out_path.stem + "_b*.c"):
            stale.unlink()
        out_path.write_text("\n".join(as1_conversions(out, movie.version)) + "\n", encoding="utf-8", newline="\n")
        for suffix, s_lines in shards:
            shard_path = out_path.with_name(out_path.stem + suffix)
            shard_path.write_text("\n".join(as1_conversions(s_lines, movie.version)) + "\n", encoding="utf-8",
                                  newline="\n")
    print("%s: %d timeline(s), %d action block(s) including %d clip event(s), %d move(s)%s" % (
        Path(a.movie).name, len(entries), sum(packed.values()), sum(len(e) for _, t in timelines for e in t.events.values()),
        sum(p[2] == -1 for _, t in timelines for p in t.places), " -> " + a.out if a.out else " (verified in memory)"))
    print("%d unique blocks, %d code bytes before sharing, %d after" % (
        len(unique), sum(len(b) * n for b, n in packed.items()), sum(map(len, unique))))
    return 0


if __name__ == "__main__":
    sys.exit(main())
