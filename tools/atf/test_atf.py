"""python -m unittest test_atf (in tools/atf): the ETC1 blocks read back with a decoder written from the format alone"""
import unittest

import numpy as np
from PIL import Image

import atf

TABLE = [[2, 8], [5, 17], [9, 29], [13, 42], [18, 60], [24, 80], [33, 106], [47, 183]]


def decode(blocks, w, h):
    out = np.zeros((h, w, 3), np.uint8)
    for b in range(w * h // 16):
        hi, lo = (int.from_bytes(blocks[b * 8 + i:b * 8 + i + 4], "big") for i in (0, 4))
        base = [[], []]
        for c in range(3):
            v = hi >> (24 - 8 * c) & 255
            if hi & 2:
                a, d = v >> 3, (v & 7) - (8 if v & 4 else 0)
                pair = [a, a + d]
                assert 0 <= a + d <= 31
                pair = [x << 3 | x >> 2 for x in pair]
            else:
                pair = [(v >> 4) * 17, (v & 15) * 17]
            base[0].append(pair[0])
            base[1].append(pair[1])
        for x in range(4):
            for y in range(4):
                half = (y if hi & 1 else x) >> 1
                bit = x * 4 + y
                m = TABLE[hi >> (2 if half else 5) & 7][lo >> bit & 1] * (-1 if lo >> (16 + bit) & 1 else 1)
                out[b // (w // 4) * 4 + y, b % (w // 4) * 4 + x] = np.clip(np.array(base[half]) + m, 0, 255)
    return out


class Etc1(unittest.TestCase):
    def picture(self):
        y, x = np.mgrid[0:32, 0:32]
        px = np.stack([x * 8, y * 8, 128 + (x - y) * 2, np.where(x < 16, 255, y * 8)], -1).astype(np.uint8)
        px[8:16, 8:16, :3] = (250, 10, 10)
        px[8:16, 10:16, :3] = (10, 10, 250)
        return px

    def test_close_to_the_picture(self):
        px = self.picture()
        got = decode(atf.etc1(px[:, :, :3]), 32, 32)
        error = np.abs(got.astype(int) - px[:, :, :3])
        self.assertLess(error.mean(), 6)
        self.assertLess(np.abs(got[8:16, 10:16].astype(int) - (10, 10, 250)).max(), 24)

    def test_one_colour(self):
        px = np.full((4, 4, 3), 200, np.uint8)
        self.assertLess(np.abs(decode(atf.etc1(px), 4, 4).astype(int) - 200).max(), 4)

    def test_header_and_empty_levels(self):
        px = self.picture()
        data = atf.write(Image.fromarray(px, "RGBA"), 16)
        fmt, w, h, mips, version, at = atf.header(data)
        self.assertEqual((fmt, w, h, mips, version), (atf.RAW_COMPRESSED_ALPHA, 32, 32, 3, 3))
        self.assertEqual(int.from_bytes(data[8:12], "big"), len(data) - 12)
        parts = atf._blocks(data, at, 12, 4)
        self.assertEqual([len(p) for p in parts], [0, 0, 0, 0, 0, 0, 16 * 16, 0, 0, 0, 8 * 8, 0])
        small = np.asarray(Image.fromarray(px[:, :, :3], "RGB").resize((8, 8), Image.Resampling.BOX)).astype(int)
        self.assertLess(np.abs(decode(parts[10][:32], 8, 8)[:, :4] - small[:, :4]).mean(), 24)
        alpha = decode(parts[6][128:], 16, 16)[:, :, 0].astype(int)
        self.assertLess(np.abs(alpha[:, :8] - 255).max(), 4)
        solid = atf.write(Image.fromarray(px[:, :, :3], "RGB"))
        self.assertEqual(atf.header(solid)[0], atf.RAW_COMPRESSED)

    def test_not_an_atf(self):
        with self.assertRaises(ValueError):
            atf.read(b"\x89PNG" + bytes(20))
        with self.assertRaises(ValueError):
            atf.write(Image.new("RGBA", (30, 32)))


if __name__ == "__main__":
    unittest.main()
