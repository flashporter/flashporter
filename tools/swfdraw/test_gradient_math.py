"""Tests of the gradient math in tools/swfdraw/display.py: the spread modes,
the color ramp, the focal parameter and GradientPaint.at.

    python tools/swfdraw/test_gradient_math.py

The expected values are what display.py computes today; they pin the CPU
gradient math so a later change to it shows up here.
"""
import sys
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))

import display  # noqa: E402
import shape  # noqa: E402

IDENTITY = (1.0, 0.0, 0.0, 1.0, 0.0, 0.0)
IDENTITY_CX = (1.0, 1.0, 1.0, 1.0, 0.0, 0.0, 0.0, 0.0)
STOPS = [(0, 0, 0, 0, 0), (255, 252, 252, 252, 252)]


def _linear(spread=0, stops=None):
    return shape.Gradient(kind="linear", matrix=IDENTITY,
                          stops=STOPS if stops is None else stops,
                          spread=spread)


def _radial():
    return shape.Gradient(kind="radial", matrix=IDENTITY, stops=STOPS)


def _focal(focal):
    return shape.Gradient(kind="focal", matrix=IDENTITY, stops=STOPS,
                          focal=focal)


def _x(t):
    """The device x that gives linear parameter t under the identity matrix."""
    return t * display.G_SPAN - display.G_HALF


class SpreadTest(unittest.TestCase):
    def test_pad_leaves_values_alone(self):
        for t in (-1.5, -0.3, 0.0, 0.5, 1.0, 1.7):
            self.assertEqual(display._spread(t, 0), t)

    def test_reflect(self):
        self.assertEqual(display._spread(0.0, 1), 0.0)
        self.assertEqual(display._spread(0.3, 1), 0.3)
        self.assertEqual(display._spread(1.0, 1), 1.0)
        self.assertAlmostEqual(display._spread(1.3, 1), 0.7)
        self.assertAlmostEqual(display._spread(2.0, 1), 0.0)
        self.assertAlmostEqual(display._spread(-0.3, 1), 0.3)
        self.assertAlmostEqual(display._spread(-0.5, 1), 0.5)
        self.assertAlmostEqual(display._spread(3.2, 1), 0.8)

    def test_repeat(self):
        self.assertEqual(display._spread(0.0, 2), 0.0)
        self.assertEqual(display._spread(1.0, 2), 0.0)
        self.assertEqual(display._spread(-1.0, 2), 0.0)
        self.assertAlmostEqual(display._spread(0.3, 2), 0.3)
        self.assertAlmostEqual(display._spread(-0.3, 2), 0.7)
        self.assertAlmostEqual(display._spread(1.25, 2), 0.25)
        self.assertAlmostEqual(display._spread(-1.25, 2), 0.75)


class RampTest(unittest.TestCase):
    def test_empty_stops(self):
        self.assertEqual(display._ramp([], 0.5), (0, 0, 0, 0))

    def test_clamped_ends(self):
        stops = [(0, 10, 20, 30, 40), (255, 200, 210, 220, 230)]
        self.assertEqual(display._ramp(stops, -1.0), (10, 20, 30, 40))
        self.assertEqual(display._ramp(stops, 0.0), (10, 20, 30, 40))
        self.assertEqual(display._ramp(stops, 1.0), (200, 210, 220, 230))
        self.assertEqual(display._ramp(stops, 2.0), (200, 210, 220, 230))

    def test_first_stop_above_zero(self):
        stops = [(64, 10, 20, 30, 40), (192, 110, 220, 70, 160)]
        self.assertEqual(display._ramp(stops, 0.0), (10, 20, 30, 40))
        self.assertEqual(display._ramp(stops, 0.25), (10, 20, 30, 40))
        self.assertEqual(display._ramp(stops, 96 / 255), (35, 70, 40, 70))

    def test_interpolation_rounding(self):
        self.assertEqual(display._ramp([(0, 0, 0, 0, 0), (255, 1, 1, 1, 1)], 0.5),
                         (1, 1, 1, 1))
        white = [(0, 0, 0, 0, 0), (255, 255, 255, 255, 255)]
        self.assertEqual(display._ramp(white, 0.5), (128, 128, 128, 128))
        self.assertEqual(display._ramp(white, 0.25), (64, 64, 64, 64))

    def test_stop_boundary_and_last_stop(self):
        stops = [(0, 10, 10, 10, 10), (128, 20, 20, 20, 20),
                 (255, 30, 30, 30, 30)]
        self.assertEqual(display._ramp(stops, 128 / 255), (20, 20, 20, 20))
        self.assertEqual(display._ramp([(0, 1, 1, 1, 1), (100, 2, 2, 2, 2)], 1.0),
                         (2, 2, 2, 2))


class FocalTTest(unittest.TestCase):
    def test_focus_at_center(self):
        r = display.G_HALF
        self.assertEqual(display._focal_t(0.0, 0.0, 0.0), 0.0)
        self.assertAlmostEqual(display._focal_t(r / 2, 0.0, 0.0), 0.5)
        self.assertAlmostEqual(display._focal_t(r, 0.0, 0.0), 1.0)
        self.assertAlmostEqual(display._focal_t(0.0, -r, 0.0), 1.0)

    def test_offset_focus(self):
        r = display.G_HALF
        self.assertEqual(display._focal_t(0.5 * r, 0.0, 0.5), 0.0)
        self.assertAlmostEqual(display._focal_t(0.75 * r, 0.0, 0.5), 0.5)
        self.assertAlmostEqual(display._focal_t(r, 0.0, 0.5), 1.0)
        self.assertAlmostEqual(display._focal_t(-r, 0.0, 0.5), 1.0)

    def test_negative_discriminant_is_clamped(self):
        r = display.G_HALF
        self.assertEqual(display._focal_t(2 * r, r, 2.0), 0.0)


class GradientPaintAtTest(unittest.TestCase):
    def test_linear_identity_pad(self):
        paint = display.GradientPaint(_linear(), IDENTITY, IDENTITY_CX)
        self.assertEqual(paint.at(_x(0.0), 0.0), (0, 0, 0, 0))
        self.assertEqual(paint.at(_x(0.5), 0.0), (126, 126, 126, 126))
        self.assertEqual(paint.at(_x(1.0), 0.0), (252, 252, 252, 252))
        self.assertEqual(paint.at(_x(1.5), 0.0), (252, 252, 252, 252))
        self.assertEqual(paint.at(_x(-0.5), 0.0), (0, 0, 0, 0))

    def test_linear_repeat(self):
        paint = display.GradientPaint(_linear(spread=2), IDENTITY, IDENTITY_CX)
        self.assertEqual(paint.at(_x(1.5), 0.0), (126, 126, 126, 126))
        self.assertEqual(paint.at(_x(-0.25), 0.0), (189, 189, 189, 189))
        self.assertEqual(paint.at(_x(-1.25), 0.0), (189, 189, 189, 189))

    def test_linear_reflect(self):
        paint = display.GradientPaint(_linear(spread=1), IDENTITY, IDENTITY_CX)
        self.assertEqual(paint.at(_x(1.5), 0.0), (126, 126, 126, 126))
        self.assertEqual(paint.at(_x(-0.5), 0.0), (126, 126, 126, 126))
        self.assertEqual(paint.at(_x(2.5), 0.0), (126, 126, 126, 126))
        self.assertEqual(paint.at(_x(0.75), 0.0), (189, 189, 189, 189))
        self.assertEqual(paint.at(_x(1.0), 0.0), (252, 252, 252, 252))

    def test_radial_identity(self):
        paint = display.GradientPaint(_radial(), IDENTITY, IDENTITY_CX)
        r = display.G_HALF
        self.assertEqual(paint.at(0.0, 0.0), (0, 0, 0, 0))
        self.assertEqual(paint.at(r / 2, 0.0), (126, 126, 126, 126))
        self.assertEqual(paint.at(r, 0.0), (252, 252, 252, 252))
        self.assertEqual(paint.at(0.0, -r), (252, 252, 252, 252))
        self.assertEqual(paint.at(-r / 4, 0.0), (63, 63, 63, 63))

    def test_radial_inverted_matrices(self):
        r = display.G_HALF
        paint = display.GradientPaint(_radial(), (2.0, 0.0, 0.0, 2.0, 0.0, 0.0),
                                      IDENTITY_CX)
        self.assertEqual(paint.at(r / 4, 0.0), (126, 126, 126, 126))
        paint = display.GradientPaint(_radial(), (0.5, 0.0, 0.0, 0.5, 0.0, 0.0),
                                      IDENTITY_CX)
        self.assertEqual(paint.at(2 * r, 0.0), (252, 252, 252, 252))
        paint = display.GradientPaint(_radial(), (-1.0, 0.0, 0.0, 1.0, 0.0, 0.0),
                                      IDENTITY_CX)
        self.assertEqual(paint.at(-r / 2, 0.0), (126, 126, 126, 126))

    def test_focal(self):
        r = display.G_HALF
        paint = display.GradientPaint(_focal(0.5), IDENTITY, IDENTITY_CX)
        self.assertEqual(paint.at(0.5 * r, 0.0), (0, 0, 0, 0))
        self.assertEqual(paint.at(0.75 * r, 0.0), (126, 126, 126, 126))
        self.assertEqual(paint.at(r, 0.0), (252, 252, 252, 252))
        self.assertEqual(paint.at(-r, 0.0), (252, 252, 252, 252))
        paint = display.GradientPaint(_focal(0.0), IDENTITY, IDENTITY_CX)
        self.assertEqual(paint.at(r / 2, 0.0), (126, 126, 126, 126))

    def test_cxform(self):
        stops = [(0, 10, 20, 30, 40), (255, 210, 220, 230, 240)]
        paint = display.GradientPaint(_linear(stops=stops), IDENTITY, IDENTITY_CX)
        self.assertEqual(paint.at(_x(0.5), 0.0), (110, 120, 130, 140))
        paint = display.GradientPaint(
            _linear(stops=stops), IDENTITY,
            (0.5, 0.5, 0.5, 0.5, 10.0, 20.0, 30.0, 40.0))
        self.assertEqual(paint.at(_x(0.5), 0.0), (65, 80, 95, 110))
        paint = display.GradientPaint(
            _linear(stops=stops), IDENTITY, (2.0, 2.0, 2.0, 2.0, 0.0, 0.0, 0.0, 0.0))
        self.assertEqual(paint.at(_x(0.5), 0.0), (220, 240, 255, 255))


if __name__ == "__main__":
    unittest.main()
