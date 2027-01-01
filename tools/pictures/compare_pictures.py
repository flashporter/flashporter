#!/usr/bin/env python3
"""Pictures of the translated games against each other, to find drawing and translation bugs that
a run without crashes does not show (run in the engine folder):

    python tools/pictures/compare_pictures.py gpu      [--only a,b]   GPU path (recorded commands, as on the 3DS)
                                                             against the CPU path (--cpu 1), PC
    python tools/pictures/compare_pictures.py azahar   [--only a,b]   Azahar's top screen against the PC's top
                                                             screen at the same frame (freeze)
    python tools/pictures/compare_pictures.py eyes     [--only a,b]   the 3D slider: the LEFT eye must be the picture without 3D, pixel
                                                             for pixel (PC). The sheet is to be looked at: left eye | right eye |
                                                             both in red/cyan. It runs tests/play_3d.txt if the game has one: the way to the
                                                             scenes with a depth map. --script, --frames, --every: another place
    python tools/pictures/compare_pictures.py farm --at DIR [--only a,b]   whole plays: the pictures azahar_farm.py --every took
                                                             (DIR: its --out) against the PC's of the same play at the
                                                             same frames, the most different ones on the sheet. The farm
                                                             runs with the real clock: a scene that goes by the clock is
                                                             at another moment there, so LOOK before you call it a fault
    python tools/pictures/compare_pictures.py film --only GAME --at DIR --script S.txt   a film against the real Flash Player: the
                                                             pictures of flash_frames.py (DIR) against the PC's stage. S.txt
                                                             presses what --click pressed; how far the two are apart is found
                                                             with the first pictures, then the whole film is played
    python tools/pictures/compare_pictures.py report --name N --a A.png --b B.png [--out DIR] [--tolerance pixel_delta=8 ...]
                                                             two pictures against explicit tolerances: one JSON
                                                             line on stdout, exit 0 pass, 1 differ, 2 size differs;
                                                             on a failure DIR/N.json (and DIR/N.png, the pair)

    sequence --pc DIR --before DIR --after DIR --frames N --every K [--max-increase-pp P]
        Check saved Azahar frames/ folders against one PC run at 0, K, ... below N. Exit 1 if any
        sample gets worse by more than P percentage points (default 0), 2 for incomplete input.

Each game runs its own test script (tests/play_translated.txt, else tests/play.txt). Output:
out/compare/<mode>/<game>.png (pictures: left | right | difference in red) and
out/compare/<mode>.md (one row per game, the share of pixels that differ clearly).

Why each one (2026-11-20, Anodyne): the GPU path lost whole rooms (a fill instead of a merged copy)
and Flixel's path lines (vector shapes drawn into a recorded camera buffer); as2c made "null41" of
null + 41 (the first tile of every room); the 3DS overlay blend ignored alpha (black maps). The CPU
path and the PC each show what the other side should look like.
"""
import argparse
import os
import pathlib
import shutil
import subprocess
import sys

ENG = pathlib.Path(__file__).resolve().parents[2]
GAMES = ENG.parent
OUT = ENG / "out" / "compare"
THRESHOLD = 16  # a channel difference above this counts (of 255)
HOST_EXE = ".exe" if os.name == "nt" else ""


def own_name(d):
    """the game's name in its port.json (its programs are <name>_host...), else its folder's"""
    try:
        import json
        return json.loads((d / "port.json").read_text(encoding="utf-8")).get("name") or d.name
    except (OSError, ValueError):
        return d.name


def games(only, ends=("_host" + HOST_EXE,)):
    """(folder, program) of each game: for each end in turn, the game's own <name><end> first (its folder can hold
    programs of other builds, as Kingdom's kingdomgen-tr_host.exe), else the only or newest one of that end"""
    found = []
    for d in sorted(p.parent for p in GAMES.glob("*/port.json")):
        if only and d.name not in only:
            continue
        built = d / "build" / "translated"
        name = own_name(d)
        exe = None
        for e in ends:
            own = built / (name + e)
            others = sorted(built.glob("*" + e), key=lambda p: (-p.stat().st_mtime, p.name))
            exe = own if own.exists() else (others[0] if others else None)
            if exe is not None:
                break
        if exe is not None:
            found.append((d, exe))
    return found


def script_of(d):
    for name in ("tests/play_translated.txt", "tests/play.txt"):
        if (d / name).exists():
            return d / name
    return None


def run(exe, d, out, frames, every, extra=(), script=None):
    shutil.rmtree(out, ignore_errors=True)
    out.mkdir(parents=True)
    cmd = [str(exe), "--assets", str(d / "assets"), "--out", str(out), "--frames", str(frames),
           "--png-every", str(every)] + list(extra)
    s = script or script_of(d)
    if s:
        cmd += ["--script", str(s)]
    r = subprocess.run(cmd, capture_output=True, timeout=1800, cwd=d)
    return r.returncode


def score(a, b):
    from PIL import ImageChops
    if a.size != b.size:
        b = b.resize(a.size)
    r, g, bl = ImageChops.difference(a.convert("RGB"), b.convert("RGB")).split()
    d = ImageChops.lighter(ImageChops.lighter(r, g), bl)
    mask = d.point(lambda v: 255 if v > THRESHOLD else 0)
    return mask.histogram()[255] / float(a.width * a.height), mask


TOLERANCES = {
    "pixel_delta": 8,      # a pixel differs when its largest channel difference is above this
    "channel_delta": 32,   # a channel is an outlier when its difference is above this
    "pixel_ratio": 0.01,   # the largest share of differing pixels that passes
    "outlier_ratio": 0.001,  # the largest share of pixels with an outlier channel that passes
}
TRACE_LIMIT = 8  # the first differing pixels listed, (x, y, dr, dg, db)


def global_ssim(a, b):
    """Global luminance SSIM of two same-size pictures (0..1, 1 = identical): a second,
    structural measure beside the per-pixel ratios (standard constants C1, C2 for 8-bit)."""
    if a.size != b.size:
        return 0.0
    pa = list(a.convert("L").getdata())
    pb = list(b.convert("L").getdata())
    n = len(pa)
    if n == 0:
        return 1.0
    c1, c2 = 6.5025, 58.5225
    sx = sum(pa)
    sy = sum(pb)
    sxx = sum(x * x for x in pa)
    syy = sum(y * y for y in pb)
    sxy = sum(x * y for x, y in zip(pa, pb))
    mx = sx / float(n)
    my = sy / float(n)
    vx = max(0.0, sxx / float(n) - mx * mx)
    vy = max(0.0, syy / float(n) - my * my)
    cov = sxy / float(n) - mx * my
    return ((2 * mx * my + c1) * (2 * cov + c2)) / ((mx * mx + my * my + c1) * (vx + vy + c2))


def picture_metrics(a, b, tolerances=None, trace_limit=TRACE_LIMIT):
    """-> a dict: size, other_size, pixels, differing, ratio, outliers (per channel), outlier_pixels,
    outlier_ratio, max_channel, trace, verdict ("PASS" or "FAIL") and reason ("ok", "size", or
    "pixels" and/or "outliers"). Pictures of different sizes are not compared (reason "size").
    Only red, green and blue are compared: alpha is dropped as by the other modes."""
    from PIL import ImageChops
    t = dict(TOLERANCES)
    if tolerances:
        unknown = set(tolerances) - set(t)
        if unknown:
            raise ValueError("unknown tolerance: %s" % ", ".join(sorted(unknown)))
        t.update(tolerances)
    m = {"size": a.size, "other_size": b.size, "pixels": 0, "differing": 0, "ratio": 0.0,
         "outliers": (0, 0, 0), "outlier_pixels": 0, "outlier_ratio": 0.0, "max_channel": (0, 0, 0),
         "ssim": 0.0, "trace": [], "verdict": "FAIL", "reason": "size"}
    if a.size != b.size:
        return m
    m["ssim"] = global_ssim(a, b)
    diff = ImageChops.difference(a.convert("RGB"), b.convert("RGB"))
    chans = diff.split()
    worst = ImageChops.lighter(ImageChops.lighter(chans[0], chans[1]), chans[2])
    mask = worst.point(lambda v: 255 if v > t["pixel_delta"] else 0)
    heavy = [c.point(lambda v: 255 if v > t["channel_delta"] else 0) for c in chans]
    pixels = a.width * a.height
    m["pixels"] = pixels
    m["differing"] = mask.histogram()[255]
    m["ratio"] = m["differing"] / float(pixels) if pixels else 0.0
    m["outliers"] = tuple(h.histogram()[255] for h in heavy)
    m["outlier_pixels"] = ImageChops.lighter(ImageChops.lighter(heavy[0], heavy[1]), heavy[2]).histogram()[255]
    m["outlier_ratio"] = m["outlier_pixels"] / float(pixels) if pixels else 0.0
    m["max_channel"] = tuple(c.getextrema()[1] for c in chans)
    if trace_limit and m["differing"]:
        top = mask.getbbox()[1]  # (the rows above have no differing pixel)
        rows = mask.crop((0, top, a.width, a.height))
        for i, v in enumerate(rows.getdata()):
            if v:
                xy = i % a.width, top + i // a.width
                m["trace"].append(xy + diff.getpixel(xy))
                if len(m["trace"]) >= trace_limit:
                    break
    bad = [name for name, value, limit in (("pixels", m["ratio"], t["pixel_ratio"]),
                                           ("outliers", m["outlier_ratio"], t["outlier_ratio"])) if value > limit]
    m["verdict"], m["reason"] = ("FAIL", ",".join(bad)) if bad else ("PASS", "ok")
    return m


def pair(a, b, mask, label):
    from PIL import Image, ImageDraw
    a, b = a.convert("RGB"), b.convert("RGB").resize(a.size)
    w, h = a.size
    img = Image.new("RGB", (3 * w + 8, h + 14), (40, 0, 40))
    img.paste(a, (0, 14))
    img.paste(b, (w + 4, 14))
    base = b.convert("L").convert("RGB").point(lambda v: v // 3)
    base.paste(Image.new("RGB", (w, h), (255, 0, 0)), (0, 0), mask)
    img.paste(base, (2 * w + 8, 14))
    ImageDraw.Draw(img).text((2, 1), label, fill=(255, 255, 0))
    return img


def sheet(rows, path):
    from PIL import Image
    if not rows:
        return
    w = max(r.width for r in rows)
    img = Image.new("RGB", (w, sum(r.height + 4 for r in rows)), (20, 20, 20))
    y = 0
    for r in rows:
        img.paste(r, (0, y))
        y += r.height + 4
    path.parent.mkdir(parents=True, exist_ok=True)
    img.save(path)


def cmd_gpu(found, md):
    from PIL import Image
    tmp = OUT / "tmp"
    md += ["| game | frames compared | worst frame | worst share |", "|---|---|---|---|"]
    for d, exe in found:
        g, c = tmp / "gpu", tmp / "cpu"
        codes = run(exe, d, g, 601, 60), run(exe, d, c, 601, 60, ["--cpu", "1"])
        # a run that failed, or frames one side lacks, are not "0 % different" (audit DER-05, 2026-11-25)
        if codes != (0, 0):
            md.append("| %s | - | run failed (gpu %d, cpu %d) | - |" % (d.name, codes[0], codes[1]))
            print("%-22s FAILED: gpu run %d, cpu run %d" % (d.name, codes[0], codes[1]), flush=True)
            continue
        rows, worst, n, missing = [], (0.0, None), 0, []
        for p in sorted(g.glob("frame_*_stage.png")):
            q = c / p.name
            if not q.exists():
                missing.append(p.name)
                continue
            n += 1
            a, b = Image.open(p), Image.open(q)
            s, mask = score(a, b)
            if s > worst[0]:
                worst = (s, p.name)
            if s > 0.002:
                rows.append(pair(a, b, mask, "%s %s gpu|cpu %.2f%%" % (d.name, p.stem, 100 * s)))
        missing += [q.name for q in c.glob("frame_*_stage.png") if not (g / q.name).exists()]
        sheet(rows[:6], OUT / "gpu" / (d.name + ".png"))
        if n == 0 or missing:
            md.append("| %s | %d | %s | not compared: %s |" % (d.name, n, worst[1] or "-",
                                                             "no frame on both sides" if n == 0 else "%d frames on one side only" % len(missing)))
            print("%-22s FAILED: %d frames compared, %d on one side only" % (d.name, n, len(missing)), flush=True)
            continue
        md.append("| %s | %d | %s | %.2f %% |" % (d.name, n, worst[1] or "-", 100 * worst[0]))
        print("%-22s gpu/cpu worst %.2f%% %s" % (d.name, 100 * worst[0], worst[1] or ""), flush=True)


def eyes(exe, d, out, frames, every, script=None):
    """a run with 3D and one without it: (what went wrong or "", [(frame, left eye, right eye, how many pixels of the left eye are not those
    of the run without 3D)])"""
    from PIL import ImageChops, Image
    on, off = out / "3d", out / "flat"
    codes = run(exe, d, on, frames, every, ["--stereo", "8"], script), run(exe, d, off, frames, every, (), script)
    if codes != (0, 0):
        return "run failed (3D %d, without %d)" % codes, []
    rows = []
    for p in sorted(on.glob("frame_*_top.png")):
        name = p.name[:-len("_top.png")]
        if not (off / (name + "_top.png")).exists():
            return "%s: only in the run with 3D" % name, rows
        second = on / (name + "_right.png")  # (not there when nothing in the frame has a depth)
        left, right, flat = (Image.open(q).convert("RGB") for q in (p, second if second.exists() else p, off / (name + "_top.png")))
        r, g, b = ImageChops.difference(left, flat).split()
        rows.append((name, left, right, left.width * left.height - ImageChops.lighter(ImageChops.lighter(r, g), b).histogram()[0]))
    return "" if rows else "no pictures", rows


def mixed_pixels(left, right):
    """the right eye's pixels in a colour that the left eye's picture has nowhere: two pixels smoothed into one, or something behind a
    joint that shows through. Pixel art has next to none (what is transparent over something else makes a few)"""
    known = {c for _n, c in left.getcolors(left.width * left.height)}
    return sum(n for n, c in right.getcolors(right.width * right.height) if c not in known)


def eyes_row(left, right, label):
    """left eye | right eye | red/cyan (glasses, or just to see the shifts)"""
    from PIL import Image, ImageDraw
    w, h = left.size
    img = Image.new("RGB", (3 * w + 8, h + 14), (40, 0, 40))
    grey = right.convert("L")
    for k, p in enumerate((left, right, Image.merge("RGB", (left.convert("L"), grey, grey)))):
        img.paste(p, (k * (w + 4), 14))
    ImageDraw.Draw(img).text((2, 1), label, fill=(255, 255, 0))
    return img


def cmd_eyes(found, md, frames, every, script):
    md += ["| game | frames | left eye | right eye |", "|---|---|---|---|"]
    bad = 0
    for d, exe in found:
        own = d / "tests/play_3d.txt"
        play = script or (own if own.exists() else None)
        last = max([int(l.split()[0]) for l in play.read_text(encoding="utf-8").splitlines() if l[:1].isdigit()] or [0]) if play else 0
        wrong, rows = eyes(exe, d, OUT / "tmp" / "eyes" / d.name, frames or max(601, last + 401), every, play)
        differ = [r for r in rows if r[3]]
        deep = sum(left.tobytes() != right.tobytes() for _n, left, right, _k in rows)
        mixed, where = max(((mixed_pixels(left, right), n) for n, left, right, _k in rows), default=(0, ""))
        say = wrong or ("DIFFERS in %d of %d frames, first %s" % (len(differ), len(rows), differ[0][0]) if differ else "the same")
        bad += bool(wrong or differ)
        sheet([eyes_row(left, right, "%s %s%s" % (d.name, n, "  LEFT EYE: %d pixels differ" % k if k else "")) for n, left, right, k in (differ or rows)[:24]],
              OUT / "eyes" / (d.name + ".png"))
        md.append("| %s | %d | %s | %s |" % (d.name, len(rows), say, "3D in %d frames, at most %d mixed pixels (%s)" % (deep, mixed, where) if deep else "no 3D seen"))
        print("%-22s left eye: %s; 3D in %d of %d frames; mixed pixels in the right eye: at most %d%s" % (
            d.name, say, deep, len(rows), mixed, " (%s)" % where if mixed else ""), flush=True)
    return bad


def worst(rows, most):
    """of (share, frame, ...) the `most` that differ most, in the order of their frames"""
    return sorted(sorted(rows, key=lambda r: -r[0])[:most], key=lambda r: r[1])


def cmd_farm(at, only, md, most=12):
    """the runs side by side, a PC run for each"""
    from concurrent.futures import ThreadPoolExecutor
    from PIL import Image
    md += ["| run | pictures | middle share that differs | most | sheet |", "|---|---|---|---|---|"]
    runs = [f.parent for f in sorted(at.glob("*/frames")) if not only or f.parent.name.rsplit("-", 1)[0] in only]

    def one(d):
        name = d.name.rsplit("-", 1)[0]
        frames = sorted(int(f.stem) for f in (d / "frames").glob("*.png"))
        found = games([name], ("_host_port" + HOST_EXE, "_host" + HOST_EXE))
        if not found or len(frames) < 2:
            return d.name, None, "no PC program or fewer than two pictures"
        game, exe = found[0]
        out = OUT / "tmp" / ("farm_" + d.name)
        code = run(exe, game, out, frames[-1] + 1, frames[1] - frames[0], script=(d / "play.txt").resolve())
        rows = []
        for f in frames:
            p = out / ("frame_%05d_top.png" % f)
            if p.exists():
                a, b = Image.open(p).convert("RGB"), Image.open(d / "frames" / ("%05d.png" % f)).convert("RGB")
                s, mask = score(a, b)
                rows.append((s, f, a, b, mask))
        shutil.rmtree(out, ignore_errors=True)
        # (a program older than the game's assets/ ends at once: that must not look like a play without pictures)
        return d.name, rows, "the PC run failed (exit %s): build it again, port.py host" % code if code != 0 else "no picture" if not rows else ""

    with ThreadPoolExecutor(4) as pool:
        for name, rows, wrong in pool.map(one, runs):
            if wrong:
                md.append("| %s | %d | %s | - | - |" % (name, len(rows or []), wrong))
                print("%-28s %s" % (name, wrong), flush=True)
            if not rows:
                continue
            sheet([pair(a, b, mask, "%s frame %d  pc | azahar  %.1f%%" % (name, f, 100 * s)) for s, f, a, b, mask in worst(rows, most)],
                  OUT / "farm" / (name + ".png"))
            shares = sorted(r[0] for r in rows)
            line = (name, len(rows), 100 * shares[len(shares) // 2], 100 * shares[-1])
            md.append("| %s | %d | %.1f %% | %.1f %% | out/compare/farm/%s.png |" % (line + (name,)))
            print("%-28s %3d pictures, pc/azahar middle %.1f%%, most %.1f%%" % line, flush=True)


FILM_APART = 45  # frames: how far a film's start may be off between the two


def later(script, frames, to):
    """a play script with every event `frames` later"""
    lines = []
    for line in script.read_text(encoding="utf-8").splitlines():
        head, _, rest = line.partition(" ")
        lines.append("%d %s" % (int(head) + frames, rest) if head.isdigit() else line)
    to.write_text("\n".join(lines) + "\n", encoding="utf-8")
    return to


FILM_SKIPS = 250  # more frames of ours than the last picture of Flash


def follow(theirs, ours, start):
    """{picture: our frame} for a film that Flash did not play frame by frame: it leaves frames out to stay with the sound, or is late
    (Last of the Dashkin: both, hundreds of frames). theirs, ours: {frame: small picture as an array}; start: how far ours is ahead at
    first. The match of the whole film that keeps the order and differs least; staying as far ahead as before is free, so a picture that
    is like many frames (a black screen) moves nothing. One that differs much counts as FAR, a fault of ours does not move the rest"""
    import numpy as np
    far, moved = 25.0, 2.0  # of 255
    keys = np.array(sorted(ours))
    film = np.stack([ours[k] for k in keys]).reshape(len(keys), -1)
    cost, came, before = None, [], None
    for n in sorted(theirs):
        here = np.minimum(far, np.concatenate([np.abs(film[i:i + 500] - theirs[n].reshape(1, -1)).mean(axis=1) for i in range(0, len(keys), 500)]))
        if cost is None:
            come = np.full(len(keys), -1)
            cost = here + moved * (keys != n + start)
        else:
            least = np.minimum.accumulate(cost)  # the best of the frames up to this one, and which it is
            which = np.maximum.accumulate(np.where(cost <= least, np.arange(len(keys)), 0))
            come, best = which, least + moved
            at = np.searchsorted(keys, keys - (n - before))
            same = keys[np.minimum(at, len(keys) - 1)] == keys - (n - before)
            stay = np.where(same, cost[np.minimum(at, len(keys) - 1)], np.inf)
            come = np.where(stay <= best, at, come)
            cost = here + np.minimum(stay, best)
        came.append(come)
        before = n
    found, k = {}, int(np.argmin(cost))
    for n, come in zip(sorted(theirs, reverse=True), reversed(came)):
        found[n] = int(keys[k])
        k = int(come[k])
    return found


RECORDED_MORE = 16  # rows: flash_frames.py's stage is so much higher than the film's (its two STRIPs)


def as_recorded(a, b, high):
    """b, our picture of a stage of `high` rows, as the film recorded in a would have made it. A film with a camera clip asks the stage for
    its height and fills it: in the recorder that is 16 rows more, and all it shows is so much higher from the top on (Prowlies: 22 %
    of the pixels differed, 0 % so, 2026-12-25), or it goes by the stage's middle only and lies 8 rows lower (the Dashkin's end). The
    nearest one of the three: not each scene has such a clip"""
    from PIL import Image
    w, h = b.size
    more = b.resize((w, round(h * (high + RECORDED_MORE) / high)), Image.BILINEAR).crop((0, 0, w, h))
    rows = round(h * RECORDED_MORE / 2 / high)
    lower = b.copy()
    lower.paste(a.crop((0, 0, w, rows)), (0, 0))  # (what was above our stage nobody knows)
    lower.paste(b.crop((0, 0, w, h - rows)), (0, rows))
    return min((b, more, lower), key=lambda p: score(a, p)[0])


ON_AZAHAR = 3  # frames: so near a picture of Flash one of Azahar must be


def on_top(picture):
    """a picture of the whole stage as the top screen has it (as high as the screen, in the middle), at half its size"""
    from PIL import Image
    w, h = picture.size
    small = min(400 / w, 240 / h)
    screen = Image.new("RGB", (400, 240))
    fit = picture.convert("RGB").resize((round(w * small), round(h * small)), Image.BOX)
    screen.paste(fit, ((400 - fit.width) // 2, (240 - fit.height) // 2))
    return screen.resize((200, 120), Image.BOX)


def nearest(at_ours, frame, far=ON_AZAHAR):
    """of {picture of Flash: our frame} the picture whose frame is nearest to `frame`, None when none is within `far`"""
    n = min(at_ours, key=lambda n: (abs(at_ours[n] - frame), n), default=None)
    return n if n is not None and abs(at_ours[n] - frame) <= far else None


def film_on_azahar(name, run, theirs, at_ours, md, most=24):
    """the pictures of azahar_farm.py's run against Flash's. The PC run told which of our frames each picture of Flash is, and
    left its script in out/compare/film_NAME_at.txt: the farm must have played that one (a click some frames later is not the same film
    some frames later)"""
    from PIL import Image
    rows = []
    for f in sorted((run / "frames").glob("*.png")):
        n = nearest(at_ours, int(f.stem))
        if n is not None:
            a, b = on_top(Image.open(theirs[n])), Image.open(f).convert("RGB").crop((0, 0, 400, 240)).resize((200, 120), Image.BOX)
            b = as_recorded(a, b, Image.open(theirs[n]).height)
            s, mask = score(a, b)
            rows.append((s, n, a, b, mask))
    if not rows:
        print("%s: no picture of Azahar near one of Flash" % name)
        return
    sheet([pair(a, b, mask, "%d  flash | azahar  %.1f%%" % (n, 100 * s)) for s, n, a, b, mask in worst(rows, most)], OUT / "film" / (name + "_azahar.png"))
    shares = sorted(r[0] for r in rows)
    middle, top = 100 * shares[len(shares) // 2], 100 * shares[-1]
    md += ["", "Azahar: %d pictures, middle %.1f %%, most %.1f %%, out/compare/film/%s_azahar.png" % (len(rows), middle, top, name), "",
           "| frame | differs in Azahar |", "|---|---|"] + ["| %d | %.1f %% |" % (r[1], 100 * r[0]) for r in rows]
    print("%-28s %3d pictures, flash/azahar middle %.1f%%, most %.1f%% at %d" % (name, len(rows), middle, top, max(rows, key=lambda r: r[0])[1]), flush=True)


def cmd_film(game, exe, at, script, md, most=24, farm=None):
    """compare_film, and every picture of ours (some GB) is gone afterwards, however it ended"""
    try:
        compare_film(game, exe, at, script, md, most, farm)
    finally:
        shutil.rmtree(OUT / "tmp" / ("film_" + game.name), ignore_errors=True)


def compare_film(game, exe, at, script, md, most, farm):
    from PIL import Image
    name = game.name
    theirs = {int(f.stem): f for f in sorted(at.glob("[0-9]*.png"))}
    numbers = sorted(theirs)
    every = min(b - a for a, b in zip(numbers, numbers[1:]))
    out = OUT / "tmp" / ("film_" + name)
    OUT.mkdir(parents=True, exist_ok=True)
    clicks = at / "clicks.txt"  # (flash_frames.py: how late its last click was)
    if clicks.exists():
        meant, worked = map(int, clicks.read_text(encoding="utf-8").splitlines()[-1].split())
        script = later(script, worked - meant, OUT / ("film_%s_late.txt" % name))
    base = later(script, FILM_APART, OUT / ("film_%s.txt" % name))
    small = lambda f: Image.open(f).convert("RGB").resize((160, 120))  # noqa: E731
    probe = [n for n in numbers if n > FILM_APART][:4]
    run(exe, game, out, probe[-1] + 3 * FILM_APART, 1, script=base)
    ours = {}

    def off(shift):
        total = 0.0
        for n in probe:
            f = out / ("frame_%05d_stage.png" % (n + shift))
            if not f.exists():
                return 1e9
            ours[n + shift] = ours.get(n + shift) or small(f)
            total += score(small(theirs[n]), ours[n + shift])[0]
        return total
    shift = min(range(0, 2 * FILM_APART + 1), key=off)
    print("%s: the film is %d frames apart (%.1f %% of the first pictures differ)" % (name, shift - FILM_APART, 100 * off(shift) / len(probe)), flush=True)
    # so many frames earlier or later that both take their pictures of the same frame
    rest = -shift if FILM_APART - shift + min_event(script) > 0 else -(shift % every) or -every
    ahead = shift + rest
    # every frame of ours, small, and the nearest one to each picture: Flash leaves frames of a film out here and there (Waterlollies: a
    # tenth of its pictures were another moment, 93 % of one differed, 2026-12-25)
    import numpy as np
    from concurrent.futures import ThreadPoolExecutor
    tiny = lambda f: np.asarray(Image.open(f).convert("RGB").resize((64, 48), Image.BOX), dtype=np.int16)  # noqa: E731
    code = run(exe, game, out, numbers[-1] + ahead + 2 * FILM_SKIPS, 1, script=later(base, rest, OUT / ("film_%s_at.txt" % name)))
    all_ours = sorted(out.glob("frame_*_stage.png"))
    rows, at_ours = [], {}
    if all_ours:
        with ThreadPoolExecutor(8) as pool:
            ours = dict(zip((int(f.name[6:11]) for f in all_ours), pool.map(tiny, all_ours)))
        at_ours = follow({n: tiny(theirs[n]) for n in numbers}, ours, ahead)
        for n, k in sorted(at_ours.items()):
            a, b = Image.open(theirs[n]).convert("RGB"), Image.open(out / ("frame_%05d_stage.png" % k)).convert("RGB")
            b = as_recorded(a, b, a.height)
            s, mask = score(a, b)
            rows.append((s, n, a, b, mask))
        apart = [at_ours[n] - n - ahead for n in at_ours]
        print("%s: followed; Flash was %d frames late to %d early" % (name, -min(apart), max(apart)), flush=True)
    md += ["| film | pictures | middle share that differs | most | sheet |", "|---|---|---|---|---|"]
    if not rows:
        print("%s: no pictures (exit %s)" % (name, code))
        return
    sheet([pair(a, b, mask, "%s frame %d  flash | pc  %.1f%%" % (name, n, 100 * s)) for s, n, a, b, mask in worst(rows, most)], OUT / "film" / (name + ".png"))
    shares = sorted(r[0] for r in rows)
    md.append("| %s | %d | %.1f %% | %.1f %% | out/compare/film/%s.png |" % (name, len(rows), 100 * shares[len(shares) // 2], 100 * shares[-1], name))
    md += ["", "| frame | differs | Flash is ahead by |", "|---|---|---|"] + ["| %d | %.1f %% | %d |" % (r[1], 100 * r[0], at_ours[r[1]] - r[1] - ahead) for r in rows]
    if farm is not None:
        film_on_azahar(name, farm, theirs, at_ours, md)
    print("%-28s %3d pictures, flash/pc middle %.1f%%, most %.1f%% at %d" % (
        name, len(rows), 100 * shares[len(shares) // 2], 100 * shares[-1], max(rows, key=lambda r: r[0])[1]), flush=True)


def min_event(script):
    return min([int(line.split()[0]) for line in script.read_text(encoding="utf-8").splitlines() if line.split() and line.split()[0].isdigit()] or [0])


def cmd_azahar(found, md, frame):
    from PIL import Image
    md += ["| game | frame | share that differs | sheet |", "|---|---|---|---|"]
    for d, exe in found:
        pc = OUT / "tmp" / "pc"
        pcode = run(exe, d, pc, frame + 1, frame)
        az = d / "build" / "translated" / "out" / "azahar_screen_top.png"
        # an old Azahar picture is not this run's: removed first, so a run that made none has none
        # (audit DER-06, 2026-11-25)
        az.unlink(missing_ok=True)
        r = subprocess.run([sys.executable, str(ENG / "tools" / "port.py"), "--game", str(d), "--mode", "translated", "azahar",
                            "--freeze", str(frame), "--wait", "120"], capture_output=True, text=True, errors="replace")
        p = pc / ("frame_%05d_top.png" % frame)
        if r.returncode != 0 or pcode != 0 or not az.exists() or not p.exists():
            md.append("| %s | %d | no picture (%s) | - |" % (d.name, frame, "azahar failed" if r.returncode else
                                                         "pc run failed" if pcode else "missing"))
            print("%-22s no picture" % d.name, flush=True)
            continue
        a, b = Image.open(p).convert("RGB"), Image.open(az).convert("RGB")
        s, mask = score(a, b)
        sheet([pair(a, b, mask, "%s frame %d  pc | azahar  %.1f%%" % (d.name, frame, 100 * s))], OUT / "azahar" / (d.name + ".png"))
        md.append("| %s | %d | %.1f %% | out/compare/azahar/%s.png |" % (d.name, frame, 100 * s, d.name))
        print("%-22s pc/azahar %.1f%%" % (d.name, 100 * s), flush=True)


def report_case(name, a, b, tolerances=None, out=None):
    """Two picture files against the tolerances -> (the record, exit code 0 pass / 1 differ / 2 size).
    A failure leaves out/<name>.json, and out/<name>.png (the pair) when the sizes match; a pass
    leaves neither, and an old one of the same name is removed first."""
    import json
    import math
    from PIL import Image, ImageChops
    a, b, root = pathlib.Path(a), pathlib.Path(b), pathlib.Path(out or OUT / "report")
    files = [root / (name + e) for e in (".json", ".png")]
    if any(p.resolve() in (a.resolve(), b.resolve()) for p in files):
        raise ValueError("the report would overwrite an input: %s" % name)
    t = dict(TOLERANCES, **(tolerances or {}))
    if not all(math.isfinite(v) for v in t.values()):
        raise ValueError("a tolerance is not a finite number")
    with Image.open(a) as x, Image.open(b) as y:
        left, right = x.convert("RGB"), y.convert("RGB")
    for p in files:
        p.unlink(missing_ok=True)
    m = picture_metrics(left, right, tolerances)
    code = 2 if m["reason"] == "size" else 0 if m["verdict"] == "PASS" else 1
    written = []
    if code:
        root.mkdir(parents=True, exist_ok=True)
        written.append(str(files[0]))
        if m["reason"] != "size":
            r, g, bl = ImageChops.difference(left, right).split()
            mask = ImageChops.lighter(ImageChops.lighter(r, g), bl).point(lambda v: 255 if v > t["pixel_delta"] else 0)
            pair(left, right, mask, "%s %s" % (name, m["reason"])).save(files[1])
            written.append(str(files[1]))
    rec = dict(m, case=name, a=str(a), b=str(b), tolerances=t, artifacts=written)
    if code:
        files[0].write_text(json.dumps(rec, sort_keys=True), encoding="utf-8")
    return rec, code


def report_main(argv=None):
    import json
    ap = argparse.ArgumentParser(prog="compare_pictures.py report")
    for k in ("--name", "--a", "--b"):
        ap.add_argument(k, required=True)
    ap.add_argument("--out", help="where a failure's .json and .png go (out/compare/report)")
    ap.add_argument("--tolerance", action="append", default=[], help="name=value, of: " + ", ".join(TOLERANCES))
    args = ap.parse_args(argv)
    tolerances = {}
    for item in args.tolerance:
        key, sep, value = item.partition("=")
        if not sep or key not in TOLERANCES:
            ap.error("unknown tolerance: %s" % item)
        try:
            tolerances[key] = float(value)
        except ValueError:
            ap.error("not a number: %s" % item)
    try:
        rec, code = report_case(args.name, args.a, args.b, tolerances, args.out)
    except ValueError as error:
        ap.error(str(error))
    print(json.dumps(rec, sort_keys=True))
    return code


def sequence_main(argv=None):
    """Check two Azahar frames/ folders against the same PC top-screen sequence."""
    from PIL import Image
    ap = argparse.ArgumentParser(prog="compare_pictures.py sequence", description=sequence_main.__doc__)
    for name in ("pc", "before", "after"):
        ap.add_argument("--" + name, required=True, type=pathlib.Path)
    ap.add_argument("--frames", type=int, required=True, help="PC frame count (exclusive end, starting at 0)")
    ap.add_argument("--every", type=int, required=True, help="the capture interval in both runs")
    ap.add_argument("--max-increase-pp", type=float, default=0,
                    help="allowed increase in different pixels, in percentage points per frame (default 0)")
    args = ap.parse_args(argv)
    if args.frames <= 0 or args.every <= 0 or not 0 <= args.max_increase_pp <= 100:
        ap.error("positive frame count and interval required, tolerance must be between 0 and 100")
    checked = worse = missing = 0
    for i in range(0, args.frames, args.every):
        capture = "%05d.png" % i
        try:
            with Image.open(args.pc / ("frame_%05d_top.png" % i)) as pc, \
                    Image.open(args.before / capture) as before, Image.open(args.after / capture) as after:
                if not pc.size == before.size == after.size:
                    raise ValueError("different image sizes: %s, %s, %s" % (pc.size, before.size, after.size))
                old = score(pc, before)[1].histogram()[255]
                new = score(pc, after)[1].histogram()[255]
                pixels = pc.width * pc.height
        except (OSError, ValueError) as error:
            print("frame %d: %s" % (i, error))
            missing += 1
            continue
        checked += 1
        if 100 * (new - old) / pixels > args.max_increase_pp:
            print("frame %d: %.5f%% -> %.5f%%" % (i, 100 * old / pixels, 100 * new / pixels))
            worse += 1
    print("%d checked, %d over tolerance, %d missing or invalid" % (checked, worse, missing))
    return 2 if missing else int(worse > 0)


def main():
    if sys.argv[1:2] == ["sequence"]:
        sys.exit(sequence_main(sys.argv[2:]))
    if sys.argv[1:2] == ["report"]:
        sys.exit(report_main(sys.argv[2:]))
    ap = argparse.ArgumentParser()
    ap.add_argument("mode", choices=["gpu", "azahar", "eyes", "farm", "film"])
    ap.add_argument("--only", default="")
    ap.add_argument("--frame", type=int, default=300, help="azahar: the frame both are stopped at")
    ap.add_argument("--script", help="eyes: a play script instead of the game's own")
    ap.add_argument("--frames", type=int, default=0, help="eyes: how long (0: 400 more than the script)")
    ap.add_argument("--every", type=int, default=100, help="eyes: a picture each so many frames")
    ap.add_argument("--at", type=pathlib.Path, help="farm: the --out folder of azahar_farm.py; film: flash_frames.py's")
    ap.add_argument("--farm", type=pathlib.Path, help="film: also a run of azahar_farm.py with --script out/compare/film_NAME_at.txt (the folder with frames/)")
    a = ap.parse_args()
    only = [x for x in a.only.split(",") if x]
    if a.mode == "farm":
        if a.at is None:
            ap.error("farm needs --at")
        md = ["# Whole plays: PC against Azahar", ""]
        cmd_farm(a.at.resolve(), only, md)
        OUT.mkdir(parents=True, exist_ok=True)
        (OUT / "farm.md").write_text("\n".join(md) + "\n", encoding="utf-8")
        print("report:", OUT / "farm.md")
        return
    if a.mode == "film":
        if a.at is None or not a.script or len(only) != 1:
            ap.error("film needs --only GAME, --at and --script")
        md = ["# A film: the real Flash Player against the PC", ""]
        for d, exe in games(only, ("_host_port" + HOST_EXE, "_host" + HOST_EXE)):
            cmd_film(d, exe, a.at.resolve(), pathlib.Path(a.script).resolve(), md, farm=a.farm.resolve() if a.farm else None)
            (OUT / "film").mkdir(parents=True, exist_ok=True)
            (OUT / "film" / (d.name + ".md")).write_text("\n".join(md) + "\n", encoding="utf-8")
        return
    if a.mode == "eyes":  # (the depth is in the game's port/ files, so it is the build with them)
        md = ["# Both eyes of the 3D slider", ""]
        bad = cmd_eyes(games(only, ("_host_port" + HOST_EXE, "_host" + HOST_EXE)), md, a.frames, a.every,
                       pathlib.Path(a.script).resolve() if a.script else None)
        OUT.mkdir(parents=True, exist_ok=True)
        (OUT / "eyes.md").write_text("\n".join(md) + "\n", encoding="utf-8")
        print("report:", OUT / "eyes.md")
        sys.exit(1 if bad else 0)
    found = games(only)
    md = ["# Picture comparison: %s" % a.mode, ""]
    {"gpu": lambda: cmd_gpu(found, md), "azahar": lambda: cmd_azahar(found, md, a.frame)}[a.mode]()
    OUT.mkdir(parents=True, exist_ok=True)
    (OUT / (a.mode + ".md")).write_text("\n".join(md) + "\n", encoding="utf-8")
    print("report:", OUT / (a.mode + ".md"))


if __name__ == "__main__":
    main()
