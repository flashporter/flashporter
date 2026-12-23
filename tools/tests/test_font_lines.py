"""tools/port.py: a text field's line is as high as the font in the SWF says (its layout), not as the letters drawn in it.
Big Pixel Racing's talks (a font with 1.38 above the line for letters of 0.88, and -9 pixels between the lines) stood line upon
line, and its HUD was cut at the top of the screen (2026-12-22)."""
import struct
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

ENG = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ENG / "tools"))
sys.path.insert(0, str(ENG / "tools" / "swffont"))
import port  # noqa: E402
import test_export_fonts as swf  # noqa: E402


class Made:
    def stale(self, _dst, *_sources, salt=b""):
        return True


def edit_text(char_id, font_id, size):
    """DefineEditText: a font and a height, nothing else"""
    return struct.pack("<H", char_id) + swf.rect(0, 2000, 0, 400) + bytes([0x01, 0x00]) + struct.pack("<HH", font_id, size * 20) + b"\0"


class TestFontLines(unittest.TestCase):
    def header(self, layout):
        square = swf.shape([("M", 0, 0), ("L", 700, 0), ("L", 700, -700), ("L", 0, -700), ("L", 0, 0)])
        codes = tuple(range(33, 127))
        if layout is not None:
            layout = layout + (0, [800] * len(codes), [swf.rect(0, 0, 0, 0)] * len(codes), [])
        font = swf.define_font2([square] * len(codes), codes=codes, layout=layout, name="Lines", font_id=7)
        movie = swf.swf_bytes([(48, font), (37, edit_text(9, 7, 20))])
        with tempfile.TemporaryDirectory() as tmp:
            tmp = Path(tmp)
            (tmp / "a.swf").write_bytes(movie)
            with mock.patch.object(port, "ROMFS", tmp), mock.patch.object(port, "BUILD", tmp):
                port._swf_timeline_fonts([tmp / "a.swf"], set(), [32, 65], b"", Made(), [])
            return struct.unpack_from("<IIiiiI", (tmp / "fonts" / "Lines_20.font").read_bytes())[2:5]

    def test_the_line_is_the_swf_fonts(self):
        self.assertEqual(self.header((1411, 384)), (28, 8, 36))  # 1.378 and 0.375 of 1024, at 20 pixels

    def test_a_font_without_a_layout_keeps_its_files_own(self):
        up, down, line = self.header(None)
        self.assertEqual(line, up + down)
        self.assertLess(line, 36)

    def test_a_name_two_swfs_have(self):
        # Demons vs Fairyland (2026-12-23): its preloader has 8 letters of "SF Comic Script Extended", the game's own SWF
        # 123. The preloader's came first: "Create new game" was a row of boxes
        square = swf.shape([("M", 0, 0), ("L", 700, 0), ("L", 700, -700), ("L", 0, -700), ("L", 0, 0)])

        def movie(codes, size):
            font = swf.define_font2([square] * len(codes), codes=codes, name="Same", font_id=7)
            return swf.swf_bytes([(48, font), (37, edit_text(9, 7, size))])
        few, many = movie((65,), 20), movie(tuple(range(33, 127)), 14)
        made = []
        for movies in ([few, many], [many]):
            with tempfile.TemporaryDirectory() as tmp:
                tmp = Path(tmp)
                paths = [tmp / ("%d.swf" % i) for i in range(len(movies))]
                for path, data in zip(paths, movies):
                    path.write_bytes(data)
                with mock.patch.object(port, "ROMFS", tmp), mock.patch.object(port, "BUILD", tmp):
                    port._swf_timeline_fonts(paths, set(), [65, 66], b"", Made(), [])
                made.append({p.name: p.read_bytes() for p in (tmp / "fonts").glob("*.font")})
        self.assertEqual(sorted(made[0]), ["Same_14.font", "Same_20.font"])     # the sizes of both
        self.assertEqual(made[0]["Same_14.font"], made[1]["Same_14.font"])      # the letters of the larger one


if __name__ == "__main__":
    unittest.main()
