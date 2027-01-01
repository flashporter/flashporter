#!/usr/bin/env python3
"""The order of a mesh's triangles on the 3DS (platform/3ds/indexorder.h): index_order/case_*.c.

    python -m unittest discover tools/tests
"""
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import host_cc  # noqa: E402


@unittest.skipIf(host_cc.CC is None, "no C compiler")
class IndexOrder(unittest.TestCase):
    def test_cases(self):
        with tempfile.TemporaryDirectory() as d:
            found = host_cc.problems(Path(__file__).resolve().parent / "index_order", d)
        self.assertTrue(found)
        for name, wrong in found.items():
            with self.subTest(name):
                self.assertEqual(wrong, "")


if __name__ == "__main__":
    unittest.main()
