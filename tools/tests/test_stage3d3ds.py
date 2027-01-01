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

sys.path.insert(0, str(host_cc.ROOT / "vendor/pica_rules"))
import pica_shader_paths  # noqa: E402

CASES = Path(__file__).resolve().parent / "stage3d3ds"


def broken_rules(code, descriptors, program):
    """what stops a console on some way through a vertex program (an emulator runs it): two MOVA in a row, an output written
    twice or not at all, two blocks that end at one instruction"""
    explorer = pica_shader_paths.Explorer(code, descriptors, program)
    explorer.run()
    return sorted(explorer.findings)


@unittest.skipIf(host_cc.CC is None, "no gcc (on Windows: MSYS2's ucrt64)")
class Stage3d3dsTest(unittest.TestCase):
    def test_cases(self):
        with tempfile.TemporaryDirectory() as d:
            made = Path(d) / "programs"
            made.mkdir()
            found = host_cc.problems(CASES, d, holes=True, flags=("-w",))
            rules = {}
            for file in sorted(made.iterdir()):
                code, descriptors, programs = pica_shader_paths.load(file)
                rules[file.name] = [x for p in programs for x in broken_rules(code, descriptors, p)]
        self.assertTrue(found)
        self.assertGreater(len(rules), 50, "the vertex programs of the cases were not written down")
        for name, wrong in rules.items():
            with self.subTest(name):
                self.assertEqual(wrong, [])
        for name, wrong in found.items():
            with self.subTest(name):
                self.assertEqual(wrong, "")

    def test_the_rules_are_seen(self):
        """programs written by hand that break one rule each"""
        mov = 0x13 << 26 | 0x10 << 12  # mov o0, r0
        mova, end, nop = 0x12 << 26 | 0x10 << 12, 0x22 << 26, 0x21 << 26
        jump_if = 0x2C << 26 | 2 << 22  # jmpc: to the instruction in its bits 10..21
        program = {"entry": 0, "end": 0, "outputs": [0], "bools": {}, "ints": {}}

        def rules(*code):
            return broken_rules(code, [0x36F], program)

        self.assertEqual(rules(mova, nop, mova, mov, end), [])
        self.assertIn("back to back", " ".join(rules(mova, mova, mov, end)))
        self.assertIn("written more than once", " ".join(rules(mov, mov, end)))
        self.assertIn("not written in .xyzw", " ".join(rules(jump_if | 2 << 10, mov, end)))


if __name__ == "__main__":
    unittest.main()
