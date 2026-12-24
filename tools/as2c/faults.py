#!/usr/bin/env python3
"""A game's faults on the 3DS, found by the translator before the game is built or played.

    python tools/port.py --game ../<name> gen                 tells them at its end; all of them: gen_report.txt
    python tools/as2c/faults.py ../hack_slash_crawl THE.swf THE.zip [--all] [--level 2] [--json out.json]
    python tools/as2c/faults.py --table D:/zips/*.zip         one line a cause: how many games have it, which

It is a part of the translation: as2c.py --faults gives it the linked files, the World (what the game, its libraries and our Flash have)
and the Emitter's own notes (a name nobody has, a place not translated). fault_facts.py turns the code into facts and finds what Flash
runs in every frame; fault_rules.py says what of it is slow, waits for ever, does nothing here, needs a button, is too small to read.
What is drawn is read from the SWF (fault_drawing.py). ActionScript 1 and 2: tools/avm1/avm1_faults.py. How to add a rule: README.md, "Faults".
"""
import argparse
import concurrent.futures
import glob
import json
import os
import re
import subprocess
import sys
import tempfile
from collections import namedtuple
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path[:0] = [str(HERE), str(HERE.parent)]
from fault_facts import SKIP, Game, every_frame  # noqa: E402
from fault_rules import AREAS, RULES, Ctx, Finding  # noqa: E402

Missing = namedtuple("Missing", "cls name called flash file line function")  # flash: a class of Flash, not of the game

# ---------------------------------------------------------------- in as2c.py

DYNAMIC = {"Object", "*", "Array", "Dictionary", "Proxy", "Function", "Class", "XML", "XMLList", "MovieClip"}
OF_OBJECT = {"toString", "valueOf", "hasOwnProperty", "propertyIsEnumerable", "isPrototypeOf", "setPropertyIsEnumerable", "toLocaleString",
             "constructor", "prototype", "length", "call", "apply"}
ENGINE = HERE.parents[1]


def by_name():
    """{class: names that the engine answers when the game asks by name}: the methods of the language's own types and BitmapData's table"""
    rt = (ENGINE / "as3/as3rt.c").read_text(encoding="utf-8", errors="replace")
    words = set(re.findall(r'strcmp\(\w+, "(\w+)"\)', rt))
    flash = (ENGINE / "flash/flash.c").read_text(encoding="utf-8", errors="replace")
    m = re.search(r"bitmapDataMethods\[\] = \{(.*?)\n\};", flash, re.S)
    found = {t: words for t in ("String", "Number", "int", "uint", "Boolean", "Date", "RegExp")}
    found["BitmapData"] = set(re.findall(r'\{"(\w+)"', m[1])) if m else set()
    return found


def missing_names(em):
    """what the Emitter had to leave to a look-up while the game runs although it knew the type -> [Missing]"""
    w, answered = em.w, by_name()
    given = {(t, n.name) for t, static, n, _, _ in em.not_there if static and getattr(n, "is_set", False)}  # (Haxe: Math.NaN = ...)
    below = {}
    for name in w.classes:
        for ci in w.chain(name)[1:]:
            below.setdefault(ci.name, []).append(name)
    out, seen = [], set()
    for t, static, n, cls, fn in em.not_there:
        chain = w.chain(t)
        if getattr(cls, "lib", False) or n.name in OF_OBJECT or cls.file.rel.startswith(SKIP) or (t, n.name) in given:
            continue
        if not static and any(c.name in DYNAMIC - {"Object"} or "dynamic" in getattr(c.node, "mods", ()) for c in chain) or t in ("Object", "*"):
            continue
        if n.name in answered.get(t, ()) or any(n.name in w.classes[s].members for s in below.get(t, ())):
            continue  # a class built on this one has it: the object is one of those (Event.stageX)
        if (id(n)) not in seen:
            seen.add(id(n))
            own = [c for c in chain if c.builtin or c.engine or getattr(c, "lib", False)]
            out.append(Missing(t, n.name, bool(getattr(n, "is_callee", False)), bool(own) and own[0] is chain[0], cls.file.rel, n.line,
                               "%s.%s" % (cls.name, getattr(fn, "name", None) or "?")))
    return out


def prepare(w, library, root, cfg, stage):
    """before the Emitter runs: the facts of the linked files, as the game wrote them -> Ctx"""
    lib = {id(f) for f in library}
    game = Game([f for f in w.files if id(f) not in lib], w)
    return Ctx(game, every_frame(game), [f for f in w.files if id(f) in lib], Path(root).resolve(), cfg, stage)


def worst_first(found):
    return sorted(found, key=lambda d: (-d.level, AREAS.index(d.area), -d.score, d.file, d.line))


def find(ctx, em, failed=(), movies=()):
    """after it: -> [Finding], the worst first. movies: the SWFs whose drawings are looked at too (fault_drawing.py)"""
    ctx.missing = missing_names(em)
    ctx.noted = em.noted
    ctx.movies = movies
    ctx.trouble = [("file not read", re.sub(r"^.*?([^\\/]+\.as)", r"\1", e, count=1), 3) for e in em.w.errors]
    ctx.trouble += [("translation", "%s:%d not translated: %s" % x, 3) for x in em.todos]
    ctx.trouble += [("translation", "%s:%d nobody defines %s: an error when reached" % x, 2) for x in em.undefined]
    ctx.trouble += [("translation", "the engine has no %s" % c, 3) for c in em.missing_c]
    ctx.trouble += [("translation", "the class crashed the translator: %s" % str(c).split("\n")[0], 3) for c in failed]
    for rule in RULES:
        rule(ctx)
    if movies:
        from fault_drawing import scan_all
        ctx.found += scan_all(movies)
    ctx.found = worst_first(ctx.found)
    return ctx.found


# ---------------------------------------------------------------- the report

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
                where = (d.file + (":%d" % d.line if d.line else "") + "  ") if d.file else ""
                out.append("    %s %s: %s%s%s" % ("!!" if d.level == 3 else " *", cause, where, d.text, " (and %d more there)" % (n - 1) if n > 1 else ""))
                if d.way:
                    out.append("          " + " > ".join(d.way[:1] + d.way[1:][-3:] + [d.function]))
            if most and len(ds) > most:
                out.append("       %s: %d places more (--all)" % (cause, len(ds) - most))
    return out


def head(name, found):
    return "%s: %d will be wrong or slow, %d to look at" % (name, sum(d.level == 3 for d in found), sum(d.level == 2 for d in found))


def write(path, found):
    Path(path).parent.mkdir(parents=True, exist_ok=True)  # (build/translated of a game that was not generated yet)
    Path(path).write_text(json.dumps([d._asdict() for d in found], indent=1), encoding="utf-8")


def read(path):
    return [Finding(**d) for d in json.loads(Path(path).read_text(encoding="utf-8"))]


# ---------------------------------------------------------------- the command

def title_of(path):
    """a Flashpoint zip by its title: its file has a number for a name"""
    path = Path(path)
    if path.suffix.lower() == ".zip":
        import flashpoint
        return flashpoint.launch(path)[0] or path.stem
    return path.resolve().name if path.is_dir() else path.stem


def one(path):
    """a game's folder, a SWF or a zip -> (findings or None, a note)"""
    path = Path(path).resolve()
    with tempfile.TemporaryDirectory() as tmp:
        out = Path(tmp) / "faults.json"
        if path.is_dir():
            cmd, note = [sys.executable, str(HERE.parent / "port.py"), "--game", str(path), "faults", "--faults-json", str(out)], ""
        else:
            from fault_movies import KEEP, opened
            root, cfg, stage, note = opened(path, KEEP)
            if root is None:
                return None, note
            if "avm1" in cfg:
                sys.path.insert(0, str(HERE.parent / "avm1"))
                from avm1_faults import scan
                from fault_drawing import scan_all
                return worst_first(scan(root, cfg)[0] + scan_all([Path(root).parent / "game.swf"])), note
            cmd = [sys.executable, str(HERE / "as2c.py"), "--src", str(root), "--out", tmp, "--faults", str(out), "--faults-only",
                   "--faults-swf", str(Path(root) / "game.swf")]
            if stage:
                cmd += ["--stage", "%g,%g,%g" % tuple(stage)]
        r = subprocess.run(cmd, stdin=subprocess.DEVNULL, capture_output=True, text=True, errors="replace")
        if not out.exists():
            return None, "the translator stopped: %s" % " ".join((r.stderr or r.stdout).strip().split("\n")[-1:])[-200:]
        return read(out), note


def main():
    sys.stdout.reconfigure(errors="replace")  # (a class can be named in any script; a Windows console cannot show them all)
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("games", nargs="+", help="game folders, .swf, .zip")
    ap.add_argument("--all", action="store_true", help="every place")
    ap.add_argument("--level", type=int, default=2, help="3: will be wrong or slow; 2: look at it; 1: good to know")
    ap.add_argument("--table", action="store_true")
    ap.add_argument("--json")
    ap.add_argument("--jobs", type=int, default=max(1, (os.cpu_count() or 4) // 2))
    a = ap.parse_args()
    games = [g for w in a.games for g in (sorted(glob.glob(w)) if "*" in w else [w])]
    kept, unread = {}, {}
    with concurrent.futures.ThreadPoolExecutor(min(a.jobs, len(games) or 1)) as pool:
        for path, (found, note) in zip(games, pool.map(one, games)):
            name = title_of(path)
            if found is None:
                unread.setdefault(note, []).append(name)
                continue
            while name in kept:
                name += "'"
            kept[name] = found
            if not a.table:
                print(head(name, found))
                print("\n".join(lines(found, a.level, 0 if a.all else 4)), flush=True)
    if a.table:
        columns = {d.cause for f in kept.values() for d in f if d.level >= a.level}
        print("%d games read" % len(kept))
        for c in sorted(columns, key=lambda c: -sum(any(d.cause == c and d.level >= a.level for d in f) for f in kept.values())):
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
