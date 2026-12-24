#!/usr/bin/env python3
"""Run port.py commands for every game of games.txt (the folders next to flashporter).

  python tools/all_games.py check build deploy
  python tools/all_games.py --mode translated check build deploy      (the same: the only mode)
        every game translated WITH ITS OWN Flixel (docs/PORTING_GUIDE.md), with this FlashPorter (port.py
        --game): writes generated/, assets/, build/translated/ and release/ of each game
  python tools/all_games.py check build sync       also the games' own copies of the engine and their flashporter.lock
  python tools/all_games.py publish                every game's repository: commit what sync wrote and push it
                                                   (FlashPorter committed and synced first; the game's own files stay out)
  python tools/all_games.py --only kingdom,canabalt check     some games only
  python tools/all_games.py --avm1 check                    local AVM1 games beside flashporter
  python tools/all_games.py --all check                     games.txt plus local AVM1 games
  python tools/all_games.py --jobs 1 check                       one game after the other (default: 4 at a time; with azahar always 1)

A game folder is a folder beside flashporter named in games.txt (each with its port.json and its
ActionScript). Use this after every change here. The result table at the end says which game failed
at which step.
"""
import argparse
import json
import re
import subprocess
import sys
import threading
import time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ENGINE = Path(__file__).resolve().parent.parent


def game_names():
    """the game folder names of games.txt, in its order (# comments and empty lines left out)"""
    names = (ENGINE / "games.txt").read_text(encoding="utf-8").splitlines()
    return [n.strip() for n in names if n.strip() and not n.startswith("#")]


def game_folders():
    """the games of games.txt (the same list the sync workflow uses), each a folder with a port.json:
    no framework or engine is looked at or named here (2026-12-07)"""
    return sorted(p for p in (ENGINE.parent / n for n in game_names()) if (p / "port.json").exists())


def avm1_game_folders():
    """local AVM1 games beside flashporter (explicit avm1.player=true, or timeline SWF with AVM1 actions) not in games.txt"""
    listed = set(game_names())
    avm1_dir = str(ENGINE / "tools" / "avm1")
    if avm1_dir not in sys.path:
        sys.path.insert(0, avm1_dir)
    from swf import is_avm1_swf
    out = []
    for p in sorted(ENGINE.parent.iterdir()):
        if not p.is_dir() or p.name in listed:
            continue
        pj = p / "port.json"
        if not pj.exists():
            continue
        try:
            cfg = json.loads(pj.read_text(encoding="utf-8"))
        except (OSError, ValueError):
            continue
        if not isinstance(cfg, dict):
            continue
        avm1_cfg = cfg.get("avm1")
        if isinstance(avm1_cfg, dict) and "player" in avm1_cfg:
            if avm1_cfg["player"]:
                out.append(p)
            continue
        tl = cfg.get("timeline")
        if isinstance(tl, str) and tl and is_avm1_swf(p / tl):
            out.append(p)
    return out


GAMES = game_folders()


def azahar_freeze(game: Path) -> int:
    """Target freeze frame past the game's autotest script (tests/play_translated.txt or tests/play.txt)."""
    script = next((game / n for n in ("tests/play_translated.txt", "tests/play.txt") if (game / n).exists()), None)
    if script is None:
        return 300
    max_action, quit_at = 0, None
    for line in script.read_text(encoding="utf-8", errors="replace").splitlines():
        s = line.split("#", 1)[0].strip()
        m = re.match(r"^(\d+)\s+(.*)$", s)
        if not m:
            continue
        frame, body = int(m.group(1)), m.group(2).strip()
        if body.startswith("quit"):
            if quit_at is None or frame < quit_at:
                quit_at = frame
        elif frame > max_action:
            max_action = frame
    freeze = max(300, max_action + 60)
    if quit_at is not None and freeze >= quit_at:
        freeze = max(1, quit_at - 10)
    return freeze


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--mode", choices=("translated",), default="translated", help="the only mode (kept for the commands' habit)")
    ap.add_argument("--only", help="comma-separated game folder names")
    ap.add_argument("--avm1", action="store_true", help="run on local AVM1 games (port.json avm1.player=true) not in games.txt")
    ap.add_argument("--all", action="store_true", help="run on games.txt plus local AVM1 games")
    ap.add_argument("--base", action="store_true", help="every game without its port/ overrides (port.py --base)")
    ap.add_argument("--jobs", type=int, default=4, help="games at a time")
    ap.add_argument("--freeze", type=int, default=None, help="azahar freeze frame override; default plays past each game's tests/play*.txt")
    ap.add_argument("steps", nargs="+")
    a = ap.parse_args()
    if "sync-engine" in a.steps:
        print("FlashPorter has no sync-engine: it never changes a game's own engine copy")
        return 1
    if a.all:
        pool_games = GAMES + avm1_game_folders()
    elif a.avm1:
        pool_games = avm1_game_folders()
    else:
        pool_games = GAMES
    games = pool_games
    if a.only:
        want = {n.strip() for n in a.only.split(",") if n.strip()}
        games = [g for g in games if g.name in want]
        # a misspelt name ran nothing and said "0 failures" (audit F3DS-05, 2026-11-25)
        unknown = sorted(n for n in want if not any(g.name == n for g in games))
        if unknown:
            print("no such game: %s (games: %s)" % (", ".join(unknown), " ".join(g.name for g in pool_games)))
            return 1
    if not games:
        print("no game to run the steps on")
        return 1
    sys.path.insert(0, str(ENGINE / "tools"))
    from one_run import only_run
    running = only_run(ENGINE / "out" / "all_games.lock", "all_games.py")  # noqa: F841 (held until the end)
    results = []
    lock = threading.Lock()

    def one(game):
        for step in a.steps:
            # azahar: freeze past each game's play script (or --freeze), stopped early when it hangs or crashes
            if step == "azahar":
                freeze = a.freeze if a.freeze is not None else azahar_freeze(game)
                wait = max(180, freeze // 3 + 60)
                extra = ["--freeze", str(freeze), "--wait", str(wait), "--stall", "45"]
            else:
                extra = []
            cmd = [sys.executable, str(ENGINE / "tools/port.py"), "--game", str(game), "--mode", "translated"] + (["--base"] if a.base else []) + [step] + extra
            t0 = time.time()
            r = subprocess.run(cmd, cwd=ENGINE, capture_output=True, text=True, errors="replace")
            ok = r.returncode == 0
            with lock:
                results.append((game.name, step, ok))
                print("%-22s %-12s %-6s %5.0f s" % (game.name, step, "ok" if ok else "FAILED", time.time() - t0), flush=True)
                if not ok:
                    print((r.stdout or "")[-1500:])
                    print((r.stderr or "")[-1500:], flush=True)
            if not ok:
                break

    # the biggest first: at the end they would run alone
    size = {g: sum(f.stat().st_size for f in (g / "build/translated/host").glob("*.obj")) for g in games}
    with ThreadPoolExecutor(max_workers=1 if "azahar" in a.steps else max(1, a.jobs)) as pool:
        list(pool.map(one, sorted(games, key=lambda g: (-size[g], g.name))))
    failed = [x for x in results if not x[2]]
    print("\n%d games, %d failures%s" % (len(games), len(failed), "".join("\n  %s: %s" % (g, s) for g, s, _ in failed)))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
