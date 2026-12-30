#!/usr/bin/env python3
"""Play a game on the PC with a few presses at places of its stage, and put the pictures of the run on one sheet to look at.

    python tools/pictures/click_play.py ../<game> OUT --stage 720x400 --frames 2700 --every 150 --from 1500 \\
        [--watch "gameHolder.currentCell,_currentframe"] [--do "630 set _root.episode 2"] [--keys 900-960:LEFT] 640:360,205 900:360,337 ...

640:360,205 presses the stage at 360,205 in frame 640; 640:sheet:832,455 at the place that is at 832,455 on a sheet of an earlier
run (the label above each picture is taken off: read by eye, it moved a press onto the next number of a dial, 2026-12-25). The stage is taken to lie on the lower screen as it does without a
port/ override: as wide as the screen, in the middle. --keys holds a button. --do is a command of the script's `do` (set, call, log;
platform/common/script.h) in a frame, as often as needed: to begin at a later part of the game (say in a report that the part was not reached by
playing). The sheets are of the pictures the game WROTE, from --from on: asking
for a frame that --every does not reach cannot fail (a throwaway script of this kind did, 2026-12-25), and a press after the
last frame, a game that is not built, or a run without a picture is said at once.
"""
import argparse
import os
import re
import subprocess
import sys
from pathlib import Path

from PIL import Image

sys.path.insert(0, str(Path(__file__).resolve().parent))
import picture_sheets  # noqa: E402

HELD = 6  # frames a press lasts
CELL = (500, 294)  # one picture of a sheet


def press(text):
    """'640:360,205' -> (640, 360, 205, False); '640:sheet:832,455' -> (640, 832, 455, True)"""
    m = re.fullmatch(r"(\d+):(sheet:)?(\d+),(\d+)", text)
    if m is None:
        raise argparse.ArgumentTypeError("a press is frame:x,y or frame:sheet:x,y, not %r" % text)
    return int(m[1]), int(m[3]), int(m[4]), m[2] is not None


def on_stage(x, y, stage):
    """the stage place at x,y of a sheet (picture_sheets.write_sheets lays it out)"""
    scale = picture_sheets.fitted(stage, CELL)
    left, top = picture_sheets.INSET
    return round((x % CELL[0] - left) / scale), round((y % CELL[1] - top) / scale)


def script(presses, stage, frames):
    """the lines of the game's --script: presses at stage places as touches of the lower screen (320 x 240)"""
    scale = min(320 / stage[0], 240 / stage[1])
    left, top = (320 - stage[0] * scale) / 2, (240 - stage[1] * scale) / 2
    lines, free = [], 0
    for frame, x, y in sorted(presses):
        if frame + HELD >= frames:
            raise ValueError("the press in frame %d is after the last frame (%d)" % (frame, frames))
        if frame < free:
            raise ValueError("the press in frame %d begins before the one before it ends (%d)" % (frame, free))
        if not (0 <= x < stage[0] and 0 <= y < stage[1]):
            raise ValueError("%d,%d is not on the stage (%d x %d)" % (x, y, *stage))
        lines += ["%d touch %d %d" % (frame, round(left + x * scale), round(top + y * scale)), "%d touch up" % (frame + HELD)]
        free = frame + HELD
    return "\n".join(lines) + "\n"


def orders(commands, keys):
    """--do and --keys as lines of the script ("do" and "btn", platform/common/script.h)"""
    lines = []
    for text in commands:
        m = re.fullmatch(r"(\d+) ((set|call|log|why|ifis|ifnot)\?? \S.*)", text)
        if m is None:
            raise ValueError("--do is 'frame command', like '630 set _root.episode 2', not %r" % text)
        lines.append("%s do %s" % (m[1], m[2]))
    for text in filter(None, keys.split(",")):
        m = re.fullmatch(r"(\d+)-(\d+):(A|B|X|Y|L|R|ZL|ZR|UP|DOWN|LEFT|RIGHT|SELECT|START)", text)
        if m is None or int(m[1]) >= int(m[2]):
            raise ValueError("--keys is from-to:BUTTON,... not %r" % text)
        lines += ["%s btn %s down" % (m[1], m[3]), "%s btn %s up" % (m[2], m[3])]
    return "".join(s + "\n" for s in lines)


def written(out, first=0):
    """the stage pictures that are there, from frame `first` on, in order"""
    found = sorted((int(m[1]), p) for p in out.glob("frame_*_stage.png") if (m := re.fullmatch(r"frame_(\d+)_stage\.png", p.name)))
    return [p for frame, p in found if frame >= first]


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("game", type=Path)
    ap.add_argument("out", type=Path, help="a folder for the pictures; those of an earlier run in it are replaced")
    ap.add_argument("presses", nargs="*", type=press, metavar="frame:x,y")
    ap.add_argument("--stage", default="720x400")
    ap.add_argument("--frames", type=int, default=1800)
    ap.add_argument("--every", type=int, default=150)
    ap.add_argument("--from", type=int, default=0, dest="first")
    ap.add_argument("--watch", default="")
    ap.add_argument("--do", default=[], dest="commands", action="append", metavar="'frame command'")
    ap.add_argument("--keys", default=[], action="append", metavar="from-to:BUTTON,...")
    ap.add_argument("--timeout", type=int, default=110)
    a = ap.parse_intermixed_args(argv)  # (presses after an option: parse_args of Python 3.10 to 3.12 refuses them)
    stage = tuple(int(n) for n in a.stage.split("x"))
    presses = [(f, *(on_stage(x, y, stage) if sheet else (x, y))) for f, x, y, sheet in a.presses]
    try:
        lines = script(presses, stage, a.frames) + orders(a.commands, ",".join(a.keys))
        # in the order of the frames: a line after a later one would wait for that one's frame
        lines = "".join(sorted(filter(str.strip, lines.splitlines(True)), key=lambda s: int(s.split()[0])))
    except ValueError as e:
        ap.error(str(e))
    exes = [p for p in sorted((a.game / "build/translated").glob("*_host*")) if p.suffix in (".exe", "") and p.is_file()]
    if len(exes) != 1:
        ap.error("%s: %d built PC games (tools/port.py check builds one)" % (a.game / "build/translated", len(exes)))
    a.out.mkdir(parents=True, exist_ok=True)
    for old in [*a.out.glob("frame_*.png"), *a.out.glob("sheet_*.png")]:
        old.unlink()
    (a.out / "script.txt").write_text(lines)
    r = subprocess.run([str(exes[0].resolve()), "--assets", str(a.game / "assets"), "--out", str(a.out), "--frames", str(a.frames), "--png-every", str(a.every),
                        "--script", str(a.out / "script.txt")], stdin=subprocess.DEVNULL, capture_output=True, env=dict(os.environ, FLASH_WATCH=a.watch),
                       timeout=a.timeout)
    said = r.stderr.decode("utf-8", "replace").splitlines()
    (a.out / "said.txt").write_text("\n".join(said), encoding="utf-8")
    print("exit %d" % r.returncode)
    print("\n".join([s for s in said if s.startswith("watch")][-14:]))
    print("\n".join(dict.fromkeys(s for s in said if "as3:" in s or "avm1:" in s or "uncaught" in s)))
    pictures = [(p, Image.open(p)) for p in written(a.out, a.first)]
    if not pictures:
        print("no picture from frame %d on (every %d of %d)" % (a.first, a.every, a.frames))
        return 1
    for sheet in picture_sheets.write_sheets(pictures, a.out, cols=3, rows=3, cell=CELL):
        print(sheet)
    return r.returncode


if __name__ == "__main__":
    sys.exit(main())
