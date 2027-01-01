#!/usr/bin/env python3
"""Can the cost of a heavy work be told before it is done? Reads jobs.bin (PORT_CFLAGS=-DPORT_JOB_LOG, platform/common/joblog.h).

    python tools/jobs.py RUN/jobs.bin [more...]          for each kind of work: time, and how well its size tells it
    python tools/jobs.py --learn A.bin --try B.bin ...   the costs learned from some plays, tried on others

A cost is a line over the sizes that are known before the work begins, fitted to one half of the records and tried on the other (or on
other plays). "Near" means within 30 % or within 0.5 ms: a planner that decides in milliseconds needs no more."""
import argparse
import bisect
import struct
from collections import defaultdict, namedtuple

import numpy as np

Record = namedtuple("Record", "seq frame end us a b kind flags n")
FRAME, PLAY, READ, UNPACK, PICTURE, FONT, PAGE, BLUR, SHADOW, GRADIENT, MATRIX, KEEP, PACK, ASK, NEED, HELP, SHOW, DROP, ROOM = range(1, 20)
NAMES = {READ: "file read by the reader", UNPACK: "unpacked by the reader", PICTURE: "picture read by the game", FONT: "font", PAGE: "texture page",
         BLUR: "blur", SHADOW: "shadow or glow", GRADIENT: "gradient filter", MATRIX: "colour matrix", KEEP: "kept copy", PACK: "frame packed"}
NEAR, NEAR_US = 0.30, 500
FORM = "<6I2BH"


def read(path):
    """-> [Record], how many are missing"""
    data = open(path, "rb").read()
    size = struct.calcsize(FORM)
    got = [Record(*struct.unpack_from(FORM, data, at)) for at in range(0, len(data) - size + 1, size)]
    return got, (got[-1].seq - got[0].seq + 1 - len(got)) if got else 0


def group(r):
    """records whose cost follows the same line: (kind, variant), or None: no work of its own"""
    if r.kind in (UNPACK, READ):
        return None if r.flags & 1 else (r.kind, 0)
    if r.kind == PAGE:
        return (PAGE, r.n & 63)
    if r.kind == PICTURE:
        return None if r.flags & 3 else (PICTURE, r.n | r.flags & 4)
    if r.kind == KEEP:
        return (KEEP, r.n)
    return (r.kind, 0) if r.kind in NAMES else None


def sizes(r):
    """what is known before the work begins"""
    if r.kind in (UNPACK, PICTURE):
        return (r.a, r.b)
    if r.kind in (BLUR, SHADOW, GRADIENT):
        return (r.a, r.a * r.b)
    if r.kind == FONT:
        return (r.a * r.a,)
    if r.kind == KEEP:
        return (r.a, r.a * r.b)
    return (r.a,)


def fit(rows):
    """the line cost = c0 + c1 * size1 + ..., nowhere below 0; each record counts by its own size (a relative error), outliers less"""
    x = np.array([(1,) + tuple(s) for s, _us in rows], float)
    y = np.array([us for _s, us in rows], float)
    scale = np.maximum(np.abs(x).max(axis=0), 1)
    weight = 1 / np.maximum(y, NEAR_US)
    c = np.zeros(x.shape[1])
    for _turn in range(12):
        c = np.linalg.lstsq(x / scale * weight[:, None], y * weight, rcond=None)[0]
        off = np.abs(x / scale @ c - y) / np.maximum(y, NEAR_US)
        weight = 1 / np.maximum(y, NEAR_US) / np.sqrt(np.maximum(off, 0.05))
    return tuple(c / scale)


def guess(model, size):
    return max(0.0, model[0] + sum(c * s for c, s in zip(model[1:], size)))


def hits(model, rows):
    """-> the share of the records, and of their time, that the line tells"""
    near = [(abs(guess(model, s) - us) <= max(NEAR * us, NEAR_US), us) for s, us in rows]
    return sum(n for n, _us in near) / len(near), sum(us for n, us in near if n) / max(1, sum(us for _n, us in near))


def leads(records):
    """-> [(frames between the asking and the need, it was there)], needs that nobody had asked for"""
    asked, out, alone = {}, [], 0
    for r in records:
        if r.kind == ASK:
            asked[r.a] = r.frame
        elif r.kind == NEED:
            if r.a in asked:
                out.append((r.frame - asked.pop(r.a), bool(r.flags & 1)))
            elif not r.flags & 1:
                alone += 1
    return out, alone


def alone(records):
    """the works of the other core without the time in which another thread of that core went before them: the helper before the frames'
    thread, both before the reader. What is left is the work's own time (and that of waiting for the card)"""
    def spans(kinds):
        return sorted((r.end - r.us, r.end) for r in records if r.kind in kinds)

    def without(r, first):
        at, end, taken = r.end - r.us, r.end, 0
        i = bisect.bisect_left(first, (at - 200000, 0))
        reached = at
        while i < len(first) and first[i][0] < end:
            a, b = max(first[i][0], reached), min(first[i][1], end)
            if b > a:
                taken += b - a
                reached = b
            i += 1
        return r._replace(us=r.us - taken)
    helper, frames = spans((HELP,)), spans((HELP, PACK, SHOW))
    return [without(r, frames) if r.kind in (READ, UNPACK) else without(r, helper) if r.kind == PACK else r for r in records]


def rows_of(files, own=False):
    out = defaultdict(list)
    for f in files:
        last = None
        for r in (alone(read(f)[0]) if own else read(f)[0]):
            g = group(r)
            if g:
                if r.kind == PACK:  # (its size is the picture: like the one before it)
                    if last is not None:
                        out[g].append(((last,), r.us))
                    last = r.us
                else:
                    out[g].append((sizes(r), r.us))
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("files", nargs="*")
    ap.add_argument("--learn", nargs="+", default=[])
    ap.add_argument("--try", nargs="+", default=[], dest="tried")
    ap.add_argument("--own", action="store_true", help="the other core's works without the time another thread of it took from them")
    a = ap.parse_args()
    learn = rows_of(a.learn or a.files, a.own)
    tried = rows_of(a.tried, a.own) if a.tried else None
    print("%-28s %8s %9s %8s %8s   told within 30 %% (or 0.5 ms)" % ("", "count", "time s", "mean ms", "most ms"))
    sums = {False: [0, 0], True: [0, 0]}  # on the other core?
    for g in sorted(learn, key=lambda g: -sum(us for _s, us in learn[g])):
        rows = learn[g]
        test = tried.get(g, []) if tried is not None else rows[1::2]
        known = rows if tried is not None else rows[::2]
        name = NAMES[g[0]] + (" %d" % g[1] if g[1] else "")
        shown = test if tried is not None and test else rows
        us = [u for _s, u in shown]
        line = "%-28s %8d %9.1f %8.2f %8.1f" % (name, len(us), sum(us) / 1e6, sum(us) / len(us) / 1000, max(us) / 1000)
        if len(known) < 20 or len(test) < 10:
            print(line + "   too few")
            continue
        near, part = hits(fit(known), test)
        t = sum(u for _s, u in test)
        sums[g[0] in (READ, UNPACK, PACK)][0] += part * t
        sums[g[0] in (READ, UNPACK, PACK)][1] += t
        print(line + "   %3.0f %% of them, %3.0f %% of their time" % (100 * near, 100 * part))
    for other, name in ((False, "the game's thread"), (True, "the other core")):
        print("%s: %.0f %% of the time told" % (name, 100 * sums[other][0] / max(1, sums[other][1])))
    for f in a.tried or a.files:
        records, lost = read(f)
        lead, alone = leads(records)
        if lead:
            far = sorted(x for x, _there in lead)
            print("%s: %d records, %d lost; %d pictures asked for in time, there %.0f %%; asked %d / %d / %d frames before (a tenth, middle, nine tenths); needed without asking %d" % (
                f.replace("\\", "/").split("/")[-2], len(records), lost, len(lead), 100 * sum(t for _x, t in lead) / len(lead),
                far[len(far) // 10], far[len(far) // 2], far[len(far) * 9 // 10], alone))


if __name__ == "__main__":
    main()
