#!/usr/bin/env python3
"""set_filter of platform/3ds/gpu.c with a citro2d and a citro3d as they are: citro2d binds a texture only when it is another
one than before, and the texture unit takes the filter at a bind.

    python -m unittest discover tools/tests
"""
import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

GPU = Path(__file__).resolve().parents[2] / "platform" / "3ds" / "gpu.c"
CC = shutil.which("gcc") or shutil.which("clang")

BEFORE = """
#include <stdbool.h>
#include <stdio.h>
enum { GPU_NEAREST, GPU_LINEAR };
typedef struct { int filter; } C3D_Tex;
static const C3D_Tex *boundTex; /* gpu.c: the texture of the last quad */
static const C3D_Tex *curTex;   /* citro2d's */
static int unitFilter, waiting, drawn[16], drawnCount;
static void C3D_TexSetFilter(C3D_Tex *t, int mag, int min) { (void)min; t->filter = mag; }
static void C3D_TexBind(int unit, const C3D_Tex *t) { (void)unit; unitFilter = t->filter; }
static void C2D_Flush(void) { while (waiting > 0) { drawn[drawnCount++] = unitFilter; waiting--; } }
static void quad(const C3D_Tex *t)
{
	if (t != curTex) {
		C2D_Flush();
		C3D_TexBind(0, t);
		curTex = t;
	}
	boundTex = t;
	waiting++;
}
"""

AFTER = """
int main(void)
{
	static C3D_Tex a, b;
	bool aSmooth = false, bSmooth = false;
	static const struct { bool second, smooth; } quads[] = {{0, 0}, {0, 1}, {0, 1}, {0, 0}, {1, 1}, {0, 1}, {1, 0}, {1, 1}};
	int count = (int)(sizeof quads / sizeof quads[0]), wrong = 0;
	for (int i = 0; i < count; i++) {
		C3D_Tex *t = quads[i].second ? &b : &a;
		set_filter(t, quads[i].second ? &bSmooth : &aSmooth, quads[i].smooth);
		quad(t);
	}
	C2D_Flush();
	for (int i = 0; i < count; i++) {
		if (drawn[i] != quads[i].smooth) {
			printf("quad %d is drawn %s\\n", i, drawn[i] ? "smooth" : "with hard pixels");
			wrong++;
		}
	}
	return wrong != 0 || drawnCount != count;
}
"""


@unittest.skipIf(CC is None, "needs gcc or clang")
class GpuFilterTest(unittest.TestCase):
    def test_each_quad_has_its_own_filter(self):
        function = re.search(r"^static void set_filter\(.*?^}\n", GPU.read_text(encoding="utf-8"), re.M | re.S)
        self.assertIsNotNone(function)
        with tempfile.TemporaryDirectory() as d:
            source, program = Path(d) / "filter.c", Path(d) / "filter"
            source.write_text(BEFORE + function.group(0) + AFTER, encoding="utf-8")
            subprocess.run([CC, "-std=gnu11", "-w", "-o", str(program), str(source)], check=True)
            r = subprocess.run([str(program)], capture_output=True, text=True, timeout=60)
            self.assertEqual((r.returncode, r.stdout), (0, ""))


if __name__ == "__main__":
    unittest.main()
