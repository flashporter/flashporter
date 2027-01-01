#!/usr/bin/env python3
"""Long plays of many games in several Azahar windows at once.

    python tools/azahar/azahar_farm.py [--games a,b] [--windows 4] [--frames 6000] [--mode normal,64] [--flat] [--script a.txt,b.txt] --farm DIR --out DIR

Each game has a window of its own, other games beside it. Every window is a copy of Azahar with a folder of its own (settings, SD card), in --farm: the user's saves, settings and
open windows are not touched, and the same game can run twice. Without a speed limit: the times in runtime.log are the
emulated console's own, only the wait is shorter. Mode 64: the memory of a console that gives the game 64 MB, written
into the copy of the .3dsx (platform/flash/main_3ds.c simLeft; no build of its own). The play is tests/long.txt of the
game, else one that tools/azahar/soak_script.py makes up. Build the games first (all_games.py build). The first minute of all games, is it
at full speed: --seconds 60 --mode 64 --every 100. Without --games: those
of games.txt and every other built one with a tests/long.txt.

Results: DIR/<game>-<mode>/ (runtime.log, stderr.txt, crash.txt, the screens of the last frame, the script) and
DIR/table.txt, a line for each run: frames, slowest and average fps, longest frame, memory, problems.
"""
import argparse
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import threading
import time
from pathlib import Path

ENGINE = Path(__file__).resolve().parents[2]
SIM_MARK = b"FP_SIM_LEFT_KB="
SIM_KB = 56328
BAD = ("OUT OF MEMORY", "PROBLEM at", "CRASH", "LINEAR MEMORY FULL", "found no room", "drawn on the CPU again", "UNCAUGHT", "missing embedded", "truncated embedded",
       "no video memory", "pictures not drawn", "scene texture could not be made")  # (the last: the top screen stands still, the game goes on)


def find_azahar():
    for f in sorted((Path.home() / "Downloads").glob("azahar*/azahar.exe")):
        return f.parent
    sys.exit("azahar_farm: no unpacked Azahar in Downloads (--azahar FOLDER)")


def make_window(farm, n, source, stereo, speed=0, picture=None):
    """the copy number n: the program copied once, settings from the user's own with this window's folders"""
    at = farm / ("w%d" % n)
    if not (at / "azahar.exe").exists():
        shutil.copytree(source, at, dirs_exist_ok=True)
    user = at / "user"
    mine = Path(os.environ["APPDATA"]) / "Azahar"
    for d in ("nand", "sysdata"):
        if (mine / d).is_dir() and not (user / d).exists():
            shutil.copytree(mine / d, user / d)
    (user / "config").mkdir(parents=True, exist_ok=True)
    (user / "sdmc/3ds").mkdir(parents=True, exist_ok=True)
    want = {"sdmc_directory": (user / "sdmc").as_posix() + "/", "nand_directory": (user / "nand").as_posix() + "/", "frame_limit": str(speed),
            "use_vsync": "false", "use_gdbstub": "false", "render_3d": "1" if stereo else "0", "check_for_update_on_start": "false",
            "volume": "0", "layout_option": "0", "confirmClose": "false", "firstStart": "false"}
    want.update({"software": {"graphics_api": "0"}, "native": {"resolution_factor": "1"}}.get(picture, {}))
    lines = []
    for line in (mine / "config/qt-config.ini").read_text(encoding="utf-8-sig", errors="replace").splitlines():
        key = line.split("=")[0]
        plain = key.replace("\\default", "")
        if plain in want:
            line = key + "=" + ("false" if key.endswith("\\default") else want[plain])
        lines.append(line)
    (user / "config/qt-config.ini").write_text("\n".join(lines) + "\n", encoding="utf-8")
    return at


def names(game):
    cfg = json.loads((game / "port.json").read_text(encoding="utf-8"))
    name = cfg.get("name", game.name)
    data = cfg.get("data_root", "").rstrip("/").split("/")[-1]
    return name, data or name


def the_program(game, name):
    for f in (game / "build/translated/3ds" / (name + ".3dsx"), game / "release" / (name + ".3dsx")):
        if f.exists():
            return f
    return None


def small_memory(program, to):
    """a copy of the .3dsx with the 64 MB of a console switched on"""
    data = bytearray(program.read_bytes())
    at = data.find(SIM_MARK)
    if at < 0 or data.find(SIM_MARK, at + 1) >= 0:
        raise ValueError("no place for the memory limit in %s: build it with this FlashPorter" % program.name)
    struct.pack_into("<I", data, at + 16, SIM_KB)
    to.write_bytes(data)


def rate_of(game):
    """the game's frames a second: port.json's document, else the head of its SWF"""
    cfg = json.loads((game / "port.json").read_text(encoding="utf-8"))
    doc = (cfg.get("translated") or {}).get("document") or {}
    if doc.get("frameRate"):
        return float(doc["frameRate"])
    sys.path.insert(0, str(ENGINE / "tools/as2c"))
    from fault_movies import head
    movies = sorted((game / "original").glob("*.swf"), key=lambda f: -f.stat().st_size)
    return head(movies[0].read_bytes())[0][2] if movies else 60.0


def freezes(log):
    """the frames in which the game itself stood still for 300 ms or more, and what for: [text]. (The time of the pictures that a test
    saves is not in them: main_3ds.c dumpMs)"""
    found = []
    for m in re.finditer(r"slow frame (\d+): \d+ ms; safe point (\d+), game (\d+),.*?made (\d+) KB.*?avm1 (\d+) enterFrame (\d+) stage (\d+).*?files \d+ in (\d+) ms", log):
        frame, safe, game, made, avm1, enter, stage, files = map(int, m.groups())
        if safe + game >= 300:
            # files are read inside one of the others: taken out of the longest. What is in none of them ran in an event (a click, a
            # loaded file), or before or after the frame's own work
            inside = {"enterFrame": max(avm1, enter), "drawing": stage, "events and the rest": max(0, game - max(avm1, enter) - stage)}
            longest = max(inside, key=inside.get)
            inside[longest] -= min(files, inside[longest])
            parts = dict(inside, **{"reading files": files, "collecting": safe})
            found.append((safe + game, frame, max(parts, key=parts.get), made))
    if not found:
        return []
    found.sort(reverse=True)
    return ["stood still %d times, %.0f s in all: %s" % (len(found), sum(f[0] for f in found) / 1000, ", ".join(
        "%.1f s at %d (%s, %d MB made)" % (ms / 1000, frame, why, made / 1024) for ms, frame, why, made in found[:4]))]


def played_seconds(text):
    """in how many seconds (60 frames) of a recording the player did something: a touch, a button or the stick, held ones too"""
    seconds, held = set(), {}
    for m in re.finditer(r"^(\d+) (btn|touch|circle) (\S+) ?(\S*)", text, re.M):
        at = int(m.group(1))
        what = "btn " + m.group(3) if m.group(2) == "btn" else m.group(2)
        down = {"btn": m.group(4) == "down", "touch": m.group(3) != "up", "circle": (m.group(3), m.group(4)) != ("0", "0")}[m.group(2)]
        seconds.add(at // 60)
        if what in held:
            seconds.update(range(held.pop(what) // 60, at // 60 + 1))
        if down:
            held[what] = at
    return len(seconds)


def most_played(game):
    """(the play of the game with the most playing in it, its last frame): tests/long.txt, tests/plays/ and what a person played on
    Azahar's card (only read); (None, 0): nobody played it yet. Not the one of the most frames: that may be a title screen left open. A long.txt made by
    repeating a short play counts only when there is no other: Relic of War's pressed buttons for 69 seconds, all but a few of them
    in the box that asks for a name"""
    card = Path(os.environ.get("APPDATA", "")) / "Azahar/sdmc/3ds" / names(game)[1] / "plays"
    best, most = (None, 0), (False, 0, 0)
    for f in [game / "tests/long.txt", *sorted(game.glob("tests/plays/*/play.txt")), *sorted(card.glob("*/play.txt"))]:
        if f.is_file():
            text = f.read_text(encoding="utf-8", errors="replace")
            last = max((int(x) for x in re.findall(r"^(\d+) ", text, re.M)), default=0)
            worth = (not text.startswith("# made from a short play"), played_seconds(text), last)
            if worth > most:
                most, best = worth, (f, last)
    return best


def play_of(game, frames, to):
    own = game / "tests/long.txt"
    if own.exists():
        to.write_text(own.read_text(encoding="utf-8"), encoding="utf-8")
    else:
        subprocess.run([sys.executable, str(ENGINE / "tools/azahar/soak_script.py"), str(game), str(frames), str(to)], check=True, capture_output=True)


def sheet(folder, seq):
    """the pictures of dump_every as one, eight in a row, the upper screen over the lower: <folder>/sheet_1.png ..., 48 in each"""
    from PIL import Image, ImageDraw
    frames = sorted({f.stem[-5:] for f in seq.glob("seq_top_*.bmp")})
    for part in range(0, len(frames), 48):
        some = frames[part:part + 48]
        whole = Image.new("RGB", (8 * 244, (len(some) + 7) // 8 * 292), (90, 0, 90))
        for i, f in enumerate(some):
            x, y = i % 8 * 244, i // 8 * 292
            for name, size, dx, dy in (("top", (240, 144), 0, 0), ("bottom", (192, 144), 24, 146)):
                p = seq / ("seq_%s_%s.bmp" % (name, f))
                if p.exists():
                    whole.paste(Image.open(p).convert("RGB").resize(size, Image.BILINEAR), (x + dx, y + dy))
            ImageDraw.Draw(whole).text((x + 1, y + 146), str(int(f)), fill="white")
        whole.save(folder / ("sheet_%d.png" % (part // 48 + 1)))


def collect_logs(folder, to):
    for f in ("runtime.log", "stderr.txt", "crash.txt", "frame_trace.bin", "frame_worker.bin", "jobs.bin"):
        if (folder / f).is_file():
            shutil.copy2(folder / f, to / f)


def run_one(at, game, mode, frames, to, stereo, stall, longest, script=None, every=0):
    name, data = names(game)
    shutil.rmtree(to, ignore_errors=True)
    to.mkdir(parents=True)
    program = the_program(game, name)
    if program is None:
        return "not built"
    sd = at / "user/sdmc/3ds"
    for f in list(sd.iterdir()):  # this window's own card: the last game's files
        shutil.rmtree(f) if f.is_dir() else f.unlink()
    here = sd / (name + ".3dsx")
    if mode == "64":
        small_memory(program, here)
    else:
        shutil.copyfile(program, here)
    folder = sd / data
    folder.mkdir()
    if script is not None:
        shutil.copyfile(script, to / "play.txt")
        for f in Path(script).parent.glob("*.sol"):  # a person's play (plays/<number>): the saves it began with
            shutil.copy2(f, folder / f.name)
    else:
        play_of(game, frames, to / "play.txt")
    (folder / "autotest.txt").write_text("freeze %d\nrealtime 1\n%s%s%s" % (frames, "dump_every %d\n" % every if every else "", "slider 1\n" if stereo else "", (to / "play.txt").read_text(encoding="utf-8")),
                                         encoding="ascii", errors="replace")
    show = subprocess.STARTUPINFO()
    show.dwFlags, show.wShowWindow = subprocess.STARTF_USESHOWWINDOW, 4  # shown, without taking the keyboard from the person
    log = folder / "runtime.log"
    began = grown = time.time()
    size, why = -1, "time over"
    p = subprocess.Popen([str(at / "azahar.exe"), str(here)], cwd=at, startupinfo=show, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        while time.time() - began < longest:
            time.sleep(0.5)
            if p.poll() is not None:
                why = "Azahar ended (%s)" % p.returncode
                break
            text = log.read_text(errors="replace") if log.exists() else ""
            if "FROZEN at frame" in text:
                why = ""
                time.sleep(1.5)
                break
            if len(text) != size:
                size, grown = len(text), time.time()
            elif time.time() - grown > stall:
                why = "stopped: nothing in runtime.log for %d s" % stall
                break
    finally:
        p.kill()
        p.wait()
    collect_logs(folder, to)
    try:
        from PIL import Image
        for f in folder.glob("screen_*.bmp"):
            Image.open(f).save(to / (f.stem + ".png"))
        sheet(to, folder)
        for f in folder.glob("seq_top_*.bmp"):  # for tools/pictures/compare_pictures.py farm
            (to / "frames").mkdir(exist_ok=True)
            Image.open(f).convert("RGB").save(to / "frames" / (f.stem[-5:] + ".png"))
    except (ImportError, OSError) as e:
        why += " pictures: %s" % e
    return why


def told(folder, why, seconds):
    """a line for the table from a run's logs"""
    log = (folder / "runtime.log").read_text(errors="replace") if (folder / "runtime.log").exists() else ""
    err = (folder / "stderr.txt").read_text(errors="replace") if (folder / "stderr.txt").exists() else ""
    rows = re.findall(r"^frames (\d+)  flash fps ([\d.]+) \(of ([\d.]+)\).*?game avg ([\d.]+) ms max (\d+).*?free (\d+) KB \(linear (\d+) KB", log, re.M)
    if not rows:
        return "no frames; %s" % (why or "?")
    share = [min(1.0, float(r[1]) / max(1.0, float(r[2]))) for r in rows[1:] or rows]
    text = "to %6s  speed avg %3.0f%% worst %3.0f%% of %4s fps  game avg %5.1f ms longest %5s ms  free least %6d KB linear least %6d KB  %4.0f s" % (
        rows[-1][0], 100 * sum(share) / len(share), 100 * min(share), rows[-1][2], sum(float(r[3]) for r in rows) / len(rows),
        max(int(r[4]) for r in rows), min(int(r[5]) for r in rows), min(int(r[6]) for r in rows), seconds)
    bad = [why] if why else []
    for word in BAD:
        n = log.count(word) + err.count(word)
        if n:
            bad.append("%s x%d" % (word, n))
    slow = [r for r in rows[1:] if float(r[1]) < 0.9 * float(r[2])]
    if slow:  # where: the frames that each line of runtime.log ends at
        bad.append("slow in %d of %d parts, to frame %s" % (len(slow), len(rows) - 1, ", ".join(r[0] for r in slow[:10])))
    bad += freezes(log)
    return text + ("  !! " + "; ".join(bad) if bad else "  ok")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--games", default="")
    ap.add_argument("--windows", type=int, default=4)
    ap.add_argument("--frames", type=int, default=6000)
    ap.add_argument("--seconds", type=float, default=0, help="so many seconds of each game at its own frame rate instead of --frames, "
                    "with the play that has the most playing in it")
    ap.add_argument("--plays", action="store_true", help="the play of each game with the most playing in it, to its end (tests/, or the person's on "
                    "Azahar's card); --frames or --seconds for a game that nobody played")
    ap.add_argument("--mode", default="normal,64")
    ap.add_argument("--flat", action="store_true", help="without 3D (default: the 3D slider at its end, both eyes drawn)")
    ap.add_argument("--script", default="", help="these scripts instead of the game's own: a run for each")
    ap.add_argument("--every", type=int, default=0, help="a picture of both screens every so many frames, all in sheet_1.png ... (LOOK at them)")
    ap.add_argument("--speed", type=int, default=0, help="per cent of a console's; 0: as fast as it goes. 100 to time waits for files and sounds")
    ap.add_argument("--picture", choices=("software", "native"), help="software: Azahar draws on the CPU, from the console's memory byte by "
                    "byte (slow, but no texture of its own that may be an old one: is a wrong picture ours or Azahar's?); native: the console's resolution")
    ap.add_argument("--stall", type=int, default=60)
    ap.add_argument("--longest", type=int, default=600, help="seconds for one run at most")
    ap.add_argument("--farm", type=Path, required=True, help="the folder for the windows' copies")
    ap.add_argument("--out", type=Path, required=True)
    ap.add_argument("--azahar", type=Path)
    a = ap.parse_args()
    if a.games:
        games = [ENGINE.parent / g for g in a.games.split(",")]
    else:
        games = [ENGINE.parent / l.strip() for l in (ENGINE / "games.txt").read_text().splitlines() if l.strip() and not l.startswith("#")]
        # and the built ones beside this folder that have no repository yet, once somebody wrote them a long play
        games += [g for g in sorted(p.parents[1] for p in ENGINE.parent.glob("*/tests/long.txt"))
                  if g not in games and (g / "port.json").is_file() and any((g / "release").glob("*.3dsx"))]
    scripts = [Path(f) for f in a.script.split(",")] if a.script else [None]
    work = [(g, m, f) for m in a.mode.split(",") for g in games for f in scripts]
    source = a.azahar or find_azahar()
    a.out.mkdir(parents=True, exist_ok=True)
    lock, table = threading.Lock(), []

    def window(n):
        time.sleep(n)
        at = make_window(a.farm, n, source, not a.flat, a.speed, a.picture)
        while True:
            with lock:
                if not work:
                    return
                game, mode, script = work.pop(0)
            t = time.time()
            name = game.name if script is None else "%s-%s" % (game.name, script.stem)
            to = a.out / ("%s-%s" % (name, mode))
            try:
                frames = a.frames
                if a.seconds:
                    frames = round(a.seconds * rate_of(game))
                if (a.seconds or a.plays) and script is None:
                    script, last = most_played(game)
                    if a.plays and script:
                        frames = last
                why = run_one(at, game, mode, frames, to, not a.flat, a.stall, a.longest, script, a.every)
                line = told(to, why, time.time() - t)
            except (OSError, ValueError, subprocess.CalledProcessError) as e:
                line = "!! %s" % e
            with lock:
                table.append("%-42s %-6s %s" % (name, mode, line))
                print(table[-1], flush=True)
                (a.out / "table.txt").write_text("\n".join(sorted(table)) + "\n", encoding="utf-8")

    threads = [threading.Thread(target=window, args=(i,)) for i in range(a.windows)]
    for t in threads:
        t.start()
    for t in threads:
        t.join()
    print("%d runs, %d with something to look at: %s" % (len(table), sum("!!" in l for l in table), a.out / "table.txt"))


if __name__ == "__main__":
    main()
