#!/usr/bin/env python3
"""Tests of tools/swfexport/swfvideo.py and the video type of export_assets.py: the frame type of
each codec's packet, the FLV file (header, metadata, tags, times, the VP6 crop byte) and a SWF
built here whose video frames sit in a sprite, with a repeated and a conflicting frame.

    python tools/swfexport/test_swfvideo.py
"""
import contextlib
import io
import json
import struct
import sys
import tempfile
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import export_assets as ea  # noqa: E402
import swfvideo  # noqa: E402
from test_export_assets import bits_bytes, swf, tag  # noqa: E402


def h263(kind, size=2, custom=(0, 0)):
    """The start of a Sorenson H.263 picture: start code, version, temporal reference, size, type."""
    fields = [(1, 17), (0, 5), (7, 8), (size, 3)]
    if size == 0:
        fields += [(custom[0], 8), (custom[1], 8)]
    elif size == 1:
        fields += [(custom[0], 16), (custom[1], 16)]
    return bits_bytes(*(fields + [(kind, 2), (0, 7)])) + b"\x55\x66"


def screen(blocks):
    """A screen video frame of 32x16 pixels in blocks of 16x16 (two blocks)."""
    out = bits_bytes((0, 4), (32, 12), (0, 4), (16, 12))
    for data in blocks:
        out += struct.pack(">H", len(data)) + data
    return out


def stream_tag(cid, frames, w, h, codec):
    return tag(60, struct.pack("<HHHHBB", cid, frames, w, h, 0, codec))


def frame_tag(cid, num, packet):
    return tag(61, struct.pack("<HH", cid, num) + packet)


def sprite(sid, *tags):
    return tag(39, struct.pack("<HH", sid, 1) + b"".join(tags) + tag(1) + tag(0))


def flv_tags(data):
    """[(type, ms, data)] of an FLV file, checking its header and the back-pointers."""
    assert data[:3] == b"FLV" and data[4] == 1 and struct.unpack_from(">I", data, 5)[0] == 9
    at = 9
    assert struct.unpack_from(">I", data, at)[0] == 0
    at += 4
    out = []
    while at < len(data):
        kind = data[at]
        size = int.from_bytes(data[at + 1:at + 4], "big")
        ms = int.from_bytes(data[at + 4:at + 7], "big") | data[at + 7] << 24
        body = data[at + 11:at + 11 + size]
        at += 11 + size
        assert struct.unpack_from(">I", data, at)[0] == 11 + size
        at += 4
        out.append((kind, ms, body))
    return out


class FrameTypes(unittest.TestCase):
    def test_h263(self):
        self.assertEqual(swfvideo.h263_type(h263(0)), swfvideo.KEY)
        self.assertEqual(swfvideo.h263_type(h263(1)), swfvideo.INTER)
        self.assertEqual(swfvideo.h263_type(h263(2, size=0, custom=(255, 1))), swfvideo.DISPOSABLE)
        self.assertEqual(swfvideo.h263_type(h263(0, size=1, custom=(65535, 1))), swfvideo.KEY)
        self.assertIsNone(swfvideo.h263_type(b"\x00\x00\x00"))  # no start code
        self.assertIsNone(swfvideo.h263_type(h263(0)[:3]))  # cut before the type

    def test_vp6(self):
        self.assertEqual(swfvideo.frame_type(4, b"\x00\x10", False), (swfvideo.KEY, True))
        self.assertEqual(swfvideo.frame_type(4, b"\x80\x10", True), (swfvideo.INTER, True))
        # VP6 with alpha: the frame header comes after the 3-byte offset to the alpha
        self.assertEqual(swfvideo.frame_type(5, b"\x00\x00\x02\x80\x00", False), (swfvideo.INTER, True))
        self.assertEqual(swfvideo.frame_type(5, b"\x80\x80\x80\x00\x00", False), (swfvideo.KEY, True))

    def test_screen(self):
        self.assertEqual(swfvideo.screen_type(screen([b"ab", b"c"])), swfvideo.KEY)
        self.assertEqual(swfvideo.screen_type(screen([b"ab", b""])), swfvideo.INTER)
        self.assertIsNone(swfvideo.screen_type(screen([b"ab"])))  # a block missing

    def test_screen2(self):
        head = bits_bytes((0, 4), (32, 12), (0, 4), (16, 12))
        key = head + b"\x00" + b"\x00\x02\x10a" + b"\x00\x02\x10b"
        diff = head + b"\x00" + b"\x00\x02\x10a" + b"\x00\x02\x15b"  # HasDiffBlocks, ZlibPrimePrevious
        self.assertEqual(swfvideo.frame_type(6, key, False), (swfvideo.KEY, True))
        self.assertEqual(swfvideo.frame_type(6, diff, True), (swfvideo.INTER, True))
        self.assertEqual(swfvideo.screen_type(head + b"\x01" + b"\x00\x02\x10a", 2), None)  # a palette
        self.assertIsNone(swfvideo.screen_type(head + b"\x00" + b"\x00\x05", 2))  # cut inside a block
        self.assertIsNone(swfvideo.screen_type(head + b"\x00\x02ab\x00\x01", 1))

    def test_unread_types_are_guessed(self):
        self.assertEqual(swfvideo.frame_type(6, b"x", True), (swfvideo.KEY, False))
        self.assertEqual(swfvideo.frame_type(6, b"x", False), (swfvideo.INTER, False))
        self.assertEqual(swfvideo.frame_type(9, b"x", False), (swfvideo.INTER, False))


class FlvFile(unittest.TestCase):
    def test_vp6_stream(self):
        s = swfvideo.Stream(3, 3, 100, 60, 4)
        swfvideo.add_frame(s, 2, b"\x80two")
        swfvideo.add_frame(s, 0, b"\x00zero")
        swfvideo.add_frame(s, 1, b"\x80one")
        data, notes = swfvideo.flv_bytes(s, 24.0)
        self.assertEqual(data[4], 1)  # video only
        tags = flv_tags(data)
        self.assertEqual(tags[0][0], 18)
        self.assertIn(b"onMetaData", tags[0][2])
        video = tags[1:]
        self.assertEqual([t[1] for t in video], [0, 42, 83])
        # frame type and codec, then the crop byte: 100 is 112 - 12, 60 is 64 - 4
        self.assertEqual([t[2][:2] for t in video], [b"\x14\xc4", b"\x24\xc4", b"\x24\xc4"])
        self.assertEqual(video[0][2][2:], b"\x00zero")
        self.assertIn("1 key frames", notes)

    def test_h263_has_no_crop_byte(self):
        s = swfvideo.Stream(1, 1, 64, 48, 2)
        swfvideo.add_frame(s, 0, h263(0))
        tags = flv_tags(swfvideo.flv_bytes(s, 12.0)[0])
        self.assertEqual(tags[1][2], b"\x12" + h263(0))

    def test_repeated_and_conflicting_frames(self):
        s = swfvideo.Stream(1, 2, 16, 16, 4)
        swfvideo.add_frame(s, 0, b"\x00a")
        swfvideo.add_frame(s, 0, b"\x00a")
        swfvideo.add_frame(s, 0, b"\x00b")
        self.assertEqual((s.packets, s.repeated, s.conflicts), ({0: b"\x00a"}, 1, [0]))

    def test_no_frame_rate(self):
        s = swfvideo.Stream(1, 2, 16, 16, 4)
        swfvideo.add_frame(s, 1, b"\x00a")
        data, notes = swfvideo.flv_bytes(s, 0)
        self.assertEqual(flv_tags(data)[1][1], 83)  # 1000 / 12
        self.assertTrue(any("12 frames a second" in n for n in notes))


class Export(unittest.TestCase):
    def movie(self):
        frames = [frame_tag(5, 0, b"\x00k0"), frame_tag(5, 1, b"\x80i1"), frame_tag(5, 1, b"\x80i1"),
                  frame_tag(5, 2, b"\x80i2"), frame_tag(5, 2, b"\x80XX")]
        return swf(stream_tag(5, 3, 100, 60, 4), sprite(9, *frames), tag(1))

    def test_export_writes_flv(self):
        with tempfile.TemporaryDirectory() as tmp:
            src = Path(tmp) / "movie.swf"
            src.write_bytes(self.movie())
            out = Path(tmp) / "out"
            assets, errors = ea.export(src, out, {"video"})
            self.assertEqual([a["output"] for a in assets], ["video/5.flv"])
            self.assertEqual(assets[0]["tag"], "DefineVideoStream")
            self.assertTrue(any("1 repeated frames" in n for n in assets[0]["notes"]))
            self.assertEqual(len(errors), 1)
            self.assertIn("video 5 frame 2", errors[0][0])
            video = flv_tags((out / "video/5.flv").read_bytes())[1:]
            self.assertEqual([t[1] for t in video], [0, 42, 83])
            self.assertEqual(video[2][2], b"\x24\xc4\x80i2")  # the first packet of frame 2 is kept

    def test_frame_of_an_unknown_stream_is_an_error(self):
        with tempfile.TemporaryDirectory() as tmp:
            src = Path(tmp) / "movie.swf"
            src.write_bytes(swf(frame_tag(8, 0, b"\x00"), tag(1)))
            assets, errors = ea.export(src, Path(tmp) / "out", {"video"})
            self.assertEqual(assets, [])
            self.assertIn("video stream 8", errors[0][1])

    def test_other_types_leave_video_alone(self):
        with tempfile.TemporaryDirectory() as tmp:
            src = Path(tmp) / "movie.swf"
            src.write_bytes(self.movie())
            assets, errors = ea.export(src, Path(tmp) / "out", {"image"})
            self.assertEqual((assets, errors), ([], []))
            self.assertFalse((Path(tmp) / "out/video").exists())

    def test_command_and_manifest(self):
        with tempfile.TemporaryDirectory() as tmp:
            src = Path(tmp) / "movie.swf"
            src.write_bytes(self.movie())
            out = Path(tmp) / "out"
            with contextlib.redirect_stdout(io.StringIO()):
                code = ea.main([str(src), str(out), "--types", "video", "--manifest"])
            self.assertEqual(code, 0)
            manifest = json.loads((out / "manifest.json").read_text(encoding="utf-8"))
            self.assertEqual(manifest["assets"][0]["type"], "video")


if __name__ == "__main__":
    unittest.main()
