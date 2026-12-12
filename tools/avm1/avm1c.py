#!/usr/bin/env python3
"""Packs an AS2 (AVM1) movie's timelines into C data for the AVM1 player of
as3/avm1.c:

    python tools/avm1/avm1c.py <movie.swf> --out <movie.c> [--symbols]
    python tools/avm1/avm1c.py <movie.swf> --verify   check packing without writing C
    python tools/avm1/avm1c.py --check          tests itself on a small SWF it writes

Writes one Avm1ClipData per timeline (the root, id 0, and every DefineSprite):
its frame scripts (DoAction blocks, in frame order), the frame labels and, with
--symbols, the exported names (Avm1Symbol). Includes DoInitAction, button and placement events. The generated file includes "avm1.h".
"""
import argparse
from collections import Counter
import math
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


def pack(timeline):
    """-> (blocks, lengths, frameFirst, labels) of one timeline"""
    frames = frames_of(timeline)
    blocks, lengths, first, labels = [], [], [0], []
    for frame in frames:
        for t in frame:
            if t.code == 12:  # DoAction
                blocks.append(t.body)
                lengths.append(len(t.body))
        first.append(len(blocks))
        labels.append(timeline.labels.get(len(first) - 1))
    return blocks, lengths, first, labels


def cstr(s):
    if s is None:
        return "NULL"
    return '"' + "".join(chr(b) if 32 <= b < 127 and b not in (34, 63, 92)
                          else "\\%03o" % b for b in s.encode("utf-8")) + '"'


def place_text(pl, records, label, emit, out, opacity):
    f, d, i, n, mat = pl
    x, y, sx, sy, angle = 0, 0, 1, 1, 0
    if mat is not None:
        a, b, c, e, x, y = mat
        sx, sy = math.hypot(a, b), math.hypot(c, e)
        if a * e - b * c < 0:
            sy = -sy
        # ADAPTATION: the AVM1 display bridge exposes rotation and scales, not skew.
        angle = math.degrees(math.atan2(b, a) if sx else math.atan2(-c, e))
    if records:
        rows = []
        for j, (flags, key, block) in enumerate(records):
            code = emit("%s_%d" % (label, j), block)
            rows.append("{%d, %d, %s, %d}" % (flags, key, code, len(block)))
        out.append("static const Avm1Event %s[] = {%s};" % (label, ", ".join(rows)))
    return "{%d, %d, %d, %s, %.12g, %.12g, %.12g, %.12g, %.12g, %d, %s, %d, %d}" % (
        f, d, i, cstr(n), x, y, sx, sy, angle, mat is not None, label if records else "NULL", len(records),
        0 if opacity is None else 1 + max(0, opacity))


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
    print("avm1c: ok (%d bytes of C)" % len(text))
    return 0


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("movie", nargs="?")
    output = ap.add_mutually_exclusive_group()
    output.add_argument("--out")
    output.add_argument("--verify", action="store_true", help="check that every action block is packed exactly once per use")
    ap.add_argument("--native", action="store_true", help="compile shared C sequences with AS2C")
    ap.add_argument("--symbols", action="store_true", help="also the exported names")
    ap.add_argument("--check", action="store_true", help="test itself on a small SWF it writes")
    a = ap.parse_args()
    if a.check:
        (Path(__file__).resolve().parent / "build").mkdir(exist_ok=True)
        return check()
    if a.movie is None or (a.out is None and not a.verify):
        ap.error("a movie with --out or --verify (or --check)")
    movie = swf.read(a.movie)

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

    for tid, timeline in timelines:
        blocks, lengths, first, labels = pack(timeline)
        places = timeline.places
        inits = movie.inits.get(tid, [])
        if not blocks and len(first) <= 1 and not places and not inits:
            continue  # nothing to run
        codes = []
        for i, block in enumerate(blocks):
            name = "code_%d_%d" % (tid, i)
            codes.append(emit(name, block))
        init_codes = []
        for i, block in enumerate(inits):
            name = "init_%d_%d" % (tid, i)
            init_codes.append(emit(name, block))
        out.append("static const unsigned char *const codes_%d[] = {%s};" % (tid, ", ".join(codes) or "NULL"))
        out.append("static const uint32_t lengths_%d[] = {%s};" % (tid, ", ".join(str(n) for n in lengths) or "0"))
        out.append("static const int32_t first_%d[] = {%s};" % (tid, ", ".join(str(n) for n in first)))
        out.append("static const char *const labels_%d[] = {%s};" % (tid, ", ".join(cstr(l) for l in labels) or "NULL"))
        if places:
            rows = [place_text(pl, timeline.events.get(j, ()), "events_%d_%d" % (tid, j), emit, out, timeline.opacity.get(j))
                    for j, pl in enumerate(places)]
            out.append("static const Avm1Place places_%d[] = {\n\t%s\n};" % (tid, ",\n\t".join(rows)))
        if inits:
            out.append("static const unsigned char *const initcodes_%d[] = {%s};" % (tid, ", ".join(init_codes)))
            out.append("static const uint32_t initlengths_%d[] = {%s};" % (tid, ", ".join(str(len(b)) for b in inits)))
        out.append("")
        entries.append("\t{%d, %d, first_%d, codes_%d, lengths_%d, labels_%d, %s, %d, %s, %s, %d}," % (
            tid, len(first) - 1, tid, tid, tid, tid, "places_%d" % tid if places else "NULL", len(places),
            "initcodes_%d" % tid if inits else "NULL", "initlengths_%d" % tid if inits else "NULL", len(inits)))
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
    out.append("const uint32_t avm1_movieBytes = %d;" % Path(a.movie).stat().st_size)
    out.append("const double avm1_movieRate = %r;" % movie.frame_rate)
    expected = Counter(block for _, block in movie.action_blocks)
    if packed != expected:
        print("action block mismatch: %d missing, %d extra" % (
            sum((expected - packed).values()), sum((packed - expected).values())), file=sys.stderr)
        return 1
    if a.native:
        sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "as2c"))
        from emit_avm1 import compile_movie
        out[3:3] = compile_movie(unique, bytes_array)
    if a.out:
        Path(a.out).parent.mkdir(parents=True, exist_ok=True)
        Path(a.out).write_text("\n".join(out) + "\n", encoding="utf-8", newline="\n")
    print("%s: %d timeline(s), %d action block(s) including %d clip event(s), %d move(s)%s" % (
        Path(a.movie).name, len(entries), sum(packed.values()), sum(len(e) for _, t in timelines for e in t.events.values()),
        sum(p[2] == -1 for _, t in timelines for p in t.places), " -> " + a.out if a.out else " (verified in memory)"))
    print("%d unique blocks, %d code bytes before sharing, %d after" % (
        len(unique), sum(len(b) * n for b, n in packed.items()), sum(map(len, unique))))
    return 0


if __name__ == "__main__":
    sys.exit(main())
