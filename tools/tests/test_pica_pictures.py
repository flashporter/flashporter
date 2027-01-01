#!/usr/bin/env python3
"""Pictures of platform/3ds/stage3d_pica.inc without a console and without an emulator: every pica_pictures/case_*.c is compiled
with it and with a PICA200 in software (tools/tests/pica_host), and looks at the pixels. What such a run cannot show: its speed, and the
lights for each pixel, the procedural texture and cube textures, which that GPU does not have (it says so).

    python -m unittest discover tools/tests
"""
import shutil
import subprocess
import sys
import tempfile
import unittest
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import host_cc  # noqa: E402

CASES = Path(__file__).resolve().parent / "pica_pictures"
GPU = host_cc.ROOT / "tools/tests/pica_host"
CXX = shutil.which("g++") or shutil.which("g++", path=str(host_cc.MSYS))


def compile_gpu(out):
    """the GPU's three files and the door to it for C -> their objects"""
    def one(source):
        made = Path(out) / (source.stem + ".o")
        subprocess.run([CXX, "-std=c++20", "-O2", "-fno-strict-aliasing", "-I", str(host_cc.ROOT), "-c", str(source), "-o", str(made)],
                       check=True, env=host_cc.environment())
        return str(made)

    with ThreadPoolExecutor(4) as pool:
        return list(pool.map(one, [*sorted(GPU.glob("*.cpp")), CASES / "pica_c.cpp"]))


@unittest.skipIf(host_cc.CC is None or CXX is None, "no gcc with g++ (on Windows: MSYS2's ucrt64)")
class PicaPictures(unittest.TestCase):
    def test_cases(self):
        with tempfile.TemporaryDirectory() as d:
            found = host_cc.problems(CASES, d, holes=True, flags=("-w", *compile_gpu(d), "-lstdc++"))
        self.assertTrue(found)
        for name, wrong in found.items():
            with self.subTest(name):
                self.assertEqual(wrong, "")


if __name__ == "__main__":
    unittest.main()
