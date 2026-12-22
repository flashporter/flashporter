#!/usr/bin/env python3
"""port.py convert_png: a large deflated picture of many colours has no run-length codes, for they need a block of their
own beside the pixels while they are read (Lume at 64 MB had no room for both, 2026-12-22); older files are made again.

    python -m unittest discover tools/tests
"""
import struct
import sys
import tempfile
import unittest
import zlib
from pathlib import Path

from PIL import Image

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import port  # noqa: E402


def many_colours(w, h):
    """no 256 colours are enough, in the whole picture or in one square of it"""
    img = Image.new("RGBA", (w, h))
    img.putdata([(x * 7 % 256, y * 5 % 256, (x ^ y) % 256, 255) for y in range(h) for x in range(w)])
    return img


class ArgbDirectTest(unittest.TestCase):
    def convert(self, w, h, deflate=True):
        with tempfile.TemporaryDirectory() as d:
            src, dst = Path(d) / "a.png", Path(d) / "a.argb"
            img = many_colours(w, h)
            img.save(src)
            port.convert_png(src, dst, rle=True, palette=True, deflate=deflate)
            return img, dst.read_bytes(), port.is_current_argb(dst, deflate)

    def test_large_is_plain(self):
        img, data, current = self.convert(160, 128)
        word, high, _packed, plain = struct.unpack_from("<4I", data)
        self.assertEqual((word & 0x03FFFFFF, high), (160, 128))
        self.assertEqual(word & (port.ARGB_RLE | port.ARGB_PALETTE), 0)
        self.assertTrue(word & port.ARGB_DEFLATE)
        self.assertEqual(plain, 160 * 128 * 4)
        pixels = zlib.decompressobj(-15).decompress(data[16:])
        r, g, b, a = img.getpixel((37, 5))
        self.assertEqual(struct.unpack_from("<I", pixels, (5 * 160 + 37) * 4)[0], a << 24 | r << 16 | g << 8 | b)
        self.assertTrue(current)

    def test_small_or_not_deflated_keeps_its_codes(self):
        for w, h, deflate in ((100, 100, True), (160, 128, False)):
            _img, data, current = self.convert(w, h, deflate)
            self.assertTrue(struct.unpack_from("<I", data)[0] & port.ARGB_RLE)
            self.assertTrue(current)

    def test_an_older_large_file_is_made_again(self):
        with tempfile.TemporaryDirectory() as d:
            old = Path(d) / "old.argb"
            flags = port.ARGB_RLE | port.ARGB_CHECKED | port.ARGB_TRIED | port.ARGB_DEFLATE
            old.write_bytes(struct.pack("<II", 160 | flags, 128))
            self.assertFalse(port.is_current_argb(old))
            old.write_bytes(struct.pack("<II", 100 | flags, 100))
            self.assertTrue(port.is_current_argb(old))


if __name__ == "__main__":
    unittest.main()
