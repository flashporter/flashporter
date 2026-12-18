"""Clip-depth masks in tools/swfdraw: which masks display.expand puts over each
layer when clip depths nest or overlap, display._mask multiplying the alpha of
several masks, and raster._span reading a mask row.

    python tools/swfdraw/test_mask_chains.py

An object placed with a clip depth masks the objects above it up to that depth;
two such ranges that overlap both apply to the objects inside both.
"""
import sys
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest import mock

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))

import display  # noqa: E402
import raster  # noqa: E402


class _SolidPaint:
    def __init__(self, rgba):
        self.solid = rgba

    def at(self, x, y):
        return self.solid


def _item(depth, char, clip_depth=0):
    return SimpleNamespace(
        depth=depth,
        char=char,
        clip_depth=clip_depth,
        visible=True,
        matrix=("item-matrix", char),
        cxform=("item-cxform", char),
        placed_frame=0,
        ratio=0,
    )


def _movie(shapes):
    return SimpleNamespace(
        sprites={},
        buttons={},
        morphshapes={},
        shapes=shapes,
        bitmaps={},
        unsupported={},
    )


def _mask_data(layer):
    return tuple(tuple(inner.data for inner in group) for group in layer.masks)


class MaskChainTest(unittest.TestCase):
    def test_expand_nested_clip_depths_assigns_exact_mask_chains(self):
        items = [
            _item(1, 10, clip_depth=5),
            _item(2, 11),
            _item(3, 12, clip_depth=4),
            _item(4, 13),
            _item(5, 14),
            _item(6, 15),
        ]
        shapes = {10: "A", 11: "S1", 12: "B", 13: "S2", 14: "S3", 15: "S4"}
        with mock.patch.object(display, "compose", lambda parent, child: parent):
            with mock.patch.object(display, "combine_cx", lambda parent, child: parent):
                layers = display.expand(_movie(shapes), items, 1, "M", "C", 0, (), [])
        self.assertEqual(
            [(layer.data, _mask_data(layer)) for layer in layers],
            [
                ("S1", (("A",),)),
                ("S2", (("A",), ("B",))),
                ("S3", (("A",),)),
                ("S4", ()),
            ],
        )

    def test_expand_intersected_clip_depths_stack_until_depth_passes(self):
        items = [
            _item(2, 20, clip_depth=5),
            _item(3, 21),
            _item(4, 22, clip_depth=5),
            _item(5, 23),
            _item(6, 24),
        ]
        shapes = {20: "A", 21: "S1", 22: "B", 23: "S2", 24: "S3"}
        with mock.patch.object(display, "compose", lambda parent, child: parent):
            with mock.patch.object(display, "combine_cx", lambda parent, child: parent):
                layers = display.expand(_movie(shapes), items, 1, "M", "C", 0, (), [])
        self.assertEqual(
            [(layer.data, _mask_data(layer)) for layer in layers],
            [
                ("S1", (("A",),)),
                ("S2", (("A",), ("B",))),
                ("S3", ()),
            ],
        )

    def test_mask_multiplies_alpha_across_layer_groups(self):
        group_alphas = {
            ("a",): bytes((255, 128)),
            ("b",): bytes((128, 64)),
            ("c",): bytes((255, 0)),
        }

        def fake_render(width, height, layers, ss=1):
            self.assertEqual((width, height, ss), (2, 1, 1))
            return b"".join(bytes((0, 0, 0, alpha)) for alpha in group_alphas[tuple(layers)])

        with mock.patch.object(
                display, "raster_layers",
                side_effect=lambda m, layers, width, height, ss, winding: layers):
            with mock.patch.object(display.raster, "render", side_effect=fake_render):
                alpha = display._mask(None, [["a"], ["b"], ["c"]], 2, 1, 1, 0)
        self.assertEqual(alpha, bytes((128, 0)))

    def test_span_mask_row_scales_alpha_and_skips_zero_pixels(self):
        canvas = bytearray(3 * 4)
        raster._span(canvas, 0, 3, 0, 3, _SolidPaint((10, 20, 30, 255)), [0, 128, 255], 1)
        self.assertEqual(
            bytes(canvas),
            bytes((0, 0, 0, 0, 10, 20, 30, 128, 10, 20, 30, 255)),
        )

    def test_span_mask_row_uses_subsample_index_and_skips_zero_pixels(self):
        canvas = bytearray(4 * 4)
        raster._span(canvas, 0, 4, 0, 4, _SolidPaint((1, 2, 3, 255)), [0, 255], 2)
        self.assertEqual(
            bytes(canvas),
            bytes((0, 0, 0, 0)) * 2 + bytes((1, 2, 3, 255)) * 2,
        )


if __name__ == "__main__":
    unittest.main()
