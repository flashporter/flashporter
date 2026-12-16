#!/usr/bin/env python3
"""Tests of tools/swfedit/swfedit.py: the byte-identical FWS round-trip, the
CWS and ZWS body round-trips, tag removal (inside sprites and the export
tables too), binary and image replacement, the header edits, long tags and the
error cases.

    python tools/swfedit/test_swfedit.py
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

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(HERE.parent / "avm1"))
import swf as avm1_swf  # noqa: E402
import swfedit  # noqa: E402


# --- SWFs built here ------------------------------------------------------------

def bits_bytes(*fields):
    """The bytes of (value, bits) fields, MSB first, padded to a whole byte."""
    out = n = 0
    for v, b in fields:
        out = (out << b) | (v & ((1 << b) - 1))
        n += b
    pad = -n % 8
    return (out << pad).to_bytes((n + pad) // 8, "big")


def rect(w, h):
    return bits_bytes((15, 5), (0, 15), (w, 15), (0, 15), (h, 15))


def tag(code, body=b""):
    if len(body) < 63:
        return struct.pack("<H", code << 6 | len(body)) + body
    return struct.pack("<HI", code << 6 | 63, len(body)) + body


def swf(*tags, version=8):
    body = rect(1600, 1200) + struct.pack("<HH", 24 << 8, 1) + b"".join(tags) + tag(0)
    return b"FWS" + bytes([version]) + struct.pack("<I", len(body) + 8) + body


def exports(*pairs):
    return tag(56, struct.pack("<H", len(pairs))
               + b"".join(struct.pack("<H", i) + n.encode() + b"\0" for i, n in pairs))


def symbol_class(*pairs):
    return tag(76, struct.pack("<H", len(pairs))
               + b"".join(struct.pack("<H", i) + n.encode() + b"\0" for i, n in pairs))


def binary_data(cid, data, reserved=0):
    return tag(87, struct.pack("<HI", cid, reserved) + data)


def background(rgb):
    return tag(9, bytes.fromhex(rgb))


def zws_alone(data):
    """A ZWS the way a Flash tool makes it: the .lzma header's properties and
    a raw LZMA1 stream (tools/swfexport's reading of ZWS)."""
    alone = lzma.compress(data[8:], format=lzma.FORMAT_ALONE)
    raw = alone[13:]
    return (b"ZWS" + data[3:4] + struct.pack("<I", len(data))
            + struct.pack("<I", len(raw)) + alone[:5] + raw)


def tags_of(data):
    """The tags of a FWS/CWS/ZWS as tools/avm1/swf.py reads them."""
    body = swfedit.decompress(data)
    _w, _h, at = avm1_swf.read_rect(body, 0)
    return list(avm1_swf.tag_stream(body[at + 4:]))


# --- the tests -------------------------------------------------------------------

class SwfEditTest(unittest.TestCase):
    def setUp(self):
        self._tmp = tempfile.TemporaryDirectory()
        self.dir = Path(self._tmp.name)

    def tearDown(self):
        self._tmp.cleanup()

    def run_main(self, argv):
        out, err = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            rc = swfedit.main(argv)
        return rc, out.getvalue(), err.getvalue()

    def edit(self, data, *ops):
        src = self.dir / "in.swf"
        src.write_bytes(data)
        out = self.dir / "out.swf"
        rc, stdout, stderr = self.run_main([str(src), "-o", str(out), *ops])
        return rc, out, stdout, stderr

    def edit_ok(self, data, *ops):
        rc, out, stdout, stderr = self.edit(data, *ops)
        self.assertEqual(rc, 0, stderr)
        return out.read_bytes(), stdout, stderr

    def edit_error(self, data, *ops):
        rc, out, _stdout, stderr = self.edit(data, *ops)
        self.assertEqual(rc, 1)
        self.assertFalse(out.exists(), "an error must not write the output")
        return stderr

    # --- round trips ---
    def test_repo_assemble_check_roundtrip(self):
        fixture = HERE.parent / "avm1" / "build" / "assemble_check.swf"
        if not fixture.exists():
            self.skipTest("tools/avm1/build/assemble_check.swf is not there")
        data = fixture.read_bytes()
        out, _stdout, _stderr = self.edit_ok(data)
        self.assertEqual(out, data)

    def test_fws_roundtrip_byte_identical(self):
        data = swf(background("102030"), binary_data(1, b"abc"), tag(1),
                   tag(2, b"x" * 100), exports((1, "a")))
        out, stdout, stderr = self.edit_ok(data)
        self.assertEqual(out, data)
        self.assertEqual(stderr, "")
        self.assertIn("tags: 6 -> 6", stdout)

    def test_roundtrip_keeps_a_non_canonical_long_header(self):
        # a short tag written with the long header: the input bytes stay
        body = b"abc"
        data = swf(struct.pack("<HI", 87 << 6 | 63, len(body)) + body, tag(1))
        out, _stdout, _stderr = self.edit_ok(data)
        self.assertEqual(out, data)

    def test_cws_roundtrip_body(self):
        plain = swf(binary_data(1, b"a"), tag(1), tag(2, b"y" * 80))
        body = plain[8:]
        cws = b"CWS" + plain[3:4] + struct.pack("<I", len(body) + 8) + zlib.compress(body)
        out, _stdout, _stderr = self.edit_ok(cws)
        self.assertEqual(out[:3], b"CWS")
        self.assertEqual(swfedit.decompress(out), body)
        # and --compress cws on a FWS
        out, _stdout, _stderr = self.edit_ok(plain, "--compress", "cws")
        self.assertEqual(out[:3], b"CWS")
        self.assertEqual(swfedit.decompress(out), body)

    def test_zws_roundtrip_body(self):
        plain = swf(binary_data(2, b"lzma" * 50), tag(1))
        out, _stdout, _stderr = self.edit_ok(plain, "--compress", "zws")
        self.assertEqual(out[:3], b"ZWS")
        self.assertEqual(swfedit.decompress(out), plain[8:])
        # the compressed length counts the LZMA data alone, not the 5 properties bytes before it
        self.assertEqual(struct.unpack_from("<I", out, 8)[0], len(out) - 17)
        # a ZWS in, a FWS out: the same body
        out, _stdout, _stderr = self.edit_ok(out, "--compress", "none")
        self.assertEqual(out[:3], b"FWS")
        self.assertEqual(out[8:], plain[8:])

    def test_zws_read_from_a_flash_style_stream(self):
        plain = swf(binary_data(4, b"alone header style"), tag(1))
        out, _stdout, _stderr = self.edit_ok(zws_alone(plain), "--compress", "none")
        self.assertEqual(out, plain)

    # --- tags ---
    def test_encode_tag_length_boundary(self):
        for n in (0, 62, 63, 64, 1000):
            body = b"z" * n
            raw = swfedit.encode_tag(1, body) + swfedit.encode_tag(0, b"")
            again = list(avm1_swf.tag_stream(raw))
            self.assertEqual([t.code for t in again], [1, 0])
            self.assertEqual(again[0].body, body)
            if n >= 63:
                self.assertEqual(struct.unpack_from("<H", raw, 0)[0], 1 << 6 | 63)
                self.assertEqual(struct.unpack_from("<I", raw, 2)[0], n)

    def test_remove_id(self):
        data = swf(background("000000"), binary_data(1, b"one"), binary_data(2, b"two"),
                   exports((1, "first"), (2, "second")),
                   symbol_class((1, "First"), (2, "Second")), tag(1))
        out, stdout, _stderr = self.edit_ok(data, "--remove-id", "1")
        tags = tags_of(out)
        self.assertEqual([t.code for t in tags], [9, 87, 56, 76, 1, 0])
        self.assertEqual(tags[1].body[6:], b"two")
        self.assertEqual(struct.unpack_from("<H", tags[2].body, 0)[0], 1)
        self.assertIn(b"second", tags[2].body)
        self.assertNotIn(b"first", tags[2].body)
        self.assertEqual(struct.unpack_from("<H", tags[3].body, 0)[0], 1)
        self.assertIn(b"Second", tags[3].body)
        self.assertNotIn(b"First", tags[3].body)
        m = avm1_swf.read(self.dir / "out.swf")
        self.assertEqual(m.exports, {2: "second"})
        self.assertIn("tags: 7 -> 6", stdout)

    def test_remove_id_in_sprite(self):
        sprite = tag(39, struct.pack("<HH", 50, 1)
                     + binary_data(7, b"inner") + tag(1) + tag(0))
        out, _stdout, _stderr = self.edit_ok(swf(sprite, binary_data(7, b"root")), "--remove-id", "7")
        tags = tags_of(out)
        self.assertEqual([t.code for t in tags], [39, 0])
        inner = list(avm1_swf.tag_stream(tags[0].body[4:]))
        self.assertEqual([t.code for t in inner], [1, 0])

    def test_remove_missing_id(self):
        err = self.edit_error(swf(tag(1)), "--remove-id", "999")
        self.assertIn("999", err)

    def test_remove_all_export_entries_drops_the_tag(self):
        out, _stdout, _stderr = self.edit_ok(swf(exports((5, "gone")), tag(1)), "--remove-id", "5")
        self.assertEqual([t.code for t in tags_of(out)], [1, 0])

    # --- replacement ---
    def test_replace_binary(self):
        payload = b"the new payload\x00\xff"
        file = self.dir / "payload.bin"
        file.write_bytes(payload)
        out, _stdout, _stderr = self.edit_ok(swf(binary_data(3, b"old", reserved=7)),
                                            "--replace-binary", "3", str(file))
        tags = tags_of(out)
        self.assertEqual(tags[0].code, 87)
        self.assertEqual(struct.unpack_from("<HI", tags[0].body, 0), (3, 7))
        self.assertEqual(tags[0].body[6:], payload)

    def test_replace_binary_missing_or_wrong_kind(self):
        file = self.dir / "payload.bin"
        file.write_bytes(b"x")
        err = self.edit_error(swf(binary_data(3, b"old")), "--replace-binary", "9", str(file))
        self.assertIn("DefineBinaryData", err)
        image = swf(tag(21, struct.pack("<H", 5) + b"\xff\xd8jpeg"))
        err = self.edit_error(image, "--replace-binary", "5", str(file))
        self.assertIn("DefineBinaryData", err)

    def test_replace_image(self):
        data = swf(tag(21, struct.pack("<H", 5) + b"\xff\xd8old"))
        png = b"\x89PNG\r\n\x1a\n" + b"rest"
        file = self.dir / "pic.png"
        file.write_bytes(png)
        out, _stdout, stderr = self.edit_ok(data, "--replace-image", "5", str(file))
        self.assertEqual(stderr, "")
        tags = tags_of(out)
        self.assertEqual(tags[0].body[:2], struct.pack("<H", 5))
        self.assertEqual(tags[0].body[2:], png)
        # a file of another kind: a warning, the bytes still go in
        file = self.dir / "pic.txt"
        file.write_bytes(b"not an image")
        out, _stdout, stderr = self.edit_ok(data, "--replace-image", "5", str(file))
        self.assertIn("warning", stderr)
        self.assertEqual(tags_of(out)[0].body[2:], b"not an image")

    def test_replace_image_lossless(self):
        zdata = zlib.compress(b"\x00\x00\x00\xff")
        data = swf(tag(36, struct.pack("<HBHH", 9, 5, 1, 1) + zdata))
        payload = struct.pack("<BHH", 5, 1, 1) + zdata
        file = self.dir / "pixel.bin"
        file.write_bytes(payload)
        out, _stdout, stderr = self.edit_ok(data, "--replace-image", "9", str(file))
        self.assertEqual(stderr, "")
        self.assertEqual(tags_of(out)[0].body, struct.pack("<H", 9) + payload)

    def test_replace_image_wrong_kind(self):
        file = self.dir / "pic.png"
        file.write_bytes(b"\x89PNG\r\n\x1a\n")
        err = self.edit_error(swf(binary_data(5, b"x")), "--replace-image", "5", str(file))
        self.assertIn("DefineBits", err)

    # --- header ---
    def test_set_background_and_version(self):
        out, _stdout, _stderr = self.edit_ok(swf(background("000000"), tag(1), version=8),
                                            "--set-background", "FF8000", "--set-version", "10")
        self.assertEqual(out[3], 10)
        tags = tags_of(out)
        self.assertEqual((tags[0].code, tags[0].body), (9, b"\xff\x80\x00"))
        self.assertEqual(swfedit.read(self.dir / "out.swf").frame_rate, 24 << 8)

    def test_set_background_inserted(self):
        out, _stdout, _stderr = self.edit_ok(swf(tag(1)), "--set-background", "#102030")
        tags = tags_of(out)
        self.assertEqual((tags[0].code, tags[0].body), (9, b"\x10\x20\x30"))

    def test_set_background_bad_color(self):
        err = self.edit_error(swf(tag(1)), "--set-background", "red")
        self.assertIn("RRGGBB", err)

    def test_set_version_range(self):
        err = self.edit_error(swf(tag(1)), "--set-version", "256")
        self.assertIn("0..255", err)

    # --- listing and errors ---
    def test_list_writes_nothing(self):
        src = self.dir / "in.swf"
        src.write_bytes(swf(binary_data(3, b"x"), tag(1)))
        out = self.dir / "out.swf"
        rc, stdout, _stderr = self.run_main([str(src), "-o", str(out), "--list"])
        self.assertEqual(rc, 0)
        self.assertFalse(out.exists())
        self.assertIn("FWS 8, 80x60, 24 fps", stdout)
        self.assertIn("87 DefineBinaryData id 3, 7 bytes", stdout)
        self.assertIn("0 End, 0 bytes", stdout)

    def test_not_a_swf(self):
        src = self.dir / "bad.swf"
        src.write_bytes(b"not a swf at all")
        rc, _stdout, stderr = self.run_main([str(src), "-o", str(self.dir / "out.swf")])
        self.assertEqual(rc, 1)
        self.assertIn("error", stderr)

    def test_missing_input(self):
        rc, _stdout, stderr = self.run_main([str(self.dir / "none.swf"), "-o", str(self.dir / "out.swf")])
        self.assertEqual(rc, 1)
        self.assertIn("error", stderr)

    def test_no_output_and_no_list(self):
        src = self.dir / "in.swf"
        src.write_bytes(swf(tag(1)))
        rc, _stdout, stderr = self.run_main([str(src)])
        self.assertEqual(rc, 1)
        self.assertIn("-o", stderr)


if __name__ == "__main__":
    unittest.main()
