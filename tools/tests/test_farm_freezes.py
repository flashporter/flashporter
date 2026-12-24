"""tools/azahar/azahar_farm.py freezes: what a frame that stood still was for, from the console's own lines."""
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "azahar"))
from azahar_farm import freezes  # noqa: E402

LINE = ("   slow frame %d: %d ms; safe point %d, game %d, gpu play 17 ms; 38 commands; upload 0 KB; made %d KB; no state; "
        "parts ms: start 0 avm1 0 enterFrame %d stage %d after 0; files 307 in %d ms; saves 0 in 0 ms\n")


class Freezes(unittest.TestCase):
    def cause(self, *line):
        told = freezes(LINE % line)
        return told[0].split("(")[1].split(",")[0] if told else None

    def test_an_event(self):  # Happy Wheels makes its level at a click: 394 ms of the 11.5 s were files
        self.assertEqual(self.cause(505, 11783, 0, 11526, 137142, 8, 154, 394), "events and the rest")

    def test_files_read_while_drawing(self):  # Relic of War
        self.assertEqual(self.cause(3188, 11299, 0, 11092, 4137, 622, 10470, 10142), "reading files")

    def test_the_game_s_enter_frame_and_the_collector(self):
        self.assertEqual(self.cause(13, 7581, 135, 7436, 8044, 7435, 1, 1820), "enterFrame")
        self.assertEqual(self.cause(90, 900, 870, 20, 10, 15, 3, 0), "collecting")

    def test_a_frame_that_is_only_slow(self):
        self.assertIsNone(self.cause(501, 34, 0, 5, 9, 1, 4, 0))


if __name__ == "__main__":
    unittest.main()
