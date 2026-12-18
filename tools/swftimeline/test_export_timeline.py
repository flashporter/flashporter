#!/usr/bin/env python3
"""Tests of tools/swftimeline/export_timeline.py with SWFs built in memory (tools/swfdraw/test_draw.py).

    python tools/swftimeline/test_export_timeline.py
"""
import io
import struct
import sys
import tempfile
import unittest
import wave
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(HERE.parent / "swfdraw"))
import export_timeline  # noqa: E402
import test_draw as fx  # noqa: E402


class Reader:
    def __init__(self, data):
        self.data, self.at = data, 0

    def get(self, fmt):
        out = struct.unpack_from(">" + fmt, self.data, self.at)
        self.at += struct.calcsize(">" + fmt)
        return out if len(out) > 1 else out[0]

    def utf(self):
        n = self.get("H")
        text = self.data[self.at:self.at + n].decode("utf-8")
        self.at += n
        return text

    def entries(self):
        out = []
        for _ in range(self.get("H")):
            depth, char, key, a, b, c, d, tx, ty, flags = self.get("3H6fB")
            e = {"depth": depth, "char": char, "key": key, "matrix": (a, b, c, d, tx, ty)}
            if flags & 1:
                e["cx"] = self.get("8f")
            if flags & 2:
                e["name"], e["field"] = self.utf(), self.utf()
            if flags & 4:
                e["clip"] = self.get("H")
            out.append(e)
        return out


    def frame(self):
        """a sprite's frame (version 2): what it places or changes, and the depths it takes away; -> (entries, removed)"""
        entries = self.entries()
        return entries, [self.get("H") for _ in range(self.get("H"))]


def read_timeline(path):
    """-> (width, height, {id: (kind, Reader of its data)})"""
    data = path.read_bytes()
    assert data[:4] == b"SWTL" and data[4] == export_timeline.VERSION
    width, height, count = struct.unpack_from(">3H", data, 5)
    at, chars = 11, {}
    for _ in range(count):
        cid, kind, size = struct.unpack_from(">HBI", data, at)
        chars[cid] = (kind, Reader(data[at + 7:at + 7 + size]))
        at += 7 + size
    return width, height, chars


class UtfTest(unittest.TestCase):
    def test_long_text_is_cut_at_a_character(self):
        # 0x8000 two-byte characters are 0x10000 bytes: one more than the length field holds
        out = export_timeline.utf("\u011f" * 0x8000)
        n = struct.unpack_from(">H", out, 0)[0]
        self.assertEqual(n, len(out) - 2)
        self.assertEqual(out[2:].decode("utf-8"), "\u011f" * 0x7FFF)

    def test_short_text_unchanged(self):
        self.assertEqual(export_timeline.utf("abc"), b"\x00\x03abc")
        self.assertEqual(export_timeline.utf("a" * 0x10000), b"\xff\xff" + b"a" * 0xFFFF)


class AlphaMaskTest(unittest.TestCase):
    @staticmethod
    def rgba(*alphas):
        out = bytearray()
        for alpha in alphas:
            out.extend((1, 2, 3, alpha))
        return bytes(out)

    def test_rejects_partial_pixel(self):
        for size in (1, 3, 5):
            with self.subTest(size=size):
                with self.assertRaises(ValueError):
                    export_timeline.alpha_mask_bytes(bytes((255,)) * size)

    def test_empty(self):
        self.assertEqual(export_timeline.alpha_mask_bytes(b''), b'')

    def test_pixel_bit_packing(self):
        cases = (
            (7, bytes((0x55,)), (1, 0, 1, 0, 1, 0, 1)),
            (8, bytes((0xD5,)), (1, 0, 1, 0, 1, 0, 1, 1)),
            (9, bytes((0xD5, 0x01)), (1, 0, 1, 0, 1, 0, 1, 1, 1)),
        )
        for count, expected, alphas in cases:
            with self.subTest(pixels=count):
                self.assertEqual(export_timeline.alpha_mask_bytes(self.rgba(*alphas)), expected)

    def test_cross_row_bits_are_contiguous(self):
        # 3x3: rows start at bits 3 and 6, not at byte boundaries.
        self.assertEqual(
            export_timeline.alpha_mask_bytes(self.rgba(1, 1, 1, 0, 0, 0, 1, 1, 1)),
            bytes((0xC7, 0x01)))


class ExportTest(unittest.TestCase):
    def test_a_negative_stage_does_not_stop_the_export(self):
        # a header RECT whose xmax is below xmin (-768 twips): the timeline is still written
        with tempfile.TemporaryDirectory() as folder:
            out = Path(folder)
            src = out / "odd.swf"
            src.write_bytes(fx.swf([fx.tag(12, bytes([7, 0])), fx.show_frame()], width=-768, height=8000))
            warned = []
            export_timeline.export(src, out, warn=warned.append, compact=True)
            width, height, _chars = read_timeline(out / "timeline.bin")
            self.assertEqual((width, height), (0, 400))
            self.assertTrue(any("-38 x 400" in w for w in warned), warned)

    def test_morph_pose_is_shared_by_player_and_picture_export(self):
        import swf
        from test_morph import morph_tag
        for code in (46, 84):
            with self.subTest(code=code), tempfile.TemporaryDirectory() as folder:
                out = Path(folder)
                src = out / "shape.swf"
                src.write_bytes(fx.swf([
                    morph_tag(code, None, 100, colors=((255, 0, 0, 255), (0, 0, 255, 255))),
                    fx.place2(7, 1), fx.show_frame(),
                    fx.tag(26, struct.pack("<BHH", 17, 1, 65535)), fx.show_frame(),
                    fx.tag(70, struct.pack("<HHH", 17, 1, 32768)), fx.show_frame(),
                    fx.tag(26, struct.pack("<BH", 1, 1)), fx.show_frame()]))
                info = export_timeline.export(src, out, warn=lambda msg: None, compact=True)
                self.assertEqual(info["skipped"], 0)
                self.assertEqual(info["pictures"], 3)
                movie = swf.read(src)
                plan = swf.morph_pictures(movie)
                self.assertEqual(movie.root.ratios, {1: 65535, 2: 32768})
                _, _, chars = read_timeline(out / "timeline.bin")
                root = chars[0][1]
                self.assertEqual(root.get("2H"), (4, 0))
                ids = [root.frame()[0][0]["char"] for _ in range(3)]
                self.assertEqual(ids, [7, plan[7, 65535], plan[7, 32768]])
                self.assertEqual(root.frame(), ([], []))
                pixels = [(out / ("%d.argb" % cid)).read_bytes() for cid in ids]
                self.assertEqual(len(set(pixels)), 3)
                # The AVM1 player must swap only the picture on move-only tags.
                import subprocess
                generated = out / "actions.c"
                subprocess.run([sys.executable, str(HERE.parent / "avm1/avm1c.py"), str(src),
                                "--out", str(generated)], check=True, capture_output=True)
                rows = generated.read_text(encoding="utf8").split("places_0[] = {")[1].split("};")[0]
                for frame, cid in enumerate(ids[1:], 2):
                    self.assertRegex(rows, r"\{%d, 1, -1, [^\n]+, %d\}" % (frame, cid))


    def test_static_text_and_morph_shape_pictures_say_what_they_are(self):
        """a static text's picture ends with FORM_TEXT and its characters (from DefineFontInfo's code table),
        a morph's with FORM_MORPH: SwfTimeline makes a StaticText or a MorphShape of them"""
        from test_morph import morph_tag

        def glyph(box):
            b = fx.Bits()
            b.write(1, 4)  # NumFillBits
            b.write(0, 4)
            b.write(0, 1)
            b.write(0x01 | 0x02, 5)  # moveTo + fill0
            b.write(16, 5)
            b.signed(box[0], 16)
            b.signed(box[1], 16)
            b.write(1, 1)
            fx._rect_edges(b, box)
            b.write(0, 1)
            b.write(0, 5)
            return b.bytes()

        shapes = [glyph((0, -800, 600, 0)), glyph((0, -800, 400, 0))]
        font = struct.pack("<HHH", 3, 4, 4 + len(shapes[0])) + b"".join(shapes)
        info = struct.pack("<HB", 3, 1) + b"F" + bytes([0]) + b"AB"
        text = struct.pack("<H", 9) + fx.rect(0, 2000, -400, 1000) + fx.matrix() + bytes([1, 12])
        b = fx.Bits()
        for flags, y, glyphs in ((0x80 | 0x08 | 0x04 | 0x01 | 0x02, 0, (0, 1)), (0x80 | 0x02, 800, (0,))):
            b.write(flags, 8)
            if flags & 0x08:
                fx.le16(b, 3)
            if flags & 0x04:
                b.write(0, 8), b.write(0, 8), b.write(0, 8)
            if flags & 0x01:
                fx.le16(b, 0)
            fx.le16(b, y)
            if flags & 0x08:
                fx.le16(b, 400)
            b.write(len(glyphs), 8)
            for index in glyphs:
                b.write(index, 1)
                b.signed(400, 12)
            b.align()
        b.write(0, 8)
        text += b.bytes()
        with tempfile.TemporaryDirectory() as folder:
            out = Path(folder)
            src = out / "text.swf"
            src.write_bytes(fx.swf([
                fx.tag(10, font), fx.tag(13, info), fx.tag(11, text),
                morph_tag(46, None, 100, colors=((255, 0, 0, 255), (0, 0, 255, 255))),
                fx.place2(9, 1), fx.place2(7, 2), fx.show_frame()]))
            info = export_timeline.export(src, out, warn=lambda msg: None)
            self.assertEqual(info["skipped"], 0)
            _, _, chars = read_timeline(out / "timeline.bin")
            kind, r = chars[9]
            self.assertEqual(kind, export_timeline.PICTURE)
            r.get("3f")
            self.assertEqual(r.get("B"), export_timeline.FORM_TEXT)
            self.assertEqual(r.utf(), "AB\nA")
            kind, r = chars[7]
            self.assertEqual(kind, export_timeline.PICTURE)
            r.get("3f")
            self.assertEqual(r.get("B"), export_timeline.FORM_MORPH)

    def test_exported_sprite_outside_root(self):
        # AS2 attachMovie can create a symbol that no display tag places.
        data = fx.swf([fx.sprite(42, [fx.show_frame()]), fx.sprite(43, [fx.show_frame()]),
                       fx.tag(56, struct.pack("<HH", 1, 42) + b"linked\0"), fx.show_frame()])
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "link.swf"
            path.write_bytes(data)
            self.assertEqual(set(export_timeline.Swf(path).reach()), {0, 42})

    def test_malformed_metadata_tags_are_read_past(self):
        # a cut SymbolClass / ExportAssets or a DefineText / DefineEditText too short for its id
        # stopped the whole export with EOFError or struct.error
        tags = [fx.sprite(42, [fx.show_frame()]), fx.sprite(43, [fx.show_frame()]),
                fx.tag(76, struct.pack("<HH", 2, 42) + b"Linked\0"),
                fx.tag(56, struct.pack("<HH", 1, 43) + b"no end"),
                fx.tag(11, b"\x01"), fx.tag(37, b"\x01"), fx.show_frame()]
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "bad.swf"
            path.write_bytes(fx.swf(tags))
            swf = export_timeline.Swf(path)
            self.assertEqual(swf.classes, {42: "Linked"})  # the name before the cut is kept
            self.assertEqual(swf.exports, {})
            self.assertEqual(len(swf.errors), 4)
            warnings = []
            export_timeline.export(path, Path(tmp) / "out", warn=warnings.append)
            self.assertTrue((Path(tmp) / "out" / "timeline.bin").exists())
            self.assertEqual(sum("timeline: tag" in w for w in warnings), 4)

    def test_single_pass_preserves_previous_frames(self):
        # 2026-12-12: long SWF timelines were replayed from the beginning for each frame.
        from unittest.mock import patch
        display = export_timeline.display
        data = fx.swf([fx.place2(1, 1, fx.matrix()), fx.show_frame(),
                       fx.place2(None, 1, fx.matrix(tx=40), move=True), fx.show_frame(),
                       fx.show_frame(), fx.tag(28, struct.pack("<H", 1)), fx.show_frame()])
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "move.swf"
            path.write_bytes(data)
            swf = export_timeline.Swf(path)
            reference = [display.play(swf.m.root, n) for n in range(1, 5)]
            with patch.object(display, "_tag", wraps=display._tag) as visit:
                states = list(swf.states(0))
            self.assertEqual(states, reference)
            self.assertEqual(visit.call_count, 3)

    def test_transparent_tile_edges(self):
        # Sparse scenery exhausted the handheld texture budget during panning.
        rgba = bytearray(8 * 6 * 4)
        self.assertIsNone(export_timeline.tile_region(8, 6, rgba))
        rgba[4 * (8 * 3 + 5) + 3] = 1
        x, y, w, h, pixels = export_timeline.tile_region(8, 6, rgba)
        self.assertEqual((x, y, w, h), (4, 2, 3, 3))
        self.assertEqual(pixels[4 * 4 + 3], 1)
        rgba[-1] = 255
        self.assertEqual(export_timeline.tile_region(8, 6, rgba)[:4], (4, 2, 4, 4))

    def test_compact_large_shape(self):
        data = fx.swf([fx.shape_tag(32, 1, (0, 0, 20480, 5120)),
                       fx.place2(1, 1, fx.matrix()), fx.show_frame()])
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "large.swf"
            path.write_bytes(data)
            export_timeline.export(path, tmp, warn=self.fail, compact=True)
            kind, record = read_timeline(Path(tmp) / "timeline.bin")[2][1]
            self.assertEqual(kind, 5)
            self.assertEqual(record.get("3fHH"), (0, 0, 1, 1024, 256))
            for col in range(4):
                self.assertEqual(record.get("BBHH"), (0, 0, 256, 256))
                header = (Path(tmp) / ("1_%d.argb" % col)).read_bytes()
                self.assertEqual(struct.unpack_from("<I", header)[0] & 0xffffff, 256)
            export_timeline.export(path, tmp, warn=self.fail)
            self.assertEqual(read_timeline(Path(tmp) / "timeline.bin")[2][1][0], 1)
            header = (Path(tmp) / "1.argb").read_bytes()
            self.assertEqual(struct.unpack_from("<I", header)[0] & 0xffffff, 1024)

    def test_sprite_frames_names_and_pictures(self):
        # a red square at (100, 40) px inside sprite 2, which moves it right on its second frame; the root
        # places the sprite twice, one with a name no AS3 identifier can have
        inner = [fx.place2(1, 1, fx.matrix(tx=0, ty=0)), fx.show_frame(),
                 fx.place2(None, 1, fx.matrix(tx=200, ty=0), move=True), fx.show_frame()]
        data = fx.swf([fx.shape_tag(32, 1, (0, 0, 400, 400)), fx.sprite(2, inner, frames=2),
                       fx.symbol_class([(2, "pack.Clip")]),
                       fx.place2(2, 3, fx.matrix(tx=2000, ty=800)), fx.show_frame()])
        with tempfile.TemporaryDirectory() as tmp:
            swf = Path(tmp) / "t.swf"
            swf.write_bytes(data)
            count = export_timeline.export(swf, Path(tmp) / "out", warn=self.fail)
            width, height, chars = read_timeline(Path(tmp) / "out" / "timeline.bin")
            self.assertEqual((width, height), (550, 400))
            self.assertEqual(count, {"sprites": 2, "buttons": 0, "texts": 0, "pictures": 1, "skipped": 0, "sounds": 0})
            root = chars[0][1]
            self.assertEqual(root.get("HH"), (1, 0))
            placed, taken = root.frame()
            self.assertEqual(taken, [])
            self.assertEqual([(e["depth"], e["char"]) for e in placed], [(3, 2)])
            self.assertEqual(placed[0]["matrix"], (1.0, 0.0, 0.0, 1.0, 100.0, 40.0))
            kind, clip = chars[2]
            self.assertEqual(kind, export_timeline.SPRITE)
            self.assertEqual(clip.get("HH"), (2, 0))
            first, second = clip.frame()[0], clip.frame()[0]
            self.assertEqual(first[0]["matrix"][4], 0.0)
            self.assertEqual(second[0]["matrix"][4], 10.0)
            self.assertEqual(first[0]["key"], second[0]["key"])  # the same instance, moved
            kind, picture = chars[1]
            self.assertEqual((kind, picture.get("3f")), (export_timeline.PICTURE, (0.0, 0.0, 1.0)))
            self.assertTrue((Path(tmp) / "out" / "1.argb").exists())

    def test_a_frame_holds_only_what_changed(self):
        # GROW CUBE's cube: 1029 frames of up to 820 placements, 2621 of them new or moved. Written whole (version 1)
        # that was 835 000 places and 38 MB in the program's memory. Here: a still child (depth 1) all the way, a
        # child (depth 2) that comes on frame 2, moves on frame 3 and goes on frame 4, a frame with no change at all
        still, comes, moves, goes = (fx.place2(1, 1, fx.matrix()), fx.place2(1, 2, fx.matrix(tx=20)),
                                     fx.place2(None, 2, fx.matrix(tx=60), move=True), fx.tag(28, struct.pack("<H", 2)))
        inner = [still, fx.show_frame(), comes, fx.show_frame(), moves, fx.show_frame(), goes, fx.show_frame(),
                 fx.show_frame()]
        data = fx.swf([fx.shape_tag(32, 1, (0, 0, 400, 400)), fx.sprite(2, inner, frames=5),
                       fx.symbol_class([(2, "pack.Clip")]), fx.place2(2, 1, fx.matrix()), fx.show_frame()])
        with tempfile.TemporaryDirectory() as tmp:
            swf = Path(tmp) / "t.swf"
            swf.write_bytes(data)
            export_timeline.export(swf, Path(tmp) / "out", warn=self.fail)
            _, _, chars = read_timeline(Path(tmp) / "out" / "timeline.bin")
            clip = chars[2][1]
            self.assertEqual(clip.get("HH"), (5, 0))
            frames = [clip.frame() for _ in range(5)]
            self.assertEqual([[(e["depth"], e["matrix"][4]) for e in f[0]] for f in frames],
                             [[(1, 0.0)], [(2, 1.0)], [(2, 3.0)], [], []])
            self.assertEqual([f[1] for f in frames], [[], [], [], [2], []])
            self.assertEqual(frames[1][0][0]["key"], frames[2][0][0]["key"])  # the same instance, moved

    def test_sounds_started_by_frames(self):
        # GROW CUBE's sound effects are clips whose frames start the sounds (StartSound): the program needs which
        # frame starts which sound (stop, one at a time, loops) and the sound itself, MP3 as the file has it
        mp3 = b"\xff\xfb\x90\x00MP3FRAMES"
        define = fx.tag(14, struct.pack("<HBIh", 5, 0x28, 100, 0) + mp3)  # sound 5: MP3, 22 kHz, mono
        start = lambda info, extra=b"": fx.tag(15, struct.pack("<HB", 5, info) + extra)  # noqa: E731
        inner = [fx.show_frame(), start(0x00), fx.show_frame(), start(0x04, struct.pack("<H", 3)), fx.show_frame(),
                 start(0x10), start(0x20), fx.show_frame()]
        data = fx.swf([define, fx.sprite(2, inner, frames=4), fx.symbol_class([(2, "pack.Clip")]),
                       fx.place2(2, 1, fx.matrix()), fx.show_frame()])
        with tempfile.TemporaryDirectory() as tmp:
            swf = Path(tmp) / "t.swf"
            swf.write_bytes(data)
            count = export_timeline.export(swf, Path(tmp) / "out", warn=self.fail, sounds_dir=Path(tmp) / "sounds")
            self.assertEqual(count["sounds"], 1)
            self.assertEqual((Path(tmp) / "sounds" / "5.mp3").read_bytes(), mp3)
            _, _, chars = read_timeline(Path(tmp) / "out" / "timeline.bin")
            clip = chars[2][1]
            self.assertEqual(clip.get("HH"), (4, 0))
            for _ in range(4):
                clip.frame()
            self.assertEqual(clip.get("H"), 4)
            events = [clip.get("HHBH") for _ in range(4)]
            # (frame, sound, flags: 1 stop 2 not while it plays, loops)
            self.assertEqual(events, [(2, 5, 0, 1), (3, 5, 0, 3), (4, 5, 2, 1), (4, 5, 1, 1)])

    def test_instance_names(self):
        self.assertEqual(export_timeline.field_name("in"), "in")
        self.assertEqual(export_timeline.field_name("lev02"), "lev02")
        self.assertEqual(export_timeline.field_name("_-2a"), "__2a")
        self.assertEqual(export_timeline.field_name("true "), "true_")

    def test_compact_writes_alpha_mask(self):
        # Alpha bits: 7x3 tile -> 21 pixels -> 3 bytes, LSB first across rows.
        rgba = bytearray(7 * 3 * 4)
        for px, py in ((2, 0), (1, 1), (6, 2)):
            rgba[(py * 7 + px) * 4 + 3] = 255
        bits = export_timeline.alpha_mask_bytes(rgba)
        # Pixel bits: (2,0)->bit 2 (byte0=4); (1,1)->bit 8 (byte1=1); (6,2)->bit 20 (byte2=16).
        self.assertEqual(bits, bytes([4, 1, 16]))

        data = fx.swf([fx.shape_tag(32, 1, (0, 0, 20480, 5120)),
                       fx.place2(1, 1, fx.matrix()), fx.show_frame()])
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "large.swf"
            path.write_bytes(data)
            export_timeline.export(path, tmp, warn=self.fail, compact=True)
            _, _, chars = read_timeline(Path(tmp) / "timeline.bin")
            kind, record = chars[1]
            self.assertEqual(kind, 5)
            self.assertEqual(record.get("3fHH"), (0, 0, 1, 1024, 256))
            for col in range(4):
                dx, dy, rw, rh = record.get("BBHH")
                mask = (Path(tmp) / ("1_%d.mask" % col)).read_bytes()
                self.assertEqual(len(mask), (rw * rh + 7) // 8)
                self.assertTrue(any(mask))

    def test_wav_bytes_refuses_a_header_it_cannot_write(self):
        for kw in ({"channels": 0}, {"channels": 3}, {"bits": 12}, {"bits": 0}, {"rate": 0}, {"rate": -8000},
                   {"rate": 0x80000000}):  # 2 bytes a frame: the byte rate is over 32 bits
            args = dict(rate=11025, channels=1, bits=16)
            args.update(kw)
            with self.subTest(kw), self.assertRaises(ValueError):
                export_timeline.wav_bytes(b"\0\0", **args)
        for channels, bits in ((1, 8), (2, 8), (1, 16), (2, 16)):
            with wave.open(io.BytesIO(export_timeline.wav_bytes(b"\0" * 8, 22050, channels, bits))) as w:
                self.assertEqual((w.getnchannels(), w.getsampwidth() * 8, w.getframerate()),
                                 (channels, bits, 22050))

    def test_tile_region_refuses_a_size_that_is_not_its_bytes(self):
        for w, h, n in ((0, 4, 0), (4, 0, 0), (-1, 4, 16), (4, 4, 60), (4, 4, 68)):
            with self.subTest((w, h, n)), self.assertRaises(ValueError):
                export_timeline.tile_region(w, h, bytes(n))

    def test_decode_swf_adpcm_and_wav(self):
        # 4-bit mono ADPCM: code_size=2 (4 bits/sample), init sample=100, init index=2 (step=9).
        # First nibble 0b0010 (sign=0, delta=2): diff = floor((2 + 0.5) * 9 / 4) = 5 -> 105; idx = 2 + (-1) = 1 (step=8).
        # Bitstream (MSB first): code_size(2)=2 (10), sample(16)=100 (0x0064), idx(6)=2 (000010), nib(4)=2 (0010).
        bits = (2 << 26) | (100 << 10) | (2 << 4) | 2  # 28 bits total -> pack into 4 bytes << 4
        data = struct.pack(">I", bits << 4)
        pcm = export_timeline.decode_swf_adpcm(data, channels=1, sample_count=2)
        self.assertEqual(struct.unpack("<2h", pcm), (100, 105))
        wav = export_timeline.wav_bytes(pcm, rate=11025, channels=1, bits=16)
        with wave.open(io.BytesIO(wav), "rb") as w:
            self.assertEqual((w.getnchannels(), w.getsampwidth(), w.getframerate(), w.getnframes()), (1, 2, 11025, 2))
            self.assertEqual(w.readframes(2), pcm)

    def test_export_assets_and_non_mp3_sounds(self):
        bits = (2 << 26) | (100 << 10) | (2 << 4) | 2
        adpcm_body = struct.pack(">I", bits << 4)
        # DefineSound: fmt=1 (ADPCM), rate=1 (11025), 16-bit, mono -> how = (1<<4)|(1<<2)|(1<<1)|0 = 0x16
        def_adpcm = fx.tag(14, struct.pack("<HBI", 7, 0x16, 2) + adpcm_body)
        # DefineSound: fmt=3 (LE uncompressed PCM), rate=2 (22050), 16-bit, stereo -> how = (3<<4)|(2<<2)|(1<<1)|1 = 0x3B
        pcm_raw = struct.pack("<4h", 10, -10, 200, -200)
        def_pcm = fx.tag(14, struct.pack("<HBI", 8, 0x3B, 2) + pcm_raw)
        mp3_raw = b"\xff\xfb\x90\x00MP3"
        def_mp3 = fx.tag(14, struct.pack("<HBIh", 9, 0x28, 100, 0) + mp3_raw)
        # ExportAssets (tag 56) exports all three sounds for AS2 Sound.attachSound without any StartSound tag.
        exp_payload = struct.pack("<H", 3) + struct.pack("<H", 7) + b"boom\0" + struct.pack("<H", 8) + b"tone\0" + struct.pack("<H", 9) + b"song\0"
        data = fx.swf([def_adpcm, def_pcm, def_mp3, fx.tag(56, exp_payload), fx.show_frame()])
        with tempfile.TemporaryDirectory() as tmp:
            swf = Path(tmp) / "snd.swf"
            swf.write_bytes(data)
            sounds = Path(tmp) / "sounds"
            count = export_timeline.export(swf, Path(tmp) / "out", warn=self.fail, sounds_dir=sounds)
            self.assertEqual(count["sounds"], 3)
            self.assertEqual((sounds / "9.mp3").read_bytes(), mp3_raw)
            with wave.open(str(sounds / "7.wav"), "rb") as w7:
                self.assertEqual((w7.getnchannels(), w7.getframerate(), w7.getnframes()), (1, 11025, 2))
            with wave.open(str(sounds / "8.wav"), "rb") as w8:
                self.assertEqual((w8.getnchannels(), w8.getframerate(), w8.readframes(2)), (2, 22050, pcm_raw))


if __name__ == "__main__":
    unittest.main()
