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

HEADER = ("Canabalt (translated Flixel); built Dec 16 2026 10:00:00; new3ds=1; ndspInit 0x00000000 (0 = sound ok); autotest=%d\n"
          "document Canabalt, stage 480x160, 30 fps, drawing on the GPU\n"
          "startup 812 ms, free memory 40000 KB (heap 30000 KB, linear heap 24576 KB of which free 20000 KB, application region 124000 KB)\n")


def window(frame, state, fps, game, gpu, free=40000, lowest=18000, new=False):
    return ("in %s%s\n"
            "frames %d  flash fps %.1f (of 30)  screen fps 60.0  game avg %.1f ms max %d  render+upload avg 0.0 ms  "
            "gpu play avg %.1f ms  commands 120 (pieces 3, lower kept 0)  free %d KB (linear 19000 KB, lowest %d KB)  "
            "gc runs 2 last 4 ms  minor 10 last 1 ms (kept 12 KB, freed 300 KB)\n"
            "   gpu play ms/screen frame: prepare 0.1 wait 10.0 render 2.0\n") % (
        "new " if new else "", state, frame, fps, game, int(game * 3), gpu, free, lowest)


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
                     'slowLines < 20', 'slowLines = 0;'):
            self.assertIn(part, c, part)


class SummaryTest(unittest.TestCase):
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

    def test_twenty_slow_lines_is_the_cap(self):
        s = runtime_log.summary(runtime_log.parse(make_log(slows=[slow(i, 40, 0, 30, 5) for i in range(20)], tail=end(100, 57, 90))))
        self.assertTrue(any("1 window(s) got the 20 slow frame lines" in n for n in s["notes"]))

    def test_the_cap_is_twenty_lines_a_window(self):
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
