"""2026-12-12: Super Mario 63 exposed loss of the actions after a filter list."""
import struct
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "avm1"))
import swf
import avm1c
import swf_survey


def tag(code, data=b""):
    return struct.pack("<HI", (code << 6) | 63, len(data)) + data


def read(*tags):
    body = bytes(1) + struct.pack("<HH", 24 << 8, 1) + b"".join(tags) + tag(1) + tag(0)
    with tempfile.TemporaryDirectory() as tmp:
        path = Path(tmp) / "test.swf"
        path.write_bytes(b"FWS" + struct.pack("<BI", 8, 8 + len(body)) + body)
        return swf.read(path)


def events(flags, *blocks):
    return (struct.pack("<HI", 0, flags) +
            b"".join(struct.pack("<II", flags, len(block)) + block for block in blocks) + bytes(4))


class TestPlaces(unittest.TestCase):
    def test_vm_inventory(self):
        # Count nested code too. ActionFSCommand2 (0x2D, Flash Lite) is decoded but has no VM case.
        nested = bytes([0x2D, 0])
        function = bytes([0x9b, 5, 0, 0, 0, 0, len(nested), 0]) + nested
        movie = read(tag(12, function + bytes([0x30, 7, 0])))
        blocks, errors = movie.decode()
        self.assertFalse(errors)
        self.assertEqual(swf_survey.vm_gaps(blocks), {0x2D: ["root frame 1 DoAction"]})
        self.assertEqual(swf_survey.vm_gaps({}), {})

    def test_trailing_blank_frames_count(self):
        # Two ShowFrames, the second without any changes. It still takes one tick.
        movie = read(tag(12, bytes([7, 0])), tag(1))
        self.assertEqual(avm1c.pack(movie.root)[2], [0, 1, 1])

    def test_filters(self):
        filters = bytes([8]) + b"".join(bytes([i]) + payload for i, payload in enumerate((
            bytes(23), bytes(9), bytes(15), bytes(27), bytes([2]) + bytes(29),
            bytes([2, 3]) + bytes(37), bytes(80), bytes([1]) + bytes(24))))
        head = struct.pack("<HHH", 0x6782, 3, 8)
        movie = read(tag(70, head + filters + bytes([8, 1, 1, 1, 2, 3, 4]) + events(128, bytes([7, 0]))))
        self.assertEqual(movie.action_blocks, [("root frame 1 depth 3 clip event 0x80", bytes([7, 0]))])
        self.assertFalse(movie.errors)

    def test_key_and_duplicate_records(self):
        head = struct.pack("<BHH", 0x82, 4, 5)
        movie = read(tag(26, head + events(0x20000, bytes([65, 6, 0]), bytes([66, 7, 0]))))
        self.assertEqual([b for _, b in movie.action_blocks], [bytes([6, 0]), bytes([7, 0])])
        self.assertEqual(len(movie.decode()[0]), 2)

    def test_bad_filter_is_local(self):
        movie = read(tag(70, struct.pack("<HHHBB", 0x182, 4, 5, 1, 255)), tag(12, bytes([7, 0])))
        self.assertEqual(len(movie.errors), 1)
        self.assertEqual(movie.action_blocks, [("root frame 1 DoAction", bytes([7, 0]))])

    def test_filtered_button(self):
        records = struct.pack("<BHH", 0x31, 1, 1) + bytes([0, 0, 1, 6]) + bytes(80) + bytes([8, 0])
        button = struct.pack("<HBH", 3, 0, 2 + len(records)) + records + struct.pack("<HHBB", 0, 8, 7, 0)
        self.assertEqual(read(tag(34, button)).buttons[3], [(8, bytes([7, 0]))])

    def test_image_by_id(self):
        # Ruffle read_place_object: with a character ID, HasImage alone does not imply a class name.
        movie = read(tag(70, struct.pack("<HHH", 0x1002, 3, 42)))
        self.assertFalse(movie.errors)
        self.assertEqual(movie.root.places[0][2], 42)

    def test_class_and_move(self):
        place = struct.pack("<HH", 0x802, 3) + b"Clip\0" + struct.pack("<H", 42)
        movie = read(tag(70, place), tag(26, struct.pack("<BHB", 5, 3, 0)))
        self.assertEqual([p[2] for p in movie.root.places], [42, -1])


if __name__ == "__main__":
    unittest.main()
