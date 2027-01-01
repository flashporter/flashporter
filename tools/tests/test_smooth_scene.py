"""port.json "3ds": {"smooth": true} (platform/common/smoothscene.h) reaches the program, and the 3DS's player draws into the scene by the
scene's own size: a place that still read the frame's Port_ values would land in a quarter of it.

    python -m unittest tools.tests.test_smooth_scene
"""
import re
import sys
import unittest
from pathlib import Path
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]


class SmoothScene(unittest.TestCase):
    def setUp(self):
        with patch.object(sys, "path", [str(ROOT / "tools")] + sys.path):
            import game_schema
            import port
        self.schema, self.port = game_schema, port

    def test_the_setting(self):
        def last(**more):
            return re.search(r"(\w+)\};\s*$", self.port.flash_game_c("t", "Main", 550, 400, 0, 30, None, **more)).group(1)
        self.assertEqual(last(), "false")
        self.assertEqual(last(smooth=True), "true")
        self.assertEqual(last(film=True), "false")
        header = (ROOT / "platform/flash/flash_port.h").read_text(encoding="utf-8")
        self.assertIn("bool smooth;\n} FlashGame;", header.replace("\r\n", "\n"))  # the struct's last field, as in the list above
        errors, warnings = self.schema.validate({"name": "t", "3ds": {"smooth": "yes"}})
        self.assertIn("3ds.smooth: true or false", errors)
        self.assertEqual([w for w in warnings if "smooth" in w], [])

    def test_the_player_reads_the_scenes_own_size(self):
        gpu = (ROOT / "platform/3ds/gpu.c").read_text(encoding="utf-8")
        gpu = re.sub(r"/\*.*?\*/", "", gpu, flags=re.S)
        # sized in one place; shown, and compared with the last frame's, in two
        allowed = [re.search(r"static void scene_size\(void\)\n\{.*?\n\}", gpu, re.S), re.search(r"void Gpu3ds_present\(.*?\n\}", gpu, re.S),
                   re.search(r"void Gpu3ds_render\(.*?\n\}", gpu, re.S)]
        for m in allowed:
            self.assertIsNotNone(m)
            gpu = gpu.replace(m.group(0), "")
        gpu = gpu.replace("if (Port_sceneW <= 0 || Port_sceneH <= 0) {", "")
        self.assertEqual(re.findall(r"Port_(?:views\[\w+\](?!\.buffer)|scene[WH])", gpu), [])


if __name__ == "__main__":
    unittest.main()
