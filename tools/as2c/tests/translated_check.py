#!/usr/bin/env python3
"""Compile check of a game translated with its own Flixel (translated_survey.py output): the generated C
with the engine's as3/ and flash/, every file through the compiler's syntax and type
check. Counts the errors by kind.

    python tools/as2c/tests/translated_check.py kingdom
"""
import os
import pathlib
import re
import shutil
import subprocess
import sys
from collections import Counter

HERE = pathlib.Path(__file__).resolve().parent
ENGINE = HERE.parents[2]
OUT = HERE / "build" / "translated"
GCC = pathlib.Path(os.environ.get("DEVKITARM", "C:/devkitPro/devkitARM")) / "bin" / "arm-none-eabi-gcc"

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


def main():
    name = sys.argv[1]
    root = OUT / ("build_" + name)
    if root.exists():
        shutil.rmtree(root)
    for d in ("as3", "flash", "vendor", "engine"):
        if (ENGINE / d).exists():
            shutil.copytree(ENGINE / d, root / d)
    shutil.copytree(OUT / name, root / "game" / "gen")
    (root / "game" / "game.h").write_text(GAME_H, encoding="utf-8")
    files = sorted((root / "game" / "gen").glob("*.c"))
    if not files:
        print("%s: no C files in %s" % (name, OUT / name))
        return 1
    errors = []
    for i in range(0, len(files), 16):
        r = subprocess.run([str(GCC), "-std=gnu11", "-fsyntax-only", "-w", "-fmax-errors=0", "-I" + str(root / "vendor"), "-I" + str(root)]
                           + [str(f) for f in files[i:i + 16]], capture_output=True, text=True, errors="replace")
        found = [l for l in r.stderr.splitlines() if "error:" in l]
        if r.returncode != 0 and not found:
            # the compiler failed without an error line (it did not start, a crash): still a failure
            found = ["%s: error: the compiler returned %d: %s" % (files[i].name, r.returncode, (r.stderr or "").strip()[-200:])]
        errors += found
    (root / "errors.txt").write_text("\n".join(errors) + "\n", encoding="utf-8")
    kinds = Counter(re.sub(r"'[^']*'", "'X'", l.split("error:", 1)[1].strip()) for l in errors)
    print("%s: %d compiler errors in %d files (%s)" % (name, len(errors), len(files), root / "errors.txt"))
    for k, v in kinds.most_common(40):
        print("%6d  %s" % (v, k))
    # the exit code tells a batch run what the screen says (audit F3DS-04, 2026-11-25)
    return 1 if errors else 0


if __name__ == "__main__":
    sys.exit(main())
