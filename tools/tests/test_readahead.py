"""Exercise the actual 3DS queue with host pthreads and controlled decoding."""
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
import frame_trace


class ReadAhead(unittest.TestCase):
    def test_worker_ownership_and_handoff(self):
        cc = shutil.which("gcc") or shutil.which("cc")
        if not cc:
            self.skipTest("requires a C11 compiler with pthreads")
        fixture = Path(__file__).with_name("readahead")
        with tempfile.TemporaryDirectory() as name:
            tmp = Path(name)
            exe = tmp / ("reader.exe" if os.name == "nt" else "reader")
            subprocess.run([cc, "-std=gnu11", "-O2", "-DPORT_FRAME_TRACE", "-pthread",
                            "-I", str(fixture), "-I", str(ROOT), "-I", str(ROOT / "vendor"), str(fixture / "worker.c"),
                            "-o", str(exe)], check=True)
            for letter in "abc":
                (tmp / (letter + ".argb")).write_bytes(b"bytes")
            subprocess.run([str(exe)], cwd=tmp, timeout=10, check=True)
            peak = frame_trace.read(tmp / "peak.bin")
            self.assertFalse(peak["issues"])
            self.assertEqual((peak["header"]["mask"], peak["header"]["capacity"]), (8, 512))
            self.assertEqual([(s["name"], s["frame"], s["inclusive_us"]) for s in peak["spans"]],
                             [("flash_frame", 7801, 303), ("stage", 7801, 301)])
            self.assertTrue(frame_trace.read(tmp / "gap.bin")["issues"])
            overflow = frame_trace.read(tmp / "overflow.bin")
            self.assertTrue(overflow["issues"])
            self.assertEqual(overflow["header"]["lost"], 10)
            self.assertNotIn("peak_game", overflow)
            self.assertTrue(frame_trace.compare(peak, peak)["issues"])
            sparse = frame_trace.read(tmp / "recovery.bin")
            self.assertFalse(sparse["issues"])
            self.assertEqual(sparse["header"]["mask"], 2)
            self.assertEqual([s["frame"] for s in sparse["spans"]], [10, 7401, 7401, 14700])
            self.assertTrue(frame_trace.compare(sparse, sparse)["issues"])
            main = frame_trace.read(tmp / "main.bin")
            worker = frame_trace.read(tmp / "worker.bin")
            report = frame_trace.join_worker(main, worker)
            self.assertFalse(report["issues"])
            self.assertEqual([w["request"] for w in report["waits"]], [2])
            self.assertEqual([(s["result"], s["unpack_reason"], s["wanted_bytes"]) for s in worker["spans"]
                              if s["name"] == "unpack"], [("failed", "no_room", 262152)] * 3)
            self.assertGreater(report["waits"][0]["wait_us"], 0)
            def events(kind):
                return [s for s in main["spans"] if s["name"] == kind]
            self.assertEqual([s["state"] for s in events("delivery")],
                             ["ready", "ready", "absent", "failed"])
            self.assertEqual([(s["request"], s["reason"]) for s in events("discard")],
                             [(2, "age"), (3, "forget")])
            self.assertEqual([s["request"] for s in events("renew")], [2])
            self.assertEqual([(s["request"], s["result"]) for s in events("offer")], [(1, "failed")])
            keys = [s["path_tag"] for s in events("request")]
            self.assertEqual(len(set(keys)), 4)
            self.assertEqual([s["path_tag"] for s in events("delivery")], keys)
            self.assertEqual(events("offer")[0]["path_tag"], keys[0])
            self.assertEqual([(s["request"], s["result"]) for s in worker["spans"]
                              if s["name"] == "worker"],
                             [(1, "ok"), (2, "ok"), (3, "cancelled"), (4, "failed")])
