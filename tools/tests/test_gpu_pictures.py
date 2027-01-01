#!/usr/bin/env python3
"""Pictures of the 3DS's 2D player (platform/3ds/gpu.c) without a console and without an emulator: the file as it is, with the engine,
the real citro3d and citro2d (tools/tests/console3ds), a stand-in for the console (gpu_pictures/console.c) and a PICA200 in software
(tools/tests/pica_host). Every gpu_pictures/case_*.c records frames as a game does and compares the upper screen with the PC's player.
What such a run cannot show: the speed, a cache that was not flushed, and a console with little memory.

    python -m unittest discover tools/tests
    SHOW=1 PICTURES=<folder>  (for a case's own program: every scene's numbers, and its picture as .ppm)
"""
import subprocess
import sys
import tempfile
import unittest
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import host_cc  # noqa: E402
from test_pica_pictures import CXX, compile_gpu  # noqa: E402

ROOT = host_cc.ROOT
CASES = Path(__file__).resolve().parent / "gpu_pictures"
CONSOLE = ROOT / "tools/tests/console3ds"
# (as tools/port.py links the player)
WRAPS = ["-Wl,--wrap=" + name for name in ("C3D_UpdateUniforms", "GPUCMD_Add", "C3Di_EffectBind")]
INCLUDES = [CASES, *(CONSOLE / lib / "include" for lib in ("libctru", "citro3d", "citro2d")), ROOT / "as3", ROOT / "flash"]


def compile_player(out):
    """the engine, the libraries, the stand-in and gpu.c -> their objects"""
    # citro3d's files name none of libctru's headers: its makefile does
    library = ["-include", "3ds.h", "-include", "string.h", "-include", "math.h"]
    jobs = [(f, library) for f in sorted(CONSOLE.rglob("source/**/*.c"))]
    jobs += [(f, []) for d in ("as3", "flash") for f in sorted((ROOT / d).glob("*.c"))]
    jobs.append((ROOT / "platform/3ds/gpu.c", ["-include", str(CASES / "player.h")]))
    jobs += [(f, []) for f in (ROOT / "platform/host/media.c", CASES / "console.c")]

    def one(job):
        source, flags = job
        made = Path(out) / ("_".join(source.relative_to(ROOT).parts) + ".o")
        subprocess.run([host_cc.CC, "-std=gnu11", "-fwrapv", "-ffp-contract=off", "-O1", "-g", "-w", *(x for d in INCLUDES for x in ("-I", str(d))),
                        "-I", str(ROOT), "-I", str(ROOT / "vendor"), *flags, "-c", str(source), "-o", str(made)], check=True)
        return str(made)

    with ThreadPoolExecutor(4) as pool:
        return list(pool.map(one, jobs))


# Linux: the console's memory has to lie at the console's addresses (32 bits)
@unittest.skipIf(not sys.platform.startswith("linux") or host_cc.CC is None or CXX is None, "Linux with gcc and g++")
class GpuPictures(unittest.TestCase):
    def test_cases(self):
        with tempfile.TemporaryDirectory() as d:
            flags = ["-w", *(x for i in INCLUDES for x in ("-I", str(i))), *compile_player(d), *compile_gpu(d),
                     *WRAPS, "-lstdc++"]
            found = host_cc.problems(CASES, d, flags=flags)
        self.assertTrue(found)
        for name, wrong in found.items():
            with self.subTest(name):
                self.assertEqual(wrong, "")


if __name__ == "__main__":
    unittest.main()
