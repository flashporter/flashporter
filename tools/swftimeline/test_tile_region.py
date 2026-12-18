#!/usr/bin/env python3
"""export_timeline.tile_region: the painted part of a page, cut out with a one-pixel transparent border that stops
at the page's edges, or None for a page with nothing painted.

    python tools/swftimeline/test_tile_region.py
"""
import sys
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import export_timeline  # noqa: E402


def _page(w, h, painted):
    """RGBA page; painted maps (x, y) to (r, g, b, a), everything else is transparent."""
    out = bytearray(w * h * 4)
    for (x, y), color in painted.items():
        at = (y * w + x) * 4
        out[at:at + 4] = bytes(color)
    return bytes(out)


class TileRegionTest(unittest.TestCase):
    def test_fully_transparent_page_is_none(self):
        self.assertIsNone(export_timeline.tile_region(4, 3, bytes(4 * 3 * 4)))
        self.assertIsNone(export_timeline.tile_region(2, 2, _page(2, 2, {})))

    def test_one_by_one_page(self):
        rgba = _page(1, 1, {(0, 0): (10, 20, 30, 255)})
        self.assertEqual(
            export_timeline.tile_region(1, 1, rgba),
            (0, 0, 1, 1, bytes((10, 20, 30, 255))),
        )

    def test_edge_touching_top_left_gets_clamped_border(self):
        rgba = _page(3, 3, {(0, 0): (255, 0, 0, 128)})
        self.assertEqual(
            export_timeline.tile_region(3, 3, rgba),
            (0, 0, 2, 2, bytes((255, 0, 0, 128)) + bytes(12)),
        )

    def test_edge_touching_bottom_right_gets_clamped_border(self):
        rgba = _page(4, 3, {(3, 2): (0, 255, 0, 64)})
        self.assertEqual(
            export_timeline.tile_region(4, 3, rgba),
            (2, 1, 2, 2, bytes(12) + bytes((0, 255, 0, 64))),
        )

    def test_opaque_page_is_returned_in_full(self):
        rgba = _page(2, 2, {
            (0, 0): (1, 2, 3, 255),
            (1, 0): (4, 5, 6, 255),
            (0, 1): (7, 8, 9, 255),
            (1, 1): (10, 11, 12, 255),
        })
        self.assertEqual(
            export_timeline.tile_region(2, 2, rgba),
            (0, 0, 2, 2,
             bytes((1, 2, 3, 255)) + bytes((4, 5, 6, 255))
             + bytes((7, 8, 9, 255)) + bytes((10, 11, 12, 255))),
        )

    def test_interior_pixel_gets_one_pixel_transparent_border(self):
        rgba = _page(5, 4, {(2, 1): (9, 8, 7, 6)})
        self.assertEqual(
            export_timeline.tile_region(5, 4, rgba),
            (1, 0, 3, 3,
             bytes(16) + bytes((9, 8, 7, 6)) + bytes(16)),
        )


if __name__ == "__main__":
    unittest.main()
