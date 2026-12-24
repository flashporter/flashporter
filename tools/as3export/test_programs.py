#!/usr/bin/env python3
"""Made-up programs exported and run: the text must do what the bytecode does (programs.py says how).

    python tools/as3export/test_programs.py
"""
import shutil
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import programs  # noqa: E402
from test_export_as3 import AbcBuilder  # noqa: E402


class TestInterpreter(unittest.TestCase):
    """the side that says what is right, on code written by hand"""

    def run_code(self, code, arguments=(0, 0), exceptions=()):
        return programs.run_code(bytes.fromhex(code), exceptions, arguments, {1: "t", 2: "f", 3: "h", 4: "p"})

    def test_arithmetic_and_a_branch(self):
        # return x < 3 ? x * 2 : x - 1
        code = "D1 2403 0C080000 D1 2402 A2 10040000 D1 2401 A1 48"
        self.assertEqual(self.run_code(code, (2, 0)), [[], 4])
        self.assertEqual(self.run_code(code, (5, 0)), [[], 4])
        self.assertEqual(self.run_code(code, (9, 0)), [[], 8])

    def test_calls_are_noted_in_order(self):
        # t(1, f(6)); return 0
        self.assertEqual(self.run_code("5D01 2401 5D02 2406 460201 4F0102 2400 48"), [[["f", 6], ["t", 1, 2]], 0])

    def test_an_error_goes_to_its_handler(self):
        # try { h(x); return 1; } catch { return 2; }
        code = "5D03 D1 4F0301 2401 48 29 2402 48"
        self.assertEqual(self.run_code(code, (2, 0), [(0, 9, 9)]), [[["h", 2]], 1])
        self.assertEqual(self.run_code(code, (3, 0), [(0, 9, 9)]), [[["h", 3]], 2])
        self.assertEqual(self.run_code(code, (3, 0)), [[["h", 3]], "THROWN"])


@unittest.skipIf(shutil.which("node") is None, "needs node on PATH")
class TestPrograms(unittest.TestCase):
    def test_the_text_does_what_the_code_does(self):
        counts, wrong = programs.try_programs(0, 600, AbcBuilder)
        self.assertEqual(wrong, [], "python tools/as3export/programs.py --show N prints a program")
        self.assertGreater(counts["full"], 570, counts)     # the rest says itself that it is partial or failed

    def test_a_wrong_text_is_noticed(self):
        lines = programs.export
        try:
            programs.export = lambda abc, method: ([x.replace("9999", "9998") for x in lines(abc, method)[0]], "full")
            _counts, wrong = programs.try_programs(0, 3, AbcBuilder)
        finally:
            programs.export = lines
        self.assertTrue(wrong)


if __name__ == "__main__":
    unittest.main(verbosity=2)
