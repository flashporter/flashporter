"""tools/azahar/azahar_farm.py most_played: the recording with the most playing in it, not the one of the most frames."""
import os
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "azahar"))
import azahar_farm  # noqa: E402


class MostPlayed(unittest.TestCase):
    def test_seconds(self):
        self.assertEqual(azahar_farm.played_seconds("0 clock 16\n1 steps 17 17\n9000 check ab\n"), 0)
        self.assertEqual(azahar_farm.played_seconds("10 btn RIGHT down\n310 btn RIGHT up\n"), 6)  # held for five seconds
        self.assertEqual(azahar_farm.played_seconds("60 touch 5 5\n61 touch 6 5\n62 touch up\n"), 1)  # a drag is no more than a touch
        self.assertEqual(azahar_farm.played_seconds("0 circle 0 90\n120 circle 0 0\n600 circle 0 0\n"), 4)

    def test_choice(self):
        with tempfile.TemporaryDirectory() as folder:
            game = Path(folder) / "game"
            for name, text in (("1", "60 btn A down\n62 btn A up\n9000 check ab\n"), ("2", "".join("%d btn A down\n%d btn A up\n" % (n, n + 2) for n in range(0, 1200, 60)))):
                (game / "tests/plays" / name).mkdir(parents=True)
                (game / "tests/plays" / name / "play.txt").write_text(text, encoding="utf-8")
            with mock.patch.object(azahar_farm, "names", return_value=("game", "game")), mock.patch.dict(os.environ, {"APPDATA": folder}):
                play, last = azahar_farm.most_played(game)
            self.assertEqual((play.parent.name, last), ("2", 1142))


    def test_a_repeated_play_is_the_last_choice(self):
        with tempfile.TemporaryDirectory() as folder:
            game = Path(folder) / "game"
            (game / "tests/plays/1").mkdir(parents=True)
            press = "".join("%d btn A down\n%d btn A up\n" % (n, n + 2) for n in range(0, 1200, 60))
            (game / "tests/long.txt").write_text("# made from a short play: its menus once\n" + press, encoding="utf-8")
            with mock.patch.object(azahar_farm, "names", return_value=("game", "game")), mock.patch.dict(os.environ, {"APPDATA": folder}):
                self.assertEqual(azahar_farm.most_played(game)[0].name, "long.txt")
                (game / "tests/plays/1/play.txt").write_text("60 btn A down\n62 btn A up\n", encoding="utf-8")
                self.assertEqual(azahar_farm.most_played(game)[0].name, "play.txt")


if __name__ == "__main__":
    unittest.main()
