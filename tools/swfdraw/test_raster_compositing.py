"""Compositing in swfdraw/raster.py: layer order, partial alpha, masks, span
winding and the supersample downsample.

    python tools/swfdraw/test_raster_compositing.py
"""
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import raster  # noqa: E402


def _square(x, y, w=1, h=1):
    return [[(x, y), (x + w, y), (x + w, y + h), (x, y + h)]]


SIX_LAYERS = [
    raster.Layer(_square(0, 0), raster.Solid((10, 20, 30, 255))),
    raster.Layer(_square(0, 0), raster.Solid((200, 100, 50, 128))),
    raster.Layer(_square(0, 0), raster.Solid((0, 255, 0, 64))),
    raster.Layer(_square(0, 0), raster.Solid((255, 0, 255, 200)), mask=bytes((128,))),
    raster.Layer(_square(0, 0), raster.Solid((255, 255, 0, 255))),
    raster.Layer(_square(0, 0), raster.Solid((5, 6, 7, 51))),
]


class RasterCompositingTests(unittest.TestCase):
    def test_six_synthetic_layers_compose_in_order_with_mask(self):
        self.assertEqual(
            raster.render(1, 1, SIX_LAYERS, ss=1),
            bytes((205, 205, 1, 255)),
        )

    def test_partial_alpha_over_transparent_and_opaque_backgrounds(self):
        partial = raster.Layer(_square(0, 0), raster.Solid((100, 150, 200, 128)))
        self.assertEqual(
            raster.render(1, 1, [partial], ss=1),
            bytes((100, 150, 200, 128)),
        )
        opaque = raster.Layer(_square(0, 0), raster.Solid((10, 20, 30, 255)))
        self.assertEqual(
            raster.render(1, 1, [opaque, partial], ss=1),
            bytes((55, 85, 115, 255)),
        )

    def test_mask_scales_source_alpha(self):
        layer = raster.Layer(
            _square(0, 0),
            raster.Solid((10, 20, 30, 200)),
            mask=bytes((128,)),
        )
        self.assertEqual(
            raster.render(1, 1, [layer], ss=1),
            bytes((10, 20, 30, 100)),
        )

    def test_spans_nonzero_evenodd_and_holes(self):
        crossings = [(1, 1), (2, 1), (3, -1), (4, -1)]
        self.assertEqual(raster._spans(crossings, True), [(1, 4)])
        self.assertEqual(raster._spans(crossings, False), [(1, 2), (3, 4)])
        hole = [(1, 1), (2, -1), (3, 1), (4, -1)]
        self.assertEqual(raster._spans(hole, True), [(1, 2), (3, 4)])
        self.assertEqual(raster._spans(hole, False), [(1, 2), (3, 4)])
        doubled = [(0, 1), (1, 1), (2, -1), (3, -1)]
        self.assertEqual(raster._spans(doubled, True), [(0, 3)])

    def test_downsample_weights_colour_by_alpha_and_rounds(self):
        canvas = bytes((
            10, 20, 30, 100,
            200, 100, 50, 200,
            0, 0, 0, 0,
            255, 255, 255, 55,
        ))
        self.assertEqual(
            raster._downsample(canvas, 1, 1, 2),
            bytes((155, 101, 76, 89)),
        )


if __name__ == "__main__":
    unittest.main()
