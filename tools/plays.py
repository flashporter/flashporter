#!/usr/bin/env python3
"""The plays a person recorded on the 3DS: list them, play them again, make tests of them.

A translated game that runs without a test script keeps its plays on the SD card, sdmc:/3ds/<game>/plays/<number>/
(platform/3ds/plays.h): the input and the clock of every frame, the save files it began with, and problem.txt when
something went wrong (a crash, an AS3 error nobody caught, no memory, a game that stands still, or the player's own mark:
L + R + SELECT).

    python tools/plays.py --game ../snailiad list                 what is on the card
    python tools/plays.py --game ../snailiad replay 12            on the PC: did the same thing happen again?
    python tools/plays.py --game ../snailiad replay 12 --azahar   in the emulator (build and deploy first)
    python tools/plays.py --game ../snailiad keep 12 death_loop   a test: <game>/tests/plays/death_loop

`port.py check` plays every test in tests/plays again: the game must reach the end without a crash and without an error
nobody caught. That it does exactly what it did when it was recorded is told but not asked: a fix may change it.

--sd <folder>: another card (a console's: the drive letter, e.g. E:\\); default: the Azahar emulator's.
--until N (replay, keep): only up to frame N. The picture of the last frame is written either way, so `replay 12 --until
4310` shows what the player saw when they marked frame 4310.
A play of an older build of the game may go another way than it did: `replay` says from which frame on.
"""
import argparse
import os
import re
import shutil
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import port  # noqa: E402


def use(module):
    """port.py run as a program is another module (__main__) than the one imported here: its game and folders count"""
    global port
    port = module


def last_frame(text):
    """the last frame a recording has the clock of (-1: none): a console that was switched off left no more of it"""
    last = -1
    for line in text.splitlines():
        m = re.match(r"(\d+) (\S+)(.*)", line)
        if m and m.group(2) in ("steps", "clock"):
            last = max(last, int(m.group(1)) + (len(m.group(3).split()) - 1 if m.group(2) == "steps" else 0))
    return last


def frames_of(text):
    """how many frames to play: a recording's own; a play written by hand has no clock: a second longer than its last input"""
    if last_frame(text) >= 0:
        return last_frame(text) + 1
    inputs = [int(m.group(1)) for m in re.finditer(r"^(\d+) \S", text, re.M)]
    return max(inputs) + 60 if inputs else 0


def until(text, frame):
    """the recording up to that frame"""
    out = []
    for line in text.splitlines():
        m = re.match(r"(\d+) (\S+)(.*)", line)
        if m and int(m.group(1)) > frame or line.startswith("# end"):
            continue
        if m and m.group(2) == "steps":
            line = "%s steps %s" % (m.group(1), " ".join(m.group(3).split()[:frame - int(m.group(1)) + 1]))
        out.append(line)
    return "\n".join(out) + "\n"


def problems(folder):
    """[(frame, kind, text)] of problem.txt"""
    f = folder / "problem.txt"
    if not f.exists():
        return []
    return [(int(m.group(1)), m.group(2), m.group(3)) for m in
            re.finditer(r"^frame (\d+): (\w+): (.*)$", f.read_text(errors="replace"), re.M)]


def plays_in(sd):
    folder = sd / "plays"
    return sorted((d for d in folder.iterdir() if d.is_dir() and (d / "play.txt").exists()), key=lambda d: d.name) if folder.is_dir() else []


def find(sd, name):
    """a play by its number on the card, or a test by its name"""
    for d in plays_in(sd):
        if d.name == name or (name.isdigit() and d.name.isdigit() and int(d.name) == int(name)):
            return d
    for d in (port.ROOT / "tests/plays" / name, Path(name)):
        if (d / "play.txt").exists():
            return d
    port.fail("no play %s in %s (list shows them)" % (name, sd / "plays"))


def errors_of(stderr):
    """the AS3 errors nobody caught, each once"""
    found = re.findall(r"as3: uncaught error(?: in an event listener[^:]*(?::[^:]*?ms\))?)?: (.*)", stderr)
    return sorted(set(found))


def run_pc(folder, frame_limit=None, name="play"):
    """plays it again on the PC. -> dict(crashed, errors, same: "the same" / "DIFFERENT from frame N" / "", picture, err)"""
    text = (folder / "play.txt").read_text(errors="replace")
    frames = frames_of(text)
    if frame_limit is not None:
        frames = min(frames, frame_limit + 1)
    text = until(text, frames - 1)
    if frames <= 0:
        port.fail("%s has no frame" % (folder / "play.txt"))
    out = port.BUILD / "plays" / name
    shutil.rmtree(out, ignore_errors=True)
    out.mkdir(parents=True)
    for f in folder.glob("*.sol"):
        shutil.copy2(f, out / f.name)  # the runner's data folder is --out: the game reads its saves there
    script = out / "play.txt"
    script.write_text(text)
    r = port.subprocess.run([str(x) for x in (port.host_exe(True), "--assets", port.ROMFS, "--out", out, "--frames", frames, "--png-every", "0",
                             "--script", script)], cwd=port.ROOT, capture_output=True, text=True, errors="replace",
                            env=dict(os.environ, FLASH_FILES_LOG=str(out / "files.log")))  # what it asked for: tools/foresee.py
    same = re.search(r"^replay: (.*)$", r.stdout or "", re.M)
    picture = out / ("frame_%05d_top.png" % (frames - 1))
    return {"crashed": r.returncode != 0, "code": r.returncode, "errors": errors_of(r.stderr or ""), "same": same.group(1) if same else "",
            "picture": picture if picture.exists() else None, "err": r.stderr or "", "frames": frames}


def run_azahar(folder, sd, frame_limit, wait):
    """plays it again in the emulator with the play's own save files; the card's are put back afterwards"""
    text = (folder / "play.txt").read_text(errors="replace")
    frames = frames_of(text) if frame_limit is None else min(frame_limit + 1, frames_of(text))
    if frames <= 0:
        port.fail("%s has no frame" % (folder / "play.txt"))
    text = until(text, frames - 1)
    work = port.BUILD / "plays" / "azahar"
    shutil.rmtree(work, ignore_errors=True)
    work.mkdir(parents=True)
    script = work / "play.txt"
    script.write_text(text)
    kept = port.BUILD / "plays_saves_kept"
    if kept.exists() and any(kept.iterdir()):
        port.fail("%s holds saves from an earlier run that did not finish: put them back into %s first" % (kept, sd))
    kept.mkdir(parents=True, exist_ok=True)
    moved = []
    try:
        for f in sorted(sd.glob("*.sol*")):
            shutil.move(str(f), str(kept / f.name))
            moved.append(f.name)
        for f in folder.glob("*.sol"):
            shutil.copy2(f, sd / f.name)
        a = argparse.Namespace(script=str(script), wait=str(wait), freeze=str(frames - 1), stall="60", stereo=False, out=None, keep_saves=True,
                               cxi=False)
        port.cmd_azahar(a)
    finally:
        for f in sd.glob("*.sol*"):
            f.unlink()
        for n in moved:
            shutil.move(str(kept / n), str(sd / n))
    log = (sd / "runtime.log").read_text(errors="replace") if (sd / "runtime.log").exists() else ""
    err = (sd / "stderr.txt").read_text(errors="replace") if (sd / "stderr.txt").exists() else ""
    differs = re.search(r"^replay: (DIFFERENT.*)$", log, re.M)
    checks = re.search(r"^replay: (\d+) of (\d+) checks", log, re.M)
    same = differs.group(1) if differs else "the same (%s checks)" % checks.group(2) if checks else ""
    crashed = "\nCRASH" in log or "the program ended itself" in log
    pic = port.OUT / "azahar_screen_top.png"
    return {"crashed": crashed, "code": 0, "errors": errors_of(err), "same": same, "picture": pic if pic.exists() else None, "err": err,
            "frames": frames, "reached": "FROZEN at frame" in log}


def cmd_list(a, sd):
    plays = plays_in(sd)
    if not plays:
        print("no plays in %s" % (sd / "plays"))
    for d in plays:
        text = (d / "play.txt").read_text(errors="replace")
        frames = last_frame(text) + 1
        print("%s  %6d frames  %s%s" % (d.name, frames, "left as usual" if "# end" in text else "NOT left as usual (or still running)",
                                        "  saves: %d" % len(list(d.glob("*.sol")))))
        for frame, kind, what in problems(d)[:8]:
            print("      frame %-6d %-7s %s" % (frame, kind, what))


def cmd_replay(a, sd):
    folder = find(sd, a.play)
    if a.azahar:
        r = run_azahar(folder, sd, a.until, a.wait)
    else:
        port.cmd_host(None, True)
        r = run_pc(folder, a.until, folder.name)
    print("\nplayed %d frames of %s" % (r["frames"], folder))
    print("the game's state: %s" % (r["same"] or "not compared (an old recording has no `check` lines)"))
    had = problems(folder)
    for e in r["errors"]:
        print("AS3 error nobody caught: %s" % e)
    if r["crashed"]:
        print("CRASHED (exit code %s)\n%s" % (r["code"], r["err"][-1500:]))
    elif r.get("reached") is False:
        print("did not reach the last frame: it stands still, or --wait is too short")
    for frame, kind, what in had:
        if a.until is not None and frame > a.until:
            continue
        again = None
        if kind == "error":
            again = any(what.strip() == e.strip() for e in r["errors"])
        elif kind == "crash":
            again = r["crashed"]
        print("then: frame %d, %s: %s\n   -> %s" % (frame, kind, what, {True: "HAPPENED AGAIN", False: "did not happen this time", None:
              "look: replay %s --until %d writes the picture of that frame" % (a.play, frame)}[again]))
    if r["picture"]:
        print("picture of the last frame: %s" % r["picture"])


def cmd_keep(a, sd):
    folder = find(sd, a.play)
    if not re.fullmatch(r"[A-Za-z0-9_-]+", a.name):
        port.fail("a test's name: letters, digits, _ and -")
    to = port.ROOT / "tests/plays" / a.name
    if to.exists():
        port.fail("%s is there already" % to)
    to.mkdir(parents=True)
    text = (folder / "play.txt").read_text(errors="replace")
    limit = a.until if a.until is not None else max(last_frame(text), frames_of(text) - 1)
    text = until(text, limit)
    had = ["# then: frame %d: %s: %s" % p for p in problems(folder) if p[0] <= limit]
    (to / "play.txt").write_text("\n".join(had + [text]) if had else text)
    for f in folder.glob("*.sol"):
        shutil.copy2(f, to / f.name)
    print("%s: %d frames, %d save files. port.py check plays it from now on" % (to, min(frames_of((folder / "play.txt").read_text(errors="replace")), limit + 1),
                                                                                  len(list(to.glob("*.sol")))))


def check_tests():
    """port.py check: every <game>/tests/plays/<name> again. An error the original game throws in Flash too is named in its
    play.txt: `# expect-uncaught <text>` (as in tests/scenarios)"""
    tests = sorted(d for d in (port.ROOT / "tests/plays").glob("*") if (d / "play.txt").exists())
    if not tests:
        return
    if port.has_overrides():
        port.cmd_host(None, True)  # recorded with the game's port/ overrides: they may take random numbers of their own
    bad = []
    for d in tests:
        r = run_pc(d, None, d.name)
        expected = re.findall(r"#\s*expect-uncaught\s+(.+)", (d / "play.txt").read_text(errors="replace"))
        errors = [e for e in r["errors"] if not any(x.strip() in e for x in expected)]
        print("recorded play %s: %d frames, %s" % (d.name, r["frames"], r["same"] or "state not compared"))
        if r["crashed"]:
            bad.append("%s: the program crashed (exit code %s)\n%s" % (d.name, r["code"], r["err"][-800:]))
        elif errors:
            bad.append("%s: an AS3 error nobody caught: %s" % (d.name, errors[0]))
    if bad:
        port.fail("recorded plays (tests/plays; plays.py replay <name> shows one):\n  " + "\n  ".join(bad))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--game", required=True)
    ap.add_argument("--sd", help="SD card root (default: the Azahar emulator's)")
    sub = ap.add_subparsers(dest="cmd", required=True)
    sub.add_parser("list")
    p = sub.add_parser("replay")
    p.add_argument("play", help="its number, or a test's name")
    p.add_argument("--azahar", action="store_true")
    p.add_argument("--wait", default="600", help="--azahar: seconds at most")
    p.add_argument("--until", type=int)
    p = sub.add_parser("keep")
    p.add_argument("play")
    p.add_argument("name")
    p.add_argument("--until", type=int)
    a = ap.parse_args()
    port.BASE_ONLY = False
    port.set_game(a.game)
    port.set_translated()
    sd = (Path(a.sd) if a.sd else port.azahar_sdmc()) / "3ds" / port.DATA_ROOT.split("/")[-1]
    if a.cmd == "replay" and a.azahar and a.sd:
        port.fail("--azahar plays what is on the emulator's card: copy the play's folder there first")
    {"list": cmd_list, "replay": cmd_replay, "keep": cmd_keep}[a.cmd](a, sd)


if __name__ == "__main__":
    main()
