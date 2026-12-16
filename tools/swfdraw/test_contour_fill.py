"""Fill rules of swfdraw/raster.py: holes, overlaps and concave shapes under
nonzero and even-odd winding, and a per-pixel mask.

    python tools/swfdraw/test_contour_fill.py
"""
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

from raster import Layer, Solid, render  # noqa: E402

RED = Solid((255, 0, 0, 255))


def _mask(width, height, rgba):
    rows = []
    for y in range(height):
        row = []
        for x in range(width):
            o = (y * width + x) * 4
            r, g, b, a = rgba[o:o + 4]
            if a == 0:
                row.append(".")
            elif (r, g, b, a) == (255, 0, 0, 255):
                row.append("R")
            else:
                row.append("?")
        rows.append("".join(row))
    return rows


class ContourFillRulesTest(unittest.TestCase):
    def assertRenderMask(self, expected, width, height, layers):
        self.assertEqual(_mask(width, height, render(width, height, layers)), expected)

    def test_nonzero_hole_with_opposite_winding(self):
        outer = [(1, 1), (5, 1), (5, 5), (1, 5)]
        inner = [(2, 2), (2, 4), (4, 4), (4, 2)]
        expected = [
            "......",
            ".RRRR.",
            ".R..R.",
            ".R..R.",
            ".RRRR.",
            "......",
        ]
        for nonzero in (True, False):
            with self.subTest(nonzero=nonzero):
                layer = Layer([outer, inner], RED, nonzero=nonzero)
                self.assertRenderMask(expected, 6, 6, [layer])

    def test_nonzero_fills_same_winding_nested_evenodd_holes(self):
        outer = [(1, 1), (5, 1), (5, 5), (1, 5)]
        inner = [(2, 2), (4, 2), (4, 4), (2, 4)]
        filled = [
            "......",
            ".RRRR.",
            ".RRRR.",
            ".RRRR.",
            ".RRRR.",
            "......",
        ]
        holed = [
            "......",
            ".RRRR.",
            ".R..R.",
            ".R..R.",
            ".RRRR.",
            "......",
        ]
        self.assertRenderMask(filled, 6, 6, [Layer([outer, inner], RED, nonzero=True)])
        self.assertRenderMask(holed, 6, 6, [Layer([outer, inner], RED, nonzero=False)])

    def test_overlapping_polygons_nonzero_union_evenodd_xor(self):
        a = [(1, 1), (4, 1), (4, 4), (1, 4)]
        b = [(3, 3), (6, 3), (6, 6), (3, 6)]
        union = [
            ".......",
            ".RRR...",
            ".RRR...",
            ".RRRRR.",
            "...RRR.",
            "...RRR.",
            ".......",
        ]
        xor = [
            ".......",
            ".RRR...",
            ".RRR...",
            ".RR.RR.",
            "...RRR.",
            "...RRR.",
            ".......",
        ]
        self.assertRenderMask(union, 7, 7, [Layer([a, b], RED, nonzero=True)])
        self.assertRenderMask(xor, 7, 7, [Layer([a, b], RED, nonzero=False)])

    def test_concave_polygon_splits_span_on_one_row(self):
        u_shape = [
            (1, 1), (6, 1), (6, 5), (4, 5),
            (4, 3), (3, 3), (3, 5), (1, 5),
        ]
        expected = [
            ".......",
            ".RRRRR.",
            ".RRRRR.",
            ".RR.RR.",
            ".RR.RR.",
            ".......",
            ".......",
        ]
        for nonzero in (True, False):
            with self.subTest(nonzero=nonzero):
                layer = Layer([u_shape], RED, nonzero=nonzero)
                self.assertRenderMask(expected, 7, 7, [layer])

    def test_mask_rows_and_columns(self):
        mask = bytearray([255]) * 25
        for x in range(5):
            mask[2 * 5 + x] = 0
        for y in range(5):
            mask[y * 5 + 1] = 0
        layer = Layer([[(0, 0), (5, 0), (5, 5), (0, 5)]], RED, mask=bytes(mask))
        expected = [
            "R.RRR",
            "R.RRR",
            ".....",
            "R.RRR",
            "R.RRR",
        ]
        self.assertRenderMask(expected, 5, 5, [layer])

    def test_three_overlapping_polygons_winding_parity(self):
        a = [(1, 1), (4, 1), (4, 4), (1, 4)]
        b = [(2, 2), (5, 2), (5, 5), (2, 5)]
        c = [(3, 3), (6, 3), (6, 6), (3, 6)]
        nonzero = [
            ".......",
            ".RRR...",
            ".RRRR..",
            ".RRRRR.",
            "..RRRR.",
            "...RRR.",
            ".......",
        ]
        evenodd = [
            ".......",
            ".RRR...",
            ".R..R..",
            ".R.R.R.",
            "..R..R.",
            "...RRR.",
            ".......",
        ]
        self.assertRenderMask(nonzero, 7, 7, [Layer([a, b, c], RED, nonzero=True)])
        self.assertRenderMask(evenodd, 7, 7, [Layer([a, b, c], RED, nonzero=False)])


if __name__ == "__main__":
    unittest.main()
