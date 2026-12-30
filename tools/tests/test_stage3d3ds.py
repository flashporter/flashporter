#!/usr/bin/env python3
"""platform/3ds/stage3d_pica.inc and pica.h (the console's hardware Stage3D) on this computer: every stage3d3ds/case_*.c is
compiled with them, a citro3d that writes down what it is told and a small PICA200 vertex unit, and run. What such a run
cannot show: the console's rasterizer, its texture units and its timing.

    python -m unittest discover tools/tests
"""
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import host_cc  # noqa: E402

CASES = Path(__file__).resolve().parent / "stage3d3ds"


@unittest.skipIf(host_cc.CC is None, "no gcc (on Windows: MSYS2's ucrt64)")
class Stage3d3dsTest(unittest.TestCase):
    def test_cases(self):
        with tempfile.TemporaryDirectory() as d:
            found = host_cc.problems(CASES, d, holes=True, flags=("-w",))
        self.assertTrue(found)
        for name, wrong in found.items():
            with self.subTest(name):
                self.assertEqual(wrong, "")


if __name__ == "__main__":
    unittest.main()
