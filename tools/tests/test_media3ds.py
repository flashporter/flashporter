#!/usr/bin/env python3
"""platform/3ds/media.c (the console's sound backend) on this computer: every media3ds/case_*.c is compiled with it and a
few lines that stand for libctru, and run. What such a run cannot show: the DSP itself, the reader thread and the guard.

    python -m unittest discover tools/tests
"""
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import host_cc  # noqa: E402

CASES = Path(__file__).resolve().parent / "media3ds"


@unittest.skipIf(host_cc.CC is None, "no gcc (on Windows: MSYS2's ucrt64)")
class Media3dsTest(unittest.TestCase):
    def test_cases(self):
        with tempfile.TemporaryDirectory() as d:
            found = host_cc.problems(CASES, d)
        self.assertTrue(found)
        for name, wrong in found.items():
            with self.subTest(name):
                self.assertEqual(wrong, "")


if __name__ == "__main__":
    unittest.main()
