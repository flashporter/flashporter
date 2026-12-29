"""Small anonymized examples of the 24 recovered historic measurements in §4.1.1."""
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import frame_trace


# Probe, observation point, example, reported quantity, value, missing evidence.
# FP_PROBE was a C macro producing "times" records.
CASES = [
    ("P01", "end of game tick", "GAMECOST 8 49 ms ; parts ms: start 0 avm1 0 enterFrame 1 stage 48 after 0; files 1 in 1 ms", "game_us", 49000, "nesting"),
    ("P01", "timed functions", "times 8 gap 67: Embed_readAhead=1.3", "gap_us", 67000, "parent"),
    ("P02", "prediction", "req 8 img 74 488010", "queue_bytes", 488010, "acceptance"),
    ("P02", "urgent request", "now 9 img 188 1580407", "queue_count", 188, "first_use"),
    ("P02", "ready poll", "ready 8 img 31/39 241360", "queue_index", 31, "handoff"),
    ("P02", "bitmap request", "embeded 8 img", "frame", 8, "residency"),
    ("P02", "cache state", "focus 8 img 0 0 0 0 0", "frame", 8, "generation"),
    ("P03", "file operation", "FILECOST f8 19353us 236x201 img", "elapsed_us", 19353, "source"),
    ("P03", "nested restore", "texcost 8 img 538x109 #9 0 1 0 bits 1 KB 128 ms 5.19 read 1.94", "read_us", 1940, "storage"),
    ("P04", "texture transfer", "TEXCOST frame8 rendered7 7189us 108KB 349x280 img ptr0 pal4 sparse1 half0 tight1 pushed0 fmt8", "elapsed_us", 7189, "dirty_bounds"),
    ("P04", "bitmap upload", "texcost 8 img 349x280 #2 0 1 0 bits 2 KB 108 ms 13.27 read 0.00", "elapsed_us", 13270, "submission"),
    ("P04", "transfer path", "costnow 8 img 349x280 ST P 108 KB 6.98 ms", "elapsed_us", 6980, "generation"),
    ("P04", "partial update", "box 8 img 11 8 376 311 form 0 first 1 patch 0", "patch", 0, "byte_count"),
    ("P05", "scaled upload", "HALFCOST frame8 rendered7 6889us 128KB 427x341 img px0 pal3 half1 form0", "elapsed_us", 6889, "screen_scale"),
    ("P05", "scale and restore", "halftrace 8 img 427x341 #5 0 fold 1 away 0 KB 128 ms 7.44 read 0.00", "fold", 1, "grid"),
    ("P05", "scale decision", "hcost 8 img 427x341 fold 1 ms 6.91", "elapsed_us", 6910, "rejection"),
    ("P05", "display transform", "FOLD 8 img 0.51 0 0 0.84 scale 1.00000000 shown 0.50000000", "shown_scale", 0.5, "cells"),
    ("P06", "filter", "ftype 8 4 185x185 blur 6.9 6.9 q 2", "quality", 2, "pass_cost"),
    ("P06", "shadow options", "flag 8 4 inner 0 ko 1 hide 0 surf 1", "knockout", 1, "backend"),
    ("P06", "draw type", "focus 8 smooth 123 123 60 0 0", "width", 123, "mask"),
    ("P07", "allocator recovery", "times 8 gap 68: target_shift=4.6 vram_make_room=11.4", "vram_make_room_us", 11400, "bank"),
    ("P07", "stopped heap scan", "root path to a live BitmapData (only globals followed; the stack is not):", "stack_scanned", False, "stack_roots"),
    ("P08", "sound load", "media load 0.74 sound", "elapsed_us", 740, "lock_wait"),
    ("P08", "play call", "media play 19.84 0", "elapsed_us", 19840, "audible_time"),
]


class ProbeHistory(unittest.TestCase):
    def test_recovered_examples(self):
        labels = set()
        for probe, trigger, line, quantity, value, missing in CASES:
            with self.subTest(probe=probe, trigger=trigger):
                row = frame_trace.legacy(line)
                labels.add(row["label"])
                self.assertEqual(row[quantity], value)
                self.assertNotIn(missing, row)
                self.assertFalse(row["complete"])
        self.assertEqual(len(labels), 21)
        self.assertEqual(len(CASES), 24)

    def test_unknown_and_truncated_lines(self):
        for text in ("", "TEXCOST 3", "time 5", "texcost frame3 rendered1 555us",
                     "ready 0 x", "unknown", "TEXCOST 1 image KB 5 ms 1.00 read 0"):
            self.assertIsNone(frame_trace.legacy(text))
