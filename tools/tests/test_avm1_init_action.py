"""tools/avm1/avm1c.py: a DoInitAction runs in the frame of the timeline that holds it (as3/avm1.h blockInit)."""
import struct
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "avm1"))
import avm1c  # noqa: E402
from test_avm1_places import read, tag  # noqa: E402


def sprite(sid):
    return tag(39, struct.pack("<HH", sid, 1) + tag(1) + tag(0))


class TestInitAction(unittest.TestCase):
    def test_before_the_frames_do_action(self):
        # frame 1: DoAction, then DoInitAction of sprite 7 (an AS2 class, never placed)
        movie = read(sprite(7), tag(12, bytes([7, 0])), tag(59, struct.pack("<H", 7) + bytes([6, 0])))
        inits = []
        blocks, _lengths, first, _labels = avm1c.pack(movie.root, inits)
        self.assertEqual(blocks, [bytes([6, 0]), bytes([7, 0])])
        self.assertEqual(inits, [7, -1])
        self.assertEqual(first, [0, 2])

    def test_in_its_own_frame(self):
        movie = read(sprite(7), tag(12, bytes([7, 0])), tag(1), tag(59, struct.pack("<H", 7) + bytes([6, 0])))
        inits = []
        _blocks, _lengths, first, _labels = avm1c.pack(movie.root, inits)
        self.assertEqual(inits, [-1, 7])
        self.assertEqual(first, [0, 1, 2])

    def test_without_a_list_the_frame_has_its_do_action_alone(self):
        movie = read(sprite(7), tag(12, bytes([7, 0])), tag(59, struct.pack("<H", 7) + bytes([6, 0])))
        self.assertEqual(avm1c.pack(movie.root)[0], [bytes([7, 0])])


if __name__ == "__main__":
    unittest.main()
