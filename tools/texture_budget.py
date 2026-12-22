#!/usr/bin/env python3
"""How much 3DS texture memory a game's embedded pictures would take, by the rules of platform/3ds/gpu.c.

    python tools/texture_budget.py ../<name>                 the game's assets/ (translated) or romfs/
    python tools/texture_budget.py ../<name> --top 30 --budget-kb 12000
    (--json: the same as JSON; a folder of .argb files can be given in place of the game)

Each .argb picture (not lang/: a translation replaces a picture, it does not add one) is laid out
as gpu.c texture_upload_now would lay it out the first time it is drawn: pages of at most 1024 px a side, each a
power-of-two texture of 4 bytes a texel (GPU_RGBA8); cut into power-of-two pieces when that saves an eighth
(axis_pieces, SPLIT_MIN_BYTES); a low picture wider than 1024 folded (foldH); one of at most 64x64 put into a shared
256x256 texture (shared_join). The report lists the largest, the total, and the pictures that cannot be one
texture at all (more than MAX_PAGES pages, or a side over 8192 px: gpu.c texture_as makes none, so the GPU path
does not draw them; check on the console how such a picture shows).

What it does NOT tell you (read the numbers as an upper bound of a worst moment, not a measurement):
- The textures live in the linear heap only while drawn: one not drawn for TEX_IDLE frames is freed. A game never
  has all its pictures on screen at once; runtime.log's memory lines show what is really there.
- Bitmaps the game makes while it runs (new BitmapData, text, filters, render targets) are not among the files.
- A picture drawn smoothed is never cut (gpuWhole), and one whose rows are each one colour becomes a narrow
  column (rows_uniform): both are decided at run time; this assumes neither.
- Shared textures are counted by the cells a picture takes, not by whole 256x256 textures.

The idea (power-of-two padded texture payloads summed against a byte budget) is adapted from PocketPort Anything's
`texture-budget` (pocketport/geometry_budget.py), https://github.com/Alexispher/pocketport-anything, MIT License,
Copyright (c) 2026 Hcvll. The layout rules here are gpu.c's; no code of it is copied.
"""
import argparse
import json
import struct
import sys
from pathlib import Path

# platform/3ds/gpu.c (tools/tests/test_texture_budget.py checks that these are still its values)
PAGE = 1024
MAX_PAGES = 16
MAX_AXIS = 8
SPLIT_MIN_BYTES = 64 * 1024
SHARED_LARGEST = 64
TEXEL_BYTES = 4  # GPU_RGBA8
FLAGS = 0xFC000000  # tools/port.py ARGB_RLE | ARGB_PALETTE | ARGB_CHECKED | ARGB_DEFLATE | ARGB_TRIED | ARGB_OPAQUE, in the width word


def pow2(v, least):
    p = least
    while p < v:
        p <<= 1
    return p


def floor_pow2(v):
    p = 8
    while p * 2 <= v:
        p <<= 1
    return p


def axis_pieces(length, split):
    """gpu.c axis_pieces: the texture sizes of one side's pages, [] when too large"""
    sizes, at = [], 0
    while length - at > PAGE and len(sizes) < MAX_AXIS - (4 if split else 1):
        sizes.append(PAGE)
        at += PAGE
    if length - at > PAGE:
        return []
    rest = length - at
    best_m, best_sum = 1, pow2(rest, 8)
    for m in range(2, 5) if split else ():
        r, total = rest, 0
        for k in range(m):
            if r <= 0:
                break
            p = pow2(r, 8) if k == m - 1 else floor_pow2(r)
            total += p
            r -= p
        if total < best_sum:
            best_sum, best_m = total, m
    r = rest
    for k in range(best_m):
        if r <= 0:
            break
        p = pow2(r, 8) if k == best_m - 1 else floor_pow2(r)
        sizes.append(p)
        r -= p
    return sizes


def layout(w, h):
    """-> dict: how gpu.c would hold a w x h picture (kind, pages, texture bytes)"""
    cw, rh = axis_pieces(w, False), axis_pieces(h, False)
    if not cw or not rh or len(cw) * len(rh) > MAX_PAGES:
        return {"kind": "none", "pages": 0, "bytes": 0}
    kind = "whole"
    if sum(cw) * sum(rh) * TEXEL_BYTES >= SPLIT_MIN_BYTES:
        sw, sh = axis_pieces(w, True), axis_pieces(h, True)
        if sw and sh and len(sw) * len(sh) <= MAX_PAGES and sum(sw) * sum(sh) * 8 <= sum(cw) * sum(rh) * 7:
            cw, rh, kind = sw, sh, "cut"
    if w > PAGE and h <= PAGE // 2:
        fx, ph = (w + PAGE - 1) // PAGE, pow2(h, 8)
        th = pow2(fx * ph, 8)
        if th <= PAGE and fx <= MAX_AXIS and PAGE * th * 4 <= sum(cw) * sum(rh) * 5:
            return {"kind": "folded", "pages": fx, "bytes": PAGE * th * TEXEL_BYTES}
    if len(cw) * len(rh) == 1 and cw[0] <= SHARED_LARGEST and rh[0] <= SHARED_LARGEST:
        return {"kind": "shared", "pages": 1, "bytes": cw[0] * rh[0] * TEXEL_BYTES}
    return {"kind": kind, "pages": len(cw) * len(rh), "bytes": sum(cw) * sum(rh) * TEXEL_BYTES}


def argb_size(path):
    """(width, height) from a .argb file's first two words (tools/port.py convert_png), None when it is not one"""
    with open(path, "rb") as f:
        head = f.read(8)
    if len(head) != 8:
        return None
    word, h = struct.unpack("<II", head)
    w = word & ~FLAGS & 0xFFFFFFFF
    if not (0 < w <= 65535 and 0 < h <= 65535):
        return None
    return w, h


def picture_folder(game):
    """the folder the game's .argb files are in: assets/ of a translated game (port.py set_translated), else romfs/"""
    game = Path(game)
    for sub in ("assets", "romfs"):
        if (game / sub).is_dir():
            return game / sub
    if game.is_dir() and not (game / "port.json").exists():
        return game
    raise SystemExit("%s has no assets/ or romfs/: run  python tools/port.py --game <game> assets  first" % game)


def report(romfs):
    """-> dict: every picture's layout, sorted by bytes, and the totals"""
    romfs = Path(romfs)
    pictures, skipped = [], []
    for p in sorted(romfs.rglob("*.argb")):
        rel = p.relative_to(romfs).as_posix()
        if rel.startswith("lang/") or p.is_symlink():
            continue
        size = argb_size(p)
        if size is None:
            skipped.append(rel)
            continue
        pictures.append(dict(name=rel, width=size[0], height=size[1], picture_bytes=size[0] * size[1] * TEXEL_BYTES, **layout(*size)))
    pictures.sort(key=lambda x: (-x["bytes"], x["name"]))
    total = sum(x["bytes"] for x in pictures)
    pixels = sum(x["picture_bytes"] for x in pictures if x["kind"] != "none")
    kinds = {}
    for x in pictures:
        kinds[x["kind"]] = kinds.get(x["kind"], 0) + 1
    return {"pictures": pictures, "count": len(pictures), "texture_kb": total // 1024, "picture_kb": pixels // 1024,
            "kinds": kinds, "none": [x["name"] for x in pictures if x["kind"] == "none"], "not_read": skipped}


def print_report(r, top, budget_kb=None, out=sys.stdout):
    w = out.write
    w("%d pictures: %d KB of textures for %d KB of pixels (%s)\n" % (
        r["count"], r["texture_kb"], r["picture_kb"], ", ".join("%s %d" % kv for kv in sorted(r["kinds"].items()))))
    if budget_kb:
        w("against %d KB: %s\n" % (budget_kb, "all of them would fit at once" if r["texture_kb"] <= budget_kb
                                    else "all of them at once would not fit (%d KB over)" % (r["texture_kb"] - budget_kb)))
    if r["pictures"]:
        w("\n%-56s %11s  %-7s %5s %9s\n" % ("picture", "size", "kind", "pages", "KB"))
        for x in r["pictures"][:top]:
            w("%-56s %5dx%-5d  %-7s %5d %9d\n" % (x["name"][-56:], x["width"], x["height"], x["kind"], x["pages"], x["bytes"] // 1024))
    if r["none"]:
        w("\nno texture at all (more than %d pages; gpu.c texture_as gives none): %s\n" % (MAX_PAGES, ", ".join(r["none"])))
    if r["not_read"]:
        w("\nnot read as .argb: %s\n" % ", ".join(r["not_read"][:20]))
    w("NOTE: an upper bound: textures are freed when not drawn, run-time bitmaps are not here (see --help)\n")


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("game", help="the game folder (its assets/ or romfs/ is read), or a folder of .argb files")
    ap.add_argument("--top", type=int, default=20, help="pictures listed (default 20)")
    ap.add_argument("--budget-kb", type=int, help="a size to compare the total with, in KB")
    ap.add_argument("--json", action="store_true")
    a = ap.parse_args(argv)
    r = report(picture_folder(a.game))
    if a.json:
        print(json.dumps(r, indent=2))
    else:
        print_report(r, a.top, a.budget_kb)
    return 0


if __name__ == "__main__":
    sys.exit(main())
