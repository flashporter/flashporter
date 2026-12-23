#!/usr/bin/env python3
"""What will be slow on the 3DS, found on the PC without opening the game.

    python tools/speed_check.py ../hack_slash_crawl ../alter [--frames 3000] [--script play.txt] [--jobs 3]

The PC is far too fast to show it by time, but the engine decides there as on the console. So the work is counted (flash/work.h,
FLASH_WORK=1): the pixels the CPU draws instead of the GPU, canvases that went back to the CPU, packed pictures made again and
again, the memory made a frame, collections in every frame. For each game: the worst moments, the cause, and the lines of the game's
own code that can be behind it. Run `port.py --game ../<name> gen`, `assets` and `host` first.

The milliseconds are ESTIMATES (COST below). They cover the drawing and the memory only, not the game's own code: a game with no line
here can still be slow in its scripts (tools/azahar/azahar_profile.py shows that). Exit code 1: a game has a cause over the limit.
"""
import argparse
import concurrent.futures
import json
import os
import re
import subprocess
import sys
import tempfile
from pathlib import Path

KINDS = ("fill", "copy", "draw", "colour", "filter", "noise", "shape", "pixels")
# nanoseconds a pixel on the console (Azahar): estimates, see the head of this file
COST = {"fill": 3, "copy": 30, "draw": 45, "colour": 60, "filter": 150, "noise": 100, "shape": 60, "pixels": 60}
COST_UNPACK = 30
COST_MADE_KB = 0.008  # ms: clearing it and the collections it brings
COST_COLLECTION = 60  # ms: a whole one, in a frame that waits for it
LIMIT_MS = 8  # a cause under this is not told
FRAMES = 30  # flash/work.h WORK_FRAMES
LINE = re.compile(r"^WORK (\d+) ((?:[\d.]+ ){8})canvas ([\d.]+) unpacked (\d+) again (\d+) pixels ([\d.]+) tocpu (\d+) kind (-?\d+) "
                  r"size (\d+)x(\d+) made ([\d.]+) collections (\d+)")
# what in the game's code can be behind a cause
CODE = {
    "pixels": r"\.setPixel(32)?\(|\.setPixels\(|\.setVector\(",
    "copy": r"\.copyPixels\(|\.copyChannel\(|\.merge\(",
    "draw": r"\.draw\(",
    "colour": r"\.colorTransform\(|\.threshold\(|\.paletteMap\(",
    "filter": r"\.applyFilter\(|\.filters\s*=",
    "noise": r"\.noise\(|\.perlinNoise\(",
    "fill": r"\.fillRect\(|\.floodFill\(",
    "shape": r"\.graphics\.|\.drawTriangles\(",
    "memory": r"new BitmapData\(|\.clone\(\)|\.getPixels\(|\.getVector\(",
}


def parse(text):
    """-> a list of windows: {"frame", "px": {kind: thousands a frame}, "canvas", ...}"""
    found = []
    for line in text.splitlines():
        m = LINE.match(line)
        if m:
            found.append({
                "frame": int(m[1]), "px": dict(zip(KINDS, map(float, m[2].split()))), "canvas": float(m[3]),
                "unpacked": int(m[4]), "again": int(m[5]), "unpack_px": float(m[6]), "tocpu": int(m[7]),
                "tocpu_kind": KINDS[int(m[8])] if 0 <= int(m[8]) < len(KINDS) else "?", "size": "%sx%s" % (m[9], m[10]),
                "made": float(m[11]), "collections": int(m[12])})
    return found


def causes(w):
    """one window -> [(estimated ms a frame, cause, the kind for CODE)], the largest first"""
    out = [(px * COST[k] / 1000.0, "drawn by the CPU: %s" % k, k) for k, px in w["px"].items()]
    out.append((w["unpack_px"] * COST_UNPACK / 1000.0, "packed pictures made again (%d in %d frames, %d of them soon after they were packed)" % (
        w["unpacked"], FRAMES, w["again"]), "copy"))
    memory = w["made"] * COST_MADE_KB
    if w["collections"] >= FRAMES // 3:
        memory += COST_COLLECTION * w["collections"] / FRAMES
    out.append((memory, "memory: %.0f KB made a frame, %d whole collections in %d frames" % (w["made"], w["collections"], FRAMES), "memory"))
    return sorted((c for c in out if c[0] > 0), reverse=True)


def sources(game):
    for name in ("original_swf/scripts", "original"):
        if (game / name).is_dir() and next((game / name).rglob("*.as"), None):
            return game / name
    return None


def code_lines(game, kind, most=3):
    """the places in the game's code (not Flash's or Flixel's) that make this kind of work"""
    root, found = sources(game), []
    if root is None or kind not in CODE:
        return found
    for f in sorted(root.rglob("*.as")):
        part = f.relative_to(root).as_posix()
        if part.startswith(("flash/", "mx/", "org/flixel/", "mochi/", "fl/")):
            continue
        for n, line in enumerate(f.read_text(encoding="utf-8", errors="replace").splitlines(), 1):
            if re.search(CODE[kind], line) and not line.lstrip().startswith("//"):
                found.append("%s:%d  %s" % (part, n, line.strip()[:90]))
    return found[:most] + (["... and %d more" % (len(found) - most)] if len(found) > most else [])


def scripts_of(game, given):
    if given:
        return [Path(given)]
    plays = sorted((game / "tests" / "plays").glob("*/play.txt"))
    return plays or [p for p in (game / "tests" / "play_translated.txt", game / "tests" / "play.txt") if p.exists()][:1]


def program(game):
    name = json.loads((game / "port.json").read_text(encoding="utf-8")).get("name", game.name)
    found = [p for n in {name, game.name} for tail in ("_host_port", "_host") for p in (game / "build/translated").glob(n + tail + ".exe")]
    return max(found, key=lambda p: p.stat().st_mtime) if found else None


def run(game, script, frames):
    exe = program(game)
    if exe is None:
        return None, "no PC program: port.py --game %s host" % game
    env = dict(os.environ, FLASH_WORK="1")
    with tempfile.TemporaryDirectory(prefix="speed_check_") as out:  # (saves go there: each run begins without any)
        cmd = [str(exe), "--assets", str(game / "assets"), "--out", out, "--frames", str(frames), "--png-every", "0"]
        cmd += ["--script", str(script)] if script else []
        try:
            r = subprocess.run(cmd, stdin=subprocess.DEVNULL, capture_output=True, text=True, errors="replace", timeout=900, env=env)
        except subprocess.TimeoutExpired:
            return None, "not at its end after 15 minutes"
    windows = parse(r.stdout)
    if not windows:
        return None, "no WORK line: an older engine in it? (host builds it again); exit %d" % r.returncode
    return windows, "" if r.returncode == 0 else "exit code %d" % r.returncode


def report(game, windows):
    """-> (worst estimated ms, lines)"""
    lines, first = [], windows[1:] or windows  # (the first one is the start-up)
    by_cause = {}
    for w in first:
        for ms, text, kind in causes(w):
            key = text.split(" (")[0].split(":")[0] + kind
            old = by_cause.setdefault(key, {"ms": 0, "frames": 0})
            if ms >= LIMIT_MS:
                old["frames"] += FRAMES
            if ms > old["ms"]:
                old.update(ms=ms, text=text, kind=kind, at=w["frame"])
    for c in sorted(by_cause.values(), key=lambda c: -c["ms"] * c["frames"]):
        if c["frames"]:
            lines.append("  ~%.0f ms a frame at worst (frame %d), over %d ms in %d frames: %s" % (c["ms"], c["at"], LIMIT_MS, c["frames"], c["text"]))
            lines += ["      " + x for x in code_lines(game, c["kind"])]
    back = [w for w in first if w["tocpu"] and w["canvas"] > 0]
    if back:
        w = max(back, key=lambda w: w["canvas"])
        lines.append("  a canvas of %s went back to the CPU at frame %d, because of: %s" % (w["size"], w["frame"], w["tocpu_kind"]))
        lines += ["      " + x for x in code_lines(game, w["tocpu_kind"])]
    return max((sum(c[0] for c in causes(w)) for w in first), default=0), lines


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("games", nargs="+")
    ap.add_argument("--frames", type=int, default=3000)
    ap.add_argument("--script", help="for all of them (default: the game's tests/plays, else its test script)")
    ap.add_argument("--jobs", type=int, default=3)
    a = ap.parse_args()
    todo = [(Path(g).resolve(), s) for g in a.games for s in (scripts_of(Path(g).resolve(), a.script) or [None])]
    bad = 0
    with concurrent.futures.ThreadPoolExecutor(a.jobs) as pool:
        for (game, script), (windows, why) in zip(todo, pool.map(lambda t: run(t[0], t[1], a.frames), todo)):
            name = "%s (%s)" % (game.name, script.parent.name + "/" + script.name if script else "no script")
            if windows is None:
                print("%s: NOT CHECKED: %s" % (name, why))
                bad = 1
                continue
            worst, lines = report(game, windows)
            print("%s: %s; ~%.0f ms of drawing and memory in the worst %d frames%s" % (name, "SLOW" if lines else "ok", worst, FRAMES, "; " + why if why else ""))
            print("\n".join(lines), end="\n" if lines else "", flush=True)
            bad |= bool(lines)
    return bad


if __name__ == "__main__":
    sys.exit(main())
