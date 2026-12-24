"""The volume envelope of a StartSound tag, from the SWF to the C data (tools/avm1/swf.py, avm1c.py)."""
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

TOOLS = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(TOOLS / "avm1"), str(TOOLS / "swfdraw")]
import swf  # noqa: E402
import test_draw as fx  # noqa: E402

LEVELS = [(0, 0, 0), (44100, 32768, 16384)]


def start_sound(levels, loops=None):
    info = (4 if loops else 0) | (8 if levels else 0)
    body = struct.pack("<HB", 9, info) + (struct.pack("<H", loops) if loops else b"")
    if levels:
        body += bytes([len(levels)]) + b"".join(struct.pack("<IHH", *p) for p in levels)
    return fx.tag(15, body)


class SoundLevelsTest(unittest.TestCase):
    def test_read_and_written(self):
        data = fx.swf([start_sound(LEVELS, 3), start_sound(None), start_sound(LEVELS[1:]), fx.show_frame()])
        with tempfile.TemporaryDirectory() as folder:
            path, out = Path(folder) / "a.swf", Path(folder) / "a.c"
            path.write_bytes(data)
            root = swf.read(str(path)).root
            self.assertEqual(root.sounds, [(1, 9, 0, 3), (1, 9, 0, 1), (1, 9, 0, 1)])
            self.assertEqual(root.levels, {0: LEVELS, 2: LEVELS[1:]})
            subprocess.run([sys.executable, str(TOOLS / "avm1" / "avm1c.py"), str(path), "--out", str(out)], check=True, capture_output=True)
            text = out.read_text()
        self.assertIn("levels_0_0[][3] = {{0, 0, 0}, {44100, 32768, 16384}};", text)
        self.assertIn("{{1, 9, 0, 3, levels_0_0, 2}, {1, 9, 0, 1}, {1, 9, 0, 1, levels_0_2, 1}}", text)

    def test_a_cut_tag_gives_the_whole_points_it_has(self):
        tag = fx.tag(15, struct.pack("<HB", 9, 8) + bytes([2]) + struct.pack("<IHH", 5, 6, 7) + b"\1\2\3")
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "a.swf"
            path.write_bytes(fx.swf([tag, fx.show_frame()]))
            self.assertEqual(swf.read(str(path)).root.levels, {0: [(5, 6, 7)]})


if __name__ == "__main__":
    unittest.main()
