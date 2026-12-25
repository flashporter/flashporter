"""Every GPU frame begins with frame_start (platform/3ds/gpu.c): citro2d and citro3d keep the address of the texture drawn last, also when it
was given back. The console's code does not run on the PC, so this reads it:

    python -m unittest tools.tests.test_gpu_frame_start
"""
import re
import unittest
from pathlib import Path

GPU = (Path(__file__).resolve().parents[2] / "platform/3ds/gpu.c").read_text(encoding="utf-8")


def body(name):
    at = re.search(r"^(?:static )?\w+ %s\([^;]*?\)\n\{\n(.*?)^\}" % name, GPU, re.S | re.M)
    return re.sub(r"/\*.*?\*/", "", at.group(1), flags=re.S)


class FrameStart(unittest.TestCase):
    def test_nothing_stays_bound(self):
        code = body("frame_start")
        self.assertIn("C2D_Prepare();", code)
        self.assertIn("C3D_TexBind(0, &none);", code)
        self.assertLess(code.index("C2D_Prepare();"), code.index("C3D_TexBind(0, &none);"))

    def test_every_frame_begins_so(self):
        for name in ("play_early", "Gpu3ds_render"):
            code = body(name)
            self.assertEqual(code.count("frame_start();"), 1, name)
            self.assertNotIn("inRender = true", code, name)
        self.assertEqual(len(re.findall(r"inRender = true;", GPU)), 1)


if __name__ == "__main__":
    unittest.main()
