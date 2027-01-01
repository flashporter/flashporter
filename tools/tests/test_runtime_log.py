#!/usr/bin/env python3
"""Tests of tools/runtime_log.py: reading a 3DS runtime.log and comparing two by the same frames.

    python -m unittest discover tools/tests

The lines below follow the fprintf formats of platform/flash/main_3ds.c (header, document, startup, "in", "frames",
"slow frame", the end line); when those change, change these too.
"""
import io
import json
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import runtime_log  # noqa: E402

HEADER = ("Canabalt (FlashPorter); built Dec 16 2026 10:00:00; new3ds=1; ndspInit 0x00000000 (0 = sound ok); autotest=%d\n"
          "document Canabalt, stage 480x160, 30 fps, drawing on the GPU\n"
          "startup 812 ms, free memory 40000 KB (heap 30000 KB, linear heap 24576 KB of which free 20000 KB, application region 124000 KB)\n")


def window(frame, state, fps, game, gpu, free=40000, lowest=18000, new=False):
    return ("in %s%s\n"
            "frames %d  flash fps %.1f (of 30)  screen fps 60.0  game avg %.1f ms max %d  render+upload avg 0.0 ms  "
            "gpu play avg %.1f ms  commands 120 (pieces 3, lower kept 0)  free %d KB (linear 19000 KB, lowest %d KB)  "
            "gc runs 2 last 4 ms  minor 10 last 1 ms (kept 12 KB, freed 300 KB)\n"
            "   gpu play ms/screen frame: prepare 0.1 wait 10.0 render 2.0\n") % (
        "new " if new else "", state, frame, fps, game, int(game * 3), gpu, free, lowest)


class Header(unittest.TestCase):
    def test_the_first_line_of_a_new_and_of_an_old_log(self):
        """until 2026-12-31 every game called itself "translated Flixel", also those without Flixel: the kept logs still do"""
        old = HEADER.replace("(FlashPorter)", "(translated Flixel)")
        for text in (HEADER, old):
            self.assertEqual(runtime_log.HEADER.match((text % 1).splitlines()[0])["title"], "Canabalt")


class FrameIntervals(unittest.TestCase):
    lines = ("   flash intervals from 0 ms: 0 40 99 100\n"
             "   flash intervals from 4 ms: 210 40 120\n")

    def test_intervals_cover_late_stalls_and_cross_block_runs(self):
        capped = "   slow frame 1: 40 ms; safe point 1, game 4, gpu play 35 ms\n" * 20
        log = runtime_log.parse(capped + self.lines)
        p = runtime_log.summary(log)["intervals"]
        self.assertEqual((p["count"], p["at_least_100"], p["at_least_200"]), (6, 3, 1))
        self.assertEqual((p["peak_ms"], p["peak_frame"], p["longest_run"]), (210, 4, 2))
        self.assertFalse(runtime_log.gap_issues(log, 6, 211))
        self.assertTrue(runtime_log.gap_issues(log, 6, 210))

    def test_missing_intervals_cannot_pass_as_smooth(self):
        for text in ("", self.lines * 2, self.lines.replace("from 4", "from 5"),
                     self.lines.replace("210", "0"), self.lines.replace("120", ""),
                     self.lines.replace("40 99", "40 x"), self.lines.replace("from 0", "from 1")):
            with self.subTest(text=text):
                self.assertTrue(runtime_log.gap_issues(runtime_log.parse(text), 6, 1000))
        self.assertIsNone(runtime_log.summary(runtime_log.parse(""))["intervals"])

    def test_interrupted_gap_breaks_a_run(self):
        log = runtime_log.parse(self.lines.replace("210", "0"))
        p = runtime_log.summary(log)["intervals"]
        self.assertEqual((p["excluded"], p["count"], p["longest_run"]), (1, 5, 1))


class PeakGuard(unittest.TestCase):
    @staticmethod
    def sample(frame=60, state="Film", over=1, peak=14, total=160, game=3):
        return window(frame, state, 25, game, 16) + (
            "   render budget: %d of 60 over 8 ms, total %.2f ms max %.2f ms\n" % (over, total, peak))

    def test_absolute_budget_is_independent_of_averages(self):
        first = self.sample(over=0, peak=8, game=2).replace("of 60", "of 59")
        end = self.sample(120, over=0, peak=8, game=2)
        self.assertEqual(runtime_log.budget_issues(runtime_log.parse(first + end), 120), [])
        for bad in ("", first, first * 2, first + end.replace("of 60", "of 59"),
                    first + end.replace("max 8.00", "max 8.01"), first + end.replace("0 of", "1 of"),
                    first + end.replace("max 6 ", "max 9 "), first + end.replace("120 ", "180 ", 1)):
            with self.subTest(log=bad):
                self.assertTrue(runtime_log.budget_issues(runtime_log.parse(bad), 120))

    def test_absolute_budget_command(self):
        import contextlib
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "runtime.log"
            args = ["summary", str(path), "--check-8ms", "60", "--json"]
            for peak, expected in ((8, 0), (9, 1)):
                path.write_text(self.sample(over=0, peak=peak, game=2).replace("of 60", "of 59"))
                with contextlib.redirect_stdout(io.StringIO()) as text:
                    self.assertEqual(runtime_log.main(args), expected)
                self.assertEqual(bool(json.loads(text.getvalue())["budget_issues"]), bool(expected))

    def test_peak_frames_are_independent_and_optional(self):
        first = self.sample().rstrip() + " at draw frame 11 upload 345 KB commands 102, game frame 37\n"
        log = runtime_log.parse(first + self.sample(120))
        self.assertEqual(log["windows"][0].get("draw_frame"), 11)
        self.assertEqual(log["windows"][0]["game_frame"], 37)
        self.assertEqual(log["windows"][0]["peak_upload_kb"], 345)
        self.assertEqual(log["windows"][0]["peak_commands"], 102)
        self.assertNotIn("draw_frame", log["windows"][1])
        self.assertEqual(log["draws"][0], log["draws"][1])

    def test_peak_gate_catches_submission_stalls_and_partial_logs(self):
        def sample(times):
            values = [0, *times]
            lines = ("   flash intervals from %d ms: %s\n" % (i, " ".join(map(str, values[i:i + 60])))
                     for i in range(0, len(values), 60))
            return runtime_log.parse(self.sample() + "".join(lines))
        baseline = sample([300, 40, 100] + [40] * 57)
        self.assertFalse(runtime_log.peak_issues(baseline, baseline))
        for times, label in (([301, 40, 100], "peak_ms"), ([250, 40, 220], "at_least_200"),
                             ([250, 100, 40], "longest_run"), ([210, 120, 120], "at_least_100"),
                             ([210, 0, 120], "coverage")):
            issues = runtime_log.peak_issues(baseline, sample(times + [40] * 57))
            self.assertIn(label, " ".join(issues))
        for missing in (runtime_log.parse(self.sample()), sample([40] * 59)):
            self.assertTrue(runtime_log.peak_issues(baseline, missing))
            self.assertTrue(runtime_log.peak_issues(missing, baseline))

    def test_faster_mean_cannot_hide_a_worse_peak(self):
        before = runtime_log.parse(self.sample())
        after = runtime_log.parse(self.sample(over=3, peak=25, total=120, game=4))
        issues = runtime_log.peak_issues(before, after)
        for metric in ("game_max", "render_max", "over_8ms"):
            self.assertTrue(any(metric in msg for msg in issues), issues)

    def test_another_scene_cannot_hide_a_new_stall(self):
        before = runtime_log.parse(self.sample(peak=50) + self.sample(120))
        after = runtime_log.parse(self.sample(peak=30) + self.sample(120, peak=15))
        self.assertIn("120", " ".join(runtime_log.peak_issues(before, after)))
        self.assertEqual([], runtime_log.peak_issues(after, after))

    def test_incomplete_and_unmatched_samples_fail_closed(self):
        raw = self.sample()
        old = runtime_log.parse(raw)
        for other in ("", window(60, "Film", 25, 3, 16), self.sample(120), self.sample(state="Other"),
                      raw.replace("of 60 over", "of 59 over"), raw + raw, raw + "LINEAR MEMORY FULL: 1 KB\n"):
            self.assertTrue(runtime_log.peak_issues(old, runtime_log.parse(other)), other)

    def test_new_spills_and_fallbacks_cannot_pass_on_better_timings(self):
        raw = self.sample()
        for message in ("no room for a block: 32 pictures the program made went to the card (not: 8 in work)",
                        "GPU: a 720x576 bitmap (13) is drawn on the CPU again (no GPU surface could be made)",
                        "GPU: no video memory for a 256x256 canvas"):
            before = runtime_log.parse(raw)
            after = runtime_log.parse(self.sample(peak=11) + message + "\n")
            self.assertTrue(runtime_log.peak_issues(before, after), message)
            self.assertEqual(runtime_log.peak_issues(after, after), [])

    def test_cli_rejects_regression_only_on_request(self):
        import contextlib
        with tempfile.TemporaryDirectory() as root, contextlib.redirect_stdout(io.StringIO()):
            paths = [Path(root) / name for name in ("old", "new")]
            for path, peak in zip(paths, (10, 40)):
                path.write_text(self.sample(peak=peak))
            args = ["compare", *map(str, paths), "--json"]
            self.assertEqual(runtime_log.main(args), 0)
            self.assertEqual(runtime_log.main(args + ["--check-peaks"]), 1)


def slow(frame, ms, safe, game, gpu):
    return ("   slow frame %d: %d ms; safe point %d, game %d, gpu play %d ms; 120 commands; upload 4 KB; made 30 KB; PlayState\n"
            % (frame, ms, safe, game, gpu))


def end(frame, count, longest):
    return "the game was left at frame %d: %d frames of 34 ms or more, the longest %d ms\n" % (frame, count, longest)


def make_log(autotest=1, windows=(), slows=(), tail=""):
    return HEADER % autotest + "".join(slows) + "".join(windows) + tail


class ParseTest(unittest.TestCase):
    def test_header_windows_slow_end(self):
        text = make_log(windows=[window(60, "MenuState", 59.8, 2.0, 15.0, new=True), window(120, "PlayState", 31.0, 20.5, 12.0, new=True),
                                 window(180, "PlayState", 29.5, 22.5, 13.0)],
                        slows=[slow(130, 45, 1, 38, 6)], tail=end(200, 3, 51) + "CRASH type 2 at pc 00100000 lr 00100004 sp 0ffffff0, address 00000000 (fsr 00000005)\n")
        log = runtime_log.parse(text)
        self.assertEqual(log["title"], "Canabalt")
        self.assertEqual((log["autotest"], log["new3ds"], log["target_fps"], log["drawing_on"], log["startup_ms"]), (1, 1, 30.0, "GPU", 812))
        self.assertEqual([w["state"] for w in log["windows"]], ["MenuState", "PlayState", "PlayState"])  # "new " dropped
        self.assertEqual(log["windows"][1]["game_avg"], 20.5)
        self.assertEqual(log["windows"][2]["linear_lowest_kb"], 18000)
        self.assertEqual(log["slow"], [{"frame": 130, "ms": 45, "safe": 1, "game": 38, "gpu": 6}])
        self.assertEqual(log["end"], {"frame": 200, "slow": 3, "longest_ms": 51})
        self.assertEqual(len(log["problems"]), 1)
        self.assertTrue(log["problems"][0].startswith("CRASH"))
        self.assertEqual(runtime_log.window_size(log), 60)

    def test_the_real_format_strings_still_match(self):
        """the formats this tool reads, as main_3ds.c writes them: a changed line there must fail here"""
        src = (Path(__file__).resolve().parents[2] / "platform/flash/main_3ds.c")
        if not src.exists():
            self.skipTest("no platform/flash/main_3ds.c")
        c = src.read_text(encoding="utf-8", errors="replace")
        for part in ('"in %s\\n"', '"frames %lu  flash fps %.1f (of %.0f)  screen fps %.1f  game avg %.1f ms max %llu  render+upload avg %.1f ms  gpu play avg %.1f ms',
                     'free %lu KB (linear %lu KB, lowest %lu KB)', '"   slow frame %lu: %llu ms; safe point %llu, game %llu, gpu play %llu ms;',
                     '"the game was left at frame %lu: %lu frames of 34 ms or more, the longest %lu ms\\n"',
                     '"document %s, stage %dx%d, %.0f fps, drawing on the %s\\n"', 'new3ds=%d; ndspInit 0x%08lX (0 = sound ok)%s; autotest=%d\\n"',
                     'FramePace_detail(took, slowLines)', 'slowLines = 0;'):
            self.assertIn(part, c, part)
        policy = (src.parents[1] / "common/framepace.h").read_text(encoding="utf-8")
        self.assertIn("workMs >= 100 || (workMs >= 34 && lines < 20)", policy)


class SummaryTest(unittest.TestCase):
    def test_draw_budget_counts_new_frames_only(self):
        first = window(60, "Film", 25, 1, 16) + "   render budget: 1 of 59 over 8 ms, total 118.00 ms max 31.25 ms\n"
        last = window(120, "Film", 25, 1, 16) + "   render budget: 2 of 60 over 8 ms, total 120.00 ms max 10.00 ms\n"
        result = runtime_log.summary(runtime_log.parse(first + last))
        self.assertEqual(result["draw_budget"], {"frames": 119, "over_8ms": 3, "mean_ms": 2.0, "max_ms": 31.25})
        self.assertIsNone(runtime_log.summary(runtime_log.parse(window(60, "Film", 25, 1, 16)))["draw_budget"])
        output = io.StringIO()
        runtime_log.print_summary(result, output)
        self.assertIn("3 of 119 over 8 ms", output.getvalue())

    def test_by_state_and_slow_parts(self):
        text = make_log(windows=[window(60, "MenuState", 60.0, 2.0, 15.0), window(120, "PlayState", 30.0, 20.0, 12.0, free=38000),
                                 window(180, "PlayState", 28.0, 24.0, 14.0, free=36000, lowest=17000)],
                        slows=[slow(100, 50, 0, 40, 10), slow(101, 40, 1, 30, 9), slow(150, 60, 2, 8, 50), slow(160, 40, 15, 13, 12)],
                        tail=end(200, 4, 60))
        s = runtime_log.summary(runtime_log.parse(text))
        play = s["states"]["PlayState"]
        self.assertEqual((play["windows"], play["first_frame"], play["last_frame"]), (2, 120, 180))
        self.assertEqual((play["flash_fps_mean"], play["flash_fps_min"], play["game_avg_mean"]), (29.0, 28.0, 22.0))
        self.assertEqual((play["free_kb_min"], play["linear_lowest_kb"]), (36000, 17000))
        self.assertEqual(s["slow_largest_part"], {"safe point": 0, "game": 2, "gpu play": 1})
        self.assertEqual(s["slow_mixed"], 1)  # 15 of 40 ms: no part was half
        self.assertEqual(s["slowest"][0]["frame"], 150)
        self.assertTrue(any("PF-01" in n for n in s["notes"]))  # autotest=1

    def test_notes_for_a_person_play_without_end(self):
        s = runtime_log.summary(runtime_log.parse(make_log(autotest=0, windows=[window(600, "PlayState", 30.0, 10.0, 20.0)])))
        self.assertFalse(any("PF-01" in n for n in s["notes"]))
        self.assertTrue(any("no end line" in n for n in s["notes"]))

    def test_quota_keeps_long_frames_and_reports_only_known_loss(self):
        lines = [slow(i, 40, 0, 30, 5) for i in range(3, 23)] + [slow(23, 100, 0, 95, 5)]
        for tail, missing in [(end(60, 21, 100), False), (end(60, 22, 100), True),
                              (end(60, 22, 100)[:26], False)]:
            with self.subTest(tail=tail):
                log = runtime_log.parse(make_log(slows=lines, tail=tail))
                self.assertEqual(log["slow"][-1]["ms"], 100)
                report = runtime_log.summary(log)
                self.assertEqual(report["slow_lines"], 21)
                notes = " ".join(report["notes"])
                self.assertIn("34-99 ms", notes)
                self.assertIn("100 ms", notes)
                self.assertEqual("1 more slow frame(s)" in notes, missing)
                self.assertEqual("no end line" in notes, log["end"] is None)

    def test_twenty_slow_lines_reach_the_detail_quota(self):
        s = runtime_log.summary(runtime_log.parse(make_log(slows=[slow(i, 40, 0, 30, 5) for i in range(20)], tail=end(100, 57, 90))))
        self.assertTrue(any("1 window(s) reached the 20-line detail quota" in n for n in s["notes"]))

    def test_the_quota_resets_each_window(self):
        """main_3ds.c counts the slow frame lines again in every speed window: 30 lines in 3 windows are all there"""
        windows = [window(600 * (k + 1), "PlayState", 30.0, 10.0, 20.0) for k in range(3)]
        slows = [slow(f, 40, 0, 30, 5) for k in range(3) for f in range(600 * k + 100, 600 * k + 110)]
        s = runtime_log.summary(runtime_log.parse(make_log(autotest=0, windows=windows, slows=slows, tail=end(1800, 30, 40))))
        self.assertEqual(s["slow_lines"], 30)
        self.assertEqual(s["notes"], [])  # no note of a cap
        # 20 in the second window (frames 599..1198) reach its cap
        slows = [slow(f, 40, 0, 30, 5) for f in range(599, 619)] + [slow(100, 40, 0, 30, 5)]
        log = runtime_log.parse(make_log(autotest=0, windows=windows, slows=slows, tail=end(1800, 70, 40)))
        self.assertEqual(runtime_log.capped_windows(log), [1])

    def test_printing(self):
        out = io.StringIO()
        runtime_log.print_summary(runtime_log.summary(runtime_log.parse(make_log(windows=[window(60, "PlayState", 30.0, 10.0, 20.0)],
                                                                                 slows=[slow(10, 40, 0, 30, 5)], tail=end(60, 1, 40)))), out)
        text = out.getvalue()
        self.assertIn("Canabalt", text)
        self.assertIn("PlayState", text)
        self.assertIn("left at frame 60", text)


class CompareTest(unittest.TestCase):
    def test_same_frames_same_states(self):
        a = runtime_log.parse(make_log(windows=[window(60, "MenuState", 60.0, 2.0, 15.0), window(120, "PlayState", 25.0, 30.0, 14.0),
                                                window(180, "PlayState", 24.0, 32.0, 15.0)], tail=end(200, 9, 80)))
        b = runtime_log.parse(make_log(windows=[window(60, "MenuState", 60.0, 2.0, 15.0), window(120, "PlayState", 30.0, 20.0, 12.0),
                                                window(180, "PlayState", 30.0, 22.0, 13.0, free=39000), window(240, "PlayState", 30.0, 22.0, 13.0)],
                                       tail=end(260, 2, 45)))
        c = runtime_log.compare(a, b)
        self.assertEqual(c["compared"], 3)
        self.assertEqual(c["only_after"], [240])
        self.assertEqual(c["windows"][1]["game_avg_delta"], -10.0)
        self.assertEqual(c["totals"]["game_avg"], {"before": 21.33, "after": 14.67, "delta": -6.66})
        self.assertEqual(c["totals"]["free_kb_min"]["delta"], -1000)
        self.assertEqual((c["slow_before"]["slow"], c["slow_after"]["slow"]), (9, 2))
        self.assertEqual(c["notes"], [])
        self.assertEqual(a["built"], "Dec 16 2026 10:00:00")

    def test_another_state_at_the_same_frame_is_left_out(self):
        a = runtime_log.parse(make_log(windows=[window(60, "MenuState", 60.0, 2.0, 15.0), window(120, "MenuState", 60.0, 2.0, 15.0)]))
        b = runtime_log.parse(make_log(windows=[window(60, "MenuState", 60.0, 2.0, 15.0), window(120, "PlayState", 30.0, 20.0, 12.0)]))
        c = runtime_log.compare(a, b)
        self.assertEqual(c["compared"], 1)
        self.assertFalse(c["windows"][1]["same_state"])
        self.assertEqual(c["totals"]["game_avg"]["delta"], 0.0)
        self.assertTrue(any("another state" in n for n in c["notes"]))

    def test_different_runs_are_named(self):
        a = runtime_log.parse(make_log(autotest=1, windows=[window(60, "PlayState", 60.0, 2.0, 15.0), window(120, "PlayState", 60.0, 2.0, 15.0)]))
        b = runtime_log.parse(make_log(autotest=0, windows=[window(600, "PlayState", 30.0, 2.0, 15.0), window(1200, "PlayState", 30.0, 2.0, 15.0)]))
        c = runtime_log.compare(a, b)
        self.assertEqual(c["compared"], 0)
        self.assertTrue(any("autotest 1 against 0" in n for n in c["notes"]))
        self.assertTrue(any("60 against every 600" in n for n in c["notes"]))
        self.assertTrue(any("nothing to compare" in n for n in c["notes"]))
        out = io.StringIO()
        runtime_log.print_compare(c, out)  # prints with nothing compared too
        self.assertIn("0 window(s)", out.getvalue())


class CommandLineTest(unittest.TestCase):
    def test_json_from_files(self):
        with tempfile.TemporaryDirectory() as tmp:
            p, q = Path(tmp) / "a.log", Path(tmp) / "b.log"
            p.write_text(make_log(windows=[window(60, "PlayState", 30.0, 10.0, 20.0)]), encoding="utf-8")
            q.write_text(make_log(windows=[window(60, "PlayState", 30.0, 8.0, 20.0)]), encoding="utf-8")
            old = sys.stdout
            sys.stdout = io.StringIO()
            try:
                runtime_log.main(["compare", str(p), str(q), "--json"])
                data = json.loads(sys.stdout.getvalue())
            finally:
                sys.stdout = old
            self.assertEqual(data["totals"]["game_avg"]["delta"], -2.0)
            with self.assertRaises(SystemExit):
                runtime_log.main(["summary", str(Path(tmp) / "missing.log")])


if __name__ == "__main__":
    unittest.main()
