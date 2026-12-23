#!/usr/bin/env python3
"""A game's faults on the 3DS, found in its code before anybody plays it.

    python tools/gamescan/scan.py ../hack_slash_crawl ../alter [--all] [--level 2] [--json out.json]
    python tools/gamescan/scan.py --table ../a new.swf D:/zips/*.zip       one line a cause: how many games have it, which
    python tools/gamescan/scan.py game.swf                    a SWF or a zip with one in it: nothing is translated or built

Nothing is run. reader.py turns the ActionScript into facts and finds what Flash runs in every frame; rules.py says what of it is slow,
waits for ever, does nothing here, needs a button, is too small to read. tools/speed_check.py counts the drawing in a run and gives it
numbers. AVM1 games (ActionScript 1 and 2) are not read yet. See README.md for how to add a rule.
"""
import argparse
import concurrent.futures
import glob
import json
import os
import re
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path[:0] = [str(HERE), str(HERE.parent)]
from reader import Game, every_frame  # noqa: E402
from rules import AREAS, RULES, Ctx  # noqa: E402

KEEP = HERE.parents[1] / "out" / "gamescan"  # the code of the SWFs read so far


def config(root):
    p = root / "port.json"
    return json.loads(p.read_text(encoding="utf-8")) if p.exists() else {}


def sources(root, cfg):
    """the folders of ActionScript 3, or [] (an AVM1 game)"""
    src = (cfg.get("translated") or {}).get("src")
    if (cfg.get("translated") or {}).get("avm1") or cfg.get("avm1"):
        return []
    for n in [src] if src else ["original_swf/scripts", "original"]:
        if (root / n).is_dir() and next((root / n).rglob("*.as"), None):
            return [root / n]
    return []


def stage_of(root):
    """(width, height, frame rate) from what port.py wrote, or None"""
    p = root / "generated/game/flash_game.c"
    m = p.exists() and re.search(r"Flash_game = \{(?:\"(?:\\.|[^\"])*\", ){2}(\d+), (\d+), \w+, ([\d.]+)", p.read_text(encoding="utf-8", errors="replace"))
    return (int(m[1]), int(m[2]), float(m[3])) if m else None


def scan(root, cfg=None, stage=None, rules=RULES):
    """-> (findings, the worst first; Game) or (None, None) without ActionScript 3"""
    root = Path(root).resolve()
    cfg = config(root) if cfg is None else cfg
    src = sources(root, cfg)
    if not src:
        return None, None
    game = Game(src)
    ctx = Ctx(game, every_frame(game), root, cfg, stage or stage_of(root))
    for rule in rules:
        rule(ctx)
    ctx.found.sort(key=lambda d: (-d.level, AREAS.index(d.area), -d.score, d.file, d.line))
    return ctx.found, game


def places(found):
    """findings of the same cause as one: [(first, how many)], in the order of the first"""
    kept = {}
    for d in found:
        kept.setdefault((d.area, d.cause, d.function if d.area == "speed" else d.text), []).append(d)
    return [(ds[0], len(ds)) for ds in kept.values()]


def lines(found, level=2, most=4):
    """-> the report's lines: per area the causes, of each cause at most `most` places"""
    out = []
    for area in AREAS:
        of = [d for d in found if d.area == area and d.level >= level]
        causes = {}
        for d, n in places(of):
            causes.setdefault(d.cause, []).append((d, n))
        if causes:
            out.append("  %s" % area.upper())
        for cause, ds in sorted(causes.items(), key=lambda c: (-c[1][0][0].level, -c[1][0][0].score)):
            for d, n in ds[:most] if most else ds:
                where = "%s:%d  " % (d.file, d.line) if d.file else ""
                out.append("    %s %s: %s%s%s" % ("!!" if d.level == 3 else " *", cause, where, d.text, " (and %d more there)" % (n - 1) if n > 1 else ""))
                if d.way:
                    out.append("          " + " > ".join(d.way[:1] + d.way[1:][-3:] + [d.function]))
            if most and len(ds) > most:
                out.append("       %s: %d places more (--all)" % (cause, len(ds) - most))
    return out


def one(path):
    """a game's folder, a SWF or a zip -> (name, findings or None, a note, files read, files not parsed)"""
    path = Path(path).resolve()
    try:
        if path.is_file():
            from movie import opened
            root, cfg, stage, note = opened(path, KEEP)
            if root is None:
                return path.stem, None, note, 0, 0
            found, game = scan(root, cfg, stage)
        else:
            note = ""
            found, game = scan(path)
    except Exception as e:  # noqa: BLE001 - one game must not stop the others
        return path.stem, None, "THE SCAN FAILED: %s: %s" % (type(e).__name__, e), 0, 0
    if found is None:
        return path.name, None, "no ActionScript 3", 0, 0
    return path.name if path.is_dir() else path.stem, found, note, game.files, len(game.errors)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("games", nargs="+", help="game folders, .swf, .zip")
    ap.add_argument("--all", action="store_true", help="every place")
    ap.add_argument("--level", type=int, default=2, help="3: will be wrong or slow; 2: look at it; 1: good to know")
    ap.add_argument("--table", action="store_true")
    ap.add_argument("--json")
    ap.add_argument("--jobs", type=int, default=max(1, (os.cpu_count() or 4) // 2))
    a = ap.parse_args()
    games = [g for w in a.games for g in (sorted(glob.glob(w)) if "*" in w else [w])]
    kept, unread, columns = {}, {}, []
    with concurrent.futures.ProcessPoolExecutor(min(a.jobs, len(games) or 1)) as pool:
        for name, found, note, files, errors in pool.map(one, games):
            if found is None:
                unread.setdefault(note, []).append(name)
                continue
            kept[name] = found
            columns += [d.cause for d in found if d.level >= a.level and d.cause not in columns]
            if not a.table:
                print("%s: %d will be wrong or slow, %d to look at (%d files%s)" % (name, sum(d.level == 3 for d in found), sum(d.level == 2 for d in found),
                                                                                  files, ", %d NOT PARSED" % errors if errors else ""))
                print("\n".join(lines(found, a.level, 0 if a.all else 4)), flush=True)
    if a.table:
        columns = list(dict.fromkeys(columns))
        columns.sort(key=lambda c: -sum(any(d.cause == c and d.level >= a.level for d in f) for f in kept.values()))
        print("%d games read" % len(kept))
        for c in columns:
            of = [(sum(d.level == 3 for d in f if d.cause == c), sum(d.level == 2 for d in f if d.cause == c), n) for n, f in kept.items()]
            of = sorted((x for x in of if x[0] or x[1]), reverse=True)
            print("%-26s %3d games, %3d of them surely: %s" % (c, len(of), sum(1 for x in of if x[0]), ", ".join(
                "%s %s" % (n[:24], "%d!" % s if s else m) for s, m, n in of[:12])))
    for note, names in unread.items():
        print("NOT READ, %s: %d (%s)" % (note, len(names), ", ".join(n[:24] for n in names[:6])))
    if a.json:
        Path(a.json).write_text(json.dumps({n: [d._asdict() for d in f] for n, f in kept.items()}, indent=1), encoding="utf-8")


if __name__ == "__main__":
    main()
