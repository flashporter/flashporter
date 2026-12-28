#!/usr/bin/env python3
"""Build and run a game translated with its own Flixel (translated_survey.py output) on the PC: the
generated C + as3/ + flash/ + platform/flash. The document class and the stage come from
the sources: the class with [SWF(width, height, backgroundColor, frameRate)], or its
[Frame(factoryClass=...)] preloader.

    python tools/as2c/tests/translated_run.py kingdom [--frames 600] [--png-every 60] [--script FILE]

Output: build/translated/run_<game>/out (frame_*_top.png, frame_*_stage.png, trace.csv)
"""
import pathlib
import re
import shutil
import subprocess
import sys

HERE = pathlib.Path(__file__).resolve().parent
ENGINE = HERE.parents[2]
OUT = HERE / "build" / "translated"
GITHUB = ENGINE.parent
sys.path.insert(0, str(HERE))
from run_tests import vcvars  # noqa: E402
from translated_survey import GAMES  # noqa: E402

GAME_H = """/* a game translated with its own Flixel (as2c) */
#ifndef GAME_H
#define GAME_H
#include "../as3/as3rt.h"
#include "../flash/flash.h"
#include "../flash/text.h"
#include "../flash/stage3d.h"
#include "../flash/pbj.h"
#include "../flash/filters.h"
#include "../flash/sound_backend.h"
#include "gen/gen.h"
#endif
"""


def document(src):
    """(document class, width, height, color, fps) from the [SWF] / [Frame] metadata"""
    for f in sorted(src.rglob("*.as")):
        text = f.read_text(encoding="utf-8", errors="replace")
        m = re.search(r"\[SWF\s*\(([^)]*)\)\]", text)
        if not m:
            continue
        args = dict(re.findall(r'(\w+)\s*=\s*"([^"]*)"', m.group(1)))
        cls = re.search(r"class\s+(\w+)", text[m.end():]).group(1)
        fr = re.search(r'\[Frame\s*\(\s*factoryClass\s*=\s*"([\w.]+)"', text)
        doc = fr.group(1).split(".")[-1] if fr else cls
        color = args.get("backgroundColor", "#FFFFFF").replace("#", "").replace("0x", "")
        return doc, int(float(args.get("width", 550))), int(float(args.get("height", 400))), color, float(args.get("frameRate", 24))
    sys.exit("no [SWF] metadata in %s: give --document" % src)


def romfs_of(name, game, src, flixel):
    """the game's files as the engine reads them, made from its sources (every picture, sound and data
    file under the sources and the Flixel folder; the fonts): build/assets_<game>"""
    sys.path.insert(0, str(ENGINE / "tools"))
    from port import convert_png, convert_audio, convert_font, DEFAULT_FONT_SIZES
    romfs = OUT / ("romfs_" + name)

    def stale(source, dst):
        # made again when the source is newer: an old .argb / .pcm stayed after the source changed (audit)
        return not dst.exists() or dst.stat().st_mtime < source.stat().st_mtime
    for root in (src, flixel):
        for f in sorted(root.rglob("*")):
            if not f.is_file() or f.suffix.lower() == ".as":
                continue
            rel = f.relative_to(src) if src in f.parents else f.relative_to(root)
            suffix = f.suffix.lower()
            if suffix in (".png", ".jpg", ".jpeg", ".gif"):
                dst = romfs / (str(rel) + ".argb")
                if stale(f, dst):
                    dst.parent.mkdir(parents=True, exist_ok=True)
                    convert_png(f, dst)
            elif suffix in (".mp3", ".wav"):
                dst = romfs / (str(rel) + ".pcm")
                if stale(f, dst):
                    convert_audio(f, dst)
            else:
                dst = romfs / rel
                if stale(f, dst):
                    dst.parent.mkdir(parents=True, exist_ok=True)
                    shutil.copy2(f, dst)
    fonts = romfs / "fonts"
    ttfs = [ENGINE / "tools" / "flixel_src" / "2.55" / "org" / "flixel" / "data" / "nokiafc22.ttf"] + sorted(src.rglob("*.ttf"))
    for ttf in ttfs:
        for size in DEFAULT_FONT_SIZES:
            stem = "system" if ttf.name == "nokiafc22.ttf" else ttf.stem
            if not (fonts / ("%s_%d.font" % (stem, size))).exists():
                try:
                    convert_font(ttf, stem, size, fonts)
                except Exception as e:  # a font PIL cannot read
                    print("font %s: %s" % (ttf.name, e))
                    break
    return romfs


def main():
    name = sys.argv[1]
    opts = dict(zip(sys.argv[2::2], sys.argv[3::2]))
    src_rel, flixel_rel, skip = GAMES[name]
    game = GITHUB / name
    doc, w, h, color, fps = document(game / src_rel)
    if "--document" in opts:
        doc = opts["--document"]
    root = OUT / ("run_" + name)
    for n in range(2, 20):
        shutil.rmtree(root, ignore_errors=True)
        if not root.exists():
            break
        root = OUT / ("run_%s_%d" % (name, n))  # a file is still held by a stopped run (Windows): another folder
    for d in ("as3", "flash", "vendor", "platform", "engine"):
        if (ENGINE / d).exists():
            shutil.copytree(ENGINE / d, root / d)
    shutil.copytree(OUT / name, root / "game" / "gen")
    (root / "game" / "game.h").write_text(GAME_H, encoding="utf-8")
    sys.path.insert(0, str(ENGINE / "tools"))
    from port import flash_game_c
    (root / "game" / "flash_game.c").write_text(flash_game_c(name, doc, w, h, int(color, 16), fps, None), encoding="utf-8")
    files = sorted((root / "as3").glob("*.c")) + sorted((root / "flash").glob("*.c")) + sorted((root / "game" / "gen").glob("*.c")) + [root / "game" / "flash_game.c"]
    files += [root / "platform" / "flash" / "flash_port.c", root / "platform" / "flash" / "host_main.c",
              root / "platform" / "common" / "script.c", root / "platform" / "host" / "media.c", root / "platform" / "host" / "gcroots.c"]
    exe = root / ("%s_flash.exe" % name)
    vc = vcvars()
    objs = root / "obj"
    objs.mkdir()
    flags = '/nologo /std:c11 /O2 /Zi /W0 /D_CRT_SECURE_NO_WARNINGS /I"%s" /I"%s"' % (root / "vendor", root)
    if opts.get("--asan") == "1":
        flags = flags.replace("/O2", "/Od") + " /fsanitize=address"
    rsp = root / "files.rsp"
    rsp.write_text("\n".join('"%s"' % f for f in files), encoding="utf-8")
    bat = root / "build.bat"
    bat.write_text("@echo off\ncall \"%s\" >nul\ncl %s /c @\"%s\" /Fo\"%s\\\\\" >\"%s\" 2>&1 || exit /b 1\n"
                   "link /nologo /DEBUG /STACK:16777216 \"%s\\*.obj\" /OUT:\"%s\" >>\"%s\" 2>&1 || exit /b 1\n"
                   % (vc, flags, rsp, objs, root / "build.log", objs, exe, root / "build.log"), encoding="utf-8")
    r = subprocess.run([str(bat)], cwd=root)
    if opts.get("--asan") == "1":
        shutil.copy2(HERE / "build" / "clang_rt.asan_dynamic-x86_64.dll", root)
    if r.returncode != 0:
        log = (root / "build.log").read_text(errors="replace")
        print("\n".join([l for l in log.splitlines() if "error" in l.lower()][:40]))
        sys.exit("BUILD FAILED (%s)" % (root / "build.log"))
    out = root / "out"
    args = [str(exe), "--document", doc, "--stage", "%dx%d" % (w, h), "--color", color, "--fps", str(fps),
            "--assets", str(romfs_of(name, game, game / src_rel, game / flixel_rel)), "--frames", opts.get("--frames", "600"), "--png-every", opts.get("--png-every", "60"),
            "--out", str(out)]
    for opt in ("--tree", "--gc-stress"):
        if opt in opts:
            args += [opt, opts[opt]]
    if "--script" in opts:
        args += ["--script", str(pathlib.Path(opts["--script"]).resolve())]
    print("running", doc, "%dx%d" % (w, h))
    r = subprocess.run(args, cwd=root, capture_output=True, text=True, errors="replace")
    print(r.stdout[-3000:])
    print(r.stderr[-6000:])
    print("exit", r.returncode, "->", out)


if __name__ == "__main__":
    main()
