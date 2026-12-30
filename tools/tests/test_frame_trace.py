"""Decoder contract independent of the C producer. All times are synthetic."""
import io
import struct
import sys
import tempfile
import unittest
import zlib
from contextlib import redirect_stdout
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import runtime_log


def record(seq, us, kind, op=None, parent=0, detail=0, size=0, req=0, frame=12):
    return struct.pack("<Q10I", us, seq, frame, 13, seq if op is None else op, parent, req, 1 if req else 0, kind, size, detail)


def capture(*records, lost=0, cap=8, mask=0, build=123, inp=456, producer=0, backend=1, session=0):
    header = struct.pack("<4s19I", b"FPTR", 1, 80, 48, backend, 1000000, build, inp, 12, 13,
                         0, 0, 1, producer, mask, cap, len(records), lost, 0, session)
    payload = header + b"".join(records)
    return payload + struct.pack("<I", zlib.adler32(payload))


class FrameTrace(unittest.TestCase):
    def report(self, raw, expected=0):
        with tempfile.TemporaryDirectory() as name:
            path = Path(name) / "capture.fptr"
            path.write_bytes(raw)
            with redirect_stdout(io.StringIO()) as output:
                self.assertEqual(runtime_log.main(["trace", str(path), "--json", "--strict"]), expected)
            import json
            return json.loads(output.getvalue())

    def test_sync_collection_inside_filter(self):
        result = self.report(capture(record(1, 0, 43, detail=413), record(2, 4, 42, parent=1, detail=1),
                                     record(3, 6, 0, 2, size=45), record(4, 15, 0, 1)))
        effect, gc = result["spans"]
        self.assertEqual((effect["name"], effect["exclusive_us"], effect["site_line"]), ("filter", 13, 413))
        self.assertEqual((gc["name"], gc["finishing_mark"], gc["freed_kib"]), ("sync_collection", True, 45))

    def test_peak_requires_one_complete_game_frame(self):
        from frame_trace import decode
        self.assertTrue(decode(capture(mask=8))["issues"])
        self.assertTrue(decode(capture(record(1, 0, 1), record(2, 2, 0, 1), mask=8))["issues"])
        good = decode(capture(record(1, 0, 14), record(2, 2, 0, 1), mask=8))
        self.assertFalse(good["issues"])
        self.assertNotIn("passes", good)

    def test_nested(self):
        data = capture(record(1, 0, 1), record(2, 2000, 3, parent=1, req=35),
                       record(3, 7000, 0, 2, size=4096), record(4, 12000, 0, 1))
        for _ in range(2):
            result = self.report(data)
            stage, read = result["spans"]
            self.assertEqual((stage["inclusive_us"], stage["exclusive_us"]), (12000, 7000))
            self.assertEqual((read["request"], read["generation"], read["end_bytes"]), (35, 1, 4096))
            self.assertFalse(result["issues"])

    def test_failure_is_not_a_fragmentation_verdict(self):
        result = self.report(capture(record(1, 10, 7, req=4, size=524288),
                                     record(2, 20, 0, 1, detail=1, size=524288)))
        self.assertEqual(result["spans"][0]["result"], "failed")
        self.assertEqual(result["spans"][0]["name"], "allocation")


    def test_requested_range_and_clocks(self):
        from frame_trace import decode
        raw = capture(record(1, 0, 14), record(2, 3, 0, 1), mask=1)
        self.assertIn("missing Flash frames", " ".join(decode(raw)["issues"]))
        duplicate = capture(record(1, 0, 14), record(2, 3, 0, 1),
                            record(3, 4, 14), record(4, 10, 0, 3), mask=1)
        self.assertTrue(decode(duplicate)["issues"])

    def test_compare_pairs_logical_frames_and_excludes_parallel_work(self):
        from frame_trace import compare, decode

        def run(t, build, inp=456):
            return decode(capture(record(1, 0, 14), record(2, 1, 3, parent=1),
                                  record(3, 3, 0, 2), record(4, t, 0, 1),
                                  record(5, t + 1, 14, frame=13), record(6, t + 5, 0, 5, frame=13),
                                  mask=1, build=build, inp=inp))
        a, b = run(10, 1), run(7, 2)
        self.assertEqual(compare(a, b)["frames"][0]["delta_us"], -3)
        self.assertEqual(compare(a, b)["frames"][1]["delta_us"], 0)
        self.assertTrue(compare(a, run(10, 2, inp=999))["issues"])
        self.assertTrue(compare(a, decode(b""))["issues"])
        self.assertTrue(compare(a, decode(capture(record(1, 0, 1), record(2, 5, 0, 1))))["issues"])
        self.assertEqual(compare(a, b)["frames"][0]["before_us"], 10)

    def test_handoff_only_accounts_for_an_explicit_dependency(self):
        from frame_trace import decode, join_worker
        main = decode(capture(record(1, 0, 14), record(2, 4, 11, parent=1, req=31),
                              record(3, 10, 0, 2), record(4, 12, 0, 1),
                              record(5, 13, 14, frame=13), record(6, 14, 0, 5, frame=13),
                              backend=2, mask=1, session=7))
        def worker(sid=7, req=31):
            return decode(capture(record(1, 1, 25, req=30), record(2, 3, 0, 1),
                                  record(3, 3, 25, req=req), record(4, 9, 0, 3),
                                  producer=1, backend=2, session=sid))
        joined = join_worker(main, worker())
        self.assertFalse(joined["issues"], joined)
        self.assertEqual(len(joined["waits"]), 1)
        wait = joined["waits"][0]
        self.assertEqual((wait["request"], wait["wait_us"], wait["worker_overlap_us"]), (31, 6, 5))
        self.assertTrue(join_worker(main, worker(sid=9))["issues"])
        self.assertTrue(join_worker(main, worker(req=32))["issues"])
        self.assertTrue(join_worker(main, decode(b""))["issues"])

    def test_two_playbacks_reuse_a_voice_slot_without_losing_generation(self):
        raw = capture(record(1, 5, 30, req=9, detail=24), record(2, 6, 31, parent=1),
                      record(3, 8, 0, 2), record(4, 12, 0, 1, size=27),
                      record(5, 14, 30, req=9, detail=24), record(6, 18, 0, 5, size=51))
        play, lock, again = self.report(raw)["spans"]
        self.assertEqual((play["sound_id"], play["voice_slot"], play["voice_generation"]), (8, 3, 1))
        self.assertEqual(again["voice_generation"], 2)
        self.assertEqual(lock["name"], "media_lock")
        self.assertEqual(play["exclusive_us"], 5)
        self.assertNotIn("audible_us", play)
        self.assertNotIn("end_bytes", again)

    def test_pass_cost_is_exclusive_and_reports_unattributed_gaps(self):
        from frame_trace import decode
        raw = capture(record(1, 2, 2), record(2, 4, 0, 1),
                      record(3, 6, 14), record(4, 7, 19, parent=3),
                      record(5, 9, 21, parent=4), record(6, 12, 0, 5),
                      record(7, 15, 0, 4), record(8, 17, 0, 3),
                      record(9, 19, 4), record(10, 20, 0, 9), cap=10, backend=2)
        row, = decode(raw)["passes"]
        self.assertEqual((row["elapsed_us"], row["unattributed_us"]), (18, 4))
        self.assertEqual(row["exclusive_us"], dict(safe=2, flash_frame=3, packed_lookup=5, open=3, submit=1))
        self.assertEqual(row["through_submit_us"], 18)
        self.assertEqual(row["opens"], 1)
        self.assertIsNone(decode(capture(record(1, 0, 6), record(2, 5, 0, 1)))["passes"][0]["through_submit_us"])

    def test_image_history_precedes_the_selected_window(self):
        from frame_trace import decode
        packed, raw = decode(capture(
            record(1, 2, 19, req=111, detail=0x80000000 | (4 << 1) | 1), record(2, 3, 0, 1, size=4),
            record(3, 5, 3, req=112, detail=0x80000000), record(4, 6, 0, 3)))["spans"]
        self.assertEqual((packed["hint_state"], packed["hint_frame"], packed["detail"]), ("squeeze", 3, 1))
        self.assertEqual(packed["image_tag"], 111)
        self.assertEqual(raw["hint_state"], "unobserved")
        self.assertIsNone(raw["hint_frame"])

    def test_image_hint_identifies_the_decision_before_the_window(self):
        for index, label in enumerate(("expired", "stale_prediction", "superseded", "budget", "unavailable",
                                       "peek_failed", "cache_miss", "renewed_pending", "renewed_ready",
                                       "expired_pending", "expired_ready"), 7):
            r = self.report(capture(record(1, 0, 19, detail=0x80000000 | index << 1, req=71),
                                    record(2, 4, 0, 1, size=6)))
            self.assertEqual((r["spans"][0]["hint_state"], r["spans"][0]["hint_frame"]), (label, 5))
        old = self.report(capture(record(1, 0, 19, detail=0x8000000a, req=71), record(2, 4, 0, 1, size=6)))
        self.assertEqual(old["spans"][0]["hint_state"], "dropped")

    def test_retry_during_packing_is_not_an_extra_pause(self):
        r = self.report(capture(record(1, 0, 38, size=500), record(2, 1, 40, parent=1, detail=2),
                                record(3, 5, 39, parent=2, detail=1, size=500), record(4, 7, 0, 3, size=500),
                                record(5, 8, 0, 2), record(6, 10, 0, 1, size=500)))
        path, = r["recovery_paths"]
        self.assertEqual(path["cost_us"], {"heap_recovery": 3, "pack_urgent": 5, "heap_retry": 2})
        self.assertEqual((path["batch_fit"], path["failed_retries"]), (True, 0))

    def test_recursive_recovery_does_not_credit_parent(self):
        r = self.report(capture(record(1, 0, 38, size=500), record(2, 1, 38, parent=1, size=30),
                                record(3, 2, 39, parent=2, detail=1, size=30), record(4, 3, 0, 3, size=30),
                                record(5, 4, 0, 2, size=30), record(6, 5, 0, 1, detail=1)))
        outer, inner = r["recovery_paths"]
        self.assertFalse(outer["batch_fit"])
        self.assertTrue(inner["batch_fit"])
        self.assertEqual(outer["cost_us"], {"heap_recovery": 2, "nested_recovery": 3})

    def test_recovery_tracks_failed_retry_then_fitting_retry(self):
        from frame_trace import decode
        r = decode(capture(record(1, 5, 38, size=262144), record(2, 6, 39, parent=1, size=262144),
                           record(3, 7, 0, 2, detail=1), record(4, 8, 40, parent=1, detail=2),
                           record(5, 17, 0, 4), record(6, 19, 39, parent=1, size=262144),
                           record(7, 20, 0, 6), record(8, 21, 0, 1)))
        self.assertFalse(r["issues"])
        recovery, first, action, second = r["spans"]
        self.assertEqual((recovery["name"], recovery["exclusive_us"]), ("heap_recovery", 5))
        self.assertEqual((first["name"], first["result"], second["result"]), ("heap_retry", "failed", "ok"))
        self.assertEqual((action["name"], action["action"]), ("reclaim", "pack_urgent"))

    def test_clock_inversion_preserves_identity_but_rejects_overlap(self):
        from frame_trace import decode, join_worker
        main = decode(capture(record(1, 900, 11, req=23), record(2, 1909, 0, 1),
                              backend=2, session=8))
        worker = decode(capture(record(1, 200, 25, req=23), record(2, 564, 0, 1),
                                producer=1, backend=2, session=8))
        joined = join_worker(main, worker)
        self.assertIn("336 us", " ".join(joined["issues"]))
        self.assertEqual(joined["waits"], [])
        self.assertEqual(joined["clock_conflicts"], [dict(frame=12, request=23, generation=1,
                         worker_id=1, wait_us=1009, outside_us=-336)])

    def test_correlate_image_without_guessing_from_time_or_similar_tags(self):
        from frame_trace import link_images
        from unittest.mock import patch
        raw = capture(record(1, 2, 19, req=350111922, detail=0x80000004),
                      record(2, 8, 28, parent=1, req=234, detail=1), record(3, 9, 0, 2, size=12, detail=1),
                      record(4, 10, 21, parent=1), record(5, 20, 0, 4, size=12),
                      record(6, 24, 0, 1, size=5))
        with tempfile.TemporaryDirectory() as tmp:
            assets = Path(tmp)
            (assets / "_swf").mkdir()
            f = assets / "_swf/1974_1.argb"
            f.write_bytes(b"abc")
            row, = link_images(self.report(raw), assets)["image_reads"]
            self.assertEqual((row["asset"], row["last_hint_frame"], row["delivery"], row["opens"]),
                             ("_swf/1974_1.argb", 4, "queued", 1))
            self.assertEqual(row["request"], 234)
            self.assertEqual(row["lookup_us"], 22)
            (assets / "second.argb").touch()
            with patch("frame_trace.image_tag", return_value=350111922):
                ambiguous = link_images(self.report(raw), assets)
                self.assertIsNone(ambiguous["image_reads"][0]["asset"])
                self.assertIn("ambiguous", " ".join(ambiguous["issues"]))

    def test_cancel(self):
        result = self.report(capture(record(1, 10, 3), record(2, 20, 0, 1, detail=2)))
        self.assertEqual(result["spans"][0]["result"], "cancelled")

    def test_bad_or_incomplete_data(self):
        good = capture(record(1, 0, 1), record(2, 10, 0, 1))
        for raw in [b"", b"runtime.log", good[:-1], good + b"x", good[:82]+b"z"+good[83:],
                    capture(), capture(record(1, 0, 1)), capture(record(1, 0, 0, 9)),
                    capture(record(2, 0, 1), record(3, 1, 0, 2), lost=1, cap=2),
                    capture(record(1, 0, 500), record(2, 1, 0, 1)),
                    capture(record(1, 0, 1), record(3, 2, 0, 1)),
                    capture(record(1, 0, 1, parent=7), record(2, 1, 0, 1)),
                    capture(record(1, 10, 1), record(2, 9, 0, 1)),
                    capture(record(1, 0, 1), record(2, 1, 3, parent=1), record(3, 2, 0, 1), record(4, 3, 0, 2))]:
            with self.subTest(size=len(raw)):
                self.assertTrue(self.report(raw, 1)["issues"])
