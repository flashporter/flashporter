#!/usr/bin/env python3
"""The colours of the console's 2D pictures keep all 256 levels (platform/3ds/colour_level.h), and gpu.c does it before the
first picture. What this cannot show: the chip itself.

    python -m unittest discover tools/tests
"""
import re
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import host_cc  # noqa: E402

GPU = (host_cc.ROOT / "platform/3ds/gpu.c").read_text(encoding="utf-8")


class C2dColour(unittest.TestCase):
    @unittest.skipIf(host_cc.CC is None, "no gcc (on Windows: MSYS2's ucrt64)")
    def test_every_level_stays(self):
        with tempfile.TemporaryDirectory() as d:
            found = host_cc.problems(Path(__file__).resolve().parent / "c2d_colour", d)
        self.assertEqual(found, {"case_levels": ""})

    def test_before_the_first_picture(self):
        start = re.search(r"^bool Gpu3ds_init\(void\)\n\{\n(.*?)^\}", GPU, re.S | re.M).group(1)
        self.assertIn("colours_whole();", start)
        self.assertLess(start.index("colours_whole();"), start.index("return "))


if __name__ == "__main__":
    unittest.main()
