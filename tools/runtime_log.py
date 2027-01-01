#!/usr/bin/env python3
"""Read a 3DS runtime.log: its speed lines by game state, its slow frames, its problems; or compare two of them.

    python tools/runtime_log.py summary runtime.log
    python tools/runtime_log.py compare before/runtime.log after/runtime.log
    python tools/runtime_log.py compare before/runtime.log after/runtime.log --check-peaks
    python tools/runtime_log.py summary runtime.log --check-8ms 2400
    (--json: the same as JSON)

--check-peaks exits with status 1 on unmatched windows, more reported problems, more spills to the
card, CPU fallbacks or video-memory refusals, or any increase
in a window's maximum game time, maximum render time or count of draws over 8 ms. Repeat noisy
measurements under the same emulator settings and input script before attributing a change.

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
  not the game's speed (audit/RUNTIME_LOG.md PF-01). The summary says so when the log has autotest=1.
- `gpu play` includes the wait for the screen: a 30 fps game shows ~30 ms there at 60 Hz (PF-02). It is not GPU cost.
- After 20 slow lines per speed window, current writers keep frames of at least 100 ms. Older logs may differ.
  Only a complete end line gives the total number of slow frames.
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
SLOW_LINES_MAX = 20  # FramePace_detail quota for ordinary slow lines, reset each STAT_FRAMES

HEADER = re.compile(r"^(?P<title>.*) \((?:FlashPorter|translated Flixel)\); built (?P<built>.*?); new3ds=(?P<new3ds>\d+);.*autotest=(?P<autotest>\d+)")
DOCUMENT = re.compile(r"^document (?P<doc>\S+), stage (?P<w>\d+)x(?P<h>\d+), (?P<fps>[\d.]+) fps, drawing on the (?P<on>\w+)")
STARTUP = re.compile(r"^startup (?P<ms>\d+) ms")
STATE = re.compile(r"^in (?:new )?(?P<state>.+?)\s*$")
WINDOW = re.compile(
    r"^frames (?P<frame>\d+)\s+flash fps (?P<fps>[\d.]+) \(of (?P<of>[\d.]+)\)\s+screen fps (?P<screen>[\d.]+)"
    r"\s+game avg (?P<game>[\d.]+) ms max (?P<gmax>\d+)\s+render\+upload avg (?P<render>[\d.]+) ms"
    r"\s+gpu play avg (?P<gpu>[\d.]+) ms.*?free (?P<free>\d+) KB \(linear (?P<linear>\d+) KB, lowest (?P<lowest>\d+) KB\)")
BUDGET = re.compile(r"^\s+render budget: (?P<over>\d+) of (?P<frames>\d+) over 8 ms, total (?P<total>[\d.]+) ms max (?P<peak>[\d.]+) ms")
INTERVALS = re.compile(r"^\s*flash intervals from ([0-9]{1,10}) ms:((?: [0-9]{1,10}){1,60})\s*$")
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
           "startup_ms": None, "windows": [], "draws": [], "interval_ms": [], "interval_errors": [], "slow": [], "problems": [], "end": None,
           "pressure": {"pictures_written_to_card": 0, "cpu_fallbacks": 0, "vram_refusals": 0}}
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
        m = BUDGET.match(line)
        if m:
            log["draws"].append((int(m["over"]), int(m["frames"]), float(m["total"]), float(m["peak"])))
            spot = re.match(r" at draw frame (\d+) upload (\d+) KB commands (\d+), game frame (\d+)", line[m.end():])
            if spot and len(log["draws"]) == len(log["windows"]):
                fields = ("draw_frame", "peak_upload_kb", "peak_commands", "game_frame")
                log["windows"][-1].update(zip(fields, map(int, spot.groups())))
            continue
        if line.lstrip().startswith("flash intervals "):
            m = INTERVALS.match(line)
            at = len(log["interval_ms"])
            if not m or int(m[1]) != at:
                log["interval_errors"].append("invalid or non-contiguous interval block at frame %d" % at)
            else:
                log["interval_ms"].extend(map(int, m[2].split()))
            continue
        m = SLOW.match(line)
        if m:
            log["slow"].append({k: int(m[k]) for k in ("frame", "ms", "safe", "game", "gpu")})
            continue
        m = END.match(line)
        if m:
            log["end"] = {"frame": int(m["frame"]), "slow": int(m["slow"]), "longest_ms": int(m["longest"])}
            continue
        spill = re.match(r"^no room for a block: (\d+) pictures the program made went to the card", line)
        if spill:
            log["pressure"]["pictures_written_to_card"] += int(spill[1])
        if line.startswith("GPU"):
            log["pressure"]["cpu_fallbacks"] += int("drawn on the CPU again" in line)
            log["pressure"]["vram_refusals"] += int("no video memory" in line)
        if line.startswith(PROBLEMS):
            log["problems"].append(line.strip()[:300])
    return log


def window_size(log):
    """frames between two speed lines (60 or 600), None with fewer than two lines"""
    w = log["windows"]
    return w[1]["frame"] - w[0]["frame"] if len(w) > 1 else None


def capped_windows(log):
    """Speed windows that reached the detail quota. Later long frames can still have a line.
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


def frame_intervals(log):
    """End-to-end gaps between Flash frame submissions, including waits for the next tick."""
    values = log.get("interval_ms", [])
    if not values:
        return None
    count = over = severe = peak = peak_frame = run = longest = 0
    for frame, ms in enumerate(values):
        count += ms > 0
        over += ms >= 100
        severe += ms >= 200
        run = run + 1 if ms >= 100 else 0
        longest = max(longest, run)
        if ms > peak:
            peak, peak_frame = ms, frame
    return {"count": count, "excluded": len(values) - count - int(values[0] == 0),
            "at_least_100": over, "at_least_200": severe, "longest_run": longest,
            "peak_ms": peak, "peak_frame": peak_frame}


def gap_issues(log, intervals, threshold):
    """A freeze at frame N supplies N intervals from submissions 0 through N."""
    values = log["interval_ms"]
    issues = list(log["interval_errors"])
    if intervals <= 0 or threshold <= 0:
        return ["expected a positive interval count and threshold"]
    if len(values) != intervals + 1 or not values or values[0] != 0:
        issues.append("expected submissions 0 through %d with an initial zero" % intervals)
    if any(ms == 0 for ms in values[1:]):
        issues.append("interrupted interval: record without screenshots or suspend")
    for frame, ms in enumerate(values):
        if ms >= threshold:
            issues.append("frame %d: %d ms since previous submission" % (frame, ms))
    return issues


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
    notes = list(log.get("interval_errors", []))
    if log["autotest"] == 1:
        notes.append("autotest=1: without `realtime 1` in the script, flash fps is the test's clock, not the game's speed (audit PF-01)")
    capped = capped_windows(log)
    if capped:
        notes.append("%d window(s) reached the %d-line detail quota. Later 34-99 ms frames may lack detail. "
                     "Current writers retain frames of at least 100 ms. Older logs may differ."
                     % (len(capped), SLOW_LINES_MAX))
    if log["end"] and log["end"]["slow"] > len(slow):
        notes.append("The end line counts %d more slow frame(s) than the parsed details."
                     % (log["end"]["slow"] - len(slow)))
    if log["end"] is None:
        notes.append("no end line: the game did not close normally (still running, crashed, or the log was copied early)")
    draws = log["draws"]
    n = sum(row[1] for row in draws)
    budget = {"frames": n, "over_8ms": sum(row[0] for row in draws),
              "mean_ms": round(sum(row[2] for row in draws) / n, 3), "max_ms": max(row[3] for row in draws)} if n else None
    return {"intervals": frame_intervals(log), "draw_budget": budget, "title": log["title"], "built": log["built"], "autotest": log["autotest"], "new3ds": log["new3ds"], "target_fps": log["target_fps"],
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
    if s.get("intervals"):
        w("Flash submission gaps: {count} measured, {excluded} excluded, {at_least_100} >=100 ms, "
          "{at_least_200} >=200 ms, longest run >=100 ms: {longest_run}, "
          "peak {peak_ms} ms at frame {peak_frame}\n".format(**s["intervals"]))
    if s["draw_budget"]:
        w("render (new frames only): {over_8ms} of {frames} over 8 ms, mean {mean_ms} ms, max {max_ms} ms\n".format(**s["draw_budget"]))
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


def budget_issues(log, frames):
    """Every reported game update and new draw in a fixed-length scripted run."""
    windows, draws = log["windows"], log["draws"]
    if frames <= 0 or frames % 60 or len(windows) != frames // 60 or len(draws) != len(windows):
        return ["expected one complete measurement per 60 scripted frames"]
    issues = []
    for index, (window, draw) in enumerate(zip(windows, draws)):
        end = (index + 1) * 60
        over, count, total, peak = draw
        # The first report precedes playback of the 60th list. Subsequent
        # reports include that pending list and 59 new ones.
        if window["frame"] != end or count != (59 if index == 0 else 60):
            issues.append("incomplete measurement to frame %d" % end)
        if over or peak > 8 or total > 8 * count:
            issues.append("to frame %d: render max %g ms, %d over 8 ms" % (end, peak, over))
        if window["game_max"] > 8:
            issues.append("to frame %d: game max %d ms" % (end, window["game_max"]))
    return issues


def peak_issues(before, after):
    """Strict repeat of the same scripted windows. Do not average away a local stall."""
    issues = []
    for field in ("title", "new3ds", "autotest", "target_fps", "drawing_on"):
        if before[field] != after[field]:
            issues.append("different " + field)
    # Recorded work can be faster while submission stalls on a queue or a
    # repeat. Keep legacy comparisons possible when neither log has intervals.
    if any(log["interval_ms"] or log["interval_errors"] for log in (before, after)):
        old_gaps, new_gaps = frame_intervals(before), frame_intervals(after)
        for label, log in (("before", before), ("after", after)):
            values = log["interval_ms"]
            if (log["interval_errors"] or len(values) < 2 or values[0] != 0 or 0 in values[1:]
                    or (log["windows"] and len(values) <= log["windows"][-1]["frame"])):
                issues.append(label + " incomplete submission coverage")
        if len(before["interval_ms"]) != len(after["interval_ms"]):
            issues.append("different submission coverage")
        elif old_gaps and new_gaps:
            for field in ("peak_ms", "at_least_100", "at_least_200", "longest_run"):
                if new_gaps[field] > old_gaps[field]:
                    issues.append("submission %s %d -> %d" % (field, old_gaps[field], new_gaps[field]))
    if len(after["problems"]) > len(before["problems"]):
        issues.append("more runtime problems")
    for key, count in before["pressure"].items():
        if after["pressure"][key] > count:
            issues.append("%s %d -> %d" % (key, count, after["pressure"][key]))
    for label, log in (("before", before), ("after", after)):
        frames = [row["frame"] for row in log["windows"]]
        if not frames or frames != sorted(set(frames)) or len(frames) != len(log["draws"]):
            return issues + [label + " has incomplete or repeated windows"]
    if len(before["windows"]) != len(after["windows"]):
        return issues + ["different window counts"]
    for a, b, old, new in zip(before["windows"], after["windows"], before["draws"], after["draws"]):
        frame = a["frame"]
        if (any(a[k] != b[k] for k in ("state", "frame", "of")) or old[1] != new[1]
                or any(not row[1] or row[0] > row[1] for row in (old, new))):
            issues.append("unmatched measurements at frame %d" % frame)
            continue
        for metric, x, y in (("game_max", a["game_max"], b["game_max"]),
                             ("render_max", old[3], new[3]), ("over_8ms", old[0], new[0])):
            if y > x:
                issues.append("to frame %d %s %g -> %g" % (frame, metric, x, y))
    return issues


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
    p.add_argument("--check-gaps", nargs=2, type=int, metavar=("INTERVALS", "MS"),
                   help="fail on missing intervals or submission gaps at or above MS (realtime replay without screenshots)")
    p.add_argument("--check-8ms", type=int, dest="budget_frames", metavar="FRAMES",
                   help="fail on a peak over 8 ms or missing scripted windows (multiple of 60)")
    p.add_argument("--json", action="store_true")
    p = sub.add_parser("compare", help="two runtime.logs by the same frames")
    p.add_argument("before")
    p.add_argument("after")
    p.add_argument("--check-peaks", action="store_true", help="fail on a worse or unmatched timing window")
    p.add_argument("--json", action="store_true")
    p = sub.add_parser("trace", help="read a diagnostic frame trace separately from runtime.log")
    p.add_argument("path")
    p.add_argument("--json", action="store_true")
    p.add_argument("--legacy", action="store_true", help="extract partial historic measurements from a text log")
    p.add_argument("--worker", help="join the matching file worker trace")
    p.add_argument("--assets", help="resolve image tags against the matching game assets")
    p.add_argument("--against", help="compare this capture with a matching baseline trace")
    p.add_argument("--strict", action="store_true", help="fail on loss or malformed events")
    a = ap.parse_args(argv)
    if a.cmd == "trace":
        if __package__:
            from . import frame_trace
        else:
            import frame_trace
        if a.assets and (a.legacy or a.against):
            ap.error("--assets requires one main trace")
        if a.worker and (a.legacy or a.against):
            ap.error("--worker requires one main trace")
        if a.legacy:
            if a.against:
                ap.error("legacy records cannot be compared as complete traces")
            for line in read(a.path).splitlines():
                row = frame_trace.legacy(line.strip())
                if row:
                    print(json.dumps(row))
            return int(a.strict)
        report = frame_trace.read(a.path)
        if a.worker:
            report = frame_trace.join_worker(report, frame_trace.read(a.worker))
        if a.assets:
            report = frame_trace.link_images(report, a.assets)
        if a.against:
            report = frame_trace.compare(frame_trace.read(a.against), report)
        if a.json:
            print(json.dumps(report, indent=2))
        else:
            frame_trace.describe(report)
        return int(bool(report["issues"]) and (a.strict or "header" not in report))
    if a.cmd == "summary":
        data = parse(read(a.log))
        s = summary(data)
        if a.check_gaps is not None:
            s["gap_issues"] = gap_issues(data, *a.check_gaps)
        if a.budget_frames is not None:
            s["budget_issues"] = budget_issues(data, a.budget_frames)
        print(json.dumps(s, indent=2)) if a.json else print_summary(s)
        issues = s.get("budget_issues", []) + s.get("gap_issues", [])
        if issues:
            if not a.json:
                for issue in issues:
                    print("CHECK:", issue)
            return 1
    else:
        before, after = parse(read(a.before)), parse(read(a.after))
        c = compare(before, after)
        if a.check_peaks:
            c["peak_issues"] = peak_issues(before, after)
        print(json.dumps(c, indent=2)) if a.json else print_compare(c)
        if a.check_peaks and c["peak_issues"]:
            if not a.json:
                for issue in c["peak_issues"]:
                    print("CHECK:", issue)
            return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
