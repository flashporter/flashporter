#!/usr/bin/env python3
"""Tests of the one SWF body reader (tools/avm1/swf.py decompress) and of the tools that use it.

    python -m unittest discover tools/tests
"""
import contextlib
import io
import lzma
import struct
import sys
import tempfile
import unittest
import zlib
from pathlib import Path

TOOLS = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(TOOLS))
for folder in ("swfdraw", "avm1"):
    sys.path.insert(0, str(TOOLS / folder))
import port  # noqa: E402
import swf  # noqa: E402
import test_draw as fx  # noqa: E402


def compressed(fws):
    """(CWS, ZWS) of a FWS movie; a ZWS as Flash tools write it: the compressed length (of the LZMA data alone),
    5 LZMA properties, raw LZMA1"""
    body = fws[8:]
    cws = b"CWS" + fws[3:8] + zlib.compress(body)
    filters = [{"id": lzma.FILTER_LZMA1, "dict_size": 1 << 16, "lc": 3, "lp": 0, "pb": 2}]
    comp = lzma.LZMACompressor(format=lzma.FORMAT_RAW, filters=filters)
    stream = comp.compress(body) + comp.flush()
    props = bytes([(2 * 5 + 0) * 9 + 3]) + struct.pack("<I", 1 << 16)
    zws = b"ZWS" + fws[3:8] + struct.pack("<I", len(stream)) + props + stream
    return cws, zws


class TestDecompress(unittest.TestCase):
    def test_the_three_kinds_give_one_body(self):
        fws = fx.swf([fx.show_frame()])
        for data in (fws,) + compressed(fws):
            with self.subTest(sig=data[:3]):
                self.assertEqual(swf.decompress(data), fws[8:])

    def test_bad_input_names_the_file(self):
        with self.assertRaisesRegex(ValueError, r"^a\.swf: b'GIF' is not a SWF"):
            swf.decompress(b"GIF89a\0\0\0\0", "a.swf")
        with self.assertRaisesRegex(ValueError, "ZWS shorter than its header"):
            swf.decompress(b"ZWS\x0a" + bytes(8))
        fws = fx.swf([fx.show_frame()])
        zws = bytearray(compressed(fws)[1])
        zws[4:8] = struct.pack("<I", len(fws) + 1)
        with self.assertRaisesRegex(ValueError, "ZWS says %d bytes, %d decompressed" % (len(fws) + 1, len(fws))):
            swf.decompress(bytes(zws))

    def test_the_zws_length_leaves_out_the_properties(self):
        # The compressed length at byte 8 counts the LZMA data alone. Read as counting the 5 properties bytes
        # too, the last 5 bytes of the data were cut off: harmless only while the stream ends in an end
        # marker, which Flash's own writer leaves out.
        fws = fx.swf([fx.show_frame()])
        zws = compressed(fws)[1]
        fed = []
        real = lzma.LZMADecompressor

        class Spy:
            def __init__(self, **kw):
                self.d = real(**kw)

            def decompress(self, data):
                fed.append(bytes(data))
                return self.d.decompress(data)

        lzma.LZMADecompressor = Spy
        try:
            self.assertEqual(swf.decompress(zws), fws[8:])
        finally:
            lzma.LZMADecompressor = real
        self.assertEqual(fed, [zws[17:]])

    def test_a_zws_length_that_counts_the_properties_still_reads(self):
        # what this repo's swfedit wrote before: the length plus 5
        fws = fx.swf([fx.show_frame()])
        zws = bytearray(compressed(fws)[1])
        zws[8:12] = struct.pack("<I", len(zws) - 12)
        self.assertEqual(swf.decompress(bytes(zws)), fws[8:])


class TestPortSymbolId(unittest.TestCase):
    def test_every_kind_of_swf(self):
        # [Embed(source="x.swf", symbol="Name")]: a ZWS's export table was not read, so the port stopped
        fws = fx.swf([fx.sprite(7, [fx.show_frame()]), fx.symbol_class([(7, "art.Coin")]), fx.show_frame()])
        with tempfile.TemporaryDirectory() as tmp:
            for data in (fws,) + compressed(fws):
                with self.subTest(sig=data[:3]):
                    path = Path(tmp) / "x.swf"
                    path.write_bytes(data)
                    self.assertEqual(port.swf_symbol_id(path, "Coin"), 7)
                    self.assertIsNone(port.swf_symbol_id(path, "Gem"))

    def test_not_a_swf(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "x.swf"
            path.write_bytes(b"GIF89a")
            self.assertIsNone(port.swf_symbol_id(path, "Coin"))

    def test_a_corrupt_swf_stops_with_ports_message(self):
        # it ended in the traceback of zlib or lzma
        fws = fx.swf([fx.show_frame()])
        cws, zws = compressed(fws)
        with tempfile.TemporaryDirectory() as tmp:
            for data in (cws[:8] + b"not zlib data", zws[:12] + bytes([255]) * 30):
                with self.subTest(sig=data[:3]):
                    path = Path(tmp) / "x.swf"
                    path.write_bytes(data)
                    out = io.StringIO()
                    with contextlib.redirect_stdout(out), self.assertRaises(SystemExit):
                        port.swf_symbol_id(path, "Coin")
                    self.assertIn("the SWF cannot be unpacked", out.getvalue())


if __name__ == "__main__":
    unittest.main()
