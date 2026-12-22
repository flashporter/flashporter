#!/usr/bin/env python3
"""Write tests/soak.txt for a game: its own play script (past the menus), then ~100 s of mixed input
(walk both ways, jump, shoot, up/down, START, taps and drags on the lower screen, the Circle Pad) up to frame 6000. For long runs in the emulator:
a game must not crash, hang or run out of memory after its scripted minute (2026-11-21: Robot Wants Kitty
and Snailiad closed after a few minutes of play, the short test scripts never got there).

    python tools/azahar/soak_script.py ../game [frames] [output file, default <game>/tests/soak.txt]
"""
import pathlib
import random
import sys

PATTERN = [  # (length in frames, events at the start, events at the end)
    (90, ["btn RIGHT down"], ["btn RIGHT up"]),
    (20, ["btn A down"], ["btn A up"]),
    (60, ["btn RIGHT down", "btn A down"], ["btn A up", "btn RIGHT up"]),
    (20, ["btn B down"], ["btn B up"]),
    (90, ["btn LEFT down"], ["btn LEFT up"]),
    (20, ["btn X down"], ["btn X up"]),
    (40, ["btn UP down"], ["btn UP up"]),
    (40, ["btn DOWN down"], ["btn DOWN up"]),
    (20, ["btn Y down"], ["btn Y up"]),
    (60, ["btn LEFT down", "btn B down"], ["btn B up", "btn LEFT up"]),
    (30, [], []),
]


# how a game leaves its title screen and starts again after a game over, when its play script does not
# (lower-screen touch = the mouse; key maps in generated/game/flash_game.c). Repeated during the run.
STARTS = {
    "fearless": ["touch 246 116", "touch up"],        # START in the menu (mouse only)
    "blockscometh": ["btn SELECT down", "btn SELECT up"],  # Space: start, and restart after a game over
    "levelup": ["touch 160 173", "touch up"],         # the READY! button
}


def touches(rnd, f):
    """taps and a slow drag on the lower screen, for games played with the mouse (always the same ones for a game)"""
    out = []
    for _ in range(3):
        out += ["%d touch %d %d" % (f, rnd.randrange(20, 300), rnd.randrange(20, 220)), "%d touch up" % (f + 8)]
        f += 24
    x, y, x1, y1 = rnd.randrange(30, 290), rnd.randrange(30, 210), rnd.randrange(30, 290), rnd.randrange(30, 210)
    for i in range(11):
        out.append("%d touch %d %d" % (f + i * 4, x + (x1 - x) * i // 10, y + (y1 - y) * i // 10))
    out.append("%d touch up" % (f + 46))
    return out, f + 60


def main():
    game = pathlib.Path(sys.argv[1])
    total = int(sys.argv[2]) if len(sys.argv) > 2 else 6000
    base = None
    for name in ("tests/play_translated.txt", "tests/play.txt"):
        if (game / name).exists():
            base = game / name
            break
    lines, last = [], 0
    if base is not None:
        for line in base.read_text().splitlines():
            t = line.strip()
            if not t or t.startswith("#"):
                continue
            f = t.split()[0]
            if f.isdigit():
                last = max(last, int(f))
                lines.append(t)
    lines.sort(key=lambda t: int(t.split()[0]))  # event lines must be in frame order
    out = ["# soak: %s, then mixed input up to frame %d (tools/azahar/soak_script.py)" % (base.name if base else "no play script", total)]
    out += lines
    f = last + 30
    # START once more (a title or a pause screen waiting for it), released before the pattern
    out += ["%d btn START down" % f, "%d btn START up" % (f + 10)]
    f += 40
    start = STARTS.get(game.name)

    def game_start(at):
        # the game's own way to start, three tries a few seconds apart (a splash may still be showing)
        ev = []
        for t in range(3):
            ev += ["%d %s" % (at + t * 200, start[0]), "%d %s" % (at + t * 200 + 6, start[1])]
        return ev

    if start:
        out += game_start(f)
        f += 620
    k = 0
    rnd = random.Random(game.name)
    while f < total - 200:
        length, first, last_events = PATTERN[k % len(PATTERN)]
        out += ["%d %s" % (f, e) for e in first]
        out += ["%d %s" % (f + length - 1, e) for e in last_events]
        f += length + 5
        k += 1
        if k % 4 == 0:
            more, f = touches(rnd, f)
            out += more
        if k % 9 == 0:  # the Circle Pad, slanted
            out += ["%d circle %.1f %.1f" % (f, rnd.choice((-1, 1)), rnd.choice((-1, -0.6, 0.6, 1))), "%d circle 0 0" % (f + 50)]
            f += 55
        if k % 40 == 0:  # now and then START (a menu, a game over screen)
            out += ["%d btn START down" % f, "%d btn START up" % (f + 10)]
            f += 30
        if start and k % 12 == 0:  # back into the game after a game over
            out += ["%d %s" % (f, start[0]), "%d %s" % (f + 6, start[1])]
            f += 20
    dest = pathlib.Path(sys.argv[3]) if len(sys.argv) > 3 else game / "tests" / "soak.txt"
    dest.write_text("\n".join(out) + "\n")
    print("wrote", dest, len(out), "lines, last frame", f)


if __name__ == "__main__":
    main()
