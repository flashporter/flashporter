#!/usr/bin/env python3
"""as2c regression tests: small ActionScript classes with the output Flash Player prints.

    python tools/as2c/tests/run_tests.py --all      all tests (an explicit choice is required)
    python tools/as2c/tests/run_tests.py T_Arrays   only these
    python tools/as2c/tests/run_tests.py --check avm1   every C check whose name begins so, in a minute (after each engine edit: a check
                                                    picked by hand misses the one that broke, 2026-12-25)
    python tools/as2c/tests/run_tests.py --changed  what the changes since the last full run that passed can reach
                                                    (pick_tests.py; the full run stays the last step of a series)
    python tools/as2c/tests/run_tests.py --all --3ds    the same tests on the 3DS, in the Azahar emulator
    python tools/as2c/tests/run_tests.py --all --no-asan  PC: without the address sanitizer (faster build)
    python tools/as2c/tests/run_tests.py --all --web    the same tests as WebAssembly (Emscripten), run by Node.js

Every test is checked four ways, a test passes only if all of them are clean:
  PC, address sanitizer   any read/write outside a block or into freed memory stops the test
                          with the place in the C code (MSVC /fsanitize=address, gcc -fsanitize=address)
  PC, collector stress    the same run again with the memory collector on, collecting at EVERY
                          allocation: an object that C code keeps where the collector does not
                          look is freed while in use (shows as a sanitizer error or wrong output)
  PC, incremental         the collection spread over the program (as3.h as3_gc_incremental): a marking
                          step at every allocation, each collection checked against a full marking
                          (AS3_GC_VERIFY): a pointer stored without the write barrier stops the test
  3DS (--3ds)             the output on the console, AND Azahar's own log: a NULL pointer or a
                          write past an array only gives "unmapped Read/Write" there and the
                          program goes on, while a real 3DS crashes. Such a line fails the test that
                          caused it (found by running the tests one by one) with its C function.

What it does:
  1. translates tests/cases/ with as2c, with Flixel 2.55 (tools/flixel_src) translated as a game's own,
  2. compiles the result with the engine (as3/, flash/, platform/) for the PC (Visual Studio or gcc),
  3. runs every class T_<Name>: its static run() prints with trace(),
  4. compares with cases/T_<Name>.expected, line by line.

A test that fails shows the lines that differ. Fix the TOOL or the runtime (as3/as3rt.c), never
the expected file, unless you are sure Flash prints something else (write down why in the .as).

To add a test: cases/T_Something.as (package-less class with `public static function run():void`)
and cases/T_Something.expected; where a web page can do less than the console and the PC (no TCP sockets), what it does instead
stands in cases/T_Something.web.expected, for --web. Helper classes without T_ in front are allowed.
--web: compiles the PC's test program with Emscripten, as tools/port.py web builds a game (the locals spilled to the C
stack for the collector), and runs it with Node.js in the PC's five ways (no address sanitizer there): WebAssembly keeps
a function's locals outside the memory the collector reads, so the stress runs show a block freed while a local still
held it. Needs emcc (emsdk) and node on PATH; node comes with emsdk.
--3ds: compiles with devkitARM (main_3ds.c), copies as2c_tests.3dsx to Azahar's SD card, runs it with
tools/azahar/azahar_shot.ps1 (it never touches an Azahar it did not start) and reads the output files
from sdmc/3ds/as2c_tests/. The 3DS is a 32-bit ARM: struct layouts, pointer sizes and the C
library differ from the PC, so a test can pass on one and fail on the other.
Exit code 0 = all passed.
"""
import argparse
import functools
import json
import os
import pathlib
import re
import shutil
import subprocess
import sys
import time
from concurrent.futures import ThreadPoolExecutor

HERE = pathlib.Path(__file__).resolve().parent
ENGINE = HERE.parents[2]
CASES = HERE / "cases"
WORK = HERE / "build"
# the Flixel the tests are translated with, as a game's own
FLIXEL = ENGINE / "tools" / "flixel_src" / "2.55" / "org" / "flixel"
FILES = WORK / "files"  # the embedded files as the game reads them (pictures converted like port.py assets)
ASAN = True  # --no-asan switches it off


def asan_options(current):
    """ASAN_OPTIONS for the test programs: no "fake stack", whose locals the collector does not see (why:
    platform/host/gcroots.c, which also asks for it itself), and no leak search (the collector frees nothing at
    exit; gcc's sanitizer on Linux looks for leaks, MSVC's does not)"""
    have = [o for o in (current or "").split(":") if o]
    for o in ("detect_stack_use_after_return=0", "detect_leaks=0"):
        if not any(h.split("=")[0] == o.split("=")[0] for h in have):
            have.append(o)
    return ":".join(have)


os.environ["ASAN_OPTIONS"] = asan_options(os.environ.get("ASAN_OPTIONS"))
for _s in (sys.stdout, sys.stderr):
    try:
        _s.reconfigure(errors="replace")
    except Exception:
        pass


TIMES = []  # (seconds, what), printed at the end: a run that takes long says where


def timed(what):
    """a decorator: how long the function took goes to TIMES"""
    def wrap(f):
        @functools.wraps(f)
        def g(*a, **k):
            start = time.time()
            try:
                return f(*a, **k)
            finally:
                TIMES.append((time.time() - start, what))
        return g
    return wrap


AHEAD = {}  # a check begun beside the cases: its future


def ahead(checks):
    """begins these checks now, a few at a time; answer() waits for each. They write folders of their own"""
    pool = ThreadPoolExecutor(max_workers=3)
    AHEAD.update({f: pool.submit(f) for f in checks})


def answer(check):
    return AHEAD[check].result() if check in AHEAD else check()


def vcvars():
    vswhere = pathlib.Path(r"C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe")
    if not vswhere.exists():
        return None
    out = subprocess.run([str(vswhere), "-all", "-products", "*", "-property", "installationPath"],
                         capture_output=True, text=True).stdout.split("\n")
    for line in out:
        p = pathlib.Path(line.strip()) / "VC/Auxiliary/Build/vcvars64.bat"
        if line.strip() and p.is_file():
            return p
    return None


RELIEF_MAP = 45  # @relief: a map of so many tiles of 8 x 8, rooms of 5 x 5 tiles; room 40 has no depth map


def relief_block(i):
    """@relief: the tiles of the map that are a block (the others are ground); the same in C, write_main"""
    return i % 7 == 3 and i // RELIEF_MAP % 3 == 1


def depth_files():
    """build/files/_depth: the depth maps of @stereo_picture and @relief, through port.py as a game's"""
    try:
        import numpy as np
        from PIL import Image
    except ImportError:
        return
    from port import depth_file
    src = FILES / "_depth_png"
    src.mkdir(parents=True, exist_ok=True)

    def write(name, frames):
        path = src / ("%s@%d.png" % (name, frames[0].shape[0]))
        Image.fromarray(np.concatenate(frames).astype(np.uint8)).save(path)
        depth_file(path, FILES / "_depth" / (name + ".depth"))

    for name, w, at in (("small", 60, 24), ("wide", 160, 80)):  # a block before the ground; then ten columns of ground, the rest near
        a, b = np.zeros((20, w)), np.full((20, w), 255)
        a[:, at:at + 12], b[:, :10] = 255, 0
        write(name, [a, b])
    side = np.full((6, 160), 255)
    side[:, :5] = 0
    write("side", [side])
    write("slope", [np.tile(np.round(np.arange(160) * 255 / 159), (20, 1))])
    tiles = np.array([255 if relief_block(i) else 0 for i in range(RELIEF_MAP ** 2)]).reshape(RELIEF_MAP, RELIEF_MAP)
    field = np.kron(tiles, np.ones((8, 8)))
    field[0, 0::40] = 1  # (a room without a block would be a black frame: none)
    field[0::40, 0::40] = np.maximum(field[0::40, 0::40], 1)
    rooms = [field[y:y + 40, x:x + 40] for y in range(0, 360, 40) for x in range(0, 360, 40)]
    rooms[40] = rooms[40] * 0
    write("rooms", rooms)


def embed_files():
    """cases/pics -> build/files/pics with every .png also as .png.argb (what BitmapData loading reads; the
    engine never reads a .png): without it a test that DRAWS an embedded picture gets an empty one"""
    sys.path.insert(0, str(ENGINE / "tools"))
    from port import convert_png, convert_font
    shutil.copytree(CASES / "pics", FILES / "pics")
    (FILES / "data").mkdir(exist_ok=True)
    (FILES / "data/counted.bin").write_bytes(b"".join(i.to_bytes(4, "big") for i in range(25000)))  # T_FileStreamApp
    for png in sorted((FILES / "pics").rglob("*.png")):
        convert_png(png, png.with_name(png.name + ".argb"), rle=True, palette=True, deflate=True)  # as a translated game's (port.py)
    depth_files()
    # a SWF's timeline as port.py assets exports it (cases/T_SwfTimeline)
    sys.path.insert(0, str(HERE))
    import timeline_case
    timeline_case.write(FILES / "_swf")
    timeline_case.write_movie(FILES / "_swf" / "movies" / "case")  # a loaded SWF's (cases/T_SwfTimelineMovie)
    # tests/lang as a game's port/lang (port.py lang_assets): build/files/lang/<code>.txt and the French copy of
    # pics/lang.xml (cases/T_Lang; the test main runs in French)
    import port
    port.ROMFS, port.LANG = FILES, HERE / "lang"
    port.lang_assets([])
    # Flixel's font (nokiafc22) as the engine reads it: TextField tests measure and draw with it.
    # Ã© too (T_TextChars): a code point above ASCII, which nokiafc22 has a glyph for
    for size in (8, 16):
        convert_font(FLIXEL / "data" / "nokiafc22.ttf", "system", size, FILES / "fonts",
                     [*range(32, 127), 0xE9])
    # T_PreparedSong: the ready song of a module (port.py make_songs): 100 ms of silence, one frame after another
    import struct
    import zlib
    song = FILES / "_made/music" / ("%08x.dsp" % zlib.crc32(b"a ready song"))
    song.parent.mkdir(parents=True)
    raw = WORK / "silence.raw"
    raw.write_bytes(struct.pack("<h", 0) * 3272)
    from port import dspenc_tool
    subprocess.run([str(dspenc_tool()), str(raw), "1", "32728", str(song)], check=True, capture_output=True)


RUNNING = None  # one_run.py's file


@timed("translate")
def translate():
    global RUNNING
    if RUNNING is None:
        sys.path.insert(0, str(ENGINE / "tools"))
        from one_run import only_run
        RUNNING = only_run(ENGINE / "out" / "run_tests.lock", "the tests' build folder")
    # everything of the last test build goes, but not build/translated: translated_survey / translated_check
    # keep the games' generated code there (audit AUD-009: a test run deleted it)
    for old in (WORK.iterdir() if WORK.exists() else ()):
        if old.name == "translated":
            continue
        if old.is_dir():
            shutil.rmtree(old)
        else:
            old.unlink()
    for d in ("as3", "flash", "vendor", "platform"):
        shutil.copytree(ENGINE / d, WORK / d)
    embed_files()
    gen = WORK / "game" / "gen"
    r = subprocess.run([sys.executable, str(HERE.parent / "as2c.py"), "--src", str(CASES), "--library", str(FLIXEL),
                        "--out", str(gen), "--engine", str(ENGINE), "--lang", str(HERE / "lang")],
                       capture_output=True, text=True)
    print(r.stdout.strip().splitlines()[-1] if r.stdout.strip() else "", r.stderr.strip())
    if r.returncode != 0:
        sys.exit("as2c failed")
    report = (gen / "gen_report.txt").read_text(encoding="utf-8")
    (WORK / "game" / "game.h").write_text(
        "/* as2c tests */\n#ifndef GAME_H\n#define GAME_H\n#include \"../as3/as3rt.h\"\n#include \"../as3/avm1.h\"\n#include \"../flash/flash.h\"\n"
        "#include \"../flash/text.h\"\n#include \"../flash/stage3d.h\"\n#include \"../flash/pbj.h\"\n#include \"../flash/filters.h\"\n#include \"../flash/sound_backend.h\"\n"
        "#include \"gen/gen.h\"\n#endif\n", encoding="utf-8")
    return report


def write_main(tests):
    """build/test_main.c: the C tests of c/ (prelude.c, checks_*.c, main.c) joined into one program, with
    the values only Python knows (RELIEF_MAP, the files' folders), the table of the @ checks (every
    `static int check_NAME(int argc, char **argv)` of c/checks_*.c is `run_tests.py --check NAME`) and run_case,
    which runs a translated test case by its name"""
    import avm1_case
    avm1_case.write(WORK)
    c_dir = HERE / "c"
    checks = sorted(c_dir.glob("checks_*.c"))
    names = [n for f in checks
             for n in re.findall(r"^static int check_(\w+)\(int argc, char \*\*argv\)$", f.read_text(encoding="utf-8"), re.M)]
    if len(set(names)) != len(names):
        sys.exit("c/checks_*.c: a check name twice: %s" % sorted(n for n in names if names.count(n) > 1))
    lines = ["/* made by run_tests.py write_main: the C tests are in tools/as2c/tests/c (this file only joins them) */",
             "#define TEST_RELIEF_MAP %d" % RELIEF_MAP,
             '#define TEST_FILES "%s"' % FILES.as_posix(),
             '#define TEST_DATA "%s"' % data_dir().as_posix(),
             '#include "%s"' % (c_dir / "prelude.c").as_posix()]
    lines.append('#include "actions.inc"')
    lines += ['#include "%s"' % f.as_posix() for f in checks]
    lines += ["static const struct TestCheck { const char *name; int (*run)(int argc, char **argv); } testChecks[] = {"]
    lines += ['\t{"@%s", check_%s},' % (n, n) for n in names]
    lines += ["};", "", "/* the translated test cases (cases/T_*.as) by name */", "static int run_case(int argc, char **argv)", "{"]
    # a class is set up at its first use, as in Flash (translated mode: As3_gameTablesInit runs none of them);
    # code of the program gets a guard (X_inited) where it reaches a class, this C caller calls it itself
    gen_h = (WORK / "game" / "gen" / "gen.h").read_text(encoding="utf-8")
    for t in tests:
        init = "%s_static_init(); " % t if ("void %s_static_init(void);" % t) in gen_h else ""
        lines.append('\tif (strcmp(argv[1], "%s") == 0) { %s%s_run(); fflush(stdout); '
                     'if (as3_gc_minorStress) as3_gc_minor_at_safe_point(); /* what the test left: checked too */ '
                     'if (as3_gc_stress || as3_gc_minorStress) fprintf(stderr, "collections: %%u\\n", (unsigned)(as3_gc_runs + as3_gc_minors)); return 0; }' % (t, init, t))
    lines += ["\treturn 3;", "}", '#include "%s"' % (c_dir / "main.c").as_posix()]
    (WORK / "test_main.c").write_text("\n".join(lines) + "\n", encoding="utf-8")


def jobs_at_once():
    return int(os.environ.get("PORT_JOBS") or os.cpu_count() or 4)


@timed("build")
def build(asan=None, name="as2c_tests", game_gen=None, main=None, include=()):
    asan = ASAN if asan is None else asan
    files = []
    for d in ("as3", "flash"):
        files += sorted((WORK / d).glob("*.c"))
    files += sorted((game_gen or WORK / "game" / "gen").glob("*.c"))
    files.append(WORK / "platform" / "host" / "media.c")  # the PC sound back end (flash/media.h)
    files += [WORK / "platform" / "common" / "script.c", WORK / "platform" / "common" / "playlog.c",  # @play_log
              WORK / "platform" / "common" / "pen.c", WORK / "platform" / "common" / "mapview.c", WORK / "platform" / "common" / "relief.c"]  # @pen, @map_view, @relief
    files.append(WORK / "platform" / "host" / "gcroots.c")  # the collector's roots (collector stress)
    files.append(main or WORK / "test_main.c")
    incs = [WORK / "vendor", *include, WORK, WORK / "as3"]
    exe = WORK / (name + ".exe")
    if os.name == "nt" and vcvars() is not None:
        # /MP: as many files at a time; /Z7: each object keeps its own debug information (/Zi: they wait for each other at one file)
        flags = '/nologo /std:c11 /Od /Z7 /MP%d /W0 /we4013 /D_CRT_SECURE_NO_WARNINGS /DFLASH_BITMAP_CHECK ' % jobs_at_once() + " ".join('/I"%s"' % d for d in incs)
        if asan:
            flags += " /fsanitize=address"
        bat = WORK / (name + "_build.bat")
        objs = WORK / ("obj" if name == "as2c_tests" else "obj_" + name)
        objs.mkdir()
        # the sanitizer's DLL next to the .exe, so the tests run without the Visual Studio environment
        copy_dll = ('for /f "delims=" %%%%i in (\'where clang_rt.asan_dynamic-x86_64.dll\') do copy /y "%%%%i" "%s" >nul\n' % WORK) if asan else ""
        # the file list in a response file: on one command line it passed cmd's 8191 characters when the
        # folder's path grew (as2c -> flashporter, 2026-11-27) and the rest of the line was cut off
        log = WORK / ("build.log" if name == "as2c_tests" else name + "_build.log")
        rsp = WORK / (name + "_files.rsp")
        # the collector itself optimised: a stress run is almost only the collector, at every allocation (a third less time, the same collections)
        gc = WORK / "as3" / "as3gc.c"
        rsp.write_text("\n".join('"%s"' % f for f in files if f != gc), encoding="utf-8")
        bat.write_text("@echo off\ncall \"%s\" >nul\ncl %s /c @\"%s\" /Fo\"%s\\\\\" >\"%s\" 2>&1 || exit /b 1\n"
                       "cl %s /c \"%s\" /Fo\"%s\\\\\" >>\"%s\" 2>&1 || exit /b 1\n"
                       "link /nologo \"%s\\*.obj\" /OUT:\"%s\" >>\"%s\" 2>&1 || exit /b 1\n%s"
                       % (vcvars(), flags, rsp, objs, log, flags.replace("/Od", "/O2"), gc, objs, log, objs, exe, log, copy_dll),
                       encoding="utf-8")
        r = subprocess.run([str(bat)], cwd=WORK)
    else:
        cc = shutil.which("gcc") or shutil.which("clang")
        san = ["-fsanitize=address", "-fno-omit-frame-pointer"] if asan else []
        r = subprocess.run([cc, "-std=gnu11", "-fwrapv", "-ffp-contract=off", "-g", "-w", "-DFLASH_BITMAP_CHECK", *san, *[x for d in incs for x in ("-I", str(d))], "-o", str(exe)]
                           + [str(f) for f in files] + ["-lm", *(["-lws2_32"] if os.name == "nt" else [])], cwd=WORK)
    if r.returncode != 0:
        log = WORK / ("build.log" if name == "as2c_tests" else name + "_build.log")
        text = log.read_text(errors="replace") if log.exists() else ""
        errs = [l for l in text.splitlines() if "error" in l.lower()]
        print("\n".join(errs[:40]))
        sys.exit("BUILD FAILED: the generated C does not compile (see %s)" % log)
    return exe


def inflate_cases():
    """raw deflate streams made by Python's zlib (stored, fixed and dynamic Huffman blocks, long codes,
    long matches, runs), each with what it must give: for @inflate (as3/bytes.c as3_inflate_into)"""
    import random
    import zlib
    d = WORK / "inflate_cases"
    if d.exists():
        shutil.rmtree(d)
    d.mkdir(parents=True)
    rnd = random.Random(7)
    datas = [b"", b"a", b"abc" * 1000, bytes(range(256)) * 40, bytes(rnd.getrandbits(8) for _ in range(70000)),
             bytes(rnd.choice(b"aaaaaaaabbbbccd") for _ in range(100000)),  # skewed: long Huffman codes
             bytes(rnd.choice(range(200)) for _ in range(5000)) * 6,          # long distances
             bytes([0] * 200000 + [1, 2, 3] + [0] * 1000)]                     # runs (a palette picture)
    k = 0
    for data in datas:
        for level, strategy in ((0, zlib.Z_DEFAULT_STRATEGY), (1, zlib.Z_DEFAULT_STRATEGY), (6, zlib.Z_DEFAULT_STRATEGY),
                                (9, zlib.Z_DEFAULT_STRATEGY), (9, zlib.Z_FIXED), (9, zlib.Z_HUFFMAN_ONLY), (9, zlib.Z_RLE)):
            c = zlib.compressobj(level, zlib.DEFLATED, -15, 9, strategy)
            (d / ("%d.z" % k)).write_bytes(c.compress(data) + c.flush())
            (d / ("%d.raw" % k)).write_bytes(data)
            k += 1
    return d


def checks_by_themselves():
    """["@name"] of the checks in tests/c that this file does not name: a new check runs without a line here (it was one shared
    list, and every change that added a check conflicted with every other: twelve pull requests of 2026-12-24). One that needs
    an argument, another program or several ways is named below."""
    named = set(re.findall(r'"@(\w+)"', pathlib.Path(__file__).read_text(encoding="utf-8")))
    found = [n for f in sorted((HERE / "c").glob("checks_*.c")) for n in re.findall(r"(?m)^static int check_(\w+)\(int argc", f.read_text(encoding="utf-8"))]
    return ["@" + n for n in found if n not in named]


def jpeg_cases():
    """JPEG files made by Pillow, each with the pixels Pillow reads from it (@jpeg, flash/jpeg_decode.inc): <k>.raw is its width,
    its height, the largest difference allowed, the average one in hundredths, then red, green, blue a pixel. <k>.same: the
    pixels are those of the case before it, exactly (the same coefficients, sent another way). No .raw: a file to refuse"""
    import struct
    from PIL import Image
    d = WORK / "jpeg_cases"
    if d.exists():
        shutil.rmtree(d)
    d.mkdir(parents=True)
    w, h = 131, 77  # no whole number of blocks
    im = Image.new("RGB", (w, h))
    im.putdata([((x * 2) % 256, (y * 3 + x) % 256, 200 if (x // 16 + y // 16) % 2 else (x * y) % 97) for y in range(h) for x in range(w)])
    exact, near = (4, 20), (255, 1200)  # near: Pillow blends the colour samples that are fewer than the pixels, the engine repeats them
    cases = [(im, dict(quality=85, subsampling=0), exact), (im, dict(quality=85, subsampling=0, progressive=True), "same"),
             (im, dict(quality=80, subsampling=1), near), (im, dict(quality=80, subsampling=1, progressive=True), "same"),
             (im, dict(quality=60, subsampling=2), near), (im, dict(quality=60, subsampling=2, progressive=True), "same"),
             (im, dict(quality=60, subsampling=2, restart_marker_blocks=3), "same"),
             (im, dict(quality=60, subsampling=2, progressive=True, restart_marker_blocks=2), "same"),
             (im.convert("L"), dict(quality=75), exact), (im.convert("L"), dict(quality=75, progressive=True), "same"),
             (im.convert("CMYK"), dict(quality=90), None)]
    for k, (picture, how, allowed) in enumerate(cases):
        f = d / ("%d.jpg" % k)
        picture.save(f, "JPEG", **how)
        if allowed == "same":
            (d / ("%d.same" % k)).write_bytes(b"")
        elif allowed is not None:
            (d / ("%d.raw" % k)).write_bytes(struct.pack("<4i", w, h, *allowed) + Image.open(f).convert("RGB").tobytes())
    return d


@timed("run_pool_checks")
def run_pool_checks(only=()):
    """runtime checks in a build WITHOUT the address sanitizer: under it the collector's small-block pool is
    off (as3gc.c GC_POOL), and so is its lazy sweep, so bugs of the pool's timing never show in the other
    runs. only: the beginnings of the names wanted. Returns a list of problems."""
    exe = build(asan=False, name="as2c_pool") if ASAN else WORK / "as2c_tests.exe"
    problems = []
    env = dict(os.environ, FLASH_PACK_CHECK="1")
    cases = inflate_cases()
    runs = [(exe, ["@pack_dead"]), (exe, ["@pack_urgent"]), (exe, ["@pack_in_vain"]), (exe, ["@pack_again"]), (exe, ["@big_cheap"]), (exe, ["@sheets"]), (exe, ["@sheets", "fresh"]), (exe, ["@bake_room"]), (exe, ["@sheet_whole"]), (exe, ["@sheet_small"]), (exe, ["@bitmap_store"]), (exe, ["@dispose_at_once"]), (exe, ["@view_store"]), (exe, ["@still_picture"]), (exe, ["@store_rows"]), (exe, ["@gc_pool_holes"]), (exe, ["@gc_last_again"]), (exe, ["@gc_minor_pieces"]), (exe, ["@gc_block_pieces"]), (exe, ["@gc_sorted_room"]), (exe, ["@pack_view"]), (exe, ["@view_temp"]), (exe, ["@pack_part"]), (exe, ["@pack_squares"]), (exe, ["@text_smooth"]), (exe, ["@pack_used"]), (exe, ["@pack_age"]), (exe, ["@gfx02"]), (exe, ["@gc_paced"]), (exe, ["@save_old"]), (exe, ["@save_queue"]), (exe, ["@inflate", str(cases)]), (exe, ["@list_tail"]), (exe, ["@list_far"]), (exe, ["@str_positions"]), (exe, ["@short_piece"]), (exe, ["@array_grow"]), (exe, ["@missing_api"]), (exe, ["@bitmap_matrix"]),
            (exe, ["@gc_young_marking"]), (exe, ["@gc_young_final"]), (exe, ["@gfx_gradient"]), (exe, ["@palette_map"]), (exe, ["@gfx_bitmap_triangle"]), (exe, ["@gfx_bitmap_rect"]), (exe, ["@gfx_polygons"]), (exe, ["@gc_float"]), (exe, ["@gfx_triangle_scene"]), (exe, ["@gfx_triangle_far"]), (exe, ["@gfx_triangle_shared"]), (exe, ["@stereo_face"]), (exe, ["@pack_draw"]), (exe, ["@video"]), (exe, ["@stereo_object"]), (exe, ["@gfx_filter_pieces"]), (exe, ["@gfx_filter_still"]),(exe, ["@draw_same"]), (exe, ["@draw_turned"]), (exe, ["@draw_turned_plain"]), (exe, ["@changed_box"]), (exe, ["@gc_minor_pace"]), (exe, ["@gfx_canvas_again"]), (exe, ["@gfx_canvas_back"]), (exe, ["@gfx_canvas_pixels"]), (exe, ["@stereo_canvas"]), (exe, ["@stereo_cleared"]), (exe, ["@stereo_tiles"]), (exe, ["@stereo_helper"]), (exe, ["@stereo_chain"]), (exe, ["@gfx_canvas_handed"]), (exe, ["@stereo_sheet"]), (exe, ["@stereo_crisp"]), (exe, ["@stereo_stand"]), (exe, ["@stereo_field"]), (exe, ["@field_seams"]), (exe, ["@stereo_picture"]), (exe, ["@stereo_many"]), (exe, ["@relief"]), (exe, ["@relief_shifts"]), (exe, ["@shifted_all"]), (exe, ["@surface_reused"]), (exe, ["@stereo_ripple"]), (exe, ["@floor_same"]), (exe, ["@blend_same"]), (exe, ["@xml_same"]), (exe, ["@play_log"]), (exe, ["@pen"]), (exe, ["@mem_largest"]), (exe, ["@embed_many"]), (exe, ["@map_view"]), (exe, ["@gfx_turned"]), (exe, ["@gfx_clip"]), (exe, ["@gfx_pieces"]), (exe, ["@gfx_copy_outside"]), (exe, ["@gfx_draw_outside"]), (exe, ["@gfx_canvas_early"]), (exe, ["@gfx_canvas_room_late"]), (exe, ["@gfx_pixel_fills"]), (exe, ["@gfx_canvas_ops"]), (exe, ["@gfx_canvas_faults"]), (exe, ["@noise_same"]), (exe, ["@rows_uniform"]), (exe, ["@gfx_strip_shared"]), (exe, ["@gfx_ripple"]), (exe, ["@gfx_filter_gpu"]), (exe, ["@blend_div"]), (exe, ["@pack_same"]),
            (exe, ["@ct_small"]), (exe, ["@mask_still"]), (exe, ["@mask_rect"]), (exe, ["@layer_group"]), (exe, ["@tile_texels"]), (exe, ["@tile_side"]), (exe, ["@file_records"]), (exe, ["@colour_bounds"]), (exe, ["@half_texels"]), (exe, ["@gfx_offset_draw"]), (exe, ["@find_nopage"]), (exe, ["@dstack"]), (exe, ["@bytes_self"]), (exe, ["@list_source"]), (exe, ["@weak_full"]), (exe, ["@final_full"]), (exe, ["@final_spread"]), (exe, ["@scene_again"]), (exe, ["@gc_table_reserve"]), (exe, ["@gc_list_pieces"]), (exe, ["@gfx_canvas_series"]), (exe, ["@gc_pool_pieces"]), (exe, ["@heap_region"]), (exe, ["@gc_huge"]), (exe, ["@joined"]), (exe, ["@gc_inside"]), (exe, ["@gc_grow_twice"]), (exe, ["@gc_store_field"]), (exe, ["@gc_exact"]), (exe, ["@gc_nursery_lazy_mark"]), (exe, ["@gc_nursery_untouched"]), (exe, ["@gc_tight"]), (exe, ["@gc_pool_last"]), (exe, ["@gc_dead_indexed_verify"]), (exe, ["@gc_dyn_props_young"]), (exe, ["@gfx_tint_settle"]), (exe, ["@half_place"]), (exe, ["@embed_damaged"]), (exe, ["@embed_ahead"]), (exe, ["@embed_soon"]), (exe, ["@view_tint"]), (exe, ["@bake_idle"]), (exe, ["@ripple_five"]), (exe, ["@ripple_bands"]), (exe, ["@ripple_budget"]), (exe, ["@ripple_slant"]), (exe, ["@ripple_stack"]), (exe, ["@gpu_samples"]), (exe, ["@gpu_kept"]), (exe, ["@mask_layers"]), (exe, ["@smooth_exact"]), (exe, ["@field_faces"]), (exe, ["@gpu_replace"]), (exe, ["@gpu_fills"]), (exe, ["@matrix_plan"]), (exe, ["@source_box"]), (exe, ["@noise_sparse"]), (exe, ["@gfx_copymask"]), (exe, ["@gfx_frame_view"]), (exe, ["@gfx_glyph_tint"]), (exe, ["@gfx_stroke_tiles"]), (exe, ["@gfx_surface_alias"]), (exe, ["@gfx_turned_clip"]), (exe, ["@final_reenter"]), (exe, ["@avm1"]), (exe, ["@avm1", "inc"]), (exe, ["@avm1", "nur"]), (exe, ["@avm1", "nurm"]), (exe, ["@avm1_places"]), (exe, ["@avm1_places", "inc"]), (exe, ["@avm1_places", "nur"]), (exe, ["@avm1_places", "nurm"]), (exe, ["@avm1_control"]), (exe, ["@avm1_ahead"]), (exe, ["@avm1_ahead", "nurm"]), (exe, ["@avm1_control", "nurm"]), (exe, ["@avm1_extra"]), (exe, ["@avm1_extra", "nurm"]), (exe, ["@pica_branches"]), (exe, ["@mouse_left"]), (exe, ["@embed_forget"]), (exe, ["@embed_again"]), (exe, ["@embed_in_work"]), (exe, ["@embed_second"]), (exe, ["@let_go_pieces"]), (exe, ["@embed_reading"]), (exe, ["@etc1_pica"]), (exe, ["@class_extra"]), (exe, ["@xml_deep"]), (exe, ["@xml_null_list"]), (exe, ["@file_bytes", str(FILES)]), (exe, ["@statics_again"])]
    for name in ("@weak_enum", "@bytes_string", "@xml_text", "@tofixed_zero", "@list_widen_room", "@font_long_name", "@font_fine", "@font_small", "@font_pixels", "@avm1_catch_finally"):
        runs.append((exe, [name]))
    runs += [(exe, [name]) for name in checks_by_themselves()]
    jpegs = jpeg_cases()
    runs.append((exe, ["@jpeg", str(jpegs)]))
    runs.append((exe, ["@avm1_loads"]))
    runs.append((exe, ["@avm1_loads", "nurm"]))
    runs.append((exe, ["@avm1_envelope"]))
    runs.append((exe, ["@avm1_by_script"]))
    runs.append((exe, ["@store_many"]))
    runs.append((exe, ["@test_roots"]))
    runs.append((exe, ["@final_many"]))
    runs.append((exe, ["@graphics_copy_pool"]))
    runs.append((exe, ["@avm1_broadcaster"]))  # (its own line: the list above grows with nearly every change)
    if ASAN:  # the decoder under the address sanitizer too; and the read of a freed big block (only it sees that)
        runs.append((WORK / "as2c_tests.exe", ["@inflate", str(cases)]))
        runs.append((WORK / "as2c_tests.exe", ["@jpeg", str(jpegs)]))
        runs.append((WORK / "as2c_tests.exe", ["@test_roots"]))
        runs.append((WORK / "as2c_tests.exe", ["@avm1_loads"]))
        runs.append((WORK / "as2c_tests.exe", ["@avm1_envelope"]))
        runs.append((WORK / "as2c_tests.exe", ["@avm1_by_script"]))
        runs.append((WORK / "as2c_tests.exe", ["@embed_reading"]))
        runs.append((WORK / "as2c_tests.exe", ["@gc_young_marking"]))
        runs.append((WORK / "as2c_tests.exe", ["@gc_exact"]))
        runs.append((WORK / "as2c_tests.exe", ["@gc_nursery_lazy_mark"]))
        runs.append((WORK / "as2c_tests.exe", ["@gc_dead_indexed_verify"]))
        runs.append((WORK / "as2c_tests.exe", ["@gc_dyn_props_young"]))
        runs.append((WORK / "as2c_tests.exe", ["@avm1_places", "nurm"]))
        runs.append((WORK / "as2c_tests.exe", ["@find_nopage"]))  # find() reading past the index (KS-01)
        runs.append((WORK / "as2c_tests.exe", ["@bytes_self"]))  # memcpy of overlapping ranges (KS-44)
        runs.append((WORK / "as2c_tests.exe", ["@weak_full"]))  # a weak cell's freed target (KS-48)
        runs.append((WORK / "as2c_tests.exe", ["@gc_grow_twice"]))  # the freed old place of a moved block (KS-50)
        runs.append((WORK / "as2c_tests.exe", ["@embed_damaged"]))  # pixels past their block (KS-61)

    if only:
        runs = [r for r in runs if r[0] == exe and r[1][0].startswith(tuple(only))]
        print("%d checks: %s" % (len(runs), ", ".join(" ".join(a for a in argv if len(a) < 30) for _, argv in runs)))
        if not runs:
            return ["no check has a name that begins with %s" % " or ".join(only)]

    def check_run(numbered):
        number, (exe_, argv) = numbered
        # a data folder of its own, as a case has (run_host_test): @bitmap_store and @view_store wrote the same pictures.tmp at once
        home = WORK / "runs" / ("check_%d" % number)
        shutil.rmtree(home, ignore_errors=True)
        home.mkdir(parents=True)
        own = dict(env, AS3_TEST_DATA=data_dir(home).as_posix())
        try:
            return check_once(exe_, argv, own)
        finally:
            shutil.rmtree(home, ignore_errors=True)

    def check_once(exe_, argv, own):
        check = " ".join(argv[:1]) + (" (asan)" if exe_ != exe else "")
        try:
            r = subprocess.run([str(exe_)] + argv, capture_output=True, timeout=120, env=own)
            out = r.stdout.decode("utf-8", errors="replace") + r.stderr.decode("utf-8", errors="replace")
            if r.returncode != 0 or "ok" not in out:
                return "%s: exit %d %s" % (check, r.returncode, out.strip()[-400:])
        except subprocess.TimeoutExpired:
            return "%s: timeout" % check
        return None
    with ThreadPoolExecutor(max_workers=jobs_at_once()) as pool:
        first = list(pool.map(check_run, enumerate(runs)))
    # one that failed beside the others is asked again alone (some measure a time); said, not hidden
    for number, (job, problem) in enumerate(zip(runs, first)):
        if problem is not None:
            again = check_run((number, job))
            if again is None:
                print("NOTE %s failed beside the others and passed alone: %s" % (job[1][0], problem[:200]))
            else:
                problems.append(again)
    if only:
        return problems
    # the BitmapData check itself: the impossible state must be caught, or the check proves nothing
    r = subprocess.run([str(exe), "@bitmap_check"], capture_output=True, timeout=120, env=env)
    out = (r.stdout + r.stderr).decode("utf-8", errors="replace")
    if r.returncode == 0 or "BITMAP_CHECK" not in out:
        problems.append("@bitmap_check: the impossible state was not caught (exit %d): %s" % (r.returncode, out.strip()[-300:]))
    # verify_marks must report a missing write barrier cleanly even when word 0 is not an As3Class*
    r = subprocess.run([str(exe), "@gc_verify_nonclass"], capture_output=True, timeout=120, env=env)
    out = (r.stdout + r.stderr).decode("utf-8", errors="replace")
    if r.returncode == 0 or "GC VERIFY" not in out:
        problems.append("@gc_verify_nonclass: verify_marks did not report cleanly (exit %d): %s" % (r.returncode, out.strip()[-300:]))
    return problems


@timed("standalone_check")
def standalone_check():
    """as3/ alone: no flash/ source, no game. The AS3 runtime and the collector must compile, link and run;
    the program's class table is the stub of runtime_standalone.c. -> list of problems"""
    exe = WORK / "as3_standalone.exe"
    files = sorted((WORK / "as3").glob("*.c")) + [HERE / "runtime_standalone.c"]
    log = WORK / "standalone.log"
    if os.name == "nt" and vcvars() is not None:
        objs = WORK / "obj_standalone"
        objs.mkdir(exist_ok=True)
        bat = WORK / "standalone_build.bat"
        bat.write_text('@echo off\ncall "%s" >nul\ncl /nologo /std:c11 /Od /W0 /we4013 /D_CRT_SECURE_NO_WARNINGS /DFLASH_BITMAP_CHECK /I"%s" /I"%s" %s /Fo"%s\\\\" /Fe"%s" >"%s" 2>&1 || exit /b 1\n'
                       % (vcvars(), WORK / "vendor", WORK, " ".join('"%s"' % f for f in files), objs, exe, log), encoding="utf-8")
        r = subprocess.run([str(bat)], cwd=WORK)
        text = log.read_text(errors="replace") if log.exists() else ""
    else:
        cc = shutil.which("gcc") or shutil.which("clang")
        r = subprocess.run([cc or "cc", "-std=gnu11", "-g", "-w", "-DFLASH_BITMAP_CHECK", "-I", str(WORK / "vendor"),
                            "-I", str(WORK), "-o", str(exe)] + [str(f) for f in files] + ["-lm"],
                           cwd=WORK, capture_output=True, text=True)
        text = r.stderr or ""
    if r.returncode != 0:
        return ["does not build without flash/: " + "\n".join(l for l in text.splitlines() if "error" in l.lower())[:1200]]
    r = subprocess.run([str(exe)], capture_output=True)
    out = (r.stdout + r.stderr).decode("utf-8", errors="replace")
    if r.returncode != 0:
        return ["the standalone runtime failed (exit %d): %s" % (r.returncode, out[-400:])]
    return []


def engine_parts():
    """the names of the engine's headers in flash/ that are parts of one .c file (headers_check): that file alone includes
    them, and they include nothing themselves, as they go by what the file has declared before them"""
    by = {}
    for folder in ("as3", "flash", "platform"):
        for f in (ENGINE / folder).rglob("*"):
            if f.suffix not in (".c", ".h", ".inc") or not f.is_file():
                continue
            for name in re.findall(r'^\s*#\s*include\s+"(?:\.\./)?(?:flash/)?([\w.]+\.h)"', f.read_text(encoding="utf-8", errors="replace"), re.M):
                by.setdefault(name, set()).add(f)
    own = re.compile(r'^\s*#\s*include', re.M)
    return {name for name, files in by.items()
            if len(files) == 1 and next(iter(files)).suffix == ".c" and (ENGINE / "flash" / name).is_file()
            and not own.search((ENGINE / "flash" / name).read_text(encoding="utf-8", errors="replace"))}


@timed("headers_check")
def gcc_only_part(text):
    """the lines between `#if defined(__GNUC__) && !defined(__clang__)` and its own #else or #endif"""
    out, depth = [], 0
    for line in text.splitlines():
        if depth == 0:
            depth = int(line.strip() == "#if defined(__GNUC__) && !defined(__clang__)")
            continue
        if re.match(r"\s*#\s*if", line):
            depth += 1
        elif re.match(r"\s*#\s*endif", line) or depth == 1 and re.match(r"\s*#\s*el", line):
            depth -= 1
        out.append(line)
    return "\n".join(out)


def headers_check():
    """model.py add_c_headers: the parsed engine metadata against the C compiler - every prototype it
    found is the real one (a function-pointer assignment of that type) and every field it found is in its
    struct (offsetof). Every *_FIELDS macro and typedef struct of the headers is found too. -> problems"""
    sys.path.insert(0, str(HERE.parent))
    import model
    w = model.World()
    # a header that one .c file alone includes is a part of it, read in its middle (raster.c's raster_polygons.h, flash.c's
    # bitmap_sheet.h, packed_fine.h and work.h): alone it does not compile, and its static functions are that file's own
    parts = engine_parts()
    headers = [ENGINE / "as3/as3.h"] + [p for p in sorted((ENGINE / "flash").glob("*.h")) if p.name not in parts] + [ENGINE / "as3/as3rt.h"]
    w.add_c_headers(headers)
    problems = []
    for path in headers:
        text = path.read_text(encoding="utf-8", errors="replace")
        text = re.sub(r"/\*.*?\*/", "", text, flags=re.S)
        text = re.sub(r"//[^\n]*", "", text)
        for m in re.finditer(r"#define\s+(\w+_FIELDS)\b", text):
            if m.group(1) not in getattr(w, "_macros", {}):
                problems.append("%s: %s is not read" % (path.name, m.group(1)))
        for m in re.finditer(r"typedef\s+struct(?:\s+\w+)?\s*\{", text):
            i, depth = m.end() - 1, 0
            for j in range(i, len(text)):
                if text[j] == "{":
                    depth += 1
                elif text[j] == "}":
                    depth -= 1
                    if depth == 0:
                        break
            rest = re.match(r"\s*(\w+)\s*;", text[j + 1:])
            if rest and rest.group(1) not in w.cfields:
                problems.append("%s: struct %s is not read" % (path.name, rest.group(1)))
    lines = ['#include "%s"' % path.relative_to(ENGINE).as_posix() for path in headers] + ["#include <stddef.h>", "",
             "void headers_check(void)", "{"]
    # what a header has for GCC alone (__attribute__((cleanup))) is not in this configuration
    gcc_only = gcc_only_part("\n".join(p.read_text(encoding="utf-8") for p in headers))
    for name, p in sorted(w.cprotos.items()):
        if name in w.cnames or "..." in [q[0] for q in p.params] or "fnptr" in [q[0] for q in p.params] \
                or re.search(r"\b%s\(" % re.escape(name), gcc_only):
            continue  # a macro of the name, varargs, or a function-pointer parameter: not checked this way
        params = ", ".join("%s %s" % (ct, pn or ("a%d" % i)) for i, (ct, pn) in enumerate(p.params)) or "void"
        lines.append("\t%s (*const chk_%s)(%s) = %s; (void)chk_%s;" % (p.c_ret, name, params, name, name))
        # the same type exactly, with every compiler: MSVC takes a pointer to a `char *` function as one to a
        # `const char *` function without a word, gcc 14 (CI) refuses it (2026-12-10); _Generic has no match then
        types = ", ".join(ct for ct, _pn in p.params) or "void"
        lines.append("\t(void)_Generic(%s, %s (*)(%s): 0);" % (name, p.c_ret, types))
    for s, fields in sorted(w.cfields.items()):
        if re.search(r"\}\s*%s;" % re.escape(s), gcc_only):
            continue
        for f in sorted(fields):
            lines.append("\t(void)offsetof(%s, %s);" % (s, f))
    lines += ["}"]
    src = WORK / "headers_check.c"
    src.write_text("\n".join(lines) + "\n", encoding="utf-8")
    obj, log = WORK / "headers_check.obj", WORK / "headers.log"
    if os.name == "nt" and vcvars() is not None:
        bat = WORK / "headers_build.bat"
        bat.write_text('@echo off\ncall "%s" >nul\ncl /nologo /std:c11 /Od /W0 /we4013 /c /DFLASH_BITMAP_CHECK /DAS3_ALLOC_STATS /DAS3_GC_PROBE /I"%s" /I"%s" "%s" /Fo"%s" >"%s" 2>&1 || exit /b 1\n'
                       % (vcvars(), WORK / "vendor", WORK, src, obj, log), encoding="utf-8")
        r = subprocess.run([str(bat)], cwd=WORK)
        text = log.read_text(errors="replace") if log.exists() else ""
    else:
        cc = shutil.which("gcc") or shutil.which("clang") or "cc"
        r = subprocess.run([cc, "-std=gnu11", "-w", "-c", "-DFLASH_BITMAP_CHECK", "-DAS3_ALLOC_STATS", "-DAS3_GC_PROBE", "-I", str(WORK / "vendor"), "-I", str(WORK), "-o", str(obj), str(src)],
                           cwd=WORK, capture_output=True, text=True)
        text = r.stderr or ""
    if r.returncode != 0:
        problems.append("a parsed prototype or field does not match the C: " +
                        "\n".join(l for l in text.splitlines() if "error" in l.lower())[:1500])
    return problems


def api_check():
    """tools/api_registry/flash_api.json: every status is backed by its evidence - implemented by a
    source that exists, unsupported by missing_flash_api.csv, partial / stub / platform-limited by a
    note and a test - and every class of the inventory is in it. -> list of problems"""
    import csv
    import json
    reg = json.loads((ENGINE / "tools/api_registry/flash_api.json").read_text(encoding="utf-8"))
    inventory = set()
    with (ENGINE / "tools/api_registry/missing_flash_api.csv").open(encoding="utf-8", newline="") as f:
        for row in csv.DictReader(f):
            inventory.add(row["class"][:-2] if row["class"].endswith(".*") else row["class"])
    problems = []
    counts = {}
    headers = "\n".join(p.read_text(encoding="utf-8", errors="replace") for p in
                        [ENGINE / "as3/as3.h"] + sorted((ENGINE / "flash").glob("*.h")) + [ENGINE / "as3/as3rt.h"])
    for name, e in reg["classes"].items():
        st = e.get("status")
        counts[st] = counts.get(st, 0) + 1
        members = e.get("members") or {}
        counts["members"] = counts.get("members", 0) + len(members)
        if members:
            text = headers + "\n" + "\n".join((ENGINE / w).read_text(encoding="utf-8", errors="replace") for w in e["where"])
            for m in members:
                if not re.search(r"(?:\b|_)%s\b" % re.escape(m), text):
                    problems.append("%s.%s: the member is in the registry, not in its source" % (name, m))
        if st not in ("implemented", "partial", "stub", "unsupported", "platform-limited"):
            problems.append("%s: status %r is not one of the five" % (name, st))
        elif st == "implemented":
            if not e.get("where") or not all((ENGINE / w).exists() for w in e["where"]):
                problems.append("%s: implemented without a source that exists" % name)
        elif st == "unsupported":
            if name not in inventory:
                problems.append("%s: unsupported but not in missing_flash_api.csv" % name)
        else:  # partial / stub / platform-limited: a person's note; a platform-limited one needs a test too
            if not e.get("note"):
                problems.append("%s: %s without a note" % (name, st))
            if st == "platform-limited" and not e.get("tests"):
                problems.append("%s: platform-limited without a test" % name)
    for n in sorted(inventory - set(reg["classes"])):
        problems.append("%s: in missing_flash_api.csv but not in the registry" % n)
    return problems, counts


def data_dir(base=None):
    """the SharedObject folder of the test runs. It holds a FOLDER where the save "as2c_flushfail" writes
    first (its file name escapes "_", SharedObject.fileName; the new text goes to <file>.sol.new): its
    flush must fail (T_SortSaveMask)"""
    d = (base or WORK) / "data"
    (d / "as2c_005fflushfail.sol.new").mkdir(parents=True, exist_ok=True)
    # @save_old (audit DS-01): the only save is <name>.sol.old, and the new one cannot take the name
    # (a FOLDER is there): the old one must stay
    (d / "as2c_ds01.sol").mkdir(parents=True, exist_ok=True)
    (d / "as2c_ds01.sol.old").write_text("kept", encoding="utf-8")
    return d


HOST_MODES = (("", []), (" [collector stress]", ["gc"]), (" [incremental]", ["inc"]), (" [nursery]", ["nur"]), (" [nursery+marking]", ["nurm"]))


def emcc_tool():
    """Emscripten's compiler, as tools/port.py web finds it"""
    sys.path.insert(0, str(ENGINE / "tools"))
    from port import emcc_tool as find
    return find()


def build_web():
    """the test program as WebAssembly for Node.js: build()'s files compiled with emcc (several at a time), linked
    with tools/port.py web's settings for the collector (spill-pointers) and the real file system (NODERAWFS: the
    tests read build/files and write their saves where they run) -> the program's .js"""
    emcc = emcc_tool()
    if emcc is None or shutil.which("node") is None:
        sys.exit("--web needs emcc and node on PATH (emsdk: run its emsdk_env script)")
    files = []
    for d in ("as3", "flash"):
        files += sorted((WORK / d).glob("*.c"))
    files += sorted((WORK / "game" / "gen").glob("*.c"))
    files.append(WORK / "platform" / "host" / "media.c")
    files += [WORK / "platform" / "common" / "script.c", WORK / "platform" / "common" / "playlog.c",
              WORK / "platform" / "common" / "pen.c", WORK / "platform" / "common" / "mapview.c", WORK / "platform" / "common" / "relief.c"]
    files.append(WORK / "platform" / "host" / "gcroots.c")
    files.append(WORK / "test_main.c")
    incs = [WORK / "vendor", WORK, WORK / "as3"]
    objs = WORK / "obj_web"
    objs.mkdir(exist_ok=True)
    flags = ["-std=gnu11", "-fwrapv", "-ffp-contract=off", "-O2", "-w", "-DFLASH_BITMAP_CHECK", *["-I%s" % d for d in incs]]

    def one(job):
        f, o = job
        r = subprocess.run([emcc, *flags, "-c", str(f), "-o", str(o)], capture_output=True, text=True, errors="replace")
        return f, r

    jobs = [(f, objs / ("%04d_%s.o" % (i, f.stem))) for i, f in enumerate(files)]
    with ThreadPoolExecutor(max_workers=int(os.environ.get("PORT_JOBS") or os.cpu_count() or 4)) as pool:
        bad = [(f, r) for f, r in pool.map(one, jobs) if r.returncode != 0]
    for f, r in bad[:5]:
        print("\n".join(l for l in (r.stdout + r.stderr).splitlines() if "error" in l)[:2000])
    if bad:
        sys.exit("WEB BUILD FAILED: %s does not compile with emcc" % bad[0][0])
    rsp = WORK / "web_objects.rsp"
    rsp.write_text("\n".join('"%s"' % o.as_posix() for _f, o in jobs) + "\n", encoding="utf-8")
    out = WORK / "as2c_tests_web.js"
    r = subprocess.run([emcc, "@%s" % rsp, "-O2", "-o", str(out), "-lm", "-sBINARYEN_EXTRA_PASSES=--spill-pointers", "--profiling-funcs",
                        "-sALLOW_MEMORY_GROWTH=1", "-sINITIAL_MEMORY=64MB", "-sMAXIMUM_MEMORY=2GB", "-sSTACK_SIZE=8MB",
                        "-sENVIRONMENT=node", "-sNODERAWFS=1", "-sEXIT_RUNTIME=1"], capture_output=True, text=True, errors="replace")
    if r.returncode != 0:
        print("\n".join(l for l in (r.stdout + r.stderr).splitlines() if "error" in l.lower())[:3000])
        sys.exit("WEB BUILD FAILED: the link")
    return out


def run_web(tests):
    """run_host with the WebAssembly program (build_web), run by node"""
    write_main(tests)
    program = ["node", "--stack-size=4000", str(build_web())]
    jobs = int(os.environ.get("PORT_JOBS") or 0) or max(1, (os.cpu_count() or 2) // 2)
    order = [1, 3, 2, 4, 0]
    work = [(t, *HOST_MODES[m], n) for n, m in enumerate(order) for t in tests]
    results = {}
    with ThreadPoolExecutor(max_workers=jobs) as pool:
        for key, result in pool.map(lambda w: run_host_test(program, w[0], w[1], w[2], w[3]), work):
            results[key] = result
    return results


def run_host_test(exe, t, mode, extra, number):
    """one test in one mode, in a folder of its own: the tests that write files (File, SharedObject) wrote
    them next to each other, and several runs go at the same time (run_host) -> (key, (out, err, code))"""
    start = time.time()
    home = WORK / "runs" / ("%s_%d" % (t, number))
    shutil.rmtree(home, ignore_errors=True)
    home.mkdir(parents=True)
    # its own data folder too (c/main.c AS3_TEST_DATA): TEST_DATA is one folder for all runs, and the five modes
    # of T_ScanFile, run at once, deleted each other's files (Error #3003 now and then, 2026-12-16)
    env = dict(os.environ, AS3_TEST_DATA=data_dir(home).as_posix())
    try:
        # the stress runs collect very often: T_BlockSizes [collector stress] with the sanitizer took 59 s
        # alone, and over 120 s while other builds ran: 300 s, or PORT_TEST_TIMEOUT
        limit = int(os.environ.get("PORT_TEST_TIMEOUT") or 0) or (300 if extra else 60)
        command = list(exe) if isinstance(exe, list) else [str(exe)]  # (--web: node and the program)
        r = subprocess.run(command + [t] + extra, capture_output=True, timeout=limit, cwd=home, env=env)
        out = r.stdout.decode("utf-8", errors="replace").replace("\r\n", "\n").splitlines()
        err = r.stderr.decode("utf-8", errors="replace").strip()
        code = r.returncode
        if "ERROR: AddressSanitizer" in err:  # keep the part that names the place
            err = err[err.index("ERROR: AddressSanitizer"):][:1500]
        elif extra:
            # the stress run must really have collected, or it proves nothing
            m = re.search(r"collections: (\d+)", err)
            if code == 0 and (m is None or int(m.group(1)) == 0):
                err, code = "the collector never ran in the stress run", -1
            elif m:
                err = err.replace(m.group(0), "").strip()
        result = (out, err, code)
    except subprocess.TimeoutExpired:
        result = ([], "timeout", -1)
    shutil.rmtree(home, ignore_errors=True)
    TIMES.append((time.time() - start, t + mode))
    return t + mode, result


@timed("run_host")
def run_host(tests):
    """every run (a test in a mode) is its own process in its own folder, several at a time (2026-12-11: one after
    the other it was ~1200 runs on one core of twelve, ~10 minutes; most take 0.3 s, T_Stage3D and T_BlockSizes in
    the collector's stress modes 40-150 s). PORT_JOBS sets how many at a time (default: half the cores). The
    runs that took longest the last time start first (out/test_times.json), and the quick ones fill the gaps."""
    write_main(tests)
    exe = build()
    jobs = int(os.environ.get("PORT_JOBS") or 0) or max(1, (os.cpu_count() or 2) // 2)
    order = [1, 3, 2, 4, 0]  # HOST_MODES: stress, nursery, incremental, nursery+marking, plain
    work = [(t, *HOST_MODES[m], n) for n, m in enumerate(order) for t in tests]
    kept = ENGINE / "out" / "test_times.json"
    took = json.loads(kept.read_text(encoding="utf-8")) if kept.exists() else {}
    work.sort(key=lambda w: -took.get(w[0] + w[1], 30))  # (a new one: early)
    results = {}
    with ThreadPoolExecutor(max_workers=jobs) as pool:
        for key, result in pool.map(lambda w: run_host_test(exe, w[0], w[1], w[2], w[3]), work):
            results[key] = result
    took.update({w: round(s, 1) for s, w in TIMES if w.startswith("T_")})
    kept.parent.mkdir(exist_ok=True)
    kept.write_text(json.dumps(took), encoding="utf-8")
    return results


def devkitpro():
    """devkitPro's folder, or None without it (the PC job of CI has none: the checks that only compile for the 3DS
    are skipped there; this exited before, and the whole run stopped in tools_check, 2026-12-10)"""
    for p in (os.environ.get("DEVKITPRO"), "C:/devkitPro", "/opt/devkitpro"):
        if p and pathlib.Path(p, "devkitARM").exists():
            return pathlib.Path(p)
    return None


def need_devkitpro():
    """devkitPro's folder for what cannot run without it (the 3DS build and its log): stops the run without it"""
    s = devkitpro()
    if s is None:
        sys.exit("devkitPro not found (set DEVKITPRO)")
    return s


def build_3ds(tests):
    s = need_devkitpro()
    cc = s / "devkitARM" / "bin" / ("arm-none-eabi-gcc" + (".exe" if os.name == "nt" else ""))
    shutil.copy2(HERE / "main_3ds.c", WORK / "main_3ds.c")
    # each test's class set up first, as the PC main does (write_main)
    gen_h = (WORK / "game" / "gen" / "gen.h").read_text(encoding="utf-8")
    (WORK / "tests_3ds.h").write_text(
        "".join("static void run_%s(void) { %s%s_run(); }\n" % (t, ("%s_static_init(); " % t) if ("void %s_static_init(void);" % t) in gen_h else "", t)
                for t in tests) +
        "static const struct { const char *name; void (*run)(void); } TESTS[] = {\n" +
        "".join('\t{"%s", run_%s},\n' % (t, t) for t in tests) + "};\n", encoding="utf-8")
    files = []
    for d in ("as3", "flash", "game/gen"):
        files += sorted((WORK / d).glob("*.c"))
    files += [WORK / "platform" / "3ds" / "media.c", WORK / "main_3ds.c"]
    arch = ["-march=armv6k", "-mtune=mpcore", "-mfloat-abi=hard", "-mtp=soft", "-mno-unaligned-access"]
    # -DAS3_CHECK_CASTS: the tests' 3DS run checks casts as the PC does (as3rt.h AS3_ANY_TO), so T_UntypedToClass
    # prints the same there; the compile checks below leave it out and compile the games' 3DS form
    flags = arch + ["-O2", "-g", "-w", "-D__3DS__", "-I%s" % (WORK / "as3"), "-DAS3_CHECK_CASTS", "-std=gnu11", "-fwrapv", '-DPORT_DATA_ROOT="sdmc:/3ds/as2c_tests"',
                    "-I%s" % (WORK / "vendor"), "-I%s" % WORK, "-Wa,-I%s" % WORK, "-I%s" % (s / "libctru" / "include"),
                    "-I%s" % (s / "portlibs" / "3ds" / "include")] + os.environ.get("PORT_CFLAGS", "").split()
    objs = []
    with open(WORK / "build_3ds.log", "w") as log:
        for f in files:
            o = WORK / "obj3ds" / (f.stem + "_" + f.parent.name + ".o")
            o.parent.mkdir(exist_ok=True)
            if subprocess.run([str(cc), *flags, "-c", str(f), "-o", str(o)], stdout=log, stderr=log).returncode != 0:
                sys.exit("3DS BUILD FAILED: %s (see %s)" % (f.name, WORK / "build_3ds.log"))
            objs.append(o)
        elf = WORK / "as2c_tests.elf"
        # the object files in a file of their own: a Windows command line holds 32767 characters
        (WORK / "objs3ds.txt").write_text("".join('"%s"\n' % o.as_posix() for o in objs), encoding="utf-8")
        r = subprocess.run([str(cc), *arch, "-specs=3dsx.specs", "@%s" % (WORK / "objs3ds.txt").as_posix(), "-L%s" % (s / "portlibs" / "3ds" / "lib"),
                            "-L%s" % (s / "libctru" / "lib"), "-lcitro2d", "-lcitro3d", "-lctru", "-lm", "-o", str(elf)],
                           stdout=log, stderr=log)
    if r.returncode != 0:
        print("\n".join(l for l in (WORK / "build_3ds.log").read_text(errors="replace").splitlines() if "undefined" in l or "error" in l)[:3000])
        sys.exit("3DS LINK FAILED (see %s)" % (WORK / "build_3ds.log"))
    out = WORK / "as2c_tests.3dsx"
    # the embedded files go inside the .3dsx (main_3ds.c reads romfs:), so the .3dsx alone runs on a real 3DS
    romfs = WORK / "romfs3ds"
    if romfs.exists():
        shutil.rmtree(romfs)
    shutil.copytree(FILES / "pics", romfs / "pics")
    shutil.copytree(FILES / "data", romfs / "data")
    shutil.copytree(FILES / "fonts", romfs / "fonts")
    shutil.copytree(FILES / "_swf", romfs / "_swf")
    (romfs / "expected").mkdir()
    for n in tests:  # started by hand on a console the program compares by itself
        shutil.copy2(CASES / (n + ".expected"), romfs / "expected" / (n + ".txt"))
    # 3dsxtool embeds a romfs only together with an SMDH (title + icon for the Homebrew Launcher)
    from PIL import Image
    icon, smdh = WORK / "icon.png", WORK / "as2c_tests.smdh"
    Image.open(ENGINE / "tools" / "home" / "icon.png").convert("RGB").resize((48, 48), Image.NEAREST).save(icon)
    subprocess.run([str(s / "tools" / "bin" / "smdhtool"), "--create", "as2c tests", "as2c translator tests",
                    "as2c", str(icon), str(smdh)], check=True, capture_output=True)
    subprocess.run([str(s / "tools" / "bin" / "3dsxtool"), str(elf), str(out), "--smdh=%s" % smdh, "--romfs=%s" % romfs],
                   check=True, capture_output=True)
    return out


@timed("gcc_check")
def gcc_check():
    """the engine and the generated code through the 3DS compiler (devkitARM GCC, syntax only): what MSVC
    lets pass, GCC may refuse (as3rt.h named `struct As3List` first in a parameter list: another type to
    GCC; every 3DS build failed, the PC tests passed, 2026-11-23). Returns the problems ([] = fine); None
    without devkitPro."""
    base = None
    for p in (os.environ.get("DEVKITPRO"), "C:/devkitPro", "/opt/devkitpro"):
        if p and pathlib.Path(p, "devkitARM").exists():
            base = pathlib.Path(p)
            break
    if base is None:
        return None
    cc = base / "devkitARM" / "bin" / ("arm-none-eabi-gcc" + (".exe" if os.name == "nt" else ""))
    files = []
    # platform/3ds and platform/common too: gpu.c called Port_note with printf arguments and every game's
    # 3DS build failed while this check, which did not look there, passed (2026-12-09)
    for d in ("as3", "flash", "game/gen", "platform/3ds", "platform/common"):
        files += sorted((WORK / d).glob("*.c"))
    # as platform/flash/main_3ds.c does: the game's class names next to the POSIX headers' (a class `link` stopped
    # Microputt's 3DS build, 2026-12-11, while this check passed)
    posix = WORK / "posix_names.c"
    posix.write_text('#include <unistd.h>\n#include "game/game.h"\n', encoding="utf-8")
    files.append(posix)
    flags =["-march=armv6k", "-mtune=mpcore", "-mfloat-abi=hard", "-mtp=soft", "-mno-unaligned-access", "-fsyntax-only", "-w", "-D__3DS__", "-I%s" % (WORK / "as3"),
             "-std=gnu11", "-fwrapv", '-DPORT_DATA_ROOT="sdmc:/3ds/as2c_tests"', "-I%s" % (WORK / "vendor"), "-I%s" % WORK,
             "-I%s" % (base / "libctru" / "include"), "-I%s" % (base / "portlibs" / "3ds" / "include")]
    import concurrent.futures

    def one(f):
        r = subprocess.run([str(cc), *flags, str(f)], capture_output=True, text=True, errors="replace")
        return [l for l in (r.stdout + r.stderr).splitlines() if "error" in l][:5] if r.returncode != 0 else []
    with concurrent.futures.ThreadPoolExecutor(max_workers=int(os.environ.get("PORT_JOBS") or os.cpu_count() or 4)) as pool:
        return [l for out in pool.map(one, files) for l in out]


AZAHAR_LOG = pathlib.Path(os.path.expandvars(r"%APPDATA%\Azahar\log\azahar_log.txt"))
UNMAPPED = re.compile(r"unmapped (\w+) (?:0x[0-9A-Fa-f]+ )?@ (0x[0-9A-Fa-f]+) at PC (0x[0-9A-Fa-f]+)")


def bad_accesses():
    """{test: [(kind, address, pc, function)]} from Azahar's log of the last run: what a real 3DS crashes on. The program
    writes the name of each test into that log (main_3ds.c), so one run tells whose they are"""
    if not AZAHAR_LOG.exists():
        return {}
    found, test = {}, ""
    for line in AZAHAR_LOG.read_text(errors="replace").splitlines():
        m = re.search(r"AS2C TEST (\w+);", line)
        if m:
            test = m.group(1)
        m = UNMAPPED.search(line)
        if m:
            found.setdefault((test, m.group(1), m.group(3)), m.group(2))
    tool = need_devkitpro() / "devkitARM" / "bin" / "arm-none-eabi-addr2line"
    out = {}
    for (test, kind, pc), addr in sorted(found.items()):
        r = subprocess.run([str(tool), "-f", "-e", str(WORK / "as2c_tests.elf"), pc], capture_output=True, text=True).stdout.split("\n")
        fn = "%s (%s)" % (r[0], r[1].replace("\\", "/").split("/")[-1]) if len(r) > 1 else "?"
        out.setdefault(test, []).append((kind, addr, pc, fn))
    return out


def azahar(data, start, count):
    if data.exists():
        shutil.rmtree(data)
    data.mkdir(parents=True)
    data_dir(data)  # main_3ds.c: As3_dataRoot = DIR "/data" (made after the folder is emptied: T_SortSaveMask)
    script = WORK / "autotest_in.txt"
    script.write_text("start %d\n%s" % (start, "count %d\n" % count if count else ""), encoding="ascii")
    r = subprocess.run(["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", str(ENGINE / "tools" / "azahar" / "azahar_shot.ps1"),
                        "-Product", "as2c_tests", "-Wait", "1200", "-ScriptFile", str(script),
                        "-DoneText", "TESTS FINISHED", "-StallSeconds", "60", "-Unthrottled",
                        "-Out", str(WORK / ("azahar_%d.png" % start))], capture_output=True, text=True, errors="replace")
    # a test that crashed or hung: run_3ds sees it in the outputs and goes on with the next one
    if r.returncode != 0 and "never showed" not in "".join((r.stdout + r.stderr).split("\n")):
        sys.exit("Azahar run failed: " + (r.stdout + r.stderr).strip()[-600:])


def run_3ds(tests):
    exe = build_3ds(tests)
    sd = pathlib.Path(os.path.expandvars(r"%APPDATA%\Azahar\sdmc\3ds"))
    shutil.copy2(exe, sd / "as2c_tests.3dsx")
    data = sd / "as2c_tests"
    results = {}
    start = 0
    while start < len(tests):
        azahar(data, start, 0)
        bad = bad_accesses()
        nxt = len(tests)
        for i in range(start, len(tests)):
            t = tests[i]
            f = data / (t + ".out")
            if not f.exists():
                nxt = i  # never started: the previous one crashed or hung
                break
            lines = f.read_text(encoding="utf-8", errors="replace").splitlines()
            if lines and lines[-1] == "#END":
                results[t] = (lines[:-1], "", 0)
            else:
                results[t] = (lines, "crashed or hung on the 3DS (no #END)", -1)
                nxt = i + 1
                break
        if nxt == start:
            results[tests[start]] = ([], "did not start on the 3DS", -1)
            nxt = start + 1
        for t, mine in bad.items():
            t = t or tests[start]
            out, err, code = results.get(t, ([], "", 0))
            msg = "Azahar logged a bad memory access (a real 3DS crashes here):\n" + "\n".join("%s @ %s at PC %s in %s" % m for m in mine)
            results[t] = (out, (err + "\n" if err else "") + msg, -1)
        start = nxt
    return results


@timed("roots_check")
def roots_check():
    """as2c --roots (translated games: only what the document class reaches, as mxmlc links it) on
    tests/roots_case: a `dynamic class` used by name and a class named in a string literal stay; a
    class reached only by a name made at run time ("Lev" + "el1") is left out and its lookup is listed
    in the report; naming it as a root (port.json "translated": {"keep"}) keeps it. -> list of problems"""
    out = WORK / "roots_out"
    if out.exists():
        shutil.rmtree(out)
    problems = []
    for roots, want_level in ((["Main"], False), (["Main", "Level1"], True)):
        r = subprocess.run([sys.executable, str(HERE.parent / "as2c.py"), "--src", str(HERE / "roots_case"),
                            "--library", str(ENGINE / "tools/flixel_src/2.55/org/flixel"), "--out", str(out), "--roots"] + roots, capture_output=True, text=True)
        if r.returncode != 0:
            return ["as2c failed: " + (r.stderr or r.stdout)[-400:]]
        report = (out / "gen_report.txt").read_text(encoding="utf-8")
        for cls in ("DynBox", "Named", "Main"):
            if not (out / (cls + ".c")).exists():
                problems.append("--roots %s: %s was left out" % (" ".join(roots), cls))
        if (out / "Level1.c").exists() != want_level:
            problems.append("--roots %s: Level1 %s" % (" ".join(roots), "missing" if want_level else "kept"))
        if "Main.as:14:" not in report:
            problems.append("--roots %s: the computed getDefinitionByName (Main.as:14) is not in the report" % " ".join(roots))
        shutil.rmtree(out)
    return problems


@timed("lang_check")
def lang_check():
    """as2c --lang (port/lang, tools/as2c/lang.py) refuses a table that would do less than it says: an id the code does
    not have, an id whose text in the code is no longer the one source.json has (the source changed), a "whole" of a
    literal that starts no "+" chain, a key that is not an id. (What it changes: cases/T_Lang.) -> list of problems"""
    out = WORK / "lang_out"
    folder = WORK / "lang_case"
    problems = []
    cases = (({"code": {"Main.nothing#1": "x"}}, {}, "Main.nothing#1: no such literal in the code"),
             ({"code": {"Main.Main#1": "x"}}, {"Main.Main#1": "another text"}, "port/lang/source.json has 'another text'"),
             ({"code": {"Main.Main#1": {"whole": "x"}}}, {}, "the literal starts no \"+\" chain"),
             ({"code": {"Main": "x"}}, {}, "is not an id"),
             ({"code": {"Main.Main#1": 3}}, {}, "Main.Main#1: a text"),
             ({"keyboard": {"Main": "x"}}, {}, "is not an id"),
             ({"keyboard": {"Main.nothing#1": "x"}}, {}, "Main.nothing#1: no such literal in the code"),
             ({"words": {}}, {}, 'an object with "code", "keyboard" and/or "data"'))
    import json
    for table, source, want in cases:
        shutil.rmtree(folder, ignore_errors=True)
        folder.mkdir(parents=True)
        (folder / "fr.json").write_text(json.dumps(table), encoding="utf-8")
        (folder / "source.json").write_text(json.dumps({"code": source}), encoding="utf-8")
        r = subprocess.run([sys.executable, str(HERE.parent / "as2c.py"), "--src", str(HERE / "roots_case"),
                            "--library", str(ENGINE / "tools/flixel_src/2.55/org/flixel"), "--out", str(out), "--roots", "Main",
                            "--lang", str(folder)], capture_output=True, text=True)
        if r.returncode == 0 or want not in r.stderr:
            problems.append("%s: exit %d, wanted an error with %r: %s" % (table, r.returncode, want, (r.stderr or r.stdout)[-300:]))
    shutil.rmtree(out, ignore_errors=True)
    shutil.rmtree(folder, ignore_errors=True)
    return problems


OVERRIDE_GEN = """/* Menu.as (translated by as2c: do not edit, fix the tool) */
#include "../game.h"

const char Menu_title[] = "a{b}c;";
static int Menu_tbl[3] = {1, 2, 3};

static Any Menu_fn1(void *env)
{
	return ANY_UNDEF; /* } in a comment */
}

void Menu_update(Menu *self)
{
	if (self != NULL) { self->n++; }
}

int32_t Menu_score(Menu *self, int32_t k)
{
	return k * 2;
}
"""


@timed("override_check")
def override_check():
    """tools/port_override.py (port.py's per-game C function overrides): a function of the generated file
    replaced by port/common or port/<platform> (the platform's first), helpers and includes added, every
    other function as as2c wrote it; and each refused case an error. -> list of problems"""
    sys.path.insert(0, str(ENGINE / "tools"))
    import importlib
    import port_override as po
    importlib.reload(po)
    problems = []
    root = WORK / "override_case"
    shutil.rmtree(root, ignore_errors=True)
    gen = root / "game" / "gen"
    gen.mkdir(parents=True)
    (root / "game" / "game.h").write_text("/* game.h */\n", encoding="utf-8")
    (gen / "Menu.c").write_text(OVERRIDE_GEN, encoding="utf-8")
    items, _ = po.scan(OVERRIDE_GEN)
    base = {it.name: it for it in items if it.kind == "func"}
    if sorted(base) != ["Menu_fn1", "Menu_score", "Menu_update"]:
        return ["the scanner found the functions %s" % sorted(base)]
    h = {n: po.base_hash(it) for n, it in base.items()}

    def port(files):
        d = root / "port"
        shutil.rmtree(d, ignore_errors=True)
        for rel, text in files.items():
            f = d / rel
            f.parent.mkdir(parents=True, exist_ok=True)
            f.write_text(text, encoding="utf-8")
        return d

    def merged(platform):
        out = root / "out" / platform
        shutil.rmtree(out, ignore_errors=True)
        mapping, _ = po.merge(gen, root / "port", platform, out)
        f = out / "Menu.c"
        return f.read_text(encoding="utf-8") if f.exists() else None

    common = ("#include <string.h>\n/* as2c-base: %s */\nint32_t Menu_score(Menu *self,int32_t k)\n{\n\treturn k * 3; /* COMMON */\n}\n"
              % h["Menu_score"])
    plat = ("static int Menu_helper(int v) { return v + 1; }\n\n/* as2c-base: %s */\nvoid Menu_update(Menu *self)\n{\n"
            "\tself->n = Menu_helper(self->n); /* 3DS */\n}\n" % h["Menu_update"])
    both = "/* as2c-base: %s */\nvoid Menu_update(Menu *self)\n{\n\tself->n = 0; /* COMMON UPDATE */\n}\n" % h["Menu_update"]
    port({"common/Menu.c": common + both, "3ds/Menu.c": plat})
    m3, mpc = merged("3ds"), merged("pc")
    for want, text, what in (("/* 3DS */", m3, "the 3DS override"), ("/* COMMON */", m3, "the common override in the 3DS build"),
                             ("static int Menu_helper", m3, "the static helper"), ("#include <string.h>", m3, "the include"),
                             ("/* COMMON */", mpc, "the common override in the PC build"), ("/* COMMON UPDATE */", mpc, "common's Menu_update on the PC"),
                             ("} in a comment", m3, "the untouched Menu_fn1"), ('"a{b}c;"', m3, "the untouched string"),
                             ("{1, 2, 3}", m3, "the untouched initializer"), ("#line", m3, "#line directives")):
        if text is None or want not in text:
            problems.append("merge: %s is missing" % what)
    if m3 is not None:
        if "/* COMMON UPDATE */" in m3:
            problems.append("merge: common's Menu_update was used where port/3ds has its own")
        if "return k * 2;" in m3:
            problems.append("merge: the generated Menu_score stayed beside its override")
        if m3.find("Menu_helper(int v)") > m3.find("void Menu_update"):
            problems.append("merge: the helper comes after the function that uses it")
        if "game/game.h" not in m3.replace("\\\\", "/"):
            problems.append("merge: #include \"../game.h\" was not made absolute")
    if (gen / "Menu.c").read_text(encoding="utf-8") != OVERRIDE_GEN:
        problems.append("merge: the generated file was changed")

    # a wrapper: the override calls <name>__base, the generated function kept under that name (static)
    port({"3ds/Menu.c": "/* as2c-base: %s */\nint32_t Menu_score(Menu *self, int32_t k)\n{\n"
                        "\treturn Menu_score__base(self, k) + 1; /* WRAP */\n}\n" % h["Menu_score"]})
    mw = merged("3ds")
    if mw is None or "/* WRAP */" not in mw:
        problems.append("__base: the wrapping override is missing")
    elif re.search(r"static\s+int32_t\s+Menu_score__base\s*\(\s*Menu \*self,\s*int32_t k\)\s*\{\s*return k \* 2;", mw) is None:
        problems.append("__base: the generated Menu_score is not kept as static Menu_score__base")
    elif mw.find("Menu_score__base(Menu") > mw.find("/* WRAP */"):
        problems.append("__base: Menu_score__base comes after the override that calls it")
    elif "Menu_update__base" in mw:
        problems.append("__base: a function that no override wraps was kept as __base")

    # variables shared between override files (one file defines it, another declares it extern): a name
    # of their own, kept as written, before the first function
    port({"3ds/Menu.c": "BitmapData *Port_sharedPicture;\nextern int Port_sharedCount, Port_sharedMore[4];\n\n"
                        "/* as2c-base: %s */\nvoid Menu_update(Menu *self)\n{\n\tself->n = Port_sharedCount; /* SHARED */\n}\n"
                        % h["Menu_update"]})
    try:
        ms = merged("3ds")
        if ms is None or "BitmapData *Port_sharedPicture;" not in ms or "extern int Port_sharedCount" not in ms:
            problems.append("shared: the shared variables are missing")
        elif ms.find("Port_sharedPicture;") > ms.find("/* SHARED */"):
            problems.append("shared: a shared variable comes after the function that uses it")
    except po.OverrideError as e:
        problems.append("shared: refused: %s" % str(e)[:200])

    bad = {
        "no generated file": ({"3ds/Nope.c": "static int x;\n"}, "there is no generated Nope.c"),
        "unknown folder": ({"wiiu/Menu.c": "static int x;\n"}, "unknown folder"),
        "not in the generated file": ({"3ds/Menu.c": "void Menu_other(Menu *self)\n{\n}\n"}, "is not a function of the generated"),
        "signature": ({"3ds/Menu.c": "/* as2c-base: %s */\nvoid Menu_update(Menu *self, int x)\n{\n}\n" % h["Menu_update"]}, "signature of Menu_update differs"),
        "twice": ({"3ds/Menu.c": ("/* as2c-base: %s */\nvoid Menu_update(Menu *self)\n{\n}\n" % h["Menu_update"]) * 2}, "defined twice"),
        "no hash": ({"3ds/Menu.c": "void Menu_update(Menu *self)\n{\n}\n"}, "as2c-base: %s" % h["Menu_update"]),
        "old hash": ({"3ds/Menu.c": "/* as2c-base: 000000000000 */\nvoid Menu_update(Menu *self)\n{\n}\n"}, "changed since this override"),
        "define": ({"3ds/Menu.c": "#define X 1\n"}, "only #include lines"),
        # a shared variable (not static) needs a name of its own: one of the generated program's (here a
        # function's) would be a second, different thing of that name
        "generated name": ({"3ds/Menu.c": "int Menu_fn1;\n"}, "name of the generated program"),
        "generated name, extern": ({"3ds/Menu.c": "extern Number Menu_title;\n"}, "name of the generated program"),
        "stale pc in a 3ds build": ({"pc/Menu.c": "void Menu_update(Menu *self)\n{\n}\n"}, "as2c-base"),
    }
    for what, (files, msg) in bad.items():
        port(files)
        try:
            po.merge(gen, root / "port", "3ds", root / "out" / "bad")
            problems.append("no error for %s" % what)
        except po.OverrideError as e:
            if msg not in str(e):
                problems.append("%s: the error does not say %r: %s" % (what, msg, str(e)[:200]))

    # override-accept writes the hash; then the merge goes through
    port({"3ds/Menu.c": "void Menu_update(Menu *self)\n{\n\tself->n = 7;\n}\n"})
    try:
        changed = po.accept(gen, root / "port")
        if len(changed) != 1 or merged("3ds") is None:
            problems.append("accept: %s" % changed)
    except po.OverrideError as e:
        problems.append("accept: %s" % e)
    # no port/ folder: nothing changes
    shutil.rmtree(root / "port")
    if po.merge(gen, root / "port", "3ds", root / "out" / "none")[0]:
        problems.append("without port/ a file was merged")

    # a real generated file of this build, its run() replaced: it must compile (devkitARM, as the 3DS build)
    real = WORK / "game" / "gen" / "T_ScanText.c"
    if real.exists():
        ritems, _ = po.scan(real.read_text(encoding="utf-8"), str(real))
        run_fn = next((it for it in ritems if it.kind == "func" and it.name == "T_ScanText_run"), None)
        if run_fn is None:
            problems.append("T_ScanText_run was not found in the generated T_ScanText.c")
        elif devkitpro() is not None:  # the compile is devkitARM's: skipped without it (CI's PC job)
            rgen = real.parent  # read only (the merge writes its copy under override_case)
            rport = root / "real" / "port" / "3ds"
            rport.mkdir(parents=True)
            (rport / "T_ScanText.c").write_text(
                '#include <stdio.h>\nstatic const char *T_ScanText_word(void) { return "overridden"; }\n\n'
                "/* as2c-base: %s */\nvoid T_ScanText_run(void)\n{\n\tas3_trace(T_ScanText_word());\n}\n" % po.base_hash(run_fn),
                encoding="utf-8")
            mapping, _ = po.merge(rgen, root / "real" / "port", "3ds", root / "real" / "out")
            out = root / "real" / "out" / "T_ScanText.c"
            s = devkitpro()
            cc = s / "devkitARM" / "bin" / ("arm-none-eabi-gcc" + (".exe" if os.name == "nt" else ""))
            flags = ["-march=armv6k", "-mtune=mpcore", "-mfloat-abi=hard", "-mtp=soft", "-mno-unaligned-access", "-fsyntax-only", "-w", "-D__3DS__", "-I%s" % (WORK / "as3"),
                     "-std=gnu11", "-fwrapv", "-I%s" % (WORK / "vendor"), "-I%s" % WORK,
                     "-I%s" % (s / "libctru" / "include"), "-I%s" % (s / "portlibs" / "3ds" / "include")]
            r = subprocess.run([str(cc), *flags, str(out)], capture_output=True, text=True, errors="replace")
            if r.returncode != 0:
                problems.append("the merged T_ScanText.c does not compile: " + (r.stdout + r.stderr)[-400:])
    sys.path.pop(0)
    return problems


@timed("tools_check")
def tools_check():
    """the tools must say failure in their exit code (audit F3DS-03/04/05, 2026-11-25): as2c --strict
    with a source that does not parse, translated_check.py with C that does not compile and with no C,
    all_games.py --only with a name that is no game. -> list of problems"""
    problems = []
    tmp = WORK / "tools_case"
    shutil.rmtree(tmp, ignore_errors=True)
    shutil.copytree(HERE / "roots_case", tmp / "src")
    (tmp / "src" / "Broken.as").write_text("package {\n  public class Broken {\n    public function f( {\n  }\n}\n", encoding="utf-8")
    base = [sys.executable, str(HERE.parent / "as2c.py"), "--src", str(tmp / "src"),
            "--library", str(ENGINE / "tools/flixel_src/2.55/org/flixel"), "--out", str(tmp / "out")]
    r = subprocess.run(base + ["--strict"], capture_output=True, text=True)
    if r.returncode == 0:
        problems.append("as2c --strict returned 0 with a source that does not parse (Broken.as)")
    r = subprocess.run(base, capture_output=True, text=True)
    if r.returncode != 0:
        problems.append("as2c without --strict (the survey) failed on a parse error: " + (r.stderr or r.stdout)[-300:])
    # an [Embed] without a source file: the emitter crashed on it and the class was missing from classes.c
    # (code scan KS-25). An error of the source: --strict fails and names it, the survey writes every class
    (tmp / "src" / "Broken.as").unlink()
    # the document class itself did not parse: it is not "a class nothing reaches" (Microputt, 2026-12-11). Its
    # file has the name FFDec wrote between section signs, matched as the translator keeps it
    (tmp / "src" / "§_-d§.as").write_text("package {\n  public class §_-d§ {\n    public function f( {\n  }\n}\n",
                                                    encoding="utf-8")
    r = subprocess.run(base + ["--strict", "--roots", "__d"], capture_output=True, text=True)
    if r.returncode == 0:
        problems.append("as2c --strict returned 0 with a document class that does not parse (§_-d§.as)")
    (tmp / "src" / "§_-d§.as").unlink()
    shutil.rmtree(tmp / "out", ignore_errors=True)
    (tmp / "src" / "NoSource.as").write_text("package {\n  public class NoSource {\n    [Embed(mimeType=\"image/png\")]\n"
                                             "    public static var Pic:Class;\n  }\n}\n", encoding="utf-8")
    r = subprocess.run(base + ["--strict"], capture_output=True, text=True)
    if r.returncode == 0 or "[Embed] without a source file" not in r.stderr:
        problems.append("as2c --strict did not report an [Embed] without a source (exit %d): %s" % (r.returncode, (r.stderr or r.stdout)[-300:]))
    shutil.rmtree(tmp / "out", ignore_errors=True)
    r = subprocess.run(base, capture_output=True, text=True)
    if r.returncode != 0 or "crashed: 0" not in r.stdout or "NoSource" not in (tmp / "out" / "classes.c").read_text(encoding="utf-8", errors="replace"):
        problems.append("as2c without --strict crashed on an [Embed] without a source, or left its class out: " + (r.stderr or r.stdout)[-300:])
    # an untranslated place (AS2C_TODO) fails --strict too (2026-12-07); --allow-todo is the old behaviour of a
    # partial port. Before, the port was "successful" with the TODO in it and the game misbehaved there.
    (tmp / "src" / "NoSource.as").unlink()
    (tmp / "src" / "Todo.as").write_text("package {\n  public class Todo {\n    public function f():void {\n      mysteryFunction();\n"
                                        "    }\n  }\n}\n", encoding="utf-8")
    shutil.rmtree(tmp / "out", ignore_errors=True)
    r = subprocess.run(base + ["--strict"], capture_output=True, text=True)
    if r.returncode == 0 or "untranslated" not in (r.stderr or ""):
        problems.append("as2c --strict returned %d with an untranslated place (mysteryFunction): %s" % (r.returncode, (r.stderr or r.stdout)[-300:]))
    r = subprocess.run(base + ["--strict", "--allow-todo"], capture_output=True, text=True)
    if r.returncode != 0:
        problems.append("as2c --strict --allow-todo failed on an untranslated place: " + (r.stderr or r.stdout)[-300:])
    # a call of a name no source defines (a ReferenceError where Flash Player has it too, Naya's Quest: init()) is
    # accepted by a game that names it (port.json translated.allow_undefined), and only that name (2026-12-11)
    r = subprocess.run(base + ["--strict", "--allow-undefined", "mysteryFunction"], capture_output=True, text=True)
    if r.returncode != 0:
        problems.append("as2c --strict --allow-undefined mysteryFunction failed on that call: " + (r.stderr or r.stdout)[-300:])
    r = subprocess.run(base + ["--strict", "--allow-undefined", "otherName"], capture_output=True, text=True)
    if r.returncode == 0:
        problems.append("as2c --strict --allow-undefined otherName accepted a call of mysteryFunction")
    # api_report.py: the per-game API side in one report (2026-12-07)
    case = tmp / "api_case"
    (case / "generated" / "game" / "gen").mkdir(parents=True)
    (case / "generated" / "game" / "gen" / "gen_report.txt").write_text(
        "as2c report\nclasses written: 3\nparse errors: 0\n\n"
        "classes not linked (nothing the document classes reach names them): 2\n  A\n  B\n\n"
        "classes that crashed the tool: 0\n\n"
        "names no source defines (ReferenceError #1065 when reached, as in Flash Player): 0\n\n"
        "untranslated places (AS2C_TODO): 1\n  [1] unknown name\n      Todo.as:4 unknown name mysteryFunction\n\n"
        "engine functions that are called but not declared in the engine headers: 0\n\n"
        "member names used on untyped values (dyn_get/dyn_set/dyn_call): 2\n  alpha x\n", encoding="utf-8")
    r = subprocess.run([sys.executable, str(ENGINE / "tools/api_report.py"), "--game", str(case), "--out", str(tmp / "api_out")],
                       capture_output=True, text=True)
    md = tmp / "api_out" / "api_report.md"
    if r.returncode != 0 or not md.exists() or "| api_case | 3 | 1 | 0 | 2 | 2 | 0 |" not in md.read_text(encoding="utf-8"):
        problems.append("api_report.py did not write the game's row: " + (r.stdout + r.stderr)[-300:])
    # port.json schema (tools/game_schema.py): a wrong field is named, an unknown one is a warning
    sch = tmp / "schema_case"
    sch.mkdir(parents=True)
    (sch / "port.json").write_text('{"name": 5, "3ds": {"screens": "wide"}, "odd": true}', encoding="utf-8")
    r = subprocess.run([sys.executable, str(ENGINE / "tools/port.py"), "--game", str(sch), "doctor"], capture_output=True, text=True)
    out = r.stdout + r.stderr
    if "name: a string" not in out or '"tall" or nothing' not in out or "unknown key 'odd'" not in out:
        problems.append("port.py doctor did not name the port.json schema problems: " + out[-300:])
    check = HERE / "translated_check.py"
    for name, text, want in (("__tools_empty", None, 1), ("__tools_bad", "int f(void) { return undeclared_name; }\n", 1)):
        d = WORK / "translated" / name
        shutil.rmtree(d, ignore_errors=True)
        d.mkdir(parents=True)
        if text is not None:
            if devkitpro() is None:
                continue
            (d / "Bad.c").write_text(text, encoding="utf-8")
        r = subprocess.run([sys.executable, str(check), name], capture_output=True, text=True)
        if r.returncode != want:
            problems.append("translated_check.py %s returned %d, not %d" % (name, r.returncode, want))
        shutil.rmtree(d, ignore_errors=True)
        shutil.rmtree(WORK / "translated" / ("build_" + name), ignore_errors=True)
    r = subprocess.run([sys.executable, str(ENGINE / "tools/all_games.py"), "--mode", "translated", "--only", "__no_such_game__", "check"],
                       capture_output=True, text=True)
    if r.returncode == 0:
        problems.append("all_games.py --only __no_such_game__ returned 0 (no step ran)")
    # the program's name, SD folder and title: port.json's (no -tr since the hand ports left, 2026-12-05)
    game = tmp / "names"
    game.mkdir(parents=True, exist_ok=True)
    (game / "port.json").write_text('{"name": "names", "title": "Names"}', encoding="utf-8")
    show = ("import sys; sys.path.insert(0, %r); import port; port.set_game(%r); port.set_translated(); "
            "print(port.NAME, port.DATA_ROOT, port.TITLE, sep='|')" % (str(ENGINE / "tools"), str(game)))
    want = "names|sdmc:/3ds/names|Names"
    r = subprocess.run([sys.executable, "-c", show], capture_output=True, text=True)
    if r.stdout.strip() != want:
        problems.append("port.py's names: %r, not %r %s" % (r.stdout.strip(), want, r.stderr[-200:]))
    problems += own_assets_check(tmp / "own_assets")
    shutil.rmtree(tmp, ignore_errors=True)
    return problems + home_check() + sync_check()


def own_assets_check(game):
    """port/assets/<path> takes the place of the source file <path> in the game's assets (port.py own_asset: Anodyne's font
    with Turkish letters), and a file there that replaces nothing stops the build. -> list of problems"""
    if shutil.which("ffmpeg") is None or shutil.which("ffprobe") is None:
        # the asset build converts the engine's own sound too, and without ffmpeg it stops on purpose (port.py
        # assets_translated): the check would fail on that, not on port/assets. GitHub's Linux runner has no
        # ffmpeg; the PC where the tests are developed has it, so the check still runs there (2026-12-11)
        print("skip  port/assets check (ffmpeg / ffprobe not found)")
        return []
    from PIL import Image
    problems = []
    (game / "src/res").mkdir(parents=True, exist_ok=True)
    (game / "port/assets/res").mkdir(parents=True, exist_ok=True)
    (game / "port.json").write_text('{"name": "oa", "asset_root": "src"}', encoding="utf-8")
    Image.new("RGBA", (3, 2), (255, 0, 0, 255)).save(game / "src/res/a.png")
    Image.new("RGBA", (3, 2), (0, 0, 255, 255)).save(game / "port/assets/res/a.png")
    Image.new("RGBA", (3, 2), (0, 0, 255, 255)).save(game / "want.png")
    run = ("import sys; sys.path.insert(0, %r); import port; port.set_game(%r); port.set_translated(); port.assets_translated(); "
           "port.convert_png(port.ROOT / 'want.png', port.ROOT / 'want.argb', rle=True, palette=True, deflate=True)"
           % (str(ENGINE / "tools"), str(game)))
    r = subprocess.run([sys.executable, "-c", run], capture_output=True, text=True)
    made, want = game / "assets/res/a.png.argb", game / "want.argb"
    if r.returncode != 0 or not made.exists() or not want.exists():
        problems.append("port/assets: the build failed: %s" % (r.stdout + r.stderr)[-300:])
    elif made.read_bytes() != want.read_bytes():
        problems.append("port/assets/res/a.png did not take the place of src/res/a.png")
    Image.new("RGBA", (1, 1)).save(game / "port/assets/res/nothing.png")
    r = subprocess.run([sys.executable, "-c", run], capture_output=True, text=True)
    if r.returncode == 0 or "nothing.png" not in r.stdout + r.stderr:
        problems.append("port/assets/res/nothing.png replaces nothing, and the build went on")
    return problems


def home_check():
    """the HOME menu's side of a game: icon.png and banner.png from home/3ds/art.json (tools/home/home_art.py), and the .cia's
    numbers, texts and settings file (tools/home/cia.py). Needs neither makerom nor bannertool. -> list of problems"""
    import json
    from PIL import Image
    sys.path.insert(0, str(ENGINE / "tools"))
    import all_games
    from home import cia, home_art
    problems = []
    game = WORK / "home_case"
    shutil.rmtree(game, ignore_errors=True)
    (game / "home/3ds").mkdir(parents=True)
    if home_art.make(game):
        problems.append("home_art.make: pictures without home/3ds/art.json")
    Image.new("RGBA", (4, 2), (255, 255, 255, 255)).save(game / "home/dot.png")
    layers = [{"fill": ["#000000", "#0000ff"]}, {"pic": "home/dot.png", "at": [10, 11], "scale": 2, "color": "#ff0000"},
              {"rects": [[30, 30, 4, 4, "#00ff00"]]}, {"text": "A", "at": [24, 24], "color": "#ffff00", "outline": "#112233"},
              {"map": ["#."], "cell": 3, "at": [41, 4], "colors": {"#": "#abcdef"}}]
    art = {"icon": layers, "banner": layers, "frame": "#ff00ff"}
    (game / "home/3ds/art.json").write_text(json.dumps(art), encoding="utf-8")
    home_art.make(game)
    icon, banner = Image.open(game / "home/3ds/icon.png"), Image.open(game / "home/3ds/banner.png")
    if (icon.mode, icon.size, banner.mode, banner.size) != ("RGB", (48, 48), "RGBA", (256, 128)):
        problems.append("home_art: icon %s %s, banner %s %s" % (icon.mode, icon.size, banner.mode, banner.size))
    for at, want in (((0, 0), (0, 0, 0)), ((0, 47), (0, 0, 255)), ((6, 9), (255, 0, 0)), ((13, 12), (255, 0, 0)), ((31, 31), (0, 255, 0)),
                     ((39, 4), (171, 205, 239))):
        if icon.getpixel(at) != want:
            problems.append("home_art: icon pixel %s is %s, not %s" % (at, icon.getpixel(at), want))
    if not {(255, 255, 0), (17, 34, 51)} <= {c for _n, c in icon.getcolors(4096)}:
        problems.append("home_art: the text or its outline is not in the icon")
    if banner.getpixel((0, 0))[3] != 0 or banner.getpixel((128, 2)) != (255, 0, 255, 255) or banner.getpixel((31, 31)) != (0, 255, 0, 255):
        problems.append("home_art: the banner's corner, edge or inside is wrong")
    art["icon"] = layers[1:]
    (game / "home/3ds/art.json").write_text(json.dumps(art), encoding="utf-8")
    try:
        home_art.make(game)
        problems.append("home_art: an icon with holes was accepted")
    except ValueError:
        pass
    # two games with one number would replace each other on the console
    seen = {}
    for g in all_games.GAMES:
        cfg = json.loads((g / "port.json").read_text(encoding="utf-8"))
        name = cfg.get("name", "game")
        uid, _code = cia.title_id(name, cfg.get("3ds", {}).get("cia"))
        if uid in seen:
            problems.append("cia: %s and %s have the same title number 0x%X: set unique_id in port.json" % (seen[uid], name, uid))
        seen[uid] = name
    if cia.title_id("mode") != (0xFC7AB, "CTR-P-0E5N"):  # an update would not go over the installed game any more
        problems.append("cia: the number made from a name changed: %s" % (cia.title_id("mode"),))
    if cia.title_id("x", {"unique_id": "0xFB123", "product_code": "CTR-P-ABCD"}) != (0xFB123, "CTR-P-ABCD"):
        problems.append("cia: port.json's unique_id / product_code are not used")
    try:
        cia.title_id("x", {"unique_id": "0x00123"})
        problems.append("cia: a title number outside of homebrew's range was accepted")
    except cia.CiaError:
        pass
    text = cia.rsf(0xFB123, "CTR-P-ABCD", "Fear Less! 2: More", "a/romfs")
    body = [l for l in text.splitlines() if not l.startswith("#")]
    if any("@" in l for l in body) or '"Fear Les"' not in text or "0xFB123" not in text or '"a/romfs"' not in text:
        problems.append("cia.rsf is not filled in: %s" % [l for l in body if "@" in l or "Title  " in l])
    (game / "a.smdh").write_bytes(b"SMDH" + bytes(0x36C0 - 4))
    cia.home_smdh(game / "a.smdh", game / "b.smdh", "T" * 100, "Me")
    d = (game / "b.smdh").read_bytes()
    if len(d) != 0x36C0 or d[8:0x88].decode("utf-16-le") != "T" * 63 + "\0" or d[0x188:0x18E] != "Me\0".encode("utf-16-le") or d[0x2028] != 5:
        problems.append("cia.home_smdh: texts or flags are wrong")
    shutil.rmtree(game, ignore_errors=True)
    return problems


def publish_check(game, game_sync):
    """port.py publish (game_sync.publish) on a synced game with a remote of its own: it refuses while FlashPorter has
    uncommitted changes or the lock names another commit; it commits only what sync wrote (a file of the game's own, even
    one staged by hand, stays out), pushes, and a second run does nothing. -> list of problems"""
    import json
    import os
    problems = []
    remote = WORK / "sync_remote.git"
    shutil.rmtree(remote, ignore_errors=True)
    shutil.rmtree(game / ".git", ignore_errors=True)

    def git(*a, at=game):
        r = subprocess.run(["git", "-C", str(at), *a], capture_output=True, text=True, errors="replace")
        return r.stdout.strip()

    subprocess.run(["git", "init", "-q", "--bare", str(remote)], check=True)
    git("init", "-q", "-b", "main")
    git("config", "user.name", "test")
    git("config", "user.email", "test@example.invalid")
    git("commit", "-q", "--allow-empty", "-m", "start")
    git("remote", "add", "origin", str(remote))
    git("push", "-q", "-u", "origin", "main")
    own = game / "port/own.txt"
    own.parent.mkdir(exist_ok=True)
    own.write_text("mine")
    git("add", "port/own.txt")
    fake = "f" * 40
    lock_file = game / game_sync.LOCK
    lock = json.loads(lock_file.read_text(encoding="utf-8"))
    real = game_sync.version
    try:
        for state, lock_commit, why in (((fake, True), fake, "FlashPorter has uncommitted changes"),
                                        ((fake, False), "e" * 40, "the lock names another commit")):
            game_sync.version = lambda _eng, s=state: s
            lock_file.write_text(json.dumps({**lock, "flashporter": lock_commit, "uncommitted_changes": False}), encoding="utf-8")
            try:
                game_sync.publish(game, ENGINE)
                problems.append("publish: went on though %s" % why)
            except ValueError:
                pass
        game_sync.version = lambda _eng: (fake, False)
        lock_file.write_text(json.dumps({**lock, "flashporter": fake, "uncommitted_changes": False}), encoding="utf-8")
        said = game_sync.publish(game, ENGINE)
        files = git("show", "--name-only", "--format=%s", "HEAD").splitlines()
        if files[0] != "FlashPorter " + fake[:12] or "flashporter.lock" not in files or not any(f.startswith("engine/") for f in files):
            problems.append("publish: the commit is %s" % files[:4])
        if "port/own.txt" in files or "port/own.txt" not in git("diff", "--cached", "--name-only"):
            problems.append("publish: took the game's own file, or unstaged it")
        if git("rev-parse", "HEAD") != git("rev-parse", "main", at=remote) or "port/own.txt" not in said:
            problems.append("publish: not pushed, or did not name the game's own change: %s" % said)
        again = game_sync.publish(game, ENGINE)
        if "nothing to commit" not in again or "up to date" not in again:
            problems.append("publish: the second run said %s" % again)
    except ValueError as e:
        problems.append("publish: %s" % e)
    finally:
        game_sync.version = real
    # git's objects are read-only on Windows. onerror, not onexc: onexc is Python 3.12+, and CI runs the oldest
    # supported Python (3.10, .github/workflows/tests.yml), where it is a TypeError
    for d in (remote, game / ".git"):
        shutil.rmtree(d, onerror=lambda _f, path, _e: (os.chmod(path, 0o666), os.remove(path)))
    return problems


def sync_check():
    """a game's folder as a repository (tools/game_sync.py): sync writes engine/, the workflows and flashporter.lock, a second
    sync writes nothing, verify finds a changed, an added and a lost file, a game's own copy of port.py knows its game and
    translates nothing; assets are made again by their source's content, not its time. -> list of problems"""
    import json
    import os
    from pathlib import Path
    from PIL import Image
    sys.path.insert(0, str(ENGINE / "tools"))
    import all_games
    import game_sync
    problems = []
    game = WORK / "sync_case"
    shutil.rmtree(game, ignore_errors=True)
    (game / "generated/game/gen").mkdir(parents=True)
    (game / "generated/game/gen/a.c").write_bytes(b'static const char *data = "used.xml";\n')
    (game / "port.json").write_text('{"name": "synced", "title": "Sync & Co: 2"}', encoding="utf-8")
    port = [sys.executable, str(ENGINE / "tools/port.py"), "--game", str(game)]

    def run(cmd):
        r = subprocess.run(cmd, capture_output=True, text=True, errors="replace")
        return r.returncode, r.stdout + r.stderr

    def times():
        return {f.relative_to(game).as_posix(): (f.stat().st_mtime_ns, f.read_bytes()) for f in game.rglob("*") if f.is_file() and "__pycache__" not in f.parts}

    if run(port + ["sync"])[0] == 0:
        problems.append("sync: accepted a game without assets/")
    # assets by content: a data file only when the code names it
    src = game / "original/src"
    (src / "org/flixel").mkdir(parents=True)
    (src / "org/flixel/FlxG.as").write_text("package org.flixel { public class FlxG {} }", encoding="utf-8")
    (src / "Main.as").write_text('package { public class Main {} }', encoding="utf-8")
    Image.new("RGB", (4, 4), (1, 2, 3)).save(src / "p.png")
    (src / "used.xml").write_text("<a/>", encoding="utf-8")
    (src / "unused.bak").write_text("x", encoding="utf-8")
    (src / "LICENSE.txt").write_text("free", encoding="utf-8")
    (game / "original/license.txt").write_text("free", encoding="utf-8")
    (game / "assets").mkdir()  # as the assets of before 2026-12-05 were: no checksums, files the code does not name
    (game / "assets/LICENSE.txt").write_text("free", encoding="utf-8")
    (game / "assets/unused.bak").write_text("x", encoding="utf-8")
    (game / "assets/.sources_manifest").write_text("LICENSE.txt\nunused.bak\n", encoding="utf-8")
    code, text = run(port + ["assets"])
    if not (game / "assets/LICENSE.txt").exists():
        problems.append("assets: the license was removed with the files the game does not name")
    if code or not (game / "assets/used.xml").exists() or (game / "assets/unused.bak").exists() or not (game / "assets/p.png.argb").exists():
        problems.append("assets: %s" % text[-400:])
        return problems
    first = times()
    for f in src.rglob("*"):  # as after a git checkout: every source newer than what was made from it
        os.utime(f, (4e9, 4e9))
    run(port + ["assets"])
    again = times()
    for name in ("assets/p.png.argb", "assets/used.xml", "assets/fonts/system_8.font"):
        if again[name][0] != first[name][0]:
            problems.append("assets: %s was made again though its source is the same" % name)
    (src / "used.xml").write_text("<b/>", encoding="utf-8")
    (src / "p.png").unlink()
    run(port + ["assets"])
    if (game / "assets/used.xml").read_text(encoding="utf-8") != "<b/>" or (game / "assets/p.png.argb").exists():
        problems.append("assets: a changed source was not converted, or a lost one's picture stayed")
    # sync and verify
    code, text = run(port + ["sync"])
    if code:
        return problems + ["sync: %s" % text[-400:]]
    first = times()
    run(port + ["sync"])
    again = times()
    if first != again:
        problems.append("sync: the second run wrote %s" % [n for n in again if again[n] != first.get(n)])
    crlf = [n for n, (_t, d) in first.items() if n.startswith("engine/") and Path(n).suffix in game_sync.TEXT and b"\r\n" in d]
    if crlf:
        problems.append("sync: CRLF line ends in %s" % crlf[:3])
    for n, (_t, d) in first.items():
        if n.startswith(".") and (b"@NAME@" in d or b"@TITLE@" in d or b"\r" in d):
            problems.append("sync: %s is not filled in" % n)
    flow = first.get(".github/workflows/build-3dsx.yml", (0, b""))[1]
    for want in (b"synced.3dsx", b"synced.cia", b"synced-cia-qr.png", b"build/translated/3ds/synced.elf"):
        if want not in flow:
            problems.append("sync: the workflow does not name %s" % want.decode())
    if ".github/workflows/build-cia.yml" in first:
        problems.append("sync: wrote the old build-cia.yml")
    old = game / ".github/workflows/build-cia.yml"  # an older sync's file goes; one written by people stays
    old.write_bytes(game_sync.WRITTEN_BY + b" (tools/game_repo/workflows)\n")
    run(port + ["sync"])
    if old.exists():
        problems.append("sync: the old build-cia.yml was not removed")
    old.write_bytes(b"# my own\n")
    run(port + ["sync"])
    if not old.exists():
        problems.append("sync: removed a build-cia.yml that people wrote")
    old.unlink()
    try:
        import yaml
        for n in (".github/workflows/build-3dsx.yml",):
            if not yaml.safe_load(first[n][1].decode("utf-8")).get("jobs"):
                problems.append("sync: %s has no jobs" % n)
        yaml.safe_load((ENGINE / ".github/workflows/sync-games.yml").read_text(encoding="utf-8"))
    except ImportError:
        pass
    own = [sys.executable, str(game / "engine/tools/port.py")]
    if run(own + ["verify"])[0]:
        problems.append("verify: FAILED on what sync wrote: %s" % run(own + ["verify"])[1][-300:])
    code, text = run(own + ["gen"])
    if code == 0 or "only FlashPorter translates" not in text:
        problems.append("the game's own port.py: gen said %r" % text[-200:])
    target = game / "generated/game/gen/a.c"
    data = target.read_bytes()
    extra = game / "assets/extra.txt"
    for what, do, undo in (("a changed file", lambda: target.write_bytes(data + b"/* hand */"), lambda: target.write_bytes(data)),
                           ("an added file", lambda: extra.write_text("x"), extra.unlink),
                           ("a lost file", target.unlink, lambda: target.write_bytes(data))):
        do()
        if len(game_sync.verify(game)) != 1:
            problems.append("verify: did not find %s" % what)
        undo()
    if game_sync.verify(game):
        problems.append("verify: still FAILED after the files were put back")
    problems += publish_check(game, game_sync)
    # a module that port.py and its helpers import is in the copy too (beside FlashPorter a missing one is not noticed: each
    # script adds its own folder only)
    import ast
    for f in sorted((game / "engine/tools").rglob("*.py")):
        for node in ast.walk(ast.parse(f.read_text(encoding="utf-8"))):
            used = []  # paths under tools/: "cia.py" for `import cia`, "home/cia.py" for `from home import cia` (2026-12-05: subfolders)
            if isinstance(node, ast.Import):
                used = [a.name.replace(".", "/") + ".py" for a in node.names]
            elif isinstance(node, ast.ImportFrom) and node.module:
                base = node.module.replace(".", "/")
                used = [base + ".py"] + [base + "/" + a.name + ".py" for a in node.names]
            for m in used:
                if (ENGINE / "tools" / m).exists() and not (game / "engine/tools" / m).exists():
                    problems.append("sync: %s imports %s, which is not in engine/tools (game_sync.py ENGINE_TOOLS)" % (f.name, m))
    # the list the workflow reads; beside a lone checkout of FlashPorter there are no games
    names = all_games.game_names()
    if all_games.GAMES and names != [g.name for g in all_games.GAMES]:
        problems.append("games.txt does not name the games beside flashporter: %s" % sorted(set(names) ^ {g.name for g in all_games.GAMES}))
    shutil.rmtree(game, ignore_errors=True)
    return problems


@timed("depth_test")
def depth_test():
    """tools/pictures/relief.py and port.py depth_file: a depth map is used as it is (2026-12-05: no steps), a thing has the range it was
    given though map and colours say the same for it and the wall behind it (2026-12-04, Fear Less!'s monster), and what stands in a
    room seen from above grows out of the floor"""
    try:
        import numpy as np
        import struct
        import zlib
        from PIL import Image
        sys.path.insert(0, str(ENGINE / "tools"))
        from pictures import relief
        from port import depth_file
    except ImportError:
        return None
    bad, frame = [], np.zeros((40, 60, 4), int)
    frame[...] = (48, 48, 60, 255)
    thing = np.zeros((40, 60), bool)
    thing[10:30, 20:40] = True
    slope = np.tile(np.arange(60.0), (40, 1))
    D = relief.things([frame], [([~thing], [slope], 1, 90), ([thing], [slope], 120, 250)], rim=0)[0]
    if D[thing].min() != 120 or D[thing].max() != 250 or D[~thing].min() != 1 or D[~thing].max() != 90:
        bad.append("the thing is at %s .. %s, the wall at %s .. %s" % (D[thing].min(), D[thing].max(), D[~thing].min(), D[~thing].max()))
    if len(np.unique(D[20, 20:40])) != 20 or np.diff(D[20, 20:40]).max() > 8:
        bad.append("things(): a slope has steps")
    picture = np.asarray(relief.alone(frame, thing, {0x30303C: 95}))
    if not (picture[thing] == 95).all() or not (picture[~thing] == 225).all():
        bad.append("alone() has the wrong colours")
    # a cut-out: beside it the depth of its edge goes on
    cut = frame.copy()
    cut[~thing] = 0
    D = relief.things([cut], [([thing], [slope], 1, 255)], rim=0)[0]
    if D[20, 5] != D[20, 20] or D[20, 55] != D[20, 39]:
        bad.append("things(): beside the picture its edge does not go on")
    # seen from above: a post (2 wide) with a crown (6 wide), 12 high, its foot in row 30; all of it 3.0 near for the model
    h, rise = np.zeros((40, 40)), 3 / 16
    h[19:31, 19:21] = 3
    h[15:22, 17:23] = 3
    g = relief.ground(h, rise)
    if abs(g[30, 19] - rise) > 1e-9 or abs(g[27, 19] - 4 * rise) > 1e-9 or g[16, 20] > 15 * rise + 1e-9 or g[15, 20] < 2 or (g > h + 1e-9).any():
        bad.append("ground(): the post does not stand on its foot")
    if np.diff(g[::-1], axis=0).max() > 2 * rise + 1e-9 and g[21, 17] > 11 * rise:
        bad.append("ground(): the crown jumps")
    # a wall over a floor: its foot on the floor, going up by `rise`, not over `most`, the same to its sides
    walk = np.zeros((40, 40), bool)
    walk[25:] = True
    u = relief.upright(walk, ~walk, rise, 2.0)
    if u[walk].max() > 0.2 or abs(u[20, 20] - 5 * rise) > 0.01 or u.max() > 2 or u[5, 20] != 2 or np.abs(np.diff(u, axis=0)).max() > rise + 1e-9:
        bad.append("upright(): the wall does not stand on the floor")
    # a room of tiles: floor (1), wall (2), black opening (3), water (4); the model saw waves and a hole in the wall
    tiles = np.zeros((5, 16, 16, 4), int)
    tiles[1:, ..., 3] = 255
    tiles[1, ..., :3], tiles[2, ..., :3], tiles[4, ..., :3] = 120, 160, 200
    layer = np.ones((10, 10), int)
    layer[:4] = 2
    layer[3, 5] = 3
    layer[7:9, 1:4] = 4
    see = np.sin(np.arange(160) / 9)[None] * 0.7 + np.zeros((160, 160))
    see[:64] -= 1
    R = relief.room_heights(see, tiles, [layer], np.array([True, True, False, False, False]), np.array([0, 0, 0, 0, 1]), doors=[(5, 3)])
    floor, wall, door, water = R[75:105, 100:155], R[4:14, 10:60], R[50:56, 85:91], R[120:136, 24:56]
    if np.abs(floor).max() > 0.05 or wall.min() < 1.5 or door.max() > 0 or water.max() > -0.9:
        bad.append("room_heights(): floor %.2f, wall %.2f, opening %.2f, water %.2f" % (np.abs(floor).max(), wall.min(), door.max(), water.max()))
    if abs(R[63, 20] - R[65, 20]) > 0.6:
        bad.append("room_heights(): an edge of %.2f at the foot of the wall" % abs(R[63, 20] - R[65, 20]))
    # a rock painted over the floor: two of them one above the other and a wall behind them are three things, each with its foot where
    # it ends (2026-12-05, Anodyne: the upper rock floated). The wall has the same dark as a floor tile, and is none
    rnd = np.random.default_rng(3)
    tiles = np.zeros((5, 16, 16, 4), int)
    tiles[1:, ..., 3] = 255
    tiles[1, ..., :3] = rnd.integers(90, 200, (16, 16, 3))
    tiles[2, ..., :3] = rnd.integers(90, 200, (16, 16, 3))
    tiles[2, :5, :, :3] = (15, 20, 42)
    tiles[4] = tiles[1]
    tiles[4, :5, :, :3] = (15, 20, 42)
    tiles[3] = tiles[1]
    yy, xx = np.mgrid[0:16, 0:16]
    rock = (xx - 7.5) ** 2 / 49 + (yy - 7.5) ** 2 / 72 < 1
    tiles[3][rock, :3] = (70, 60, 50)
    flat, below = np.array([False, True, False, False, True]), np.zeros(5, int)
    P = relief.painted_floor(tiles, flat, below)
    if P[2].any() or P[3][rock].any() or (P[3] == 1).sum() < 0.7 * (~rock).sum():
        bad.append("painted_floor(): wall %d, rock %d, around it %d of %d" % ((P[2] > 0).sum(), P[3][rock].sum(), (P[3] == 1).sum(), (~rock).sum()))
    layer = np.ones((10, 10), int)
    layer[:3] = 2
    layer[3, 4] = layer[4, 4] = 3
    see = np.zeros((160, 160))
    see[48:80, 64:80][np.concatenate([rock, rock])] = 4
    see[:48] = 4
    R = relief.room_heights(see, tiles, [layer], flat, below, painted=P)
    at = R[:, 71]
    if at[76] > 1 or at[60] > 1.2 or at[66] < 1.8 or at[50] < 1.8 or at[45] > 1 or at[20] < 1.9 or np.abs(R[90:, 100:]).max() > 0.01:
        bad.append("room_heights(): rocks %s, wall %s" % (at[[78, 66, 62, 50]].round(1), at[[46, 20]].round(1)))
    # a wall that goes up the picture is not higher for being long (2026-12-05)
    layer = np.ones((10, 10), int)
    layer[1:9, 5] = 2
    see = np.zeros((160, 160))
    see[16:144, 80:96] = 6
    walls = relief.repeated(5, [(see, [layer])], flat)
    if walls.tolist() != [False, False, True, False, False]:
        bad.append("repeated(): %s" % walls.tolist())
    R = relief.room_heights(see, tiles, [layer], flat, below, painted=P, walls=walls)
    if not 2.5 < R[30:110, 86:90].min() <= R[:, 60:120].max() < 3.1:
        bad.append("room_heights(): a long wall is %.1f .. %.1f high" % (R[30:110, 86:90].min(), R[:, 60:120].max()))
    # leaves that hang over everything are at one height, whatever was there (2026-12-05)
    layer = np.zeros((10, 10), int)
    layer[:3] = 2
    R = relief.roof(np.tile(np.linspace(-3, 6, 160), (160, 1)), tiles, layer, 4)
    if np.abs(R[:46] - 4).max() > 0.01 or not np.allclose(R[52:], np.linspace(-3, 6, 160)):
        bad.append("roof(): %.1f .. %.1f" % (R[:46].min(), R[:46].max()))
    # a column of three tiles (its head is wider, so is its foot) is one thing, two rocks are not
    P3 = np.ones((4, 16, 16), int)
    P3[1, :, 4:12] = P3[1, 2:10, 1:15] = P3[2, :, 4:12] = P3[2, 6:14, 1:15] = 0
    for y in range(16):
        r = int((64 - (y - 7.5) ** 2) ** 0.5) if abs(y - 7.5) < 8 else 0
        P3[3, y, 8 - r:8 + r] = 0
    layer = np.array([[1, 3], [2, 3]])
    cut = relief.feet(np.kron(layer, np.ones((16, 16), int)), P3)
    if cut[:, :16].any() or not cut[15, 16:].all():
        bad.append("feet(): a column is cut, or two rocks are not")
    # the file of a game's depth maps: every value as it was, a black frame is none
    work = WORK / "depth_test"
    shutil.rmtree(work, ignore_errors=True)
    work.mkdir(parents=True)
    # the sheets to look at
    relief.rooms_sheet(work / "rooms.png", [("a", Image.new("RGB", (160, 160), (9, 200, 9)), see, np.full((160, 160), v)) for v in (0, -3, 3, 6)], across=2, size=160)
    s = np.asarray(Image.open(work / "rooms.png"))
    if [tuple(s[y, x]) for y, x in ((90, 80), (90, 400), (90, 902), (266, 400))] != [(9, 200, 9), (110, 110, 110), (0, 0, 90), (255, 190, 0)]:
        bad.append("rooms_sheet(): %s" % [tuple(s[y, x]) for y, x in ((90, 80), (90, 400), (90, 902), (266, 400))])
    relief.tiles_sheet(work / "tiles.png", tiles, range(len(tiles)), flat, below, P, walls)
    s = np.asarray(Image.open(work / "tiles.png"))
    if not (s[12:46] == (255, 0, 255)).all(-1).any() or (s[12:46, :34] == (255, 0, 255)).all(-1).any():
        bad.append("tiles_sheet(): the painted floor is not shown beside its tile")
    rows = np.random.default_rng(5).integers(0, 256, (16, 24))
    rows[8:] = 0
    Image.fromarray(rows.astype(np.uint8)).save(work / "a@8.png")
    depth_file(work / "a@8.png", work / "out/a.depth")
    data = (work / "out/a.depth").read_bytes()
    w, high, n, at0, at1, at2 = struct.unpack("<HHIIII", data[4:24])
    got = np.frombuffer(zlib.decompress(data[at0:at1], -15), np.uint8).reshape(high, w).astype(int)
    for y in range(high):
        for x in range(w):
            up = got[y - 1, x] if y else None
            left = got[y, x - 1] if x else up if y else 0
            up = left if up is None else up
            c = got[y - 1, x - 1] if x and y else up
            got[y, x] = (got[y, x] + (min(left, up) if c >= max(left, up) else max(left, up) if c <= min(left, up) else left + up - c)) & 255
    if data[:4] != b"DPTH" or (w, high, n) != (24, 8, 2) or at1 != at2 or (got != rows[:8]).any():
        bad.append("depth_file(): the values are not the picture's")
    return bad


@timed("braces_test")
def braces_test():
    """tools/braces.py: what it finds, what it writes, and the engine's own files"""
    sys.path.insert(0, str(ENGINE / "tools"))
    from braces import check, check_text, fix_text
    cases = [
        ("void f(void)\n{\n\tif (a) {\n\t\tb();\n\t} else\n\t\tc = 0;\n\t\td();\n}\n",  # the fault of 2026-12-03
         "void f(void)\n{\n\tif (a) {\n\t\tb();\n\t} else {\n\t\tc = 0;\n\t}\n\t\td();\n}\n", 1),
        ("if (a) /* why */\n\tb(\"}\", ';'); /* so */\nelse if (c)\n\tfor (;;)\n\t\tif (d)\n\t\t\te = (T){1, 2};\n\t\telse\n\t\t\tbreak;\nelse\n\tdo x(); while (y);\nz();\n",
         "if (a) { /* why */\n\tb(\"}\", ';'); /* so */\n} else if (c) {\n\tfor (;;)\n\t\tif (d) {\n\t\t\te = (T){1, 2};\n\t\t} else {\n\t\t\tbreak;\n\t\t}\n} else {\n\tdo x(); while (y);\n}\nz();\n", 5),
        ("if (a)b();c();\nif (x) y(); /* t */\n", "if (a) { b(); }c();\nif (x) { y(); } /* t */\n", 2),
        ("#define M(a) if (a) b()\nswitch (k) {\ncase 1:\n\tif (q)\n\t\treturn;\n}\n",
         "#define M(a) if (a) b()\nswitch (k) {\ncase 1:\n\tif (q) {\n\t\treturn;\n\t}\n}\n", 1),
    ]
    bad = []
    for k, (text, want, found) in enumerate(cases):
        n, got = len(check_text(text, "x")), fix_text(text)
        if n != found:
            bad.append("case %d: %d found, not %d" % (k, n, found))
        if got != want:
            bad.append("case %d: wrote %r" % (k, got))
        if check_text(got, "x") or fix_text(got) != got:
            bad.append("case %d: not finished after one time" % k)
    return bad + check()


@timed("only_check")
def only_check():
    """as2c --only X: X and what it reaches, a whole program that builds, links and runs.
    Filtering only the written .c left gen.h, reflect.c and the GVT dispatch naming classes that
    were not there (2026-12-08). -> list of problems"""
    d = WORK / "only"
    shutil.rmtree(d, ignore_errors=True)
    d.mkdir(parents=True)
    r = subprocess.run([sys.executable, str(HERE.parent / "as2c.py"), "--src", str(CASES), "--library", str(FLIXEL),
                        "--out", str(d / "gen"), "--engine", str(ENGINE), "--only", "T_Arrays"],
                       capture_output=True, text=True)
    if r.returncode != 0:
        return ["as2c --only T_Arrays failed: " + (r.stderr or r.stdout)[-400:]]
    (d / "game.h").write_text(
        "#ifndef GAME_H\n#define GAME_H\n#include \"../as3/as3rt.h\"\n#include \"../flash/flash.h\"\n"
        "#include \"../flash/text.h\"\n#include \"../flash/stage3d.h\"\n#include \"../flash/pbj.h\"\n#include \"../flash/filters.h\"\n#include \"../flash/sound_backend.h\"\n"
        "#include \"gen/gen.h\"\n#endif\n", encoding="utf-8")
    gen_h = (d / "gen" / "gen.h").read_text(encoding="utf-8")
    init = "T_Arrays_static_init(); " if "void T_Arrays_static_init(void);" in gen_h else ""
    (d / "main.c").write_text('#include "game/game.h"\nint main(void) { %sT_Arrays_run(); return 0; }\n' % init, encoding="utf-8")
    try:
        exe = build(asan=False, name="as2c_only", game_gen=d / "gen", main=d / "main.c", include=(d,))
    except SystemExit as e:
        return ["the --only output does not build or link: %s" % e]
    rr = subprocess.run([str(exe)], capture_output=True, text=True)
    if rr.returncode != 0:
        return ["the --only program returned %d: %s" % (rr.returncode, (rr.stdout + rr.stderr)[-400:])]
    return []


def selection(argv):
    # In PowerShell an unquoted @name is array splatting. An undefined variable
    # passes no arguments at all. Validate the scope before touching build/.
    parser = argparse.ArgumentParser(allow_abbrev=False, description="Choose test names, --check PREFIX, --changed or --all.")
    scope = parser.add_mutually_exclusive_group()
    scope.add_argument("--all", action="store_true", help="run the full suite")
    scope.add_argument("--changed", action="store_true", help="use the last passing full run")
    scope.add_argument("--3ds-compile", dest="compile_only", action="store_true")
    scope.add_argument("--check", action="append", metavar="PREFIX", help="C check prefix without @ (repeatable)")
    target = parser.add_mutually_exclusive_group()
    target.add_argument("--3ds", dest="on_3ds", action="store_true")
    target.add_argument("--web", action="store_true")
    parser.add_argument("--no-asan", action="store_true")
    parser.add_argument("names", nargs="*", metavar="NAME", help="case, group or quoted '@prefix'")
    opts = parser.parse_args(argv)
    if opts.names and (opts.all or opts.changed or opts.compile_only or opts.check):
        parser.error("choose names or one scope option")
    if opts.check:
        opts.names = ["@" + name for name in opts.check]
    if not (opts.names or opts.all or opts.changed or opts.compile_only):
        parser.error("no tests selected. Use --check tile_thrift, T_Xml, --changed or explicitly --all")
    if any(name.startswith("@") for name in opts.names):
        if not all(re.fullmatch(r"@\w+", name) for name in opts.names):
            parser.error("choose only C checks with --check PREFIX or quoted '@prefix'")
        if opts.web or opts.on_3ds:
            parser.error("C checks run on the host")
    return opts


def main():
    args = selection(sys.argv[1:])
    on_3ds, on_web = args.on_3ds, args.web
    global ASAN
    ASAN = not args.no_asan
    wanted = args.names
    tests = sorted(p.stem for p in CASES.glob("T_*.as") if not wanted or p.stem in wanted)
    # build/translated (translated_survey / translated_check) must outlive the test build (AUD-009)
    marker = WORK / "translated" / "run_tests_keeps_this"
    marker.parent.mkdir(parents=True, exist_ok=True)
    marker.write_text("translate() must not delete build/translated\n", encoding="utf-8")
    report = translate()
    kept = marker.exists()
    whole = args.all and not on_3ds and not on_web and ASAN  # its result is kept to compare with (--changed)
    if args.changed:
        import pick_tests
        picked = pick_tests.pick(WORK / "game" / "gen", tests)
        whole = False
        if picked is None:
            sys.exit("--changed needs a baseline (%s). Run --all explicitly to create it." % pick_tests.KEPT)
        else:
            tests, groups, names = picked
            print("--changed: %d cases, %s; changed: %s" % (len(tests), ", ".join(groups) or "no group", ", ".join(names[:12]) or "no engine code"))
            wanted = tests + groups or ["nothing"]
    todos = [l.strip() for l in report.splitlines() if l.startswith("      ")]
    if args.compile_only:
        # CI: only the devkitARM compile check (the 3DS tests themselves need Azahar, which CI does not have)
        problems = gcc_check()
        if problems is None:
            print("skip  3ds compile (no devkitPro)")
            sys.exit(0)
        for p in problems[:20]:
            print("      " + p)
        print("FAIL  3ds compile (devkitARM GCC refuses what MSVC took)" if problems
              else "ok    3ds compile (the engine and the generated code through devkitARM GCC)")
        sys.exit(1 if problems else 0)
    checks = [a for a in wanted if a.startswith("@")]
    if checks:
        write_main([])
        problems = run_pool_checks(checks)
        for p in problems:
            print("FAIL  " + p)
        print("not ok" if problems else "ok: all of them passed (the cases and the full run are still to come)")
        sys.exit(1 if problems else 0)
    if not on_3ds and not on_web:
        groups = (("roots", roots_check), ("roots", lang_check), ("tools", tools_check), ("only", only_check), ("depth", depth_test), ("override", override_check),
                  ("headers", headers_check), ("standalone", standalone_check))
        ahead(sorted((f for g, f in groups if not wanted or g in wanted), key=lambda f: f is not tools_check))  # (the longest first)
    results = run_3ds(tests) if on_3ds else run_web(tests) if on_web else run_host(tests)
    failed = 0
    keys = [k for t in tests for k in ([t] if on_3ds else [t, t + " [collector stress]", t + " [incremental]", t + " [nursery]", t + " [nursery+marking]"])]
    for t in keys:
        name = t.split(" ")[0]
        if on_web and (CASES / (name + ".web.expected")).exists():
            name += ".web"
        expected = (CASES / (name + ".expected")).read_text(encoding="utf-8").splitlines()
        out, err, code = results.get(t, ([], "no result", -1))
        bad = [i for i in range(max(len(out), len(expected)))
               if i >= len(out) or i >= len(expected) or out[i] != expected[i]]
        if not bad and code == 0:
            print("ok    %s (%d lines)" % (t, len(expected)))
            continue
        failed += 1
        print("FAIL  %s%s" % (t, "" if code == 0 else "  (exit code %d: crashed?)" % code))
        for i in bad[:12]:
            print("      line %d: expected %-30r got %r" % (i + 1, expected[i] if i < len(expected) else "(nothing)",
                                                          out[i] if i < len(out) else "(nothing)"))
        if err:
            print("      stderr: " + err.replace("\n", "\n              ")[:600])
    if on_web:  # the PC's other checks are not about the program: they run without --web
        print("%d of %d test runs passed (WebAssembly, run by Node.js: collector stress + incremental + nursery (+ marking))"
              % (len(keys) - failed, len(keys)))
        sys.exit(1 if failed else 0)
    keys.append("keeps translated")
    if kept:
        print("ok    keeps translated (the test build leaves build/translated alone)")
    else:
        failed += 1
        print("FAIL  keeps translated (the test build deleted build/translated)")
    if not on_3ds:
        keys.append("braces")
        bad = braces_test()
        if bad:
            failed += 1
            print("FAIL  braces (AGENTS.md rule 11)\n      " + "\n      ".join(bad[:12]))
        else:
            print("ok    braces (every if and else of the engine's C code has them; tools/braces.py)")
    if not on_3ds and (not wanted or "roots" in wanted):
        keys.append("roots")
        problems = answer(roots_check)
        if problems:
            failed += 1
            print("FAIL  roots (as2c --roots, tests/roots_case)")
            for p in problems:
                print("      " + p)
        else:
            print("ok    roots (as2c --roots keeps what is reached, lists computed class lookups)")
        problems = answer(lang_check)
        if problems:
            failed += 1
            print("FAIL  lang (as2c --lang refuses a table that does less than it says)")
            for p in problems:
                print("      " + p)
        else:
            print("ok    lang (as2c --lang refuses a table that does less than it says)")
    if not on_3ds and (not wanted or "tools" in wanted):
        keys.append("tools")
        problems = answer(tools_check)
        if problems:
            failed += 1
            print("FAIL  tools (exit codes of as2c --strict, translated_check.py, all_games.py --only)")
            for p in problems:
                print("      " + p)
        else:
            print("ok    tools (as2c --strict, translated_check.py and all_games.py --only report failure)")
    if not on_3ds and (not wanted or "only" in wanted):
        keys.append("only")
        problems = answer(only_check)
        if problems:
            failed += 1
            print("FAIL  only (as2c --only output builds, links and runs)")
            for p in problems:
                print("      " + p)
        else:
            print("ok    only (as2c --only keeps the classes it reaches: the output links and runs)")
    if not on_3ds and (not wanted or "depth" in wanted):
        problems = answer(depth_test)
        if problems is None:
            print("skip  depth (no numpy)")
        else:
            keys.append("depth")
            if problems:
                failed += 1
                print("FAIL  depth (tools/pictures/relief.py, port.py depth_file)\n      " + "\n      ".join(problems))
            else:
                print("ok    depth (tools/pictures/relief.py, port.py depth_file: no steps, things with a range of their own, what stands grows out of the floor)")
    if not on_3ds and (not wanted or "override" in wanted):
        keys.append("override")
        problems = answer(override_check)
        if problems:
            failed += 1
            print("FAIL  override (port.py's per-game C function overrides, tools/port_override.py)")
            for p in problems:
                print("      " + p)
        else:
            print("ok    override (port/ functions replace generated ones; every refused case is an error)")
    if not on_3ds and (not wanted or "pool" in wanted):
        keys.append("pool")
        problems = run_pool_checks()
        if problems:
            failed += 1
            print("FAIL  pool (runtime checks with the collector's pool: no sanitizer)")
            for p in problems:
                print("      " + p)
        else:
            print("ok    pool (runtime checks with the collector's pool and its lazy sweep)")
    if not on_3ds and (not wanted or "headers" in wanted):
        keys.append("headers")
        problems = answer(headers_check)
        if problems:
            failed += 1
            print("FAIL  headers (model.py add_c_headers against the C compiler)")
            for p in problems:
                print("      " + p)
        else:
            print("ok    headers (every engine header read: prototypes and fields match the C)")
    if not on_3ds and (not wanted or "standalone" in wanted):
        keys.append("standalone")
        problems = answer(standalone_check)
        if problems:
            failed += 1
            print("FAIL  standalone (as3/ alone: no flash/ source, no game)")
            for p in problems:
                print("      " + p)
        else:
            print("ok    standalone (as3/ alone: the runtime and the collector, no Flash class)")
    if not on_3ds and (not wanted or "api" in wanted):
        keys.append("api")
        problems, counts = api_check()
        if problems:
            failed += 1
            print("FAIL  api (tools/api_registry/flash_api.json: every status backed by its evidence)")
            for p in problems[:20]:
                print("      " + p)
        else:
            print("ok    api (the registry: %s)" % ", ".join("%d %s" % (n, k) for k, n in sorted(counts.items())))
    if not on_3ds and (not wanted or "dspadpcm" in wanted):
        keys.append("dspadpcm")
        r = subprocess.run([sys.executable, str(ENGINE / "tools/dspadpcm/test_dspenc.py")], capture_output=True, text=True)
        if r.returncode != 0:
            failed += 1
            print("FAIL  dspadpcm (the .dsp sound encoder, tools/dspadpcm/test_dspenc.py)")
            print("      " + "\n      ".join(l for l in (r.stdout + r.stderr).splitlines() if "vswhere" not in l and "batch file" not in l)[-1500:])
        else:
            print("ok    dspadpcm (the .dsp sound encoder: quality and saved decoder states)")
    if not on_3ds:
        problems = gcc_check()
        if problems is None:
            print("skip  3ds compile (no devkitPro)")
        else:
            keys.append("3ds compile")
            if problems:
                failed += 1
                print("FAIL  3ds compile (devkitARM GCC refuses what MSVC took)")
                for p in problems[:20]:
                    print("      " + p)
            else:
                print("ok    3ds compile (the engine and the generated code through devkitARM GCC)")
    if todos:
        print("untranslated places in the test sources (AS2C_TODO):")
        print("  " + "\n  ".join(todos[:20]))
    print("%d of %d test runs passed%s" % (len(keys) - failed, len(keys),
          " ON THE 3DS (Azahar, its log checked for bad memory accesses)" if on_3ds else
          " (PC: %s + collector stress + incremental + nursery (+ marking))" % ("address sanitizer" if ASAN else "no sanitizer")))
    print("times: " + ", ".join("%s %.0f s" % (w, s) for s, w in TIMES if s >= 1 and not w.startswith("T_")))
    print("longest cases: " + ", ".join("%s %.0f s" % (w, s) for s, w in sorted((t for t in TIMES if t[1].startswith("T_")), reverse=True)[:12]))
    print("all cases one after another: %.0f s" % sum(s for s, w in TIMES if w.startswith("T_")))
    if whole and not failed:
        import pick_tests
        pick_tests.keep(WORK / "game" / "gen")
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
