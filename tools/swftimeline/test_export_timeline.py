#!/usr/bin/env python3
"""Tests of tools/swftimeline/export_timeline.py with SWFs built in memory (tools/swfdraw/test_draw.py).

    python tools/swftimeline/test_export_timeline.py
"""
import io
import struct
import sys
import tempfile
import unittest
from unittest import mock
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
            if flags & 8:
                e["blend"] = self.get("B")
            if flags & 16:
                e["hidden"] = True
            if flags & 32:
                e["filters"] = []
                for _ in range(self.get("B")):
                    kind, quality, bits, colors, numbers = self.get("5B")
                    e["filters"].append((kind, quality, bits, [self.get("IfB") for _ in range(colors)], [self.get("f") for _ in range(numbers)]))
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
                    self.assertRegex(rows, r"\{%d, 1, -1, [^\n]+, %d, NULL\}" % (frame, cid))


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

    def test_a_shape_that_is_only_there_for_the_mouse(self):
        # filled with alpha 0: never seen, and the usual way to make a place that can be clicked. Its picture had no painted
        # pixel, so nothing in Lume's rooms could be touched (2026-12-22). A half transparent one is an ordinary picture.
        with tempfile.TemporaryDirectory() as folder:
            out = Path(folder)
            src = out / "hit.swf"
            src.write_bytes(fx.swf([
                fx.shape_tag(32, 7, (0, 0, 400, 200), color=(255, 102, 0, 0)), fx.shape_tag(32, 8, (0, 0, 400, 200), color=(255, 102, 0, 128)),
                fx.shape_tag(32, 9, (0, 0, 40000, 400), color=(255, 102, 0, 0)),
                fx.place2(7, 1), fx.place2(8, 2), fx.place2(9, 3), fx.show_frame()]))
            for compact in (False, True):
                info = export_timeline.export(src, out, warn=lambda msg: None, compact=compact)
                self.assertEqual(info["skipped"], 0)
                _, _, chars = read_timeline(out / "timeline.bin")
                for char, form in ((7, 3), (9, 3), (8, None)):
                    kind, r = chars[char]
                    self.assertEqual(kind, export_timeline.PICTURE)
                    r.get("3f")
                    if form is not None:
                        self.assertEqual(r.get("B"), form)
                hit, seen = ((out / ("%d.argb" % c)).read_bytes() for c in (7, 8))
                self.assertIn(b"\xff", hit[12:])  # painted, for the test of the pointer
                self.assertNotEqual(hit, seen)

    def test_a_rectangle_is_known_by_its_shape(self):
        # 2026-12-25, a mask with a line around it: its large picture has round corners, and was no rectangle any more
        Paint, Path_, Shape = export_timeline.shapes.Paint, export_timeline.shapes.Path, export_timeline.shapes.Shape

        def told(*paths):
            data = export_timeline.box_of(Shape(1, (0, 400, 0, 200), [Path_(**p) for p in paths]))
            return struct.unpack(">4f", data) if data else None
        box = [(0, 0), (400, 0), (400, 200), (0, 200), (0, 0)]
        fill, line = Paint("solid"), Paint("solid")
        self.assertEqual(told({"fill": fill, "contours": [box]}), (0, 0, 20, 10))
        self.assertEqual(told({"fill": fill, "contours": [box]}, {"line": line, "width": 20, "contours": [box]}), (0, 0, 20, 10))
        # it starts in the middle of a side, and goes the other way round
        self.assertEqual(told({"fill": fill, "contours": [[(200, 0), (0, 0), (0, 200), (400, 200), (400, 0), (200, 0)]]}), (0, 0, 20, 10))
        self.assertIsNone(told({"fill": fill, "contours": [[(0, 0), (400, 0), (0, 200), (0, 0)]]}))
        self.assertIsNone(told({"fill": fill, "contours": [[(0, 0), (400, 0), (390, 200), (0, 200), (0, 0)]]}))
        self.assertIsNone(told({"fill": fill, "contours": [box, [(100, 50), (200, 50), (200, 100), (100, 50)]]}))
        self.assertIsNone(told({"line": line, "width": 20, "contours": [box]}))

    def test_the_transparent_part_of_a_fill_is_the_shape_for_the_mouse(self):
        # Flash: the pointer is on a shape where it is filled, with whatever colour. The pieces of Lume's puzzle, a picture that is
        # 84 % transparent, could be touched on their thin lines only (2026-12-22)
        def record(shape, bitmaps=None):
            return export_timeline.hit_area(shape, bitmaps or {}, 1.0)
        Paint, Path_, Shape = export_timeline.shapes.Paint, export_timeline.shapes.Path, export_timeline.shapes.Shape
        box = [(0, 0), (400, 0), (400, 200), (0, 200), (0, 0)]
        half = [(0, 0), (400, 0), (0, 200), (0, 0)]

        class Bitmap:
            width = height = 2

        clear, full = Bitmap(), Bitmap()
        clear.rgba, full.rgba = bytes([9, 9, 9, 255, 0, 0, 0, 0] * 2), bytes([9, 9, 9, 255] * 4)
        paint = Paint("bitmap", bitmap=5)
        shape = Shape(1, (0, 400, 0, 200), [Path_(fill=paint, contours=[box])])
        self.assertEqual(record(shape, {5: full}), b"")  # its picture says it all
        self.assertEqual(record(shape, {5: clear}), struct.pack(">BfHHB", 4, 1.0, 20, 10, 1))  # the whole box
        shape = Shape(1, (0, 400, 0, 200), [Path_(fill=paint, contours=[half])])
        got = record(shape, {5: clear})
        self.assertEqual(got[:10], struct.pack(">BfHHB", 4, 1.0, 20, 10, 0))
        bits = got[10:]
        self.assertEqual(len(bits), 25)
        at = lambda x, y: bits[(y * 20 + x) >> 3] >> ((y * 20 + x) & 7) & 1
        self.assertEqual([at(1, 1), at(18, 0), at(18, 8), at(2, 7)], [1, 1, 0, 1])
        self.assertEqual(record(Shape(1, (0, 400, 0, 200), [Path_(fill=Paint("solid"), contours=[half])])), b"")

    def test_a_mask_is_all_or_nothing(self):
        # Flash: a vector mask shows what is under its fills, whatever their alpha. Lume's name on its menu, under a mask painted
        # with alpha 128, was half as bright (2026-12-22). 7 and 10 only mask, 8 is also seen
        colour = (0, 51, 0, 128)
        with tempfile.TemporaryDirectory() as folder:
            out = Path(folder)
            src = out / "mask.swf"
            box = (0, 0, 400, 200)
            src.write_bytes(fx.swf([
                fx.shape_tag(32, 7, box, color=colour), fx.shape_tag(32, 8, box, color=colour), fx.shape_tag(32, 9, box, color=colour),
                fx.shape_tag(32, 10, box, color=(0, 51, 0, 0)), fx.sprite(20, [fx.place2(7, 1), fx.show_frame()]),
                fx.place2(20, 1, clip=2), fx.place2(9, 2), fx.place2(8, 3, clip=4), fx.place2(8, 5), fx.place2(10, 6, clip=7), fx.show_frame()]))
            pictures, keep = {}, export_timeline.shape_picture

            def drawn(swf, char, *more):
                got = keep(swf, char, *more)
                pictures[char] = got[4]
                return got
            self.addCleanup(setattr, export_timeline, "shape_picture", keep)
            export_timeline.shape_picture = drawn
            for compact in (False, True):
                export_timeline.export(src, out, warn=lambda msg: None, compact=compact)
                middle = lambda c: pictures[c][3::4][5 * 20 + 9]
                self.assertEqual([middle(c) for c in (7, 8, 9, 10)], [255, 128, 128, 255])
                _, _, chars = read_timeline(out / "timeline.bin")
                self.assertEqual(chars[10][1].data[chars[10][1].at + 12], export_timeline.FORM_SHAPE)  # (an ordinary picture: not form 3, which is never drawn)

    def test_exported_sprite_outside_root(self):
        # AS2 attachMovie can create a symbol that no display tag places.
        data = fx.swf([fx.sprite(42, [fx.show_frame()]), fx.sprite(43, [fx.show_frame()]),
                       fx.tag(56, struct.pack("<HH", 1, 42) + b"linked\0"), fx.show_frame()])
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "link.swf"
            path.write_bytes(data)
            self.assertEqual(set(export_timeline.Swf(path).reach()), {0, 42})

    def test_linked_button_outside_root(self):
        # `new store_but_mHasRockets1()`: a button with a class of its own that nothing places. Shopping Cart Hero 3's shop
        # had no pictures (2026-12-23): only the linked sprites were roots.
        def button(cid, char):
            # DefineButton2: up, over, down and hit test show one sprite
            body = struct.pack("<HBHBHHBB", cid, 0, 0, 0x0F, char, 1, 0, 0) + bytes(1)
            return fx.tag(34, body)
        data = fx.swf([fx.sprite(41, [fx.show_frame()]), button(42, 41), button(43, 41),
                       fx.tag(76, struct.pack("<HH", 1, 42) + b"linked\0"), fx.show_frame()])
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "link.swf"
            path.write_bytes(data)
            swf = export_timeline.Swf(path)
            self.assertEqual(set(swf.reach()), {0, 41, 42})
            self.assertEqual(swf.only_masks(), set())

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

    def test_large_shape(self):
        # no texture of the console is wider than 1024: tiles in every export
        for width, kind in ((1024, 1), (1100, 5)):
            data = fx.swf([fx.shape_tag(32, 1, (0, 0, width * 20, 2000)), fx.place2(1, 1, fx.matrix()), fx.show_frame()],
                          8000, 4800)  # the size of the screen
            with tempfile.TemporaryDirectory() as tmp:
                path = Path(tmp) / "wide.swf"
                path.write_bytes(data)
                export_timeline.export(path, tmp, warn=self.fail)
                self.assertEqual(read_timeline(Path(tmp) / "timeline.bin")[2][1][0], kind)

    def test_large_picture_has_the_screens_detail(self):
        # 2026-12-23, Alter: a ground of 2024x1446 pixels placed at 0.35 on a stage the screen shows at 0.57 was kept
        # whole: 35 MB of pictures in one frame, out of memory at 64 MB
        def size(width, height, scale, **more):
            data = fx.swf([fx.shape_tag(32, 1, (0, 0, width * 20, height * 20)), fx.place2(1, 1, fx.matrix(scale, d=scale)),
                           fx.show_frame()])
            with tempfile.TemporaryDirectory() as tmp:
                path = Path(tmp) / "ground.swf"
                path.write_bytes(data)
                stage = export_timeline.Swf(path).m
                export_timeline.export(path, tmp, warn=self.fail, **more)
                record = read_timeline(Path(tmp) / "timeline.bin")[2][1][1]
            fits.append(min(400 / stage.width, more.get("screen", (400, 240))[1] / stage.height))
            return round(record.get("3f")[2] / fits[-1], 2)
        fits = []
        def fit3(side):
            return side * fits[-1]  # pixels of the picture for a scale of 1 on the screen
        self.assertEqual(size(1000, 800, 0.75), 0.75)     # what is seen of it
        self.assertEqual(size(1000, 800, 0.1), 0.5)       # the code may make it larger
        self.assertEqual(size(1000, 800, 0.75, screen=(400, 480)), 0.75)
        fit = size(200, 200, 1.0)                         # a small one stays as it was: scale 1
        self.assertGreater(fit, 1.0)
        self.assertEqual(size(1000, 800, 0.75, whole={1}), fit)     # a language's copy has the size of the original
        # 2026-12-25, The Prowlies at the River: a face of 15 pixels shown at 25 times its size had the pixels of 3 times
        self.assertAlmostEqual(size(15, 20, 25.0), 25.0, delta=0.5)  # those of the screen
        self.assertAlmostEqual(size(70, 70, 25.0) * fit3(70), 256, delta=2)  # not over 256x256 of them

    def test_a_camera_clip_makes_the_others_larger(self):
        # 2026-12-25, The Prowlies at the River: a clip of the stage's size lies over the scene at a fifth of its size, and its
        # code makes the parent so large that the clip fills the stage. The scene's pictures had the pixels for scale 1
        def size(code, camera, by_frame=False):
            scene = [fx.shape_tag(32, 1, (0, 0, 20000, 16000)), fx.shape_tag(32, 2, (0, 0, 11000, 8000)),
                     fx.sprite(3, [fx.place2(2, 1), *code, fx.show_frame()]), fx.place2(1, 1, fx.matrix(1.0, d=1.0))]
            if by_frame:  # (the scene is gone when the camera comes)
                scene += [fx.show_frame(), fx.tag(28, struct.pack("<H", 1))]
            with tempfile.TemporaryDirectory() as tmp:
                path = Path(tmp) / "film.swf"
                path.write_bytes(fx.swf([*scene, fx.place2(3, 5, fx.matrix(camera, d=camera)), fx.show_frame()]))
                return export_timeline.Swf(path).reach()[1]
        does = fx.tag(12, b"\x88\x1e\x00\x03\x00_parent\0_xscale\0_visible\0\0")
        self.assertAlmostEqual(size([does], 0.25), 4.0, 3)
        self.assertAlmostEqual(size([does], 2.0), 1.0, 3)    # it goes away from the scene: as large as it is placed
        self.assertAlmostEqual(size([], 0.25), 1.0, 3)       # a clip like any other
        self.assertAlmostEqual(size([does], 0.25, by_frame=True), 1.0, 3)

    def test_embedded_movies(self):
        # the SWFs in a game's code share its timeline: their ids are above its own, their documents are there too
        one = fx.swf([fx.shape_tag(32, 7, (0, 0, 400, 400)), fx.place2(7, 1, fx.matrix()), fx.show_frame()])
        two = fx.swf([fx.shape_tag(32, 3, (0, 0, 800, 200)), fx.sprite(4, [fx.place2(3, 2, fx.matrix()), fx.show_frame()]),
                      fx.place2(4, 1, fx.matrix()), fx.show_frame(), fx.show_frame()])
        with tempfile.TemporaryDirectory() as tmp:
            paths = [Path(tmp) / "one.swf", Path(tmp) / "two.bin"]
            for path, data in zip(paths, (one, two)):
                path.write_bytes(data)
            placed = export_timeline.bases(paths)
            self.assertEqual(placed, [(paths[0], 0), (paths[1], 8)])
            export_timeline.export(paths[0], tmp, warn=self.fail, more=placed[1:])
            table = read_timeline(Path(tmp) / "timeline.bin")[2]
            self.assertEqual({k: v[0] for k, v in table.items()}, {0: 2, 7: 1, 8: 2, 11: 1, 12: 2})
            self.assertEqual(sorted(p.name for p in Path(tmp).glob("*.argb")), ["11.argb", "7.argb"])
            # each document places its own characters: u16 frames, u16 labels, u16 entries, then depth and character
            self.assertEqual(struct.unpack_from(">2H", table[0][1].data, 6), (1, 7))
            self.assertEqual(struct.unpack_from(">2H", table[8][1].data, 6), (1, 12))
            self.assertEqual(struct.unpack_from(">2H", table[12][1].data, 6), (2, 11))
            # its file in the package is a SWF of the same header that says which character is its document
            stub = export_timeline.stub(paths[1], 8)
            self.assertLess(len(stub), 48)
            self.assertEqual(stub[-6:], b"FP\0\x08\0\0")
            (Path(tmp) / "stub.swf").write_bytes(stub)
            small, whole = export_timeline.Swf(Path(tmp) / "stub.swf"), export_timeline.Swf(paths[1])
            self.assertEqual((small.m.width, small.m.height, small.rate), (whole.m.width, whole.m.height, whole.rate))

    def test_a_video_keeps_the_numbers(self):
        # Relic of War (2026-12-22): a movie with a video had every character moved up by the video's first frame's id, so
        # no class found its symbol
        data = fx.swf([fx.tag(60, struct.pack("<4H2B", 9, 2, 32, 32, 0, 2)),
                       fx.shape_tag(32, 7, (0, 0, 400, 400)), fx.place2(7, 1, fx.matrix()), fx.place2(9, 2, fx.matrix()),
                       fx.show_frame()])
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "video.swf"
            path.write_bytes(data)
            with mock.patch.object(export_timeline.video, "convert", return_value=b"SVID"):
                export_timeline.export(path, tmp, warn=self.fail)
            table = read_timeline(Path(tmp) / "timeline.bin")[2]
            self.assertLessEqual({0, 7, 9}, set(table))
            self.assertTrue((Path(tmp) / "9.vid").is_file())

    def test_compact_block_size(self):
        # 310x364 pixels were one block of 440 KB, and Lume at 64 MB had no hole for it (2026-12-22)
        data = fx.swf([fx.shape_tag(32, 1, (0, 0, 6200, 7280)), fx.place2(1, 1, fx.matrix()), fx.show_frame()])
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "middle.swf"
            path.write_bytes(data)
            export_timeline.export(path, tmp, warn=self.fail, compact=True)
            self.assertEqual(read_timeline(Path(tmp) / "timeline.bin")[2][1][0], 5)
            self.assertEqual(sorted(p.name for p in Path(tmp).glob("*.argb")), ["1_%d.argb" % i for i in range(4)])
            # a language's own copy replaces a picture by its name: that one stays whole
            export_timeline.export(path, tmp, warn=self.fail, compact=True, whole={1})
            self.assertEqual(read_timeline(Path(tmp) / "timeline.bin")[2][1][0], 1)
            self.assertEqual([p.name for p in Path(tmp).glob("*.argb")], ["1.argb"])

    def test_half_rgba(self):
        # Right and bottom edge texels repeat. Weight colours by alpha.
        raw = bytes([255, 0, 0, 0, 0, 255, 0, 255, 17, 45, 39, 37,
                     0, 0, 255, 255, 255, 0, 0, 0, 17, 45, 39, 37])
        self.assertEqual(export_timeline.half_rgba(3, 2, raw),
                         (2, 1, bytes([0, 128, 128, 128, 17, 45, 39, 37])))

    def test_half_picture(self):
        data = fx.swf([fx.shape_tag(32, 1, (0, 0, 8400, 6400)),
                       fx.place2(1, 1, fx.matrix()), fx.show_frame()], 14400, 9600)
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "half.swf"
            path.write_bytes(data)
            export_timeline.export(path, tmp, warn=self.fail, screen=(720, 480))
            kind, r = read_timeline(Path(tmp) / "timeline.bin")[2][1]
            self.assertEqual(kind, 1)
            r.get("3f")
            self.assertEqual(r.get("B") & 128, 128)
            self.assertEqual(r.get("HH"), (420, 320))
            head = (Path(tmp) / "1_h.argb").read_bytes()
            self.assertEqual((struct.unpack_from("<I", head)[0] & 0xffffff, struct.unpack_from("<I", head, 4)[0]), (210, 160))

    def test_distant_tiles(self):
        data = fx.swf([fx.shape_tag(32, 1, (0, 0, 20480, 10240)),
                       fx.place2(1, 1, fx.matrix()), fx.show_frame()], 8000, 4800)
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "tiled.swf"
            path.write_bytes(data)
            export_timeline.export(path, tmp, warn=self.fail, compact=True)
            kind, r = read_timeline(Path(tmp) / "timeline.bin")[2][1]
            self.assertEqual(kind, 5)
            self.assertEqual(r.get("3fHH"), (0, 0, 1, 1024, 512))
            for i in range(8):
                self.assertEqual(r.get("BBHH"), (0, 0, 256, 256))
            self.assertEqual(r.get("B") & 128, 128)
            header = (Path(tmp) / "1.argb").read_bytes()
            self.assertEqual((struct.unpack_from("<I", header)[0] & 0xffffff, struct.unpack_from("<I", header, 4)[0]), (256, 128))

    def test_half_grid_for_dense_medium_pictures(self):
        data = fx.swf([fx.shape_tag(32, 1, (0, 0, 40960, 20480)),
                       fx.place2(1, 1, fx.matrix()), fx.show_frame()], 8000, 4800)
        for w, h in [(1130, 317), (1080, 725)]:
            rgba = bytes((5, 30, 70, 255)) * (w * h)
            with self.subTest(size=(w, h)), tempfile.TemporaryDirectory() as tmp, mock.patch.object(
                    export_timeline, "shape_picture", return_value=(0, 0, w, h, rgba)):
                path = Path(tmp) / "zoom.swf"
                path.write_bytes(data)
                export_timeline.export(path, tmp, warn=self.fail, compact=True)
                kind, r = read_timeline(Path(tmp) / "timeline.bin")[2][1]
                self.assertEqual(kind, 5)
                self.assertEqual(r.get("3fHH")[3:], (w, h))
                for i in range(((w + 255) // 256) * ((h + 255) // 256)):
                    r.get("BBHH")
                self.assertEqual(r.get("B") & 160, 160)
                self.assertEqual(len(list(Path(tmp).glob("1_h_*.argb"))),
                                 ((w + 511) // 512) * ((h + 511) // 512))
                self.assertTrue((Path(tmp) / "1_0.argb").exists())

    def test_half_grid_respects_density_and_size_limits(self):
        data = fx.swf([fx.shape_tag(32, 1, (0, 0, 40960, 20480)),
                       fx.place2(1, 1, fx.matrix()), fx.show_frame()], 8000, 4800)
        # Four occupied pages, fewer than half occupied, and over six megapixels of ink.
        for cols, rows, ink_rows in [(4, 2, 1), (5, 5, 2), (13, 8, 8)]:
            w, h = cols * 256, rows * 256
            rgba = bytes((5, 30, 70, 255)) * (w * ink_rows * 256) + bytes(w * (rows - ink_rows) * 1024)
            with self.subTest(size=(w, h)), tempfile.TemporaryDirectory() as tmp, mock.patch.object(
                    export_timeline, "shape_picture", return_value=(0, 0, w, h, rgba)):
                path = Path(tmp) / "limited.swf"
                path.write_bytes(data)
                export_timeline.export(path, tmp, warn=self.fail, compact=True)
                self.assertTrue((Path(tmp) / "1_0.argb").exists())
                self.assertFalse((Path(tmp) / "1.argb").exists())
                self.assertFalse(list(Path(tmp).glob("1_h_*.argb")))

    def test_distant_empty_pages_do_not_consume_the_pixel_budget(self):
        # Eleven by nine cells exceed six megapixels. Only six rows have ink.
        w, h = 11 * 256, 9 * 256
        data = fx.swf([fx.shape_tag(32, 1, (0, 0, 40960, 20480)),
                       fx.place2(1, 1, fx.matrix()), fx.show_frame()], 8000, 4800)
        rgba = bytes((5, 30, 70, 255)) * (w * 6 * 256) + bytes(w * 3 * 256 * 4)
        with tempfile.TemporaryDirectory() as tmp, mock.patch.object(
                export_timeline, "shape_picture", return_value=(0, 0, w, h, rgba)):
            path = Path(tmp) / "zoom.swf"
            path.write_bytes(data)
            export_timeline.export(path, tmp, warn=self.fail, compact=True)
            kind, r = read_timeline(Path(tmp) / "timeline.bin")[2][1]
            self.assertEqual(kind, 5)
            self.assertEqual(r.get("3fHH")[3:], (w, h))
            for i in range(99):
                self.assertEqual(r.get("BBHH")[2:], (256, 256) if i < 66 else (0, 0))
            self.assertEqual(r.get("B") & 160, 160)
            self.assertTrue((Path(tmp) / "1_h_0.argb").exists())
            self.assertTrue((Path(tmp) / "1_65.argb").exists())

    def test_distant_companion(self):
        data = fx.swf([fx.shape_tag(32, 1, (0, 0, 40960, 20480)),
                       fx.place2(1, 1, fx.matrix()), fx.show_frame()], 8000, 4800)
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "wide.swf"
            path.write_bytes(data)
            export_timeline.export(path, tmp, warn=self.fail, compact=True)
            kind, r = read_timeline(Path(tmp) / "timeline.bin")[2][1]
            self.assertEqual(kind, 5)
            self.assertEqual(r.get("3fHH"), (0, 0, 1, 2048, 1024))
            for i in range(32):
                r.get("BBHH")
            self.assertEqual(r.get("B") & 224, 224)
            self.assertEqual(len(list(Path(tmp).glob("1_h_*.argb"))), 8)
            block = (Path(tmp) / "1_h_7.argb").read_bytes()
            self.assertEqual((struct.unpack_from("<I", block)[0] & 0xffffff, struct.unpack_from("<I", block, 4)[0]), (256, 256))
            header = (Path(tmp) / "1_h.argb").read_bytes()
            self.assertEqual((struct.unpack_from("<I", header)[0] & 0xffffff, struct.unpack_from("<I", header, 4)[0]), (256, 128))

    def test_distant_alpha(self):
        # One opaque blue texel and fifteen transparent red ones. Red never bleeds.
        pixels = bytes([0, 0, 255, 255] + [255, 0, 0, 0] * 15)
        self.assertEqual(export_timeline.quarter_rgba(4, 4, pixels), (1, 1, bytes([0, 0, 255, 16])))

    def test_compact_large_shape(self):
        data = fx.swf([fx.shape_tag(32, 1, (0, 0, 20480, 5120)),
                       fx.place2(1, 1, fx.matrix()), fx.show_frame()], 8000, 4800)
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
            (Path(tmp) / "other.argb").write_bytes(b"")  # (not a name of ours)
            export_timeline.export(path, tmp, warn=self.fail)
            self.assertEqual(sorted(p.name for p in Path(tmp).iterdir()), ["1.argb", "1_h.argb", "large.swf", "other.argb", "timeline.bin"])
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

    def test_hidden_placements(self):
        """PlaceObject3's visible field: the placement stays in the frames, marked; a move that only shows it is a change"""
        def seen(flags, *rest):
            return fx.tag(70, struct.pack("<HH", flags, 1) + b"".join(rest))
        inner = [seen(0x2006, struct.pack("<H", 1), fx.matrix(tx=20), b"\0"), fx.show_frame(), seen(0x0005, fx.matrix(tx=40)), fx.show_frame(),
                 seen(0x2001, b"\1"), fx.show_frame(), fx.show_frame(), seen(0x2001, b"\0"), fx.show_frame()]
        with tempfile.TemporaryDirectory() as tmp:
            swf = Path(tmp) / "t.swf"
            swf.write_bytes(fx.swf([fx.shape_tag(32, 1, (0, 0, 400, 400)), fx.sprite(2, inner, frames=5), fx.place2(2, 1, fx.matrix()), fx.show_frame()]))
            export_timeline.export(swf, Path(tmp) / "out", warn=self.fail)
            clip = read_timeline(Path(tmp) / "out" / "timeline.bin")[2][2][1]
            self.assertEqual(clip.get("HH"), (5, 0))
            frames = [clip.frame() for _ in range(5)]
            self.assertEqual([[(e["matrix"][4], "hidden" in e) for e in f[0]] for f in frames],
                             [[(1.0, True)], [(2.0, True)], [(2.0, False)], [], [(2.0, True)]])
            self.assertEqual([f[1] for f in frames], [[]] * 5)

    def test_filters_and_blend_of_a_buttons_state(self):
        """DefineButton2: a record can carry filters and a blend mode; the next record is read right after them"""
        blur = bytes([1, 1]) + struct.pack("<iiB", 3 << 16, 2 << 16, 2 << 3)
        record = struct.pack("<HH", 1, 1) + fx.matrix() + fx.cxform()
        body = struct.pack("<HBH", 3, 0, 0) + bytes([0x31]) + record + blur + bytes([8]) + bytes([0x02]) + record + b"\0"
        with tempfile.TemporaryDirectory() as tmp:
            swf = Path(tmp) / "t.swf"
            swf.write_bytes(fx.swf([fx.shape_tag(32, 1, (0, 0, 400, 400)), fx.tag(34, body), fx.place2(3, 1, fx.matrix()), fx.show_frame()]))
            export_timeline.export(swf, Path(tmp) / "out", warn=self.fail)
            button = read_timeline(Path(tmp) / "out" / "timeline.bin")[2][3][1]
            up, over = button.entries()[0], button.entries()[0]
            self.assertEqual((up["filters"], up["blend"]), ([(1, 2, 0, [], [3.0, 2.0])], 8))
            self.assertNotIn("filters", over)
            self.assertNotIn("blend", over)

    def test_a_buttons_own_colour(self):
        """DefineButtonCxform (23): over the characters of all states of a DefineButton, which has no colours of its own"""
        bits = fx.Bits()  # a CXFORM: no alpha
        bits.write(1, 1)
        bits.write(1, 1)
        bits.write(10, 4)
        for v in (128, 256, 256, 0, 64, 0):
            bits.signed(v, 10)
        rgb = bits.bytes()
        with tempfile.TemporaryDirectory() as tmp:
            swf = Path(tmp) / "t.swf"
            swf.write_bytes(fx.swf([fx.shape_tag(32, 1, (0, 0, 400, 400)), fx.button(3, [(9, 1, 1, fx.matrix())]),
                                    fx.tag(23, struct.pack("<H", 3) + rgb),
                                    fx.place2(3, 1, fx.matrix()), fx.show_frame()]))
            export_timeline.export(swf, Path(tmp) / "out", warn=self.fail)
            button = read_timeline(Path(tmp) / "out" / "timeline.bin")[2][3][1]
            states = [button.entries() for _ in range(4)]
            self.assertEqual([len(s) for s in states], [1, 0, 0, 1])
            for s in (states[0], states[3]):
                self.assertEqual(s[0]["cx"], (0.5, 1.0, 1.0, 1.0, 0.0, 64.0, 0.0, 0.0))

    def test_scenes_of_the_main_timeline(self):
        # two scenes, the second from frame 2 on; frame offsets are EncodedU32 numbers (200 takes two bytes)
        names = fx.tag(86, bytes([3, 0]) + b"Intro\0" + bytes([1]) + "Oyun ğ".encode() + b"\0" + bytes([0xC8, 0x01]) + b"Far\0" + bytes([0]))
        shown = [fx.shape_tag(32, 1, (0, 0, 400, 400)), fx.place2(1, 1, fx.matrix()), fx.show_frame()]
        with tempfile.TemporaryDirectory() as tmp:
            for tags, want in (([names, *shown, fx.show_frame()], [(1, "Intro"), (2, "Oyun ğ")]), (shown, []),
                               ([fx.tag(86, bytes([1, 0]) + b"Scene 1\0\0"), *shown], [])):
                swf = Path(tmp) / "t.swf"
                swf.write_bytes(fx.swf(tags))
                export_timeline.export(swf, Path(tmp) / "out", warn=self.fail)
                root = read_timeline(Path(tmp) / "out" / "timeline.bin")[2][0][1]
                frames, _ = root.get("HH")
                for _ in range(frames):
                    root.frame()
                self.assertEqual(root.get("H"), 0)  # no sounds
                found = [(root.get("H"), root.utf()) for _ in range(root.get("H"))] if root.at < len(root.data) else []
                self.assertEqual(found, want)  # one past the last frame is left out, one scene is not written
        self.assertEqual(export_timeline.scene_list(b"\x02\x00Intro\x00\x01Cut"), [(1, "Intro")])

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

    def test_sounds_of_a_button(self):
        """DefineButtonSound (17): the pointer leaves the button (here: no sound), comes onto it (an in and an out point, 3
        loops), presses it (an envelope of two points) and lets it go (a sound the SWF does not have)"""
        states = [(1, 1, 1, fx.matrix(), fx.cxform())]
        mp3 = struct.pack("<HBIh", 9, 0x28, 100, 0) + b"\xff\xfb\x90\x00x"
        body = struct.pack("<HHHBIIH", 3, 0, 9, 0x07, 1, 2, 3) + struct.pack("<HBB", 9, 0x18, 2) + bytes(16) + struct.pack("<HB", 8, 0)
        for cut, expected in ((len(body), [(0, 0, 0), (9, 0, 3), (9, 2, 1), (0, 0, 0)]), (len(body) - 1, [(0, 0, 0), (9, 0, 3), (9, 2, 1), (0, 0, 0)]),
                              (4, None)):
            with self.subTest(bytes=cut), tempfile.TemporaryDirectory() as tmp:
                src = Path(tmp) / "a.swf"
                src.write_bytes(fx.swf([fx.shape_tag(32, 1, (0, 0, 400, 400)), fx.tag(14, mp3), fx.button2(3, states),
                                        fx.tag(17, body[:cut]), fx.place2(3, 1, fx.matrix()), fx.show_frame()]))
                sounds = Path(tmp) / "sounds"
                export_timeline.export(src, Path(tmp) / "out", sounds_dir=sounds)
                kind, r = read_timeline(Path(tmp) / "out" / "timeline.bin")[2][3]
                self.assertEqual(kind, export_timeline.BUTTON)
                self.assertEqual([len(r.entries()) for _ in range(4)], [1, 0, 0, 0])
                if expected is None:
                    self.assertEqual(r.at, len(r.data))
                else:
                    self.assertEqual([r.get("HBH") for _ in range(4)], expected)
                    self.assertEqual(r.at, len(r.data))
                self.assertEqual([f.name for f in sounds.iterdir()], [] if expected is None else ["9.mp3"])

    def test_instance_names(self):
        self.assertEqual(export_timeline.field_name("in"), "in")
        self.assertEqual(export_timeline.field_name("lev02"), "lev02")
        self.assertEqual(export_timeline.field_name("_-2a"), "__2a")
        self.assertEqual(export_timeline.field_name("true "), "true_")

    def test_instance_is_bound_to_the_renamed_member(self):
        # Demons vs Fairyland (2026-12-23): its START button is named " ", the exported source has the member as `$20`;
        # the timeline said `_`, the member stayed null and the menu's start failed (#1009)
        it = export_timeline.display.Placed(char=3, placed_frame=1, name=" ", depth=1)
        for renamed, field in ((None, "_"), ({" ": "$20"}, "$20"), ({"a": "b"}, "_")):
            frame = export_timeline.frames([[it]], 0, renamed)[0]
            placed = Reader(frame).entries()[0]
            self.assertEqual((placed["name"], placed["field"]), (" ", field))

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

    def test_streamed_sound(self):
        """SoundStreamBlock: one file a timeline, and the frame it begins on among the frame's sounds; another codec than MP3: nothing"""
        block = fx.tag(19, struct.pack("<Hh", 1152, 0) + b"mp3")
        for codec, events, files in ((2, [(2, 2, 4, 1)], ["stream_2.mp3"]), (1, [], [])):
            with self.subTest(codec=codec), tempfile.TemporaryDirectory() as tmp:
                inner = [fx.tag(45, bytes([0, codec << 4]) + struct.pack("<H", 1152)), fx.show_frame(), block, fx.show_frame(), block, fx.show_frame()]
                src = Path(tmp) / "a.swf"
                src.write_bytes(fx.swf([fx.sprite(2, inner, frames=3), fx.place2(2, 1, fx.matrix()), fx.show_frame()]))
                sounds = Path(tmp) / "sounds"
                export_timeline.export(src, Path(tmp) / "out", sounds_dir=sounds)
                clip = read_timeline(Path(tmp) / "out" / "timeline.bin")[2][2][1]
                self.assertEqual(clip.get("HH"), (3, 0))
                for _ in range(3):
                    clip.frame()
                self.assertEqual([clip.get("HHBH") for _ in range(clip.get("H"))], events)
                self.assertEqual([f.name for f in sounds.iterdir()], files)
                if files:
                    self.assertEqual((sounds / files[0]).read_bytes(), b"mp3mp3")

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



class ManyAtOnceTest(unittest.TestCase):
    def movie(self, tmp, n, color=(1, 2, 3, 255)):
        shapes = [fx.shape_tag(32, 10 + k, (0, 0, 400 + 20 * k, 300), color=(k, 9, 200 - k, 255 - k)) for k in range(n)]
        src = Path(tmp) / "a.swf"
        src.write_bytes(fx.swf(shapes + [fx.shape_tag(32, 9, (0, 0, 200, 200), color=color)] + [fx.place2(9 + k, k + 1) for k in range(n + 1)] + [fx.show_frame()]))
        return src

    def files(self, folder):
        return {f.name: f.read_bytes() for f in sorted(Path(folder).iterdir())}

    def test_processes_write_what_one_writes(self):
        with tempfile.TemporaryDirectory() as tmp:
            src = self.movie(tmp, export_timeline.PICTURES_AT_ONCE + 5)
            made = []
            for jobs in ("1", "3"):
                with mock.patch.dict("os.environ", PORT_JOBS=jobs):
                    made.append((export_timeline.export(src, Path(tmp) / jobs), self.files(Path(tmp) / jobs)))
            self.assertEqual(made[0], made[1])
            self.assertEqual(made[0][0]["pictures"], export_timeline.PICTURES_AT_ONCE + 6)

    def test_no_memory_is_not_left_out(self):
        """2026-12-24: twelve pictures of a film were missing, with an empty warning: memory had been short while others were made"""
        with tempfile.TemporaryDirectory() as tmp:
            src = self.movie(tmp, 2)
            with mock.patch.dict("os.environ", PORT_JOBS="1"), mock.patch.object(export_timeline, "shape_picture", side_effect=MemoryError):
                with self.assertRaises(MemoryError):
                    export_timeline.export(src, Path(tmp) / "out")
            with mock.patch.object(export_timeline, "character", side_effect=MemoryError):
                self.assertIsNone(export_timeline._worker_character(1))  # (export_movie makes that one alone)

    def test_too_large_to_draw_is_drawn_smaller(self):
        with tempfile.TemporaryDirectory() as tmp, mock.patch.object(export_timeline.draw, "MAX_PIXELS", 300):
            count = export_timeline.export(self.movie(tmp, 2), Path(tmp) / "out", warn=self.fail)
            self.assertEqual((count["skipped"], count["pictures"] > 0), (0, True))

    def test_nothing_changed_nothing_made(self):
        with tempfile.TemporaryDirectory() as tmp:
            src, out, book = self.movie(tmp, 2), Path(tmp) / "out", Path(tmp) / "book.json"
            with mock.patch.object(export_timeline, "export", wraps=export_timeline.export) as made:
                first = export_timeline.export_once(book, src, out, whole={1, 2})
                self.assertEqual(export_timeline.export_once(book, src, out, whole={2, 1}), first)
                self.assertEqual(made.call_count, 1)
                (out / "9.argb").unlink()  # a file that went, another SWF, another question: again
                export_timeline.export_once(book, src, out, whole={1, 2})
                self.movie(tmp, 2, color=(4, 5, 6, 255))
                export_timeline.export_once(book, src, out, whole={1, 2})
                export_timeline.export_once(book, src, out, whole={1})
                self.assertEqual(made.call_count, 4)


if __name__ == "__main__":
    unittest.main()
