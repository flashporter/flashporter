"""tools/swf2game.py: a game folder from one SWF (port.json, the AVM1 document class), on SWFs built here."""
import json
import struct
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
import swf2game  # noqa: E402


def rect(x0, x1, y0, y1, n=16):
    bits = "{:05b}".format(n) + "".join(format(v & ((1 << n) - 1), "0%db" % n) for v in (x0, x1, y0, y1))
    bits += "0" * (-len(bits) % 8)
    return bytes(int(bits[i:i + 8], 2) for i in range(0, len(bits), 8))


def tag(code, body=b""):
    return struct.pack("<H", (code << 6) | 0x3F) + struct.pack("<I", len(body)) + body


def movie(tags, width=320, height=240, rate=30, x0=0):
    body = rect(x0, width * 20, 0, height * 20) + struct.pack("<HH", rate << 8, 1) + b"".join(tags) + tag(1) + tag(0)
    return b"FWS" + bytes([8]) + struct.pack("<I", 8 + len(body)) + body


class Swf2GameTest(unittest.TestCase):
    def write(self, data):
        d = Path(tempfile.mkdtemp())
        (d / "in.swf").write_bytes(data)
        return d

    def test_header_reads_stage_colour_and_kind(self):
        d = self.write(movie([tag(69, b"\x00\x00\x00\x00"), tag(9, b"\x12\x34\x56"), tag(9, b"\x00\x00\x00")]))
        h = swf2game.header(d / "in.swf")
        self.assertEqual((h["width"], h["height"], h["frameRate"], h["color"], h["as3"]),
                         (320, 240, 30.0, "#123456", False))

    def test_as3_flag_or_doabc_makes_an_as3_movie(self):
        self.assertTrue(swf2game.header(self.write(movie([tag(69, b"\x08\x00\x00\x00")])) / "in.swf")["as3"])
        self.assertTrue(swf2game.header(self.write(movie([tag(82, b"\x00")])) / "in.swf")["as3"])

    def test_a_negative_stage_is_at_least_one_pixel(self):
        d = self.write(movie([], width=10, x0=400 * 20))
        self.assertEqual(swf2game.header(d / "in.swf")["width"], 1)

    def test_not_a_swf(self):
        d = self.write(b"PNG not a movie")
        with self.assertRaises(ValueError):
            swf2game.header(d / "in.swf")

    def test_avm1_folder(self):
        d = self.write(movie([tag(9, b"\x00\x80\xff")], rate=12))
        game = d / "My Game!"
        cfg = swf2game.make(d / "in.swf", game)
        self.assertEqual(cfg["name"], "my_game")
        self.assertEqual(cfg["avm1"], {"source": "original/in.swf", "player": True})
        self.assertEqual(cfg["timeline"], "original/in.swf")
        self.assertEqual(json.loads((game / "port.json").read_text()), cfg)
        self.assertTrue((game / "original" / "in.swf").exists())
        doc = (game / "src" / "Movie.as").read_text()
        self.assertIn('[SWF(width="320", height="240", backgroundColor="#0080FF", frameRate="12")]', doc)
        self.assertNotIn("deferTimelines", doc)  # (every game reads its timelines at their first use)

    def test_as3_folder_without_export(self):
        d = self.write(movie([tag(69, b"\x08\x00\x00\x00")]))
        cfg = swf2game.make(d / "in.swf", d / "g", name="x", export=False)
        self.assertNotIn("avm1", cfg)
        self.assertEqual(cfg["asset_root"], "original_swf/scripts")
        self.assertFalse((d / "g" / "src").exists())

    def test_port_json_is_kept_without_force(self):
        d = self.write(movie([]))
        swf2game.make(d / "in.swf", d / "g")
        with self.assertRaises(FileExistsError):
            swf2game.make(d / "in.swf", d / "g")
        swf2game.make(d / "in.swf", d / "g", force=True)

    def test_port_json_passes_the_schema(self):
        import game_schema
        d = self.write(movie([]))
        errors, warnings = game_schema.validate(swf2game.make(d / "in.swf", d / "g"))
        self.assertEqual((errors, warnings), ([], []))


if __name__ == "__main__":
    unittest.main()
