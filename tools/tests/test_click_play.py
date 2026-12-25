"""tools/pictures/click_play.py: presses at stage places, and a sheet of the pictures the run wrote"""
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

from PIL import Image

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "pictures"))
import click_play  # noqa: E402


class ClickPlay(unittest.TestCase):
    def play(self, tmp, *args, every=125, frames=2200):
        """a run of a made-up game that writes a picture in every `every`th frame"""
        game, out = tmp / "game", tmp / "out"
        (game / "build/translated").mkdir(parents=True, exist_ok=True)
        (game / "build/translated/x_host.exe").write_bytes(b"")

        def run(_cmd, **_how):
            for f in range(0, frames, every):
                Image.new("RGB", (72, 40), (f % 255, 0, 0)).save(out / ("frame_%05d_stage.png" % f))
            return mock.Mock(returncode=0, stderr=b"")
        with mock.patch.object(click_play.subprocess, "run", run):
            code = click_play.main([str(game), str(out), "--frames", str(frames), "--every", str(every), *args])
        return code, sorted(p.name for p in out.glob("sheet_*.png"))

    def test_a_first_frame_between_two_pictures(self):
        # 2026-12-25: a script asked for frame 1050 of a run with a picture in every 125th, and fell over after the whole run
        with tempfile.TemporaryDirectory() as d:
            self.assertEqual(self.play(Path(d), "--from", "1050"), (0, ["sheet_00.png"]))
            self.assertEqual([p.name for p in click_play.written(Path(d) / "out", 1050)][:2], ["frame_01125_stage.png", "frame_01250_stage.png"])

    def test_no_picture_is_said(self):
        with tempfile.TemporaryDirectory() as d:
            self.assertEqual(self.play(Path(d), "--from", "2190"), (1, []))

    def test_the_pictures_of_an_earlier_run_go(self):
        with tempfile.TemporaryDirectory() as d:
            self.play(Path(d), every=50)
            self.play(Path(d), every=1000)
            self.assertEqual(len(click_play.written(Path(d) / "out")), 3)

    def test_a_press_is_on_the_lower_screen(self):
        self.assertEqual(click_play.script([(900, 360, 337), (640, 360, 205)], (720, 400), 2000),
                         "640 touch 160 122\n646 touch up\n900 touch 160 181\n906 touch up\n")

    def test_a_press_read_off_a_sheet(self):
        with tempfile.TemporaryDirectory() as d:
            out = Path(d)
            picture = Image.new("RGB", (720, 400))
            picture.paste((255, 255, 255), (470, 200, 484, 214))  # the place to press
            sheet = Image.open(click_play.picture_sheets.write_sheets([(out / "a.png", Image.new("RGB", (720, 400)))] * 4 + [(out / "b.png", picture)], out,
                                                                      cols=3, rows=3, cell=click_play.CELL)[0])
            white = [(x, y) for x in range(500, 1000) for y in range(308, 588) if sheet.getpixel((x, y)) == (255, 255, 255)]
            x, y = white[len(white) // 2]
            sx, sy = click_play.on_stage(x, y, (720, 400))
            self.assertTrue(470 <= sx <= 484 and 200 <= sy <= 214, (sx, sy))
            self.assertEqual(click_play.press("640:sheet:832,455"), (640, 832, 455, True))
            self.assertEqual(click_play.press("640:360,205"), (640, 360, 205, False))

    def test_a_press_that_cannot_be(self):
        for presses in ([(1998, 1, 1)], [(10, 720, 1)], [(10, 1, 1), (12, 1, 1)]):
            with self.assertRaises(ValueError):
                click_play.script(presses, (720, 400), 2000)

    def test_variables_and_buttons_are_lines_of_the_script(self):
        with tempfile.TemporaryDirectory() as d:
            self.play(Path(d), "--do", "700 call _root.next", "--do", "630 set _root.episode 2", "--keys", "900-960:LEFT", "640:360,205",
                      "--keys", "970-980:UP")  # (twice: the second one does not take the place of the first)
            lines = (Path(d) / "out/script.txt").read_text().splitlines()
            self.assertEqual(lines, ["630 do set _root.episode 2", "640 touch 160 122", "646 touch up", "700 do call _root.next",
                                     "900 btn LEFT down", "960 btn LEFT up", "970 btn UP down", "980 btn UP up"])
            for wrong in (("--do", "set _root.episode 2"), ("--do", "630 _root.episode"), ("--keys", "960-900:LEFT"), ("--keys", "9-20:JUMP")):
                with self.assertRaises(SystemExit), mock.patch("sys.stderr"):
                    self.play(Path(d), *wrong)

    def test_a_game_that_is_not_built(self):
        with tempfile.TemporaryDirectory() as d, self.assertRaises(SystemExit), mock.patch("sys.stderr"):
            click_play.main([d, str(Path(d) / "out")])


if __name__ == "__main__":
    unittest.main()
