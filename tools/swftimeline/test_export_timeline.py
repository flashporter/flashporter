#!/usr/bin/env python3
"""Tests of tools/swftimeline/export_timeline.py with SWFs built in memory (tools/swfdraw/test_draw.py).

    python tools/swftimeline/test_export_timeline.py
"""
import struct
import sys
import tempfile
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(HERE.parent / "swfdraw"))
import export_timeline  # noqa: E402
import test_draw as fx  # noqa: E402


class Reader:
    def __init__(self, data):
        self.data, self.at = data, 0

    def get(self, fmt):
        out = struct.unpack_from(">" + fmt, self.data, self.at)
        self.at += struct.calcsize(">" + fmt)
        return out if len(out) > 1 else out[0]

    def utf(self):
        n = self.get("H")
        text = self.data[self.at:self.at + n].decode("utf-8")
        self.at += n
        return text

    def entries(self):
        out = []
        for _ in range(self.get("H")):
            depth, char, key, a, b, c, d, tx, ty, flags = self.get("3H6fB")
            e = {"depth": depth, "char": char, "key": key, "matrix": (a, b, c, d, tx, ty)}
            if flags & 1:
                e["cx"] = self.get("8f")
            if flags & 2:
                e["name"], e["field"] = self.utf(), self.utf()
            if flags & 4:
                e["clip"] = self.get("H")
            out.append(e)
        return out


def read_timeline(path):
    """-> (width, height, {id: (kind, Reader of its data)})"""
    data = path.read_bytes()
    assert data[:4] == b"SWTL" and data[4] == export_timeline.VERSION
    width, height, count = struct.unpack_from(">3H", data, 5)
    at, chars = 11, {}
    for _ in range(count):
        cid, kind, size = struct.unpack_from(">HBI", data, at)
        chars[cid] = (kind, Reader(data[at + 7:at + 7 + size]))
        at += 7 + size
    return width, height, chars


class ExportTest(unittest.TestCase):
    def test_sprite_frames_names_and_pictures(self):
        # a red square at (100, 40) px inside sprite 2, which moves it right on its second frame; the root
        # places the sprite twice, one with a name no AS3 identifier can have
        inner = [fx.place2(1, 1, fx.matrix(tx=0, ty=0)), fx.show_frame(),
                 fx.place2(None, 1, fx.matrix(tx=200, ty=0), move=True), fx.show_frame()]
        data = fx.swf([fx.shape_tag(32, 1, (0, 0, 400, 400)), fx.sprite(2, inner, frames=2),
                       fx.symbol_class([(2, "pack.Clip")]),
                       fx.place2(2, 3, fx.matrix(tx=2000, ty=800)), fx.show_frame()])
        with tempfile.TemporaryDirectory() as tmp:
            swf = Path(tmp) / "t.swf"
            swf.write_bytes(data)
            count = export_timeline.export(swf, Path(tmp) / "out", warn=self.fail)
            width, height, chars = read_timeline(Path(tmp) / "out" / "timeline.bin")
            self.assertEqual((width, height), (550, 400))
            self.assertEqual(count, {"sprites": 2, "buttons": 0, "texts": 0, "pictures": 1, "skipped": 0})
            root = chars[0][1]
            self.assertEqual(root.get("HH"), (1, 0))
            placed = root.entries()
            self.assertEqual([(e["depth"], e["char"]) for e in placed], [(3, 2)])
            self.assertEqual(placed[0]["matrix"], (1.0, 0.0, 0.0, 1.0, 100.0, 40.0))
            kind, clip = chars[2]
            self.assertEqual(kind, export_timeline.SPRITE)
            self.assertEqual(clip.get("HH"), (2, 0))
            first, second = clip.entries(), clip.entries()
            self.assertEqual(first[0]["matrix"][4], 0.0)
            self.assertEqual(second[0]["matrix"][4], 10.0)
            self.assertEqual(first[0]["key"], second[0]["key"])  # the same instance, moved
            kind, picture = chars[1]
            self.assertEqual((kind, picture.get("3f")), (export_timeline.PICTURE, (0.0, 0.0, 1.0)))
            self.assertTrue((Path(tmp) / "out" / "1.argb").exists())

    def test_instance_names(self):
        self.assertEqual(export_timeline.field_name("in"), "in")
        self.assertEqual(export_timeline.field_name("lev02"), "lev02")
        self.assertEqual(export_timeline.field_name("_-2a"), "__2a")
        self.assertEqual(export_timeline.field_name("true "), "true_")


if __name__ == "__main__":
    unittest.main()
