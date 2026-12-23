"""raster.py with NumPy paints the bytes it paints without it (one sample after the other)"""
import random
import types
import unittest

import display
import raster
from swfread import IDENTITY_CX


def gradient(kind, spread, stops, focal=0.0):
    return types.SimpleNamespace(kind=kind, spread=spread, stops=stops, focal=focal)


@unittest.skipIf(raster.np is None, "NumPy is not installed")
class TestNumpyRows(unittest.TestCase):
    def layers(self, seed):
        r = random.Random(seed)
        bitmap = types.SimpleNamespace(width=9, height=7, rgba=bytes(r.randrange(256) for _ in range(9 * 7 * 4)))
        cxs = [IDENTITY_CX, (0.5, 1.2, 1.0, 0.7, 20.0, -30.0, 0.0, 12.0)]
        out = []
        for kind in ("linear", "radial", "focal"):
            for spread in (0, 1, 2):
                stops = [(20, 10, 200, 30, 255), (90, 250, 3, 77, r.randrange(256)), (90, 9, 9, 9, 128), (230, 0, 255, 128, 40)]
                inv = (r.uniform(100, 900), r.uniform(-90, 90), r.uniform(-90, 90), r.uniform(100, 900), -9000.0, -7000.0)
                out.append(display.GradientPaint(gradient(kind, spread, stops, 0.4), inv, r.choice(cxs)))
        for repeat in (False, True):
            out.append(display.BitmapPaint(bitmap, (0.31, 0.05, -0.07, 0.4, -2.0, -1.0), repeat, r.choice(cxs)))
        # one colour, translucent: over nothing, over the paints before, over itself
        out[2:2] = [raster.Solid((200, 30, 90, 77)), raster.Solid((10, 230, 90, 200))]
        out += [raster.Solid((9, 8, 7, 1)), raster.Solid((250, 230, 90, 254)), raster.Solid((1, 2, 3, 0))]
        mask = bytes(r.randrange(256) for _ in range(60 * 40))
        layers = []
        for i, paint in enumerate(out):
            points = [(r.uniform(-9, 69), r.uniform(-9, 49)) for _ in range(4)]
            layers.append(raster.Layer([points], paint, nonzero=bool(i & 1), mask=mask if i % 3 == 0 else None))
        return layers

    def test_same_bytes(self):
        for seed in range(6):
            for ss in (1, 4):
                quick = raster.render(60, 40, self.layers(seed), ss)
                real, raster.np = raster.np, None
                try:
                    slow = raster.render(60, 40, self.layers(seed), ss)
                finally:
                    raster.np = real
                self.assertEqual(quick, slow)
                self.assertTrue(any(quick))


if __name__ == "__main__":
    unittest.main()
