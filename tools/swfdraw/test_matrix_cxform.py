"""Matrices and colour transforms in swfdraw/swfread.py: compose, invert, apply,
and CXFORM building, combining and clamping.

    python tools/swfdraw/test_matrix_cxform.py
"""
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import swfread as s  # noqa: E402


class MatrixTest(unittest.TestCase):
    def check(self, got, want, places=9):
        self.assertEqual(len(got), len(want))
        for g, w in zip(got, want):
            self.assertAlmostEqual(g, w, places=places)

    def test_identity(self):
        m = (2.0, 1.5, -0.5, 3.0, 7.0, -4.0)
        self.check(s.compose(s.IDENTITY, m), m)
        self.check(s.compose(m, s.IDENTITY), m)
        self.assertEqual(s.apply(s.IDENTITY, 5.0, -2.0), (5.0, -2.0))
        self.check(s.invert(s.IDENTITY), s.IDENTITY)

    def test_compose(self):
        sc, tr, ro = (2.0, 0.0, 0.0, 3.0, 0.0, 0.0), (1.0, 0.0, 0.0, 1.0, 10.0, -5.0), (0.0, 1.0, -1.0, 0.0, 0.0, 0.0)
        cases = [
            (sc, tr, (2.0, 0.0, 0.0, 3.0, 20.0, -15.0)),
            (ro, sc, (0.0, 2.0, -3.0, 0.0, 0.0, 0.0)),
            (sc, ro, (0.0, 3.0, -2.0, 0.0, 0.0, 0.0)),
            ((0.0, 1.0, -1.0, 0.0, 5.0, 7.0), (2.0, 0.0, 0.0, 3.0, 10.0, -5.0), (0.0, 2.0, -3.0, 0.0, 10.0, 17.0)),
        ]
        for m, n, want in cases:
            self.check(s.compose(m, n), want)
        self.check(s.apply((0.0, 2.0, -3.0, 0.0, 10.0, 17.0), 1.0, 1.0), (7.0, 19.0))

    def test_invert(self):
        m = (2.0, 1.0, 3.0, 4.0, 5.0, 6.0)
        inv = s.invert(m)
        self.check(inv, (0.8, -0.2, -0.6, 0.4, -0.4, -1.4))
        self.check(s.compose(m, inv), s.IDENTITY)
        self.check(s.compose(inv, m), s.IDENTITY)
        x, y = s.apply(m, 7.0, -3.0)
        self.check((x, y), (10.0, 1.0))
        self.check(s.apply(inv, x, y), (7.0, -3.0))


class CxFormTest(unittest.TestCase):
    def test_cxform(self):
        self.assertTupleEqual(s.cxform((256, 128, 0), (10, -20)), (1.0, 0.5, 0.0, 1.0, 10.0, -20.0, 0.0, 0.0))
        self.assertTupleEqual(s.cxform((128, 64, 32), (5,)), (0.5, 0.25, 0.125, 1.0, 5.0, 0.0, 0.0, 0.0))
        self.assertTrue(s.is_identity_cx(s.cxform((256, 256, 256), (0, 0, 0))))
        self.assertFalse(s.is_identity_cx(s.cxform((256, 256, 256, 128), (0, 0, 0, 0))))

    def test_combine(self):
        o = (0.5, 0.25, 1.0, 0.5, 10.0, 20.0, -10.0, 5.0)
        i = (2.0, 4.0, 0.5, 2.0, -4.0, 8.0, 6.0, -2.0)
        self.assertTupleEqual(s.combine_cx(s.IDENTITY_CX, i), i)
        self.assertTupleEqual(s.combine_cx(o, s.IDENTITY_CX), o)
        c = s.combine_cx(o, i)
        self.assertTupleEqual(c, (1.0, 1.0, 0.5, 1.0, 8.0, 22.0, -4.0, 4.0))
        rgba = (50, 40, 100, 60)
        self.assertTupleEqual(s.apply_cx(c, rgba), (58, 62, 46, 64))
        self.assertTupleEqual(s.apply_cx(o, s.apply_cx(i, rgba)), (58, 62, 46, 64))

    def test_apply(self):
        cases = [
            (s.IDENTITY_CX, (10, 20, 30, 40), (10, 20, 30, 40)),
            ((2.0, 2.0, 2.0, 2.0, 0.0, 0.0, 0.0, 0.0), (100, 200, 10, 130), (200, 255, 20, 255)),
            ((1.0, 1.0, 1.0, 1.0, -50.0, -20.0, -10.0, -5.0), (10, 10, 5, 3), (0, 0, 0, 0)),
            ((1.0, 1.0, 1.0, 1.0, 0.4, 0.5, 0.6, 1.4), (10, 10, 10, 10), (10, 11, 11, 11)),
        ]
        for cx, rgba, want in cases:
            self.assertTupleEqual(s.apply_cx(cx, rgba), want)

    def test_alpha(self):
        o = (1.0, 1.0, 1.0, 0.5, 0.0, 0.0, 0.0, 100.0)
        i = (1.0, 1.0, 1.0, 0.5, 0.0, 0.0, 0.0, 50.0)
        c = s.combine_cx(o, i)
        self.assertTupleEqual(c, (1.0, 1.0, 1.0, 0.25, 0.0, 0.0, 0.0, 125.0))
        self.assertTupleEqual(s.apply_cx(c, (0, 0, 0, 100)), s.apply_cx(o, s.apply_cx(i, (0, 0, 0, 100))))


if __name__ == "__main__":
    unittest.main()
