#!/usr/bin/env python3
"""Tests of tools/swfexport/export_assets.py: the PNG writer and reader,
lossless decoding (palette, 15-bit, 32-bit), the tag walk (sprites too), the
symbol table CSV, a malformed tag that must not stop the export, ZWS, and the
command end to end on SWFs built here in memory.

    python tools/swfexport/test_export_assets.py
"""
import contextlib
import io
import json
import lzma
import struct
import sys
import tempfile
import unittest
from unittest import mock
import zlib
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import export_assets as ea  # noqa: E402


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


def zws(data):
    """The SWF's body as a ZWS: header, compressed length (of the LZMA data alone), 5 LZMA properties, raw LZMA1."""
    body = data[8:]
    alone = lzma.compress(body, format=lzma.FORMAT_ALONE)  # 13-byte header: props, dict, size
    raw = alone[13:]
    return (b"ZWS" + data[3:4] + struct.pack("<I", len(data))
            + struct.pack("<I", len(raw)) + alone[:5] + raw)


def exports(*pairs):
    return tag(56, struct.pack("<H", len(pairs))
               + b"".join(struct.pack("<H", i) + n.encode() + b"\0" for i, n in pairs))


def symbol_class(*pairs):
    return tag(76, struct.pack("<H", len(pairs))
               + b"".join(struct.pack("<H", i) + n.encode() + b"\0" for i, n in pairs))


def argb(rgba):
    """RGBA pixels as DefineBitsLossless2 format 5 stores them: A, R, G, B."""
    out = bytearray()
    for i in range(0, len(rgba), 4):
        r, g, b, a = rgba[i:i + 4]
        out += bytes((a, r, g, b))
    return bytes(out)


def lossless2(cid, w, h, rgba, fmt=5, palette=None):
    body = struct.pack("<HBHH", cid, fmt, w, h)
    if fmt == 3:
        body += bytes([len(palette) - 1])
        raw = b"".join(palette) + b"".join(rgba)
    elif fmt == 5:
        raw = argb(rgba)
    else:
        raw = rgba
    return tag(36, body + zlib.compress(raw))


def define_sound(cid, data=b"\x01\x02\x03\x04", fmt=0, rate=1, bits=8, stereo=False, samples=4):
    flags = fmt << 4 | rate << 2 | (1 if bits == 16 else 0) << 1 | (1 if stereo else 0)
    return tag(14, struct.pack("<HBI", cid, flags, samples) + data)


def binary_data(cid, data):
    return tag(87, struct.pack("<HI", cid, 0) + data)


def edit_text(cid, text, w=2000, h=400):
    return tag(37, struct.pack("<H", cid) + rect(w, h) + bytes((0x80, 0)) + b"\0" + text.encode() + b"\0")


def font_info(font, codes, name=b"Arial"):
    return tag(13, struct.pack("<H", font) + bytes([len(name)]) + name + bytes([0]) + bytes(codes))


def define_text(cid, font, glyphs, w=1000, h=500):
    body = struct.pack("<H", cid) + rect(w, h) + b"\0"  # identity matrix
    body += bytes((2, 2))  # glyph bits, advance bits
    body += bytes((0x0F,))  # has font, color, x offset, y offset
    body += struct.pack("<H", font) + b"\x10\x20\x30" + struct.pack("<hh", 5, 7) + struct.pack("<H", 240)
    body += bytes((len(glyphs),))
    body += bits_bytes(*[f for g in glyphs for f in ((g, 2), (1, 2))])
    return tag(11, body + b"\0")


class ExportTest(unittest.TestCase):
    def setUp(self):
        self._tmp = tempfile.TemporaryDirectory()
        self.dir = Path(self._tmp.name)

    def tearDown(self):
        self._tmp.cleanup()

    def export(self, data, types=None, manifest=True):
        swf_path = self.dir / "in.swf"
        swf_path.write_bytes(data)
        out = self.dir / "out"
        argv = [str(swf_path), str(out)]
        if types:
            argv += ["--types", types]
        if manifest:
            argv += ["--manifest"]
        with contextlib.redirect_stdout(io.StringIO()):
            rc = ea.main(argv)
        man = json.loads((out / "manifest.json").read_text(encoding="utf-8")) if manifest else None
        return rc, out, man

    # --- PNG ---
    def test_png_roundtrip(self):
        rgba = bytes([255, 0, 0, 255, 0, 255, 0, 128, 0, 0, 255, 0, 1, 2, 3, 4])
        png = ea.png_bytes(2, 2, rgba)
        self.assertEqual(png[:8], b"\x89PNG\r\n\x1a\n")
        self.assertEqual(ea.decode_png(png), (2, 2, rgba))
        # every chunk's CRC
        p = 8
        while p + 8 <= len(png):
            n = struct.unpack_from(">I", png, p)[0]
            kind, chunk = png[p + 4:p + 8], png[p + 8:p + 8 + n]
            self.assertEqual(struct.unpack_from(">I", png, p + 8 + n)[0],
                             zlib.crc32(kind + chunk) & 0xFFFFFFFF, kind)
            p += 12 + n

    def test_png_gray(self):
        png = ea.png_bytes(3, 1, b"\x00\x80\xff", color_type=0)
        w, h, rgba = ea.decode_png(png)
        self.assertEqual((w, h), (3, 1))
        self.assertEqual(rgba, bytes([0, 0, 0, 255, 128, 128, 128, 255, 255, 255, 255, 255]))

    def test_png_length_checked(self):
        with self.assertRaises(ValueError):
            ea.png_bytes(2, 2, b"\0" * 3)

    # --- lossless ---
    def test_lossless_palette_padded(self):
        # 3x2, 2 colors: each row of 3 indices is padded to 4 bytes
        palette = [b"\xff\x00\x00", b"\x00\xff\x00"]
        raw = b"".join(palette) + bytes([0, 1, 0, 0]) + bytes([1, 0, 0, 0])
        rgba = ea.lossless_rgba(3, 3, 2, raw, alpha=False)
        self.assertEqual(rgba, bytes([255, 0, 0, 255, 0, 255, 0, 255, 255, 0, 0, 255,
                                      0, 255, 0, 255, 255, 0, 0, 255, 255, 0, 0, 255]))

    def test_lossless_color_outside_the_palette(self):
        # one wrong pixel lost the whole picture
        self.assertEqual(ea.lossless_rgba(3, 2, 1, b"\xff\x00\x00" + bytes([0, 7, 0, 0]), alpha=False), bytes([255, 0, 0, 255, 0, 0, 0, 255]))
        self.assertEqual(ea.lossless_rgba(3, 2, 1, b"\x0a\x14\x1e\xff" + bytes([0, 7, 0, 0]), alpha=True), bytes([10, 20, 30, 255, 0, 0, 0, 0]))

    def test_lossless_palette_alpha(self):
        palette = [b"\x0a\x14\x1e\x80", b"\x28\x32\x3c\xff"]
        raw = b"".join(palette) + bytes([1, 0, 0, 0])  # the row is padded to 4
        self.assertEqual(ea.lossless_rgba(3, 2, 1, raw, alpha=True),
                         bytes([40, 50, 60, 255, 10, 20, 30, 128]))

    def test_lossless_argb32(self):
        raw = bytes([128, 10, 20, 30, 255, 40, 50, 60])  # A, R, G, B
        self.assertEqual(ea.lossless_rgba(5, 2, 1, raw, alpha=True),
                         bytes([10, 20, 30, 128, 40, 50, 60, 255]))
        # without alpha the first byte is reserved
        self.assertEqual(ea.lossless_rgba(5, 2, 1, raw, alpha=False),
                         bytes([10, 20, 30, 255, 40, 50, 60, 255]))

    def test_lossless_15bit_padded(self):
        # 3x1: 6 bytes of pixels, padded to 8; red 31, green 31, blue 31
        raw = struct.pack("<HHHH", 31 << 10, 31 << 5, 31, 0)
        self.assertEqual(ea.lossless_rgba(4, 3, 1, raw, alpha=False),
                         bytes([255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255]))

    def test_lossless_bad_data(self):
        with self.assertRaises(ValueError):
            ea.lossless_rgba(5, 4, 4, b"\0" * 8, alpha=True)
        with self.assertRaises(ValueError):
            ea.lossless_rgba(9, 1, 1, b"\0" * 4, alpha=False)

    # --- tags ---
    def test_tag_walk_sprite(self):
        sprite = tag(39, struct.pack("<HH", 50, 1) + binary_data(2, b"in a sprite") + tag(0))
        rc, out, man = self.export(swf(binary_data(1, b"at the root"), sprite), "binary")
        self.assertEqual(rc, 0)
        self.assertEqual((out / "binary" / "1.bin").read_bytes(), b"at the root")
        self.assertEqual((out / "binary" / "2.bin").read_bytes(), b"in a sprite")
        self.assertEqual(sorted(a["id"] for a in man["assets"]), [1, 2])

    def test_malformed_tag_does_not_stop(self):
        bad = tag(36, struct.pack("<HBHH", 1, 5, 2, 2) + b"\x00\x00")  # not zlib
        rc, out, man = self.export(swf(bad, binary_data(2, b"after")))
        self.assertEqual(rc, 0)  # the binary one was exported
        self.assertTrue((out / "binary" / "2.bin").exists())
        self.assertFalse((out / "image").exists())
        self.assertTrue(any("DefineBitsLossless2" in e["where"] for e in man["errors"]), man["errors"])

    def test_reader_crash_falls_back_to_raw_tags(self):
        # make the avm1 reader raise, whatever SWF stops it today: the raw tag walk
        # must still export, and the error must say what stopped the reader
        from unittest import mock
        with mock.patch.object(ea.swf, "read", side_effect=RuntimeError("forced reader failure")):
            rc, out, man = self.export(swf(binary_data(7, b"still here")), "binary")
        self.assertEqual(rc, 0)
        self.assertTrue(any(e["error"] == "the avm1 reader stopped: RuntimeError: forced reader failure"
                            for e in man["errors"]), man["errors"])
        self.assertEqual((out / "binary" / "7.bin").read_bytes(), b"still here")

    def test_truncated_placement_still_exports(self):
        # a PlaceObject2 whose matrix bit is set but has no bytes: the avm1 reader
        # used to raise on it and now reads past it; either way the binary survives
        broken = tag(26, struct.pack("<BH", 0x04, 0))
        rc, out, man = self.export(swf(broken, binary_data(7, b"still here")), "binary")
        self.assertEqual((out / "binary" / "7.bin").read_bytes(), b"still here")

    def test_zws(self):
        data = zws(swf(binary_data(3, b"lzma")))
        rc, out, man = self.export(data, "binary")
        self.assertEqual(rc, 0)
        self.assertEqual((out / "binary" / "3.bin").read_bytes(), b"lzma")

    def test_not_a_swf(self):
        rc, out, man = self.export(b"not a swf at all", "binary")
        self.assertEqual(rc, 1)
        self.assertTrue(man["errors"])

    # --- symbols ---
    def test_symbolclass_csv(self):
        rc, out, man = self.export(swf(
            exports((8, "linkage")), symbol_class((0, "Main"), (8, "com.foo.Bar"), (9, "has,comma"))),
            "symbolclass")
        self.assertEqual(rc, 0)
        rows = (out / "symbols.csv").read_text(encoding="utf-8").splitlines()
        self.assertEqual(rows[0], "id,name,kind")
        self.assertIn("0,Main,main", rows)
        self.assertIn("8,com.foo.Bar,export+symbolclass", rows)
        self.assertIn('9,"has,comma",symbolclass', rows)
        self.assertEqual(man["assets"][0]["output"], "symbols.csv")

    # --- sound ---
    def test_sound_mp3_passthrough(self):
        mp3 = b"\xff\xfb\x90\x00fake mp3"
        # DefineSound MP3 data starts with the two-byte SeekSamples field: it is not part of the MP3
        rc, out, man = self.export(swf(define_sound(4, b"\x00\x00" + mp3, fmt=2, rate=3)), "sound")
        self.assertEqual((out / "sound" / "4.mp3").read_bytes(), mp3)
        self.assertEqual(man["assets"][0]["type"], "sound")
        self.assertIn("seek 0", str(man["assets"][0]["notes"]))

    def test_sound_mp3_negative_seek(self):
        frames = b"\xff\xfb\x90\x00negative seek"
        rc, out, man = self.export(swf(define_sound(7, struct.pack("<h", -5) + frames, fmt=2)), "sound")
        self.assertEqual((out / "sound" / "7.mp3").read_bytes(), frames)
        self.assertIn("seek -5", str(man["assets"][0]["notes"]))

    def test_sound_mp3_short_data(self):
        for cid, payload in ((8, b""), (9, b"\xff")):
            rc, out, man = self.export(swf(define_sound(cid, payload, fmt=2)), "sound")
            self.assertEqual((out / "sound" / ("%d.mp3" % cid)).read_bytes(), payload)
            self.assertIn("short data", str(man["assets"][0]["notes"]))

    def test_sound_pcm_wav(self):
        pcm = struct.pack("<4h", 1, -2, 3, -4)
        rc, out, man = self.export(swf(define_sound(5, pcm, fmt=3, rate=2, bits=16, stereo=True)), "sound")
        wav = (out / "sound" / "5.wav").read_bytes()
        self.assertEqual(wav[:4], b"RIFF")
        self.assertEqual(struct.unpack_from("<I", wav, 4)[0], 36 + len(pcm))
        self.assertEqual(wav[8:16], b"WAVEfmt ")
        _size, fmt, channels, rate, _bps, block, bits = struct.unpack_from("<IHHIIHH", wav, 16)
        self.assertEqual((fmt, channels, rate, bits), (1, 2, 22050, 16))
        self.assertEqual(wav[-len(pcm):], pcm)

    def test_sound_adpcm_dumped(self):
        rc, out, man = self.export(swf(define_sound(6, b"\x01\x02", fmt=1)), "sound")
        self.assertEqual((out / "sound" / "6.adpcm").read_bytes(), b"\x01\x02")
        self.assertTrue(man["assets"][0]["notes"])

    # --- text ---
    def test_text_glyphs_mapped(self):
        rc, out, man = self.export(swf(font_info(5, [0, ord("a"), ord("b")]),
                                       define_text(12, 5, [1, 2])), "text")
        text = (out / "text" / "12.txt").read_text(encoding="utf-8")
        self.assertIn("'ab'", text)
        self.assertIn("bounds x 0..1000 y 0..500", text)

    def test_edit_text_initial_text(self):
        rc, out, man = self.export(swf(edit_text(13, "hello <b>world</b>")), "text")
        text = (out / "text" / "13.txt").read_text(encoding="utf-8")
        self.assertIn("initial text 'hello <b>world</b>'", text)
        self.assertIn("bounds x 0..2000 y 0..400", text)

    # --- images end to end ---
    def test_image_named_by_symbol(self):
        # opaque: a DefineBitsLossless2 color with alpha below 255 is unpremultiplied (the test below)
        rgba = bytes([1, 2, 3, 255, 5, 6, 7, 255, 9, 10, 11, 255, 13, 14, 15, 255])
        rc, out, man = self.export(swf(lossless2(20, 2, 2, rgba), exports((20, "pic"))), "image")
        png = (out / "image" / "20_pic.png").read_bytes()
        self.assertEqual(ea.decode_png(png), (2, 2, ea.unpremultiply(rgba)))
        self.assertEqual(man["assets"][0]["name"], "pic")
        self.assertEqual(man["assets"][0]["bytes"], len(png))

    def test_lossless2_colors_unpremultiplied(self):
        # DefineBitsLossless2 keeps its colors multiplied by alpha; a PNG keeps them straight
        # (FFDec's arithmetic, as as3export/embeds.py: 128 at alpha 128 is 255, 64 at 128 is 127)
        rgba = bytes([128, 64, 0, 128, 0, 0, 0, 0, 10, 20, 30, 255, 51, 0, 51, 51])
        rc, out, man = self.export(swf(lossless2(22, 2, 2, rgba)), "image")
        w, h, got = ea.decode_png((out / "image" / "22.png").read_bytes())
        self.assertEqual(got, bytes([255, 127, 0, 128, 0, 0, 0, 0, 10, 20, 30, 255, 255, 0, 255, 51]))

    def test_jpeg3_alpha_parts(self):
        # a tiny JPEG header (SOI, SOF0 8x4, EOI) and its alpha
        jpeg = (b"\xff\xd8" + b"\xff\xc0" + struct.pack(">H", 11) + b"\x08"
                + struct.pack(">HH", 4, 8) + b"\x03" + b"\0" * 6 + b"\xff\xd9")
        alpha = bytes(range(32))
        body = struct.pack("<HI", 21, len(jpeg)) + jpeg + zlib.compress(alpha)
        rc, out, man = self.export(swf(tag(35, body)), "image")
        self.assertEqual((out / "image" / "21.jpg").read_bytes(), jpeg)
        w, h, rgba = ea.decode_png((out / "image" / "21_alpha.png").read_bytes())
        self.assertEqual((w, h), (8, 4))
        self.assertEqual(rgba[0::4], alpha)

    def jpeg3_with_pillow(self, cid, alpha_of):
        try:
            from PIL import Image
        except ImportError:
            self.skipTest("Pillow is not installed")
        im = Image.new("RGB", (4, 2))
        im.putdata([(255, 0, 0), (0, 255, 0), (0, 0, 255), (255, 255, 255)] * 2)
        buf = io.BytesIO()
        im.save(buf, "JPEG", quality=95)
        jpeg = buf.getvalue()
        with Image.open(io.BytesIO(jpeg)) as img:
            pixels = img.convert("RGBA").tobytes()
        alpha = alpha_of(8)
        body = struct.pack("<HI", cid, len(jpeg)) + jpeg + zlib.compress(alpha)
        return jpeg, alpha, pixels, swf(tag(35, body))

    def test_jpeg3_jpeg_alpha_merged_with_pillow(self):
        jpeg, alpha, pixels, data = self.jpeg3_with_pillow(24, lambda n: bytes(range(0, 8 * n, 8)))
        rc, out, man = self.export(data, "image")
        self.assertEqual([a["output"] for a in man["assets"]], ["image/24.png"])
        w, h, rgba = ea.decode_png((out / "image" / "24.png").read_bytes())
        self.assertEqual((w, h), (4, 2))
        self.assertEqual(rgba[3::4], alpha)
        # the colours as Pillow decodes them, made straight (jpeg3_straight)
        merged = bytearray(pixels)
        merged[3::4] = alpha
        self.assertEqual(rgba, ea.jpeg3_straight(bytes(merged)))
        self.assertEqual(rgba[0:4], bytes([0, 0, 0, 0]))      # alpha 0: no colour left
        self.assertEqual(rgba[12:16], bytes([255, 255, 255, 24]))   # white at alpha 24: still white
        self.assertEqual(man["errors"], [])

    def test_jpeg3_straight(self):
        # premultiplied colours clamped to alpha, then c * 255 // a (FFDec's floor(c * 255.0 / a))
        self.assertEqual(ea.jpeg3_straight(bytes([200, 100, 50, 128, 64, 64, 64, 64, 9, 8, 7, 0, 1, 2, 3, 255])),
                         bytes([255, 199, 99, 128, 255, 255, 255, 64, 0, 0, 0, 0, 1, 2, 3, 255]))

    def test_jpeg3_jpeg_alpha_parts_without_pillow(self):
        jpeg, alpha, _pixels, data = self.jpeg3_with_pillow(25, lambda n: b"\x80" * n)
        with mock.patch.object(ea, "_pillow", return_value=None):
            rc, out, man = self.export(data, "image")
        self.assertEqual([a["output"] for a in man["assets"]], ["image/25.jpg", "image/25_alpha.png"])
        self.assertEqual((out / "image" / "25.jpg").read_bytes(), jpeg)
        self.assertIn("no Pillow", man["assets"][1]["notes"][0])

    def test_jpeg3_jpeg_alpha_of_another_size_keeps_the_parts(self):
        jpeg, alpha, _pixels, data = self.jpeg3_with_pillow(26, lambda n: b"\x80" * (n + 1))
        rc, out, man = self.export(data, "image")
        self.assertEqual([a["output"] for a in man["assets"]], ["image/26.jpg", "image/26_alpha.bin"])

    def test_jpeg3_png_alpha_merged(self):
        rgba = bytes([1, 2, 3, 255, 4, 5, 6, 255])
        png = ea.png_bytes(2, 1, rgba)
        body = struct.pack("<HI", 23, len(png)) + png + zlib.compress(bytes([10, 20]))
        rc, out, man = self.export(swf(tag(35, body)), "image")
        self.assertEqual(ea.decode_png((out / "image" / "23.png").read_bytes()),
                         (2, 1, bytes([1, 2, 3, 10, 4, 5, 6, 20])))
        self.assertEqual([a["output"] for a in man["assets"]], ["image/23.png"])

    def test_jpeg4(self):
        """DefineBitsJPEG4 (90): as DefineBitsJPEG3, with a deblocking strength before the image"""
        rgba = bytes([1, 2, 3, 255, 4, 5, 6, 255])
        png = ea.png_bytes(2, 1, rgba)
        body = struct.pack("<HIH", 23, len(png), 0x0100) + png + zlib.compress(bytes([10, 20]))
        rc, out, man = self.export(swf(tag(90, body)), "image")
        self.assertEqual(ea.decode_png((out / "image" / "23.png").read_bytes()),
                         (2, 1, bytes([1, 2, 3, 10, 4, 5, 6, 20])))
        self.assertEqual([a["tag"] for a in man["assets"]], ["DefineBitsJPEG4"])

    def test_jpeg_without_alpha_data(self):
        jpeg = b"\xff\xd8fake\xff\xd9"
        for code, extra in ((35, b""), (90, b"\0\0")):
            rc, out, man = self.export(swf(tag(code, struct.pack("<HI", 22, len(jpeg)) + extra + jpeg)), "image")
            self.assertEqual((out / "image" / "22.jpg").read_bytes(), jpeg)
            self.assertEqual(man["errors"], [])

    def test_jpeg2_passthrough(self):
        jpeg = b"\xff\xd8fake\xff\xd9"
        rc, out, man = self.export(swf(tag(21, struct.pack("<H", 22) + jpeg)), "image")
        self.assertEqual((out / "image" / "22.jpg").read_bytes(), jpeg)

    def test_jpeg2_erroneous_header_removed(self):
        # before SWF 8: FF D9 FF D8 in front of the real SOI
        jpeg = b"\xff\xd8fake\xff\xd9"
        rc, out, man = self.export(swf(tag(21, struct.pack("<H", 24) + b"\xff\xd9\xff\xd8" + jpeg)), "image")
        self.assertEqual((out / "image" / "24.jpg").read_bytes(), jpeg)
        self.assertIn("erroneous FF D9 FF D8 header", str(man["assets"][0]["notes"]))

    def test_jpeg3_erroneous_header_removed(self):
        # the header must go before the SOF is looked for, or the alpha's size is not known
        jpeg = (b"\xff\xd8" + b"\xff\xc0" + struct.pack(">H", 11) + b"\x08"
                + struct.pack(">HH", 4, 8) + b"\x03" + b"\0" * 6 + b"\xff\xd9")
        bad = b"\xff\xd9\xff\xd8" + jpeg
        body = struct.pack("<HI", 25, len(bad)) + bad + zlib.compress(bytes(32))
        rc, out, man = self.export(swf(tag(35, body)), "image")
        self.assertEqual((out / "image" / "25.jpg").read_bytes(), jpeg)
        self.assertTrue((out / "image" / "25_alpha.png").exists())

    def test_definebits_joins_jpeg_tables(self):
        tables = b"\xff\xd8\xff\xdbTABLES\xff\xd9"
        image = b"\xff\xd8\xff\xc0FRAME\xff\xd9"
        joined = b"\xff\xd8\xff\xdbTABLES\xff\xc0FRAME\xff\xd9"
        for body in (image, b"\xff\xd9\xff\xd8" + image):
            rc, out, man = self.export(swf(tag(8, tables), tag(6, struct.pack("<H", 26) + body)), "image")
            self.assertEqual(rc, 0)
            self.assertEqual((out / "image" / "26.jpg").read_bytes(), joined)
            self.assertEqual(man["assets"][0]["tag"], "DefineBits")
            self.assertIn("JPEGTables put in front", man["assets"][0]["notes"][0])

    def test_definebits_without_jpeg_tables(self):
        image = b"\xff\xd8\xff\xc0FRAME\xff\xd9"
        rc, out, man = self.export(swf(tag(6, struct.pack("<H", 27) + image)), "image")
        self.assertEqual((out / "image" / "27.jpg").read_bytes(), image)
        self.assertIn("no JPEGTables", man["assets"][0]["notes"][0])

    def test_join_jpeg_tables(self):
        S, E = b"\xff\xd8", b"\xff\xd9"
        self.assertEqual(ea.join_jpeg_tables(S + b"T" + E, S + b"I" + E), S + b"TI" + E)
        self.assertEqual(ea.join_jpeg_tables(b"", S + b"I" + E), S + b"I" + E)
        self.assertEqual(ea.join_jpeg_tables(b"T", S + b"I" + E), b"T" + S + b"I" + E)

    def test_types_filter(self):
        rc, out, man = self.export(swf(binary_data(1, b"x"), define_sound(2)), "binary")
        self.assertTrue((out / "binary" / "1.bin").exists())
        self.assertFalse((out / "sound").exists())
        self.assertFalse((out / "symbols.csv").exists())

    # the reader's own fixture in the repo: a smoke test, read only
    def test_repo_assemble_check(self):
        fixture = HERE.parent / "avm1" / "build" / "assemble_check.swf"
        if not fixture.exists():
            self.skipTest("tools/avm1/build/assemble_check.swf is not there")
        rc, out, man = self.export(fixture.read_bytes(), None)
        self.assertEqual(rc, 0)
        self.assertEqual(man["errors"], [])


if __name__ == "__main__":
    unittest.main()
