"""Tests of morph.py and of morph shapes on the timeline, with SWFs built in memory (test_draw.py's tags).

    python tools/swfdraw/test_morph.py
"""
import struct
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import display  # noqa: E402
import morph  # noqa: E402
import shape  # noqa: E402
import test_draw as fx  # noqa: E402


def edges(control, start):
    b = fx.Bits()
    b.write(int(start), 4)
    b.write(0, 4)
    if start:  # only StartEdges carries a fill style change
        b.write(0, 1)
        b.write(2, 5)
        b.write(1, 1)
    if control is None:
        fx._line_edge(b, (0, 0), (200, 0))
    else:
        b.write(2, 2)  # curved edge
        b.write(8, 4)
        for delta in (100, control, 100, -control):
            b.signed(delta, 10)
    for p, q in [((200, 0), (200, -200)), ((200, -200), (0, -200)), ((0, -200), (0, 0))]:
        fx._line_edge(b, p, q)
    b.write(0, 6)
    return b.bytes()


def morph_tag(code, a, b, cid=7, colors=((255, 0, 0, 255), (255, 0, 0, 255))):
    """A DefineMorphShape (46) or DefineMorphShape2 (84) of a 200x200 twips square whose
    bottom edge is straight (None) or a curve bending down by a/2 (start) and b/2 (end)."""
    bounds = fx.rect(0, 200, -200, 200)
    header = struct.pack("<H", cid) + bounds * 2
    if code == 84:
        header += bounds * 2 + bytes(1)
    first = bytes([1, 0]) + bytes(colors[0]) + bytes(colors[1]) + bytes(1) + edges(a, True)
    return fx.tag(code, header + struct.pack("<I", len(first)) + first + edges(b, False))


class MorphTest(unittest.TestCase):
    def test_morph_color_flash_vs_ffdec_blue_rounding(self):
        a, b = (0, 0, 0, 255), (0, 0, 255, 255)
        for r, flash, ffdec in ((0, 0, 0), (32768, 127, 128), (65535, 255, 255)):
            with self.subTest(ratio=r):
                self.assertEqual(morph.morph_color(a, b, r), (0, 0, flash, 255))
                self.assertEqual(
                    morph.morph_color(a, b, r, ffdec_compat=True),
                    (0, 0, ffdec, 255))

    def test_morph_color_bounds_endpoints_and_old_output(self):
        c1, c2 = (255, 0, 17, 200), (0, 255, 238, 55)
        for r in (0, 1, 32768, 65534, 65535):
            old = tuple(int(c1[i] + (c2[i] - c1[i]) * r / 65535.0 + 0.5)
                        for i in range(4))
            for compat in (False, True):
                got = morph.morph_color(c1, c2, r, ffdec_compat=compat)
                with self.subTest(ratio=r, compat=compat):
                    self.assertEqual(len(got), 4)
                    self.assertTrue(all(0 <= v <= 255 for v in got))
            self.assertEqual(morph.morph_color(c1, c2, r, ffdec_compat=True), old)
        self.assertEqual(morph.morph_color(c1, c2, 0), c1)
        self.assertEqual(morph.morph_color(c1, c2, 65535), c2)
        same = (10, 20, 30, 40)
        self.assertEqual(morph.morph_color(same, same, 32768), same)
        self.assertEqual(morph.morph_color(same, same, 32768, True), same)

    def test_interpolate_forwards_compat_switch(self):
        colors = ((0, 0, 0, 255), (0, 0, 255, 255))
        movie = fx.load(fx.swf([morph_tag(46, None, None, colors=colors)]))
        start, end = movie.morphshapes[7]
        self.assertEqual(
            [morph.interpolate(start, end, r).paths[0].fill.color
             for r in (0, 32768, 65535)],
            [colors[0], (0, 0, 127, 255), colors[1]])
        self.assertEqual(
            morph.interpolate(start, end, 32768,
                              ffdec_compat=True).paths[0].fill.color,
            (0, 0, 128, 255))

    def test_morph_paint_transforms(self):
        a = (1, 0, 0, 1, 0, 0)
        b = (3, -1, 2, 5, 20, -40)

        def make(matrix, focal):
            g = shape.Gradient("focal", matrix, [(0, 0, 0, 0, 255)], focal)
            fill = shape.Paint(shape.GRADIENT, gradient=g)
            stroke = shape.Paint(shape.BITMAP, bitmap=7, matrix=matrix, smoothed=False)
            return shape.Shape(1, (0, 10, 0, 10), [shape.Path(fill=fill, line=stroke)])

        start, end = make(a, -0.5), make(b, 0.5)
        for ratio in (0, 32768, 65535):
            with self.subTest(ratio=ratio):
                path = morph.interpolate(start, end, ratio).paths[0]
                r = ratio / 65535
                expected = tuple(x + (y - x) * r for x, y in zip(a, b))
                self.assertEqual(path.fill.gradient.matrix, expected)
                self.assertAlmostEqual(path.fill.gradient.focal, r - 0.5)
                self.assertEqual(path.line.matrix, expected)
                self.assertEqual((path.line.bitmap, path.line.smoothed), (7, False))
        self.assertEqual(start.paths[0].line.matrix, a)
        self.assertEqual(end.paths[0].fill.gradient.matrix, b)

    def test_solid_end_color_is_not_shifted(self):
        colors = ((0, 0, 0, 255), (0, 0, 255, 255))
        for code in (46, 84):
            with self.subTest(tag=code):
                movie = fx.load(fx.swf([morph_tag(code, None, None, colors=colors)]))
                start, end = movie.morphshapes[7]
                self.assertEqual(start.paths[0].fill.color, colors[0])
                self.assertEqual(end.paths[0].fill.color, colors[1])
                self.assertEqual(morph.interpolate(start, end, 0).paths[0].fill.color, colors[0])
                self.assertEqual(morph.interpolate(start, end, 65535).paths[0].fill.color, colors[1])

    def test_solid_color_interpolation_literals(self):
        cases = (
            ((0, 0, 0, 255), (255, 255, 255, 0), (
                (0, (0, 0, 0, 255), (0, 0, 0, 255)),
                (1, (0, 0, 0, 254), (0, 0, 0, 255)),
                (32768, (127, 127, 127, 127), (128, 128, 128, 127)),
                (65534, (254, 254, 254, 0), (255, 255, 255, 0)),
                (65535, (255, 255, 255, 0), (255, 255, 255, 0)),
            )),
            ((255, 0, 128, 255), (0, 255, 128, 0), (
                (0, (255, 0, 128, 255), (255, 0, 128, 255)),
                (1, (254, 0, 128, 254), (255, 0, 128, 255)),
                (32768, (127, 127, 128, 127), (127, 128, 128, 127)),
                (65534, (0, 254, 128, 0), (0, 255, 128, 0)),
                (65535, (0, 255, 128, 0), (0, 255, 128, 0)),
            )),
        )
        for c1, c2, rows in cases:
            with self.subTest(start=c1, end=c2):
                movie = fx.load(fx.swf([morph_tag(46, None, None, colors=(c1, c2))]))
                start, end = movie.morphshapes[7]
                self.assertEqual(start.paths[0].fill.color, c1)
                self.assertEqual(end.paths[0].fill.color, c2)
                for ratio, flash, ffdec in rows:
                    with self.subTest(ratio=ratio):
                        self.assertEqual(
                            morph.interpolate(start, end, ratio).paths[0].fill.color,
                            flash)
                        self.assertEqual(
                            morph.interpolate(start, end, ratio,
                                              ffdec_compat=True).paths[0].fill.color,
                            ffdec)

    def test_draw_morph_by_id(self):
        # the start shape, on the tag's own start RECT (0..200 x -200..200 twips: 10x20 pixels)
        movie = fx.load(fx.swf([morph_tag(46, None, None)]))
        w, h, rgba = fx.draw.render(movie, 7, ss=1)
        self.assertEqual((w, h), (10, 20))
        self.assertEqual(fx.pixel(rgba, w, 5, 5), (255, 0, 0, 255))
        self.assertEqual(fx.pixel(rgba, w, 5, 15), (0, 0, 0, 0))

    def test_root_frame_draws_the_ratio(self):
        colors = ((0, 0, 0, 255), (0, 0, 255, 255))
        tags = [morph_tag(46, None, None, colors=colors), fx.place2(7, 1), fx.show_frame(),
                fx.tag(26, struct.pack("<BHH", 17, 1, 65535)), fx.show_frame()]
        movie = fx.load(fx.swf(tags, width=200, height=200))
        for frame, color in ((0, colors[0]), (1, colors[1])):
            with self.subTest(frame=frame):
                w, h, rgba = fx.draw.render(movie, None, frame, ss=1)
                self.assertEqual(fx.pixel(rgba, w, 5, 5), (255, 255, 255, 255))  # y 0..200: below the square
        movie = fx.load(fx.swf([morph_tag(46, None, None, colors=colors),
                                fx.place2(7, 1, m=fx.matrix(ty=200)), fx.show_frame(),
                                fx.tag(26, struct.pack("<BHH", 17, 1, 65535)), fx.show_frame()],
                               width=200, height=200))
        for frame, color in ((0, colors[0]), (1, colors[1])):
            with self.subTest(frame=frame, moved=True):
                w, h, rgba = fx.draw.render(movie, None, frame, ss=1)
                self.assertEqual(fx.pixel(rgba, w, 5, 5), color)

    def test_bad_morph_is_reported_and_keeps_its_room(self):
        body = struct.pack("<H", 9) + fx.rect(0, 200, 0, 200) * 2 + struct.pack("<I", 9999)
        movie = fx.load(fx.swf([fx.tag(46, body)]))
        self.assertNotIn(9, movie.morphshapes)
        self.assertEqual(movie.tag_bounds[9], (0, 200, 0, 200))
        self.assertEqual(movie.unsupported[9],
                         "DefineMorphShape: truncated or malformed morph shape: wanted 8 bits at bit 144, 0 left")
        self.assertEqual(len(movie.errors), 1)

    def test_paired_edges_and_ratio(self):
        for code in (46, 84):
            for a, b in [(None, 200), (200, None), (20, 200), (200, 200)]:
                with self.subTest(tag=code, start=a, end=b):
                    tags = [morph_tag(code, a, b), fx.place2(7, 1), fx.show_frame(),
                            fx.tag(26, struct.pack("<BHH", 17, 1, 32768)), fx.show_frame(),
                            fx.tag(70, struct.pack("<HHH", 17, 1, 65535)), fx.show_frame(),
                            fx.show_frame(), morph_tag(code, a, b, 8),
                            fx.tag(26, struct.pack("<BHH", 3, 1, 8)), fx.show_frame()]
                    movie = fx.load(fx.swf(tags))
                    heights = []
                    for i, items in enumerate(display.states(movie.root), 1):
                        layers = display.expand(movie, items, i)
                        self.assertEqual(len(layers), 1)
                        contour = layers[0].data.paths[0].contours[0]
                        heights.append(max(y for x, y in contour))
                    x, y = (a or 0) / 2, (b or 0) / 2
                    # the last frame puts morph 8 at the depth: a move without a ratio keeps 65535
                    self.assertEqual(heights, [x, round((x + y) / 2), y, y, y])

    def test_edge_of_no_length_on_one_side(self):
        # a triangle to a square: the start's 4th edge has no length. Flash moves the records in pairs, so the
        # half-way shape has four corners; a start chained apart from its end had one point less and was never moved
        def polygon(points, start):
            b = fx.Bits()
            b.write(int(start), 4)
            b.write(0, 4)
            if start:  # fill style 1 on the left
                b.write(0, 1)
                b.write(2, 5)
                b.write(1, 1)
            for p, q in zip(points, points[1:]):
                fx._line_edge(b, p, q)
            b.write(0, 6)
            return b.bytes()

        triangle = [(0, 0), (200, 0), (200, 0), (0, -200), (0, 0)]
        square = [(0, 0), (200, 0), (200, -200), (0, -200), (0, 0)]
        first = bytes([1, 0]) + bytes((255, 0, 0, 255)) * 2 + bytes(1) + polygon(triangle, True)
        body = (struct.pack("<H", 7) + fx.rect(0, 200, -200, 0) * 2 + struct.pack("<I", len(first)) + first
                + polygon(square, False))
        _cid, start, end = morph.read_morph_shape(46, body)
        half = morph.interpolate(start, end, 32768).paths[0].contours
        self.assertEqual(half, [[(0, 0), (200, 0), (200, -100), (0, -200), (0, 0)]])
        self.assertEqual(end.paths[0].contours, [square])


if __name__ == "__main__":
    unittest.main()
