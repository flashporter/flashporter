#!/usr/bin/env python3
"""platform/3ds/media.c (the console's sound backend) on this computer: every media3ds/case_*.c is compiled with it and a
few lines that stand for libctru, and run. What such a run cannot show: the DSP itself, the reader thread and the guard.

    python -m unittest discover tools/tests
"""
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
CASES = Path(__file__).resolve().parent / "media3ds"
CC = shutil.which("cc") or shutil.which("gcc") or shutil.which("clang")


@unittest.skipIf(CC is None, "no C compiler")
class Media3dsTest(unittest.TestCase):
    def test_cases(self):
        cases = sorted(CASES.glob("case_*.c"))
        self.assertTrue(cases)
        with tempfile.TemporaryDirectory() as d:
            for case in cases:
                with self.subTest(case.stem):
                    program = Path(d) / case.stem
                    r = subprocess.run([CC, "-std=gnu11", "-g", "-I", str(CASES), "-I", str(ROOT), "-I", str(ROOT / "vendor"),
                                        "-o", str(program), str(case), "-lm"], capture_output=True, text=True)
                    self.assertEqual(r.returncode, 0, r.stderr[-3000:])
                    r = subprocess.run([str(program)], cwd=d, capture_output=True, text=True, timeout=60)
                    self.assertEqual((r.returncode, r.stdout), (0, ""), r.stderr)


if __name__ == "__main__":
    unittest.main()
