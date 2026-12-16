"""Synthetic paired edge streams, exercised through the movie reader and display list."""
import struct
import unittest
import test_draw as fx
import display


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
    bounds = fx.rect(0, 200, -200, 200 if a or b else 0)
    header = struct.pack("<H", cid) + bounds * 2
    if code == 84:
        header += bounds * 2 + bytes(1)
    first = bytes([1, 0]) + bytes(colors[0]) + bytes(colors[1]) + bytes(1) + edges(a, True)
    return fx.tag(code, header + struct.pack("<I", len(first)) + first + edges(b, False))


class MorphTimeline(unittest.TestCase):
    def test_morph_paint_transforms(self):
        import morph
        import shape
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
        import morph
        colors = ((0, 0, 0, 255), (0, 0, 255, 255))
        for code in (46, 84):
            with self.subTest(tag=code):
                movie = fx.load(fx.swf([morph_tag(code, None, None, colors=colors)]))
                start, end = movie.morphshapes[7]
                self.assertEqual(start.paths[0].fill.color, colors[0])
                self.assertEqual(end.paths[0].fill.color, colors[1])
                self.assertEqual(morph.interpolate(start, end, 0).paths[0].fill.color, colors[0])
                self.assertEqual(morph.interpolate(start, end, 65535).paths[0].fill.color, colors[1])

    def test_draw_morph_by_id(self):
        movie = fx.load(fx.swf([morph_tag(46, None, None)]))
        w, h, rgba = fx.draw.render(movie, 7, ss=1)
        self.assertEqual((w, h), (10, 10))
        self.assertEqual(fx.pixel(rgba, w, 5, 5), (255, 0, 0, 255))

    def test_paired_edges_and_ratio(self):
        for code in (46, 84):
            for a, b in [(None, 200), (200, None), (20, 200), (200, 200)]:
                with self.subTest(tag=code, start=a, end=b):
                    tags = [morph_tag(code, a, b), fx.place2(7, 1), fx.show_frame(),
                            fx.tag(26, struct.pack("<BHH", 17, 1, 32768)), fx.show_frame(),
                            fx.tag(70, struct.pack("<HHH", 17, 1, 65535)), fx.show_frame(),
                            fx.show_frame(), morph_tag(code, a, b, 8),
                            fx.tag(28, struct.pack("<H", 1)),  # remove, then place anew: no ratio inherited
                            fx.place2(8, 1), fx.show_frame()]
                    movie = fx.load(fx.swf(tags))
                    heights = []
                    for i, items in enumerate(display.states(movie.root), 1):
                        layers = display.expand(movie, items, i)
                        self.assertEqual(len(layers), 1)
                        contour = layers[0].data.paths[0].contours[0]
                        heights.append(max(y for x, y in contour))
                    x, y = (a or 0) / 2, (b or 0) / 2
                    self.assertEqual(heights, [x, round((x + y) / 2), y, y, x])


if __name__ == "__main__":
    unittest.main()
