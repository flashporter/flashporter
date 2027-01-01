#!/usr/bin/env python3
"""Build a -DDEVLOOP test .3dsx (without touching release/<name>.3dsx) and run it on a real 3DS over Wi-Fi.

Examples:
  # 1) Pair once with Dev Loop running on the 3DS:
  python tools/devloop.py pair 192.168.1.42 ABCD-EF12

  # 2) Build only (verifies -DDEVLOOP compilation, leaves release/ untouched):
  python tools/devloop_run.py --game ../away3dintermediatemouseinteraction --build-only

  # 3) Scripted hardware run (auto-exits after freeze, pulls runtime.log + screen_*.bmp):
  python tools/devloop_run.py --game ../away3dintermediatemouseinteraction --frames 180

  # 4) Custom autotest script:
  python tools/devloop_run.py --game ../away3dadvancedsponzademo --script my_test.txt --wait 240

  # 5) Interactive manual session (returns to Dev Loop on SELECT+START, then pulls runtime.log):
  python tools/devloop_run.py --game ../away3dintermediatemouseinteraction --manual
"""
import argparse
import os
import re
import subprocess
import sys
import tempfile
from pathlib import Path

TOOLS = Path(__file__).resolve().parent
sys.path.insert(0, str(TOOLS))

import devloop  # noqa: E402
import port  # noqa: E402


def test_data_root():
    """the test build's own folder on the card: a run neither reads nor writes the player's saves, and its first step, the removal
    of an older run's files, does not take the player's runtime.log (it was the game's own folder, 2026-12-30)"""
    return port.DATA_ROOT.rstrip("/") + "-devloop"


def card_data_root():
    root = test_data_root()
    if root.startswith("sdmc:"):
        root = root[5:]
    if not root.startswith("/3ds/"):
        port.fail("PORT_DATA_ROOT %r is outside /3ds/ (not supported by devloop)" % port.DATA_ROOT)
    return root.rstrip("/")


def build_devloop(watchdog_sec=60, rebuild=False):
    """Compile only platform/flash/main_3ds.c with -DDEVLOOP and relink build/translated/3ds/<name>-devloop.3dsx."""
    s = port.sdk()
    cc = port.exe(s / "devkitARM/bin/arm-none-eabi-gcc")
    if not cc.exists():
        port.fail("devkitARM not found at %s" % s)
    work = port.BUILD / "3ds"
    rsp = work / "objects.rsp"
    smdh = work / f"{port.NAME}.smdh"
    if rebuild or not rsp.exists() or not smdh.exists() or not port.ROMFS.exists():
        port.cmd_build(None)

    main_src = port.ENG / "platform/flash/main_3ds.c"
    plain_main_obj = work / (port.obj_name(main_src) + ".o")
    devloop_main_obj = work / "devloop_main_3ds.o"

    flags = list(port.CONSOLE_ARCH) + [
        "-O2", "-g", "-Wall", "-Wno-unused-parameter", "-Werror=misleading-indentation", "-Wno-override-init",
        "-ffunction-sections", "-fdata-sections", "-D__3DS__", "-std=gnu11", "-fwrapv",
        f'-DPORT_DATA_ROOT="{test_data_root()}"',
        "-DDEVLOOP", f"-DDEVLOOP_WATCHDOG_SEC={int(watchdog_sec)}",
        f"-I{port.ENG / 'vendor'}",
        *["-I%s" % d for d in port.include_roots()],
        f"-I{s / 'libctru/include'}",
        f"-I{s / 'portlibs/3ds/include'}",
    ]
    if port.CFG.get("3ds", {}).get("float32_vectors"):
        flags.append("-DAS3_FLOAT32_VECTORS")
    flags += os.environ.get("PORT_CFLAGS", "").split()

    port.run([cc, *flags, "-c", main_src, "-o", devloop_main_obj])

    existing = [line.strip().strip('"') for line in rsp.read_text(encoding="utf-8").splitlines() if line.strip()]
    replaced = False
    devloop_objs = []
    plain_norm = Path(plain_main_obj).resolve()
    for item in existing:
        if Path(item).resolve() == plain_norm:
            devloop_objs.append(str(devloop_main_obj))
            replaced = True
        else:
            devloop_objs.append(item)
    if not replaced:
        port.fail("could not locate %s in %s" % (plain_main_obj, rsp))

    devloop_rsp = work / "devloop_objects.rsp"
    devloop_rsp.write_text("\n".join('"%s"' % o for o in devloop_objs) + "\n", encoding="utf-8")

    elf = work / f"{port.NAME}-devloop.elf"
    out = work / f"{port.NAME}-devloop.3dsx"
    watch = ["-Wl,--wrap=%s" % f for f in ("linearAlloc", "linearMemAlign", "linearFree")] if any(
        f.startswith("-DPORT_LINEAR_CHECK") for f in flags
    ) else []
    port.run([
        cc, *port.CONSOLE_ARCH, "-specs=3dsx.specs", *watch,
        "-Wl,--gc-sections", "-Wl,--wrap=__system_allocateHeaps",
        "-Wl,--wrap=C3D_UpdateUniforms", "-Wl,--wrap=GPUCMD_Add", "-Wl,--wrap=C3Di_EffectBind", "-Wl,--wrap=malloc", "-Wl,--wrap=_calloc_r", "-Wl,--wrap=_realloc_r", "-Wl,--wrap=_free_r", "-Wl,--wrap=__libctru_exit",
        f"@{devloop_rsp}", f"-L{s / 'portlibs/3ds/lib'}", f"-L{s / 'libctru/lib'}",
        "-lcitro2d", "-lcitro3d", "-lctru", "-lm", "-o", elf,
    ])
    port.run([port.exe(s / "tools/bin/3dsxtool"), elf, out, f"--smdh={smdh}", f"--romfs={port.ROMFS}"])
    print("BUILT DEVLOOP %s (%.1f KB)" % (out, out.stat().st_size / 1024))
    return out, elf


TRACES = ("frame_trace.bin", "frame_worker.bin")  # a build with -DPORT_FRAME_TRACE (docs/FRAME_TRACE.md)


def try_rm(card_path):
    try:
        devloop.ask("D", card_path)
    except (OSError, devloop.Refused):
        pass


def try_get(card_path, local_path):
    try:
        data = devloop.ask("R", card_path)
        devloop.write(local_path, data)
        return True
    except (OSError, devloop.Refused):
        return False


def decode_crash(elf, text):
    addrs = re.findall(r"\b(?:pc|lr)\s+([0-9a-fA-F]{8})\b", text)
    if not addrs:
        return
    addr2line = port.exe(port.sdk() / "devkitARM/bin/arm-none-eabi-addr2line")
    if not addr2line.exists() or not Path(elf).exists():
        return
    r = subprocess.run([str(addr2line), "-fe", str(elf), *addrs], capture_output=True, text=True, errors="replace")
    if r.returncode == 0 and r.stdout.strip():
        print("--- addr2line (%s) ---" % Path(elf).name)
        print(r.stdout.strip())


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--game", required=True, help="path to game repo folder (e.g. ../away3dintermediatemouseinteraction)")
    p.add_argument("--build-only", action="store_true", help="only build <name>-devloop.3dsx without contacting the 3DS")
    p.add_argument("--no-build", action="store_true", help="reuse existing build/translated/3ds/<name>-devloop.3dsx")
    p.add_argument("--rebuild", action="store_true", help="run a full port.py build before linking the devloop build")
    p.add_argument("--watchdog", type=int, default=60, help="watchdog freeze timeout in seconds (default 60)")
    p.add_argument("--script", help="autotest.txt file to send with --put")
    p.add_argument("--frames", type=int, default=180, help="auto-generated freeze frame count when --script is omitted (default 180)")
    p.add_argument("--slider", type=float, default=None, help="optional 3D slider value for auto-generated autotest.txt (e.g. 0 or 1)")
    p.add_argument("--realtime", action="store_true", help="run auto-generated autotest.txt with realtime clock")
    p.add_argument("--manual", action="store_true", help="launch without autotest.txt (exit on 3DS with SELECT+START to return to Dev Loop)")
    p.add_argument("--wait", type=int, default=240, help="max seconds to wait for the 3DS to return (default 240)")
    p.add_argument("--out", help="directory to store fetched logs and screenshots (default <game>/build/translated/devloop)")
    p.add_argument("--clean-remote", action="store_true", help="remove /3ds/<name>-devloop.3dsx from the SD card after the run")
    a = p.parse_args()

    port.set_game(a.game)
    port.set_translated()

    work = port.BUILD / "3ds"
    out_3dsx = work / f"{port.NAME}-devloop.3dsx"
    out_elf = work / f"{port.NAME}-devloop.elf"
    if not a.no_build or not out_3dsx.exists():
        out_3dsx, out_elf = build_devloop(watchdog_sec=a.watchdog, rebuild=a.rebuild)

    if a.build_only:
        return 0

    out_dir = Path(a.out).resolve() if a.out else (port.BUILD / "devloop")
    out_dir.mkdir(parents=True, exist_ok=True)
    card_data = card_data_root()
    remote_3dsx = f"/3ds/{port.NAME}-devloop.3dsx"

    # Remove stale artifacts so we never misread an older run's files
    for fname in ("runtime.log", "stderr.txt", "crash.txt", "screen_top.bmp", "screen_top_right.bmp", "screen_bottom.bmp", "census.txt", *TRACES):
        try_rm(f"{card_data}/{fname}")

    tmp_script = None
    puts = []
    gets = [
        (f"{card_data}/runtime.log", str(out_dir / "runtime.log")),
        (f"{card_data}/stderr.txt", str(out_dir / "stderr.txt")),
    ]
    if not a.manual:
        gets.extend([
            (f"{card_data}/screen_top.bmp", str(out_dir / "screen_top.bmp")),
            (f"{card_data}/screen_bottom.bmp", str(out_dir / "screen_bottom.bmp")),
        ])
        if a.script:
            script_path = Path(a.script).resolve()
        else:
            lines = []
            if a.realtime:
                lines.append("realtime")
            if a.slider is not None:
                lines.append(f"slider {a.slider:g}")
            lines.append(f"freeze {a.frames}")
            tmp_script = tempfile.NamedTemporaryFile("w", suffix=".txt", delete=False, encoding="utf-8")
            tmp_script.write("\n".join(lines) + "\n")
            tmp_script.close()
            script_path = Path(tmp_script.name)
        puts.append((str(script_path), f"{card_data}/autotest.txt"))

    rc = 1
    try:
        rc = devloop.play(str(out_3dsx), remote_3dsx, puts, gets, a.wait)
        for opt in ("crash.txt", "screen_top_right.bmp", "census.txt", *TRACES):
            try_get(f"{card_data}/{opt}", str(out_dir / opt))
    finally:
        if tmp_script is not None:
            try:
                os.unlink(tmp_script.name)
            except OSError:
                pass
        if a.clean_remote:
            try_rm(remote_3dsx)

    rlog_path = out_dir / "runtime.log"
    if rlog_path.exists():
        lines = rlog_path.read_text(encoding="utf-8", errors="replace").splitlines()
        print("--- runtime.log (tail) ---")
        for line in lines[-12:]:
            print(line)
    crash_path = out_dir / "crash.txt"
    if crash_path.exists() and crash_path.stat().st_size > 0:
        ctext = crash_path.read_text(encoding="utf-8", errors="replace")
        print("--- crash.txt ---")
        print(ctext.strip())
        decode_crash(out_elf, ctext)
    stderr_path = out_dir / "stderr.txt"
    if stderr_path.exists() and stderr_path.stat().st_size > 0:
        print("--- stderr.txt ---")
        print(stderr_path.read_text(encoding="utf-8", errors="replace").strip())

    print("Outputs in:", out_dir)
    return rc


if __name__ == "__main__":
    sys.exit(main())
