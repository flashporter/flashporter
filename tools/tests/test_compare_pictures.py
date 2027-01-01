"""The tests of compare_pictures.py's picture_metrics and its report command (needs Pillow):

    python -m unittest tools/tests/test_compare_pictures.py
"""
import contextlib
import io
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

from PIL import Image

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "pictures"))

import compare_pictures as cp  # noqa: E402


def pic(size, colour=(0, 0, 0), pixels=()):
    image = Image.new("RGB", size, colour)
    for xy, c in pixels:
        image.putpixel(xy, c)
    return image


class SequenceTest(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        root = Path(tmp.name)
        self.args = ["--frames", "201", "--every", "100"]
        for name in ("pc", "before", "after"):
            folder = root / name
            folder.mkdir()
            self.args.extend(["--" + name, str(folder)])
            for frame in (0, 100, 200):
                filename = "frame_%05d_top.png" % frame if name == "pc" else "%05d.png" % frame
                pic((10, 10)).save(folder / filename)
        self.before = root / "before"
        self.after = root / "after"

    def run_check(self, expected, *options):
        with contextlib.redirect_stdout(io.StringIO()) as output:
            self.assertEqual(cp.sequence_main(self.args + list(options)), expected)
        return output.getvalue()

    def test_one_worse_frame_is_not_hidden_by_an_improvement(self):
        pic((10, 10), (255, 0, 0)).save(self.before / "00000.png")
        pic((10, 10), pixels=[((3, 1), (0, 17, 0))]).save(self.after / "00200.png")
        self.assertIn("frame 200", self.run_check(1))
        self.run_check(0, "--max-increase-pp", "1")

    def test_missing_or_resized_sample_fails(self):
        self.run_check(0)
        pic((9, 10)).save(self.after / "00100.png")
        self.assertIn("frame 100", self.run_check(2))
        (self.before / "00000.png").unlink()
        self.assertIn("frame 0", self.run_check(2))


class PictureMetricsTest(unittest.TestCase):
    def check(self, got, want):
        for key, value in want.items():
            if isinstance(value, float):
                self.assertAlmostEqual(got[key], value, places=12, msg=key)
            else:
                self.assertEqual(got[key], value, key)

    def test_one_pixel_in_ten_thousand_passes(self):
        got = cp.picture_metrics(pic((100, 100)), pic((100, 100), pixels=[((0, 0), (20, 0, 0))]))
        self.check(got, {"pixels": 10000, "differing": 1, "ratio": 0.0001, "outliers": (0, 0, 0),
                         "outlier_pixels": 0, "outlier_ratio": 0.0, "max_channel": (20, 0, 0),
                         "trace": [(0, 0, 20, 0, 0)], "verdict": "PASS", "reason": "ok"})

    def test_differences_at_the_pixel_delta_do_not_count(self):
        a = pic((4, 4), (100, 100, 100))
        b = pic((4, 4), (100, 100, 100), [((0, 0), (108, 100, 100)), ((1, 1), (105, 100, 100))])
        got = cp.picture_metrics(a, b)
        self.check(got, {"differing": 0, "ratio": 0.0, "max_channel": (8, 0, 0), "trace": [],
                         "verdict": "PASS", "reason": "ok"})

    def test_too_many_differing_pixels(self):
        got = cp.picture_metrics(pic((10, 10)), pic((10, 10), pixels=[((0, 0), (20, 0, 0)), ((1, 0), (0, 20, 0))]))
        self.check(got, {"pixels": 100, "differing": 2, "ratio": 0.02, "outliers": (0, 0, 0),
                         "max_channel": (20, 20, 0), "trace": [(0, 0, 20, 0, 0), (1, 0, 0, 20, 0)],
                         "verdict": "FAIL", "reason": "pixels"})

    def test_an_outlier_channel(self):
        got = cp.picture_metrics(pic((10, 10)), pic((10, 10), pixels=[((5, 5), (0, 0, 200))]))
        self.check(got, {"differing": 1, "ratio": 0.01, "outliers": (0, 0, 1), "outlier_pixels": 1,
                         "outlier_ratio": 0.01, "max_channel": (0, 0, 200), "trace": [(5, 5, 0, 0, 200)],
                         "verdict": "FAIL", "reason": "outliers"})

    def test_sizes_that_differ_are_not_compared(self):
        got = cp.picture_metrics(pic((4, 4)), pic((2, 2)))
        self.check(got, {"size": (4, 4), "other_size": (2, 2), "pixels": 0, "differing": 0, "ratio": 0.0,
                         "outliers": (0, 0, 0), "outlier_pixels": 0, "outlier_ratio": 0.0,
                         "max_channel": (0, 0, 0), "trace": [], "verdict": "FAIL", "reason": "size"})

    def test_trace_limit(self):
        b = pic((4, 1), pixels=[((x, 0), (v, 0, 0)) for x, v in enumerate((10, 20, 30, 40))])
        want = [(0, 0, 10, 0, 0), (1, 0, 20, 0, 0), (2, 0, 30, 0, 0), (3, 0, 40, 0, 0)]
        self.assertEqual(cp.picture_metrics(pic((4, 1)), b)["trace"], want)
        self.assertEqual(cp.picture_metrics(pic((4, 1)), b, trace_limit=2)["trace"], want[:2])
        self.assertEqual(cp.picture_metrics(pic((4, 1)), b, trace_limit=0)["trace"], [])

    def test_tolerances(self):
        b = pic((10, 10), pixels=[((0, 0), (20, 0, 0)), ((1, 0), (0, 20, 0))])
        self.assertEqual(cp.picture_metrics(pic((10, 10)), b, {"pixel_ratio": 0.02})["verdict"], "PASS")
        with self.assertRaisesRegex(ValueError, "unknown tolerance: nope"):
            cp.picture_metrics(pic((1, 1)), pic((1, 1)), {"nope": 1})


class ReportTest(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.out = self.root / "out"
        self.a = self.png("a.png")

    def png(self, name, size=(8, 8), pixels=()):
        pic(size, pixels=pixels).save(self.root / name)
        return self.root / name

    def test_cases(self):
        for name, b, code, written, reason in (
                ("pass", self.png("pass.png", pixels=[((0, 0), (8, 0, 0))]), 0, [False, False], "ok"),
                ("pixel", self.png("pixel.png", pixels=[((0, 0), (9, 0, 0))]), 1, [True, True], "pixels"),
                ("outlier", self.png("outlier.png", pixels=[((0, 0), (33, 0, 0))]), 1, [True, True], "pixels,outliers"),
                ("size", self.png("size.png", size=(4, 4)), 2, [True, False], "size")):
            with self.subTest(name):
                rec, result = cp.report_case(name, self.a, b, None, self.out)
                self.assertEqual((result, rec["reason"]), (code, reason))
                self.assertEqual([(self.out / (name + e)).exists() for e in (".json", ".png")], written)

    def test_a_pass_removes_an_old_failure(self):
        b = self.png("b.png", pixels=[((0, 0), (9, 0, 0))])
        self.assertEqual(cp.report_case("x", self.a, b, None, self.out)[1], 1)
        self.assertEqual(cp.report_case("x", self.a, b, {"pixel_ratio": 1.0}, self.out)[1], 0)
        self.assertFalse((self.out / "x.json").exists())
        self.assertFalse((self.out / "x.png").exists())

    def test_the_report_does_not_overwrite_an_input(self):
        with self.assertRaisesRegex(ValueError, "overwrite an input"):
            cp.report_case("a", self.a, self.png("b.png"), None, self.root)

    def test_cli(self):
        b = self.png("cli.png", pixels=[((0, 0), (8, 0, 0))])
        args = ["--name", "cli", "--a", str(self.a), "--b", str(b), "--out", str(self.out)]
        with contextlib.redirect_stdout(io.StringIO()) as printed:
            self.assertEqual(cp.report_main(args), 0)
        self.assertIn('"verdict": "PASS"', printed.getvalue())
        for bad in ("pixel_delta=nan", "pixel_delta=x", "nope=1"):
            with self.subTest(bad), contextlib.redirect_stderr(io.StringIO()):
                with self.assertRaises(SystemExit):
                    cp.report_main(args + ["--tolerance", bad])


class GamesTest(unittest.TestCase):
    """2026-12-19: Kingdom's folder also held kingdomgen-tr_host.exe (an old program of another build, which crashes);
    games() took the first *_host.exe the folder listed, that one, and both runs of the gpu mode failed."""

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name)
        self.games = cp.GAMES
        cp.GAMES = self.root

    def tearDown(self):
        cp.GAMES = self.games
        self.tmp.cleanup()

    def game(self, folder, exes, name=None):
        d = self.root / folder
        (d / "build" / "translated").mkdir(parents=True)
        (d / "port.json").write_text('{"name": "%s"}' % (name or folder))
        for e in exes:
            (d / "build" / "translated" / (e + cp.HOST_EXE)).write_bytes(b"")
        return d

    def test_the_games_own_program_before_another_one_in_its_folder(self):
        d = self.game("kingdom", ["kingdomgen-tr_host", "kingdom_host", "kingdom_host_port"])
        self.assertEqual(cp.games(None), [(d, d / "build/translated" / ("kingdom_host" + cp.HOST_EXE))])
        port = d / "build/translated" / ("kingdom_host_port" + cp.HOST_EXE)
        self.assertEqual(cp.games(None, ("_host_port" + cp.HOST_EXE, "_host" + cp.HOST_EXE)), [(d, port)])

    def test_the_name_in_port_json(self):
        d = self.game("kingdom-3ds", ["kingdom_host", "other_host"], name="kingdom")
        self.assertEqual(cp.games(None), [(d, d / "build/translated" / ("kingdom_host" + cp.HOST_EXE))])

    def test_one_program_of_another_name_is_still_taken(self):
        d = self.game("mygame", ["built_host"])
        self.assertEqual(cp.games(None), [(d, d / "build/translated" / ("built_host" + cp.HOST_EXE))])



class MixedPixels(unittest.TestCase):
    """the right eye of pixel art has the left eye's colours only (Naya's Quest, 2026-12-22)"""

    def test_moved_whole_and_smoothed(self):
        from PIL import Image
        left = Image.new("RGB", (8, 2), (0, 0, 128))
        left.paste((255, 0, 0), (2, 0, 5, 2))
        whole = Image.new("RGB", (8, 2), (0, 0, 128))
        whole.paste((255, 0, 0), (3, 0, 6, 2))
        smoothed = whole.copy()
        smoothed.paste((128, 0, 64), (3, 0, 4, 2))
        self.assertEqual(cp.mixed_pixels(left, whole), 0)
        self.assertEqual(cp.mixed_pixels(left, smoothed), 2)


class WholePlayTest(unittest.TestCase):
    def test_the_most_different_frames_in_their_order(self):
        self.assertEqual(cp.worst([(0.1, 0), (0.9, 150), (0.2, 300), (0.5, 450)], 2), [(0.9, 150), (0.5, 450)])

    def test_a_play_of_the_farm_against_the_pc(self):
        with tempfile.TemporaryDirectory() as d:
            at, old = Path(d), (cp.OUT, cp.run, cp.games)
            frames = at / "farm/toy-64/frames"
            frames.mkdir(parents=True)
            (at / "farm/toy-64/play.txt").write_text("")
            for f in (0, 150):
                pic((10, 10), (0, 0, 0) if f == 0 else (200, 0, 0)).save(frames / ("%05d.png" % f))

            def run(exe, game, out, count, every, script=None):
                self.assertEqual((count, every), (151, 150))
                out.mkdir(parents=True)
                for f in (0, 150):
                    pic((10, 10)).save(out / ("frame_%05d_top.png" % f))
            cp.OUT, cp.run, cp.games = at / "out", run, lambda only, ends: [(at, at / "toy_host")] if only == ["toy"] else []
            md = []
            try:
                with contextlib.redirect_stdout(io.StringIO()):
                    cp.cmd_farm(at / "farm", [], md)
            finally:
                cp.OUT, cp.run, cp.games = old
            self.assertIn("| toy-64 | 2 | 100.0 % | 100.0 % |", md[-1])
            self.assertTrue((at / "out/farm/toy-64.png").exists())



class RecordedStage(unittest.TestCase):
    def test_recording_excludes_both_frame_counters(self):
        import flash_frames
        from PIL import ImageChops
        # The recorder aligns its unscaled stage to the top left, including in a larger client area.
        w, h = 72, 48
        stage = pic((w, h), (12, 34, 56), [((0, 0), (1, 2, 3)), ((w - 1, h - 1), (4, 5, 6))])
        for extra in (0, 10):
            window = pic((w + extra, h + 2 * flash_frames.STRIP + extra), (0, 0, 250))
            window.paste(stage, (0, 0))
            captured = flash_frames.stage_of(window, w, h)
            self.assertEqual(captured.size, stage.size)
            self.assertIsNone(ImageChops.difference(captured, stage).getbbox())

    def test_a_film_that_fills_the_recorders_higher_stage(self):
        ours = Image.new("RGB", (72, 480), (0, 0, 90))
        ours.paste((255, 200, 0), (0, 240, 72, 300))
        theirs = Image.new("RGB", (72, 480), (0, 0, 90))
        theirs.paste((255, 200, 0), (0, 248, 72, 310))  # (496 / 480 as high)
        self.assertGreater(cp.score(theirs, ours)[0], 0.03)
        self.assertLess(cp.score(theirs, cp.as_recorded(theirs, ours, 480))[0], 0.001)
        self.assertIs(cp.as_recorded(ours, ours, 480), ours)  # (a scene without a camera)
        lower = Image.new("RGB", (72, 480), (0, 0, 90))
        lower.paste((255, 200, 0), (0, 248, 72, 308))
        self.assertEqual(cp.score(lower, cp.as_recorded(lower, ours, 480))[0], 0)

    def test_the_rows_are_the_recorders(self):
        import flash_frames
        self.assertEqual(cp.RECORDED_MORE, 2 * flash_frames.STRIP)


class Follow(unittest.TestCase):
    def test_a_picture_of_azahar_finds_that_of_flash(self):
        at_ours = {0: 10, 100: 112, 200: 205}
        self.assertEqual(cp.nearest(at_ours, 110), 100)
        self.assertEqual(cp.nearest(at_ours, 205), 200)
        self.assertIsNone(cp.nearest(at_ours, 150))
        self.assertIsNone(cp.nearest({}, 1))

    def test_the_stage_on_the_top_screen(self):
        from PIL import Image
        stage = Image.new("RGB", (720, 480), (200, 100, 50))  # 360x240 of 400x240: 20 black on both sides
        seen = cp.on_top(stage)
        self.assertEqual(seen.size, (200, 120))
        self.assertEqual([seen.getpixel((x, 60)) for x in (5, 15, 185, 195)], [(0, 0, 0), (200, 100, 50), (200, 100, 50), (0, 0, 0)])

    def test_frames_left_out_are_followed(self):
        import numpy as np
        rng = np.random.default_rng(1)
        film = {k: rng.integers(0, 255, (48, 64, 3)).astype(np.int16) for k in range(1500)}
        for k in range(400, 480):
            film[k] = np.zeros((48, 64, 3), dtype=np.int16)  # (black: like many frames)
        left_out = lambda n: 0 if n < 250 else 40 if n < 600 else 130  # noqa: E731
        theirs = {n: film[n + 7 + left_out(n)] for n in range(100, 1101, 100)}
        found = cp.follow(theirs, film, 7)
        for n in theirs:
            if n + 7 + left_out(n) in range(400, 480):
                self.assertIn(found[n], range(400, 480))
            else:
                self.assertEqual(found[n], n + 7 + left_out(n))

    def test_a_late_flash_and_a_wrong_picture(self):
        import numpy as np
        rng = np.random.default_rng(2)
        film = {k: rng.integers(0, 255, (48, 64, 3)).astype(np.int16) for k in range(1500)}
        late = lambda n: 0 if n < 250 else 60 if n < 700 else 130  # noqa: E731
        theirs = {n: film[n + 7 - late(n)] for n in range(100, 1101, 100)}
        theirs[500] = rng.integers(0, 255, (48, 64, 3)).astype(np.int16)  # (drawn wrong by us: like none)
        found = cp.follow(theirs, film, 7)
        self.assertEqual(found, {n: n + 7 - late(n) for n in theirs})


class FilmFolder(unittest.TestCase):
    def test_a_stopped_comparison_leaves_none_of_our_pictures(self):
        """every frame of ours is drawn for it: a run that was stopped left 5.5 GB (2027-01-01)"""
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp) / "tmp" / "film_game"

            def stopped(*_a):
                folder.mkdir(parents=True)
                (folder / "frame_00000_stage.png").write_bytes(b"x")
                raise KeyboardInterrupt
            with mock.patch.object(cp, "OUT", Path(tmp)), mock.patch.object(cp, "compare_film", stopped):
                with self.assertRaises(KeyboardInterrupt):
                    cp.cmd_film(Path("game"), None, None, None, [])
            self.assertFalse(folder.exists())


if __name__ == "__main__":
    unittest.main()
