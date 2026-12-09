#!/usr/bin/env python3
"""Translate every Flixel game with its OWN Flixel sources (as2c) and count what
is not translated yet, by kind, over all games. The goal of docs/AS2C_GENERAL_PLAN.md: no AS2C_TODO,
no skipped file and no hand-written compat code in any game.

    python tools/as2c/tests/translated_survey.py              all games
    python tools/as2c/tests/translated_survey.py kingdom   one game

Output: build/translated/<game>/ (the generated C) and a table on the console.
"""
import pathlib
import re
import subprocess
import sys
from collections import Counter

HERE = pathlib.Path(__file__).resolve().parent
AS2C = HERE.parent / "as2c.py"
GITHUB = HERE.parents[3]
OUT = HERE / "build" / "translated"

# game folder -> (game sources, the game's own Flixel sources, skip patterns relative to the sources)
GAMES = {
    "kingdom": ("original", "original/org/flixel", []),
    "anodyne": ("original/intra/src", "original/intra/src/org/flixel", []),
    # decompiled again from the SWFs (_swf_sources) with FFDec: the untouched original code
    "fearless": ("original_swf/scripts", "original_swf/scripts/org/flixel", []),
    "blockscometh": ("original_swf/scripts", "original_swf/scripts/org/flixel", []),
    "canabalt": ("original_swf/scripts", "original_swf/scripts/com/adamatomic/flixel", []),
    "levelup": ("original_swf/scripts", "original_swf/scripts/com/adamatomic/flixel", []),
    "robotwantskitty": ("original_swf/scripts", "original_swf/scripts/org/flixel", []),
    "snailiad": ("original_swf/scripts", "original_swf/scripts/org/flixel", []),
}


def run(name):
    src, flixel, skip = GAMES[name]
    game = GITHUB / name
    out = OUT / name
    if out.exists():
        for f in out.glob("*"):
            f.unlink()
    out.mkdir(parents=True, exist_ok=True)
    cmd = [sys.executable, str(AS2C), "--src", str(game / src), "--library", str(game / flixel), "--out", str(out)] + (["--skip"] + skip if skip else [])
    r = subprocess.run(cmd, capture_output=True, text=True, errors="replace")
    kinds = Counter()
    for c in out.glob("*.c"):
        for m in re.finditer(r'AS2C_TODO\("([^"]*)"\)', c.read_text(encoding="utf-8", errors="replace")):
            kinds[m.group(1)] += 1
    rep = (out / "gen_report.txt").read_text(encoding="utf-8", errors="replace") if (out / "gen_report.txt").exists() else r.stderr[-2000:]
    crashed = re.search(r"classes that crashed the tool: (\d+)", rep)
    return kinds, int(crashed.group(1)) if crashed else -1, rep


def main():
    names = sys.argv[1:] or list(GAMES)
    total = Counter()
    for n in names:
        kinds, crashed, rep = run(n)
        print("%-16s todo %5d  crashed %d" % (n, sum(kinds.values()), crashed))
        for k, v in kinds.items():
            total["%s" % k] += v
    print("\nall games, by kind:")
    for k, v in total.most_common():
        print("%6d  %s" % (v, k))


if __name__ == "__main__":
    main()
