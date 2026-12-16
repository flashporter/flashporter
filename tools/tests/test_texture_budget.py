#!/usr/bin/env python3
"""Tests of tools/texture_budget.py: the texture layout of a picture by platform/3ds/gpu.c's rules, and the report
over a folder of .argb files.

    python -m unittest discover tools/tests
"""
import io
import json
import re
import struct
import sys
import tempfile
import unittest
from contextlib import redirect_stdout
from pathlib import Path

TOOLS = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(TOOLS))
import texture_budget as tb  # noqa: E402

GPU = TOOLS.parent / "platform" / "3ds" / "gpu.c"


def argb(path, w, h, flags=0):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(struct.pack("<II", w | flags, h) + b"\0" * 16)


class GpuConstantsTest(unittest.TestCase):
    def test_constants_match_gpu_c(self):
        """the Python copy of gpu.c's numbers: a change there has to change texture_budget.py too"""
        c = GPU.read_text(encoding="utf-8")
        for name, value in (("PAGE", tb.PAGE), ("MAX_PAGES", tb.MAX_PAGES), ("MAX_AXIS", tb.MAX_AXIS),
                            ("SHARED_LARGEST", tb.SHARED_LARGEST)):
            m = re.search(r"^#define %s (\d+)" % name, c, re.M)
            self.assertIsNotNone(m, name)
            self.assertEqual(int(m.group(1)), value, name)
        m = re.search(r"^#define SPLIT_MIN_BYTES \((\d+) \* (\d+)\)", c, re.M)
        self.assertEqual(int(m.group(1)) * int(m.group(2)), tb.SPLIT_MIN_BYTES)
        self.assertIn("GPU_RGBA8))", c)  # tex_init: 4 bytes a texel
        self.assertIn("* 8 <= (int64_t)sum_of(cw, cols) * sum_of(rh, rows) * 7", c)  # cut when it saves an eighth
        self.assertIn("PAGE * th * 4 <= (int64_t)sum_of(cw, cols) * sum_of(rh, rows) * 5", c)  # fold rule


class AxisTest(unittest.TestCase):
    def test_gpu_c_example(self):
        self.assertEqual(tb.axis_pieces(800, True), [512, 256, 32])  # gpu.c's comment: 800 = 512 + 256 + 32
        self.assertEqual(tb.axis_pieces(800, False), [1024])

    def test_pages(self):
        self.assertEqual(tb.axis_pieces(2100, False), [1024, 1024, 64])
        self.assertEqual(tb.axis_pieces(8 * 1024, False), [1024] * 8)
        self.assertEqual(tb.axis_pieces(8 * 1024 + 1, False), [])
        self.assertEqual(tb.axis_pieces(1, False), [8])


class LayoutTest(unittest.TestCase):
    def test_small_is_shared(self):
        self.assertEqual(tb.layout(40, 64), {"kind": "shared", "pages": 1, "bytes": 64 * 64 * 4})

    def test_small_whole(self):
        self.assertEqual(tb.layout(100, 60), {"kind": "whole", "pages": 1, "bytes": 128 * 64 * 4})  # under 64 KB

    def test_cut_when_it_saves(self):
        r = tb.layout(800, 600)  # 1024x1024 whole; 800 -> 512+256+32, 600 -> 512+64+16+8
        self.assertEqual(r, {"kind": "cut", "pages": 12, "bytes": 800 * 600 * 4})
        self.assertEqual(tb.layout(100, 100)["kind"], "cut")  # 128x128 is 64 KB; 104x104 saves more than an eighth

    def test_folded(self):
        r = tb.layout(2048, 100)  # two 1024x128 pages one under the other in one 1024x256 texture
        self.assertEqual(r, {"kind": "folded", "pages": 2, "bytes": 1024 * 256 * 4})
        self.assertEqual(tb.layout(3000, 100)["kind"], "whole")  # cut would be 18 pages; folded 1024x512 is larger

    def test_too_large_gets_none(self):
        self.assertEqual(tb.layout(5000, 5000)["kind"], "none")  # 5 x 5 pages > MAX_PAGES


class ReportTest(unittest.TestCase):
    def test_folder(self):
        with tempfile.TemporaryDirectory() as d:
            d = Path(d)
            argb(d / "assets" / "big.png.argb", 800, 600, 0x80000000 | 0x20000000)  # RLE + checked flags
            argb(d / "assets" / "icon.png.argb", 16, 16, 0x40000000)
            argb(d / "assets" / "lang" / "tr" / "big.png.argb", 800, 600)  # a translation: not counted twice
            (d / "assets" / "bad.argb").write_bytes(b"\1\2")
            folder = tb.picture_folder(d)
            self.assertEqual(folder, d / "assets")
            r = tb.report(folder)
            self.assertEqual([p["name"] for p in r["pictures"]], ["big.png.argb", "icon.png.argb"])
            self.assertEqual((r["pictures"][0]["width"], r["pictures"][0]["height"]), (800, 600))
            self.assertEqual(r["not_read"], ["bad.argb"])
            self.assertEqual(r["texture_kb"], (800 * 600 * 4 + 16 * 16 * 4) // 1024)
            out = io.StringIO()
            tb.print_report(r, 10, budget_kb=100, out=out)
            self.assertIn("would not fit", out.getvalue())
            with redirect_stdout(io.StringIO()) as o:
                tb.main([str(d), "--json"])
            self.assertEqual(json.loads(o.getvalue())["count"], 2)


if __name__ == "__main__":
    unittest.main()
