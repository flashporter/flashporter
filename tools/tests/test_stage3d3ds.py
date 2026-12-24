#!/usr/bin/env python3
"""platform/3ds/stage3d_pica.inc and pica.h (the console's hardware Stage3D) on this computer: every stage3d3ds/case_*.c is
compiled with them, a citro3d that writes down what it is told and a small PICA200 vertex unit, and run. What such a run
cannot show: the console's rasterizer, its texture units and its timing.

    python -m unittest discover tools/tests
"""
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
CASES = Path(__file__).resolve().parent / "stage3d3ds"
CC = shutil.which("gcc") or shutil.which("clang")


# the file calls parts of the runtime that no case reaches: they stay without an address (GNU ld, so Linux only)
@unittest.skipIf(CC is None or not sys.platform.startswith("linux"), "needs gcc or clang on Linux")
class Stage3d3dsTest(unittest.TestCase):
    def test_cases(self):
        cases = sorted(CASES.glob("case_*.c"))
        self.assertTrue(cases)
        with tempfile.TemporaryDirectory() as d:
            for case in cases:
                with self.subTest(case.stem):
                    program = Path(d) / case.stem
                    r = subprocess.run([CC, "-std=gnu11", "-g", "-w", "-no-pie", "-I", str(CASES), "-I", str(ROOT), "-I", str(ROOT / "vendor"),
                                        "-Wl,--unresolved-symbols=ignore-all", "-o", str(program), str(case), "-lm"], capture_output=True, text=True)
                    self.assertEqual(r.returncode, 0, r.stderr[-3000:])
                    r = subprocess.run([str(program)], capture_output=True, text=True, timeout=60)
                    self.assertEqual((r.returncode, r.stdout), (0, ""), r.stderr)


if __name__ == "__main__":
    unittest.main()
