#!/usr/bin/env python3
"""Read a 3DS runtime.log: its speed lines by game state, its slow frames, its problems; or compare two of them.

    python tools/runtime_log.py summary runtime.log
    python tools/runtime_log.py compare before/runtime.log after/runtime.log
    (--json: the same as JSON)

runtime.log is written by platform/flash/main_3ds.c in sdmc:/3ds/<name>/ (Azahar: %APPDATA%/Azahar/sdmc/3ds/<name>/;
a console: the SD card). Its speed line comes every STAT_FRAMES Flash frames (60 under a test script, 600 when a person
plays), with the game's state just before it ("in PlayState").

summary: per state, the windows' flash fps, game avg/max, gpu play avg and the least free memory; the slow frames
(34 ms or more) with the part that took most of each (safe point, game, gpu play); the problem lines (CRASH, PROBLEM,
OUT OF MEMORY, LINEAR MEMORY FULL, GC ERROR, SLOW CARD).

compare: the two logs' windows matched by frame number, the way docs/PORTING_GUIDE.md mistake 66 compares two runs
"by the same frames" (AGENTS.md trap 2: numbers of different moments are not comparable). A window whose state differs
between the two logs is shown but left out of the averages: it is another workload, not a faster one.

What it does NOT tell you:
- Under a test script without `realtime 1`, every screen loop runs one Flash frame, so `flash fps` is the test's clock,
  not the game's speed (audit/PERFORMANCE_FINDINGS.md PF-01). The summary says so when the log has autotest=1.
- `gpu play` includes the wait for the screen: a 30 fps game shows ~30 ms there at 60 Hz (PF-02). It is not GPU cost.
- main_3ds.c writes at most 20 slow frame lines a speed window (the count starts again with every window); the
  last line ("the game was left at frame ...") has the full count.
- The part named for a slow frame is the largest of the three the line gives, not a proven cause.
- Azahar is not the console (AGENTS.md 6.2.7): say "Azahar" for an emulator's log.
- "built" is when main_3ds.c was last compiled; port.py compiles only changed files, so the same stamp in two logs
  does not mean the same program, nor a new one.

Adapted from the read-only telemetry triage of PocketPort Anything (pocketport/performance.py, diagnose and compare:
matched phases only, heuristic culprits, sample-count guards), https://github.com/Alexispher/pocketport-anything,
MIT License, Copyright (c) 2026 Hcvll. Rewritten for runtime.log's own lines; no code of it is copied verbatim.
"""
import argparse
import json
import re
import sys
from pathlib import Path

MAX_BYTES = 64 * 1024 * 1024  # a log of hours of play is a few MB
SLOW_LINES_MAX = 20  # main_3ds.c: slowLines < 20, set to 0 again when frames % STAT_FRAMES == 0

HEADER = re.compile(r"^(?P<title>.*) \(translated Flixel\); built (?P<built>.*?); new3ds=(?P<new3ds>\d+);.*autotest=(?P<autotest>\d+)")
DOCUMENT = re.compile(r"^document (?P<doc>\S+), stage (?P<w>\d+)x(?P<h>\d+), (?P<fps>[\d.]+) fps, drawing on the (?P<on>\w+)")
STARTUP = re.compile(r"^startup (?P<ms>\d+) ms")
STATE = re.compile(r"^in (?:new )?(?P<state>.+?)\s*$")
WINDOW = re.compile(
    r"^frames (?P<frame>\d+)\s+flash fps (?P<fps>[\d.]+) \(of (?P<of>[\d.]+)\)\s+screen fps (?P<screen>[\d.]+)"
    r"\s+game avg (?P<game>[\d.]+) ms max (?P<gmax>\d+)\s+render\+upload avg (?P<render>[\d.]+) ms"
    r"\s+gpu play avg (?P<gpu>[\d.]+) ms.*?free (?P<free>\d+) KB \(linear (?P<linear>\d+) KB, lowest (?P<lowest>\d+) KB\)")
SLOW = re.compile(r"^\s+slow frame (?P<frame>\d+): (?P<ms>\d+) ms; safe point (?P<safe>\d+), game (?P<game>\d+), gpu play (?P<gpu>\d+) ms")
END = re.compile(r"^the game was left at frame (?P<frame>\d+): (?P<slow>\d+) frames of 34 ms or more, the longest (?P<longest>\d+) ms")
PROBLEMS = ("CRASH", "PROBLEM", "OUT OF MEMORY", "LINEAR MEMORY FULL", "GC ERROR", "SLOW CARD")
PARTS = ("safe", "game", "gpu")
PART_NAMES = {"safe": "safe point", "game": "game", "gpu": "gpu play"}


def read(path):
    """the text of a runtime.log (a regular file of at most MAX_BYTES)"""
    p = Path(path)
    if not p.is_file():
        raise SystemExit("no such file: %s" % p)
    if p.stat().st_size > MAX_BYTES:
        raise SystemExit("%s is larger than %d MB" % (p, MAX_BYTES // (1024 * 1024)))
    return p.read_text(encoding="utf-8", errors="replace")


def parse(text):
    """-> dict: header (title, autotest, target fps, startup ms), windows, slow frames, problems, end line"""
    log = {"title": None, "built": None, "new3ds": None, "autotest": None, "target_fps": None, "drawing_on": None,
           "startup_ms": None, "windows": [], "slow": [], "problems": [], "end": None}
    state = "no state"
    for line in text.splitlines():
        m = HEADER.match(line)
        if m:  # a second start in the same file (the game was run again): the newest header wins
            log["title"], log["built"] = m["title"], m["built"]
            log["new3ds"], log["autotest"] = int(m["new3ds"]), int(m["autotest"])
            continue
        m = DOCUMENT.match(line)
        if m:
            log["target_fps"], log["drawing_on"] = float(m["fps"]), m["on"]
            continue
        m = STARTUP.match(line)
        if m:
            log["startup_ms"] = int(m["ms"])
            continue
        m = STATE.match(line)
        if m:
            state = m["state"]
            continue
        m = WINDOW.match(line)
        if m:
            log["windows"].append({
                "frame": int(m["frame"]), "state": state, "flash_fps": float(m["fps"]), "of": float(m["of"]),
                "screen_fps": float(m["screen"]), "game_avg": float(m["game"]), "game_max": int(m["gmax"]),
                "render_avg": float(m["render"]), "gpu_play": float(m["gpu"]), "free_kb": int(m["free"]),
                "linear_kb": int(m["linear"]), "linear_lowest_kb": int(m["lowest"])})
            continue
        m = SLOW.match(line)
        if m:
            log["slow"].append({k: int(m[k]) for k in ("frame", "ms", "safe", "game", "gpu")})
            continue
        m = END.match(line)
        if m:
            log["end"] = {"frame": int(m["frame"]), "slow": int(m["slow"]), "longest_ms": int(m["longest"])}
            continue
        if line.startswith(PROBLEMS):
            log["problems"].append(line.strip()[:300])
    return log


def window_size(log):
    """frames between two speed lines (60 or 600), None with fewer than two lines"""
    w = log["windows"]
    return w[1]["frame"] - w[0]["frame"] if len(w) > 1 else None


def capped_windows(log):
    """the speed windows that got SLOW_LINES_MAX slow frame lines: main_3ds.c writes no more in a window.
    A line written in the frames of window k (frames k*S .. k*S+S-1) names the frame before, so its window is
    (frame + 1) // S; S is the speed lines' distance, else 60 under a test script and 600 when a person plays."""
    size = window_size(log) or {1: 60, 0: 600}.get(log["autotest"])
    counts = {}
    for s in log["slow"]:
        k = (s["frame"] + 1) // size if size else 0
        counts[k] = counts.get(k, 0) + 1
    return sorted(k for k, n in counts.items() if n >= SLOW_LINES_MAX)


def largest_part(slow):
    """the part of a slow frame's line that took the most ms, and whether it was at least half of the frame"""
    part = max(PARTS, key=lambda k: slow[k])
    return part, slow[part] * 2 >= slow["ms"]


def _mean(values):
    return round(sum(values) / len(values), 2) if values else None


def by_state(windows):
    """-> {state: figures} in the order the states first came"""
    out = {}
    for w in windows:
        out.setdefault(w["state"], []).append(w)
    return {s: {"windows": len(ws), "first_frame": ws[0]["frame"], "last_frame": ws[-1]["frame"],
                "flash_fps_mean": _mean([w["flash_fps"] for w in ws]), "flash_fps_min": min(w["flash_fps"] for w in ws),
                "of": ws[-1]["of"], "game_avg_mean": _mean([w["game_avg"] for w in ws]),
                "game_max": max(w["game_max"] for w in ws), "gpu_play_mean": _mean([w["gpu_play"] for w in ws]),
                "free_kb_min": min(w["free_kb"] for w in ws), "linear_lowest_kb": min(w["linear_lowest_kb"] for w in ws)}
            for s, ws in out.items()}


def summary(log):
    """-> dict of the figures the summary prints"""
    slow = log["slow"]
    tally = {p: 0 for p in PARTS}
    mixed = 0
    for s in slow:
        part, most = largest_part(s)
        if most:
            tally[part] += 1
        else:
            mixed += 1
    notes = []
    if log["autotest"] == 1:
        notes.append("autotest=1: without `realtime 1` in the script, flash fps is the test's clock, not the game's speed (audit PF-01)")
    capped = capped_windows(log)
    if capped:
        notes.append("%d window(s) got the %d slow frame lines main_3ds.c writes in a window: their later slow frames "
                     "have no line; the end line has the full count" % (len(capped), SLOW_LINES_MAX))
    if log["end"] is None:
        notes.append("no end line: the game did not close normally (still running, crashed, or the log was copied early)")
    return {"title": log["title"], "built": log["built"], "autotest": log["autotest"], "new3ds": log["new3ds"], "target_fps": log["target_fps"],
            "drawing_on": log["drawing_on"], "startup_ms": log["startup_ms"], "window_frames": window_size(log),
            "states": by_state(log["windows"]), "slow_lines": len(slow),
            "slow_largest_part": {PART_NAMES[p]: n for p, n in tally.items()}, "slow_mixed": mixed,
            "slowest": sorted(slow, key=lambda s: -s["ms"])[:5], "end": log["end"], "problems": log["problems"],
            "notes": notes}


def compare(a, b):
    """-> dict: the windows of two logs matched by frame number, with the differences (b minus a)"""
    notes = []
    if a["title"] != b["title"]:
        notes.append("different games: %r and %r" % (a["title"], b["title"]))
    if a["autotest"] != b["autotest"]:
        notes.append("autotest %s against %s: a test script's clock against a person's play" % (a["autotest"], b["autotest"]))
    if window_size(a) != window_size(b):
        notes.append("speed lines every %s against every %s frames: the windows are not the same length" % (window_size(a), window_size(b)))
    if a["new3ds"] != b["new3ds"]:
        notes.append("new3ds=%s against new3ds=%s: different consoles" % (a["new3ds"], b["new3ds"]))
    after = {w["frame"]: w for w in b["windows"]}
    rows, same = [], []
    for w in a["windows"]:
        v = after.get(w["frame"])
        if v is None:
            continue
        row = {"frame": w["frame"], "state_before": w["state"], "state_after": v["state"],
               "same_state": w["state"] == v["state"]}
        for k in ("flash_fps", "game_avg", "gpu_play", "free_kb", "linear_lowest_kb"):
            row[k + "_before"], row[k + "_after"] = w[k], v[k]
            row[k + "_delta"] = round(v[k] - w[k], 2)
        rows.append(row)
        if row["same_state"]:
            same.append(row)
    only_a = sorted(set(w["frame"] for w in a["windows"]) - set(after))
    only_b = sorted(set(after) - set(w["frame"] for w in a["windows"]))
    if len(rows) - len(same):
        notes.append("%d window(s) are in another state in the two logs: another workload, left out of the averages" % (len(rows) - len(same)))
    if not same:
        notes.append("no window is in the same state at the same frame: nothing to compare")
    totals = {}
    for k in ("flash_fps", "game_avg", "gpu_play"):
        before, now = _mean([r[k + "_before"] for r in same]), _mean([r[k + "_after"] for r in same])
        totals[k] = {"before": before, "after": now,
                     "delta": round(now - before, 2) if before is not None and now is not None else None}
    for k in ("free_kb", "linear_lowest_kb"):
        before = min((r[k + "_before"] for r in same), default=None)
        now = min((r[k + "_after"] for r in same), default=None)
        totals[k + "_min"] = {"before": before, "after": now,
                              "delta": now - before if before is not None and now is not None else None}
    return {"windows": rows, "compared": len(same), "only_before": only_a, "only_after": only_b, "totals": totals,
            "slow_before": a["end"], "slow_after": b["end"], "problems_before": len(a["problems"]),
            "problems_after": len(b["problems"]), "notes": notes}


def _num(v):
    return "-" if v is None else ("%g" % v if isinstance(v, float) else str(v))


def print_summary(s, out=sys.stdout):
    w = out.write
    w("%s, built %s  (autotest=%s, new3ds=%s, %s fps, drawing on the %s, startup %s ms, a speed line every %s frames)\n" % (
        s["title"] or "(no title line)", s["built"] or "?", _num(s["autotest"]), _num(s["new3ds"]), _num(s["target_fps"]), s["drawing_on"] or "?",
        _num(s["startup_ms"]), _num(s["window_frames"])))
    if s["states"]:
        w("\nstate                         windows  frames        flash fps (min)   game avg  max   gpu play  free KB min  linear lowest KB\n")
        for name, f in s["states"].items():
            w("%-29s %7d  %5d-%-6d  %6s (%s) of %s  %8s  %4d  %8s  %11d  %16d\n" % (
                name[:29], f["windows"], f["first_frame"], f["last_frame"], _num(f["flash_fps_mean"]), _num(f["flash_fps_min"]),
                _num(f["of"]), _num(f["game_avg_mean"]), f["game_max"], _num(f["gpu_play_mean"]), f["free_kb_min"], f["linear_lowest_kb"]))
    else:
        w("\nno speed lines\n")
    if s["slow_lines"]:
        parts = ", ".join("%s %d" % (p, n) for p, n in s["slow_largest_part"].items())
        w("\nslow frames with a line: %d; the largest part was half or more of the frame: %s; mixed %d\n" % (s["slow_lines"], parts, s["slow_mixed"]))
        for f in s["slowest"]:
            w("   frame %d: %d ms (safe point %d, game %d, gpu play %d)\n" % (f["frame"], f["ms"], f["safe"], f["game"], f["gpu"]))
    if s["end"]:
        w("\nleft at frame %d: %d frames of 34 ms or more, the longest %d ms\n" % (s["end"]["frame"], s["end"]["slow"], s["end"]["longest_ms"]))
    if s["problems"]:
        w("\nproblems (%d):\n" % len(s["problems"]))
        for p in s["problems"][:20]:
            w("   %s\n" % p)
        if len(s["problems"]) > 20:
            w("   ... %d more\n" % (len(s["problems"]) - 20))
    for n in s["notes"]:
        w("NOTE: %s\n" % n)


def print_compare(c, out=sys.stdout):
    w = out.write
    w("frame   state (before -> after)                    flash fps       game avg ms     gpu play ms     free KB\n")
    for r in c["windows"]:
        state = r["state_before"] if r["same_state"] else "%s -> %s (DIFFERENT)" % (r["state_before"], r["state_after"])
        w("%5d   %-40s  %5s->%-5s %+6.1f  %5s->%-5s %+6.1f  %5s->%-5s %+6.1f  %+d\n" % (
            r["frame"], state[:40], _num(r["flash_fps_before"]), _num(r["flash_fps_after"]), r["flash_fps_delta"],
            _num(r["game_avg_before"]), _num(r["game_avg_after"]), r["game_avg_delta"],
            _num(r["gpu_play_before"]), _num(r["gpu_play_after"]), r["gpu_play_delta"], r["free_kb_delta"]))
    t = c["totals"]
    w("\n%d window(s) in the same state compared" % c["compared"])
    if c["only_before"] or c["only_after"]:
        w("; only in the first log: %d, only in the second: %d" % (len(c["only_before"]), len(c["only_after"])))
    w("\n")
    if c["compared"]:
        for k, name in (("flash_fps", "flash fps mean"), ("game_avg", "game avg ms mean"), ("gpu_play", "gpu play ms mean"),
                        ("free_kb_min", "free KB lowest"), ("linear_lowest_kb_min", "linear KB lowest")):
            w("   %-18s %s -> %s (%s)\n" % (name, _num(t[k]["before"]), _num(t[k]["after"]),
                                            "%+g" % t[k]["delta"] if t[k]["delta"] is not None else "-"))
    sb, sa = c["slow_before"], c["slow_after"]
    if sb and sa:
        w("   %-18s %d -> %d (the longest %d -> %d ms)\n" % ("frames of 34+ ms", sb["slow"], sa["slow"], sb["longest_ms"], sa["longest_ms"]))
    w("   %-18s %d -> %d\n" % ("problem lines", c["problems_before"], c["problems_after"]))
    for n in c["notes"]:
        w("NOTE: %s\n" % n)


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("summary", help="one runtime.log by state, its slow frames and problems")
    p.add_argument("log")
    p.add_argument("--json", action="store_true")
    p = sub.add_parser("compare", help="two runtime.logs by the same frames")
    p.add_argument("before")
    p.add_argument("after")
    p.add_argument("--json", action="store_true")
    a = ap.parse_args(argv)
    if a.cmd == "summary":
        s = summary(parse(read(a.log)))
        print(json.dumps(s, indent=2)) if a.json else print_summary(s)
    else:
        c = compare(parse(read(a.before)), parse(read(a.after)))
        print(json.dumps(c, indent=2)) if a.json else print_compare(c)
    return 0


if __name__ == "__main__":
    sys.exit(main())
