#!/usr/bin/env python3
"""Tests of extract_swf.py on projectors built here: an Adobe trailer (FWS, CWS, ZWS),
a wrapper without one (the largest whole movie is taken, the player's own small one is not), false
headers, a wrong trailer, a SWF inside a SWF, --fws and the command.

    python tools/projector/test_extract_swf.py
"""
import contextlib
import io
import lzma
import os
import struct
import sys
import tempfile
import unittest
import zlib
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import extract_swf as ex  # noqa: E402


def tag(code, body=b""):
    if len(body) < 63:
        return struct.pack("<H", code << 6 | len(body)) + body
    return struct.pack("<HI", code << 6 | 63, len(body)) + body


def rect(w, h):
    # 15 bits a field: xmin 0, xmax w, ymin 0, ymax h (twips)
    v = 15
    for x in (0, w, 0, h):
        v = v << 15 | x
    bits = 5 + 60
    return (v << (-bits % 8)).to_bytes((bits + 7) // 8, "big")


def fws(w=550, h=400, fps=24, payload=b"", frames=1):
    body = rect(w * 20, h * 20) + struct.pack("<HH", fps << 8, frames)
    body += tag(9, b"\x00\x00\x00") + (tag(87, b"\x01\x00\0\0\0\0" + payload) if payload else b"") + tag(1) + tag(0)
    return b"FWS\x0a" + struct.pack("<I", len(body) + 8) + body


def cws(data):
    return b"CWS" + data[3:8] + zlib.compress(data[8:])


def zws(data):
    alone = lzma.compress(data[8:], format=lzma.FORMAT_ALONE)  # props (5), size (8), raw LZMA1
    raw = alone[13:]
    return b"ZWS" + data[3:8] + struct.pack("<I", len(raw)) + alone[:5] + raw


def player(size=40000):
    """Stand-in player bytes: an MZ header and noise with false SWF signatures in it."""
    noise = bytes((i * 7919 + 13) & 0xFF for i in range(size))
    return b"MZ" + noise[:1000] + b"CWS\x09\xff\xff\x00\x00junk" + noise[1000:2000] + b"FWS\x0a\x40\x00\x00\x00" + noise[2000:]


def projector(swf_bytes, prefix=None):
    return (player() if prefix is None else prefix) + swf_bytes + struct.pack("<II", ex.MAGIC, len(swf_bytes))


class Trailer(unittest.TestCase):
    def check(self, swf_bytes):
        best, every = ex.find(projector(swf_bytes))
        self.assertIsNotNone(best)
        self.assertEqual(best.how, "trailer")
        self.assertEqual(best.data, swf_bytes)
        self.assertEqual(best.fws(), fws(payload=b"game" * 50))
        self.assertEqual(best.summary()["stage"], [550, 400])
        return best, every

    def test_fws(self):
        self.check(fws(payload=b"game" * 50))

    def test_cws(self):
        self.check(cws(fws(payload=b"game" * 50)))

    def test_zws(self):
        self.check(zws(fws(payload=b"game" * 50)))

    def test_classic_mac_trailer(self):
        # length, then the magic, both big endian (a PEF projector that starts with "Joy!")
        game = zws(fws(payload=b"game" * 50))  # ZWS: found only through a trailer
        best, _ = ex.find(b"Joy!peffpwpc" + player() + game + struct.pack(">II", len(game), ex.MAGIC))
        self.assertIsNotNone(best)
        self.assertEqual((best.how, best.data), ("trailer", game))

    def test_a_wrong_trailer_falls_back_to_the_search(self):
        game = cws(fws(payload=b"game" * 50))
        data = player() + game + struct.pack("<II", ex.MAGIC, len(game) + 3)
        best, _ = ex.find(data)
        self.assertEqual((best.how, best.data), ("search", game))


class Search(unittest.TestCase):
    def test_the_largest_whole_movie(self):
        own = cws(fws(100, 100))  # the player's own small movie
        game = cws(fws(payload=os.urandom(3000)))
        data = player() + own + player(5000) + game + b"\0" * 100
        best, every = ex.find(data)
        self.assertEqual(best.data, game)
        self.assertEqual(best.how, "search")
        self.assertEqual([f.data for f in every], [own, game])

    def test_false_headers_are_not_movies(self):
        self.assertEqual(ex.find(player()), (None, []))

    def test_a_cut_movie_is_not_taken(self):
        game = cws(fws(payload=os.urandom(3000)))
        self.assertEqual(ex.find(player() + game[:-20]), (None, []))

    def test_a_movie_inside_a_movie_is_not_a_candidate(self):
        inner = fws(64, 64)
        game = fws(payload=inner)
        best, every = ex.find(player() + game)
        self.assertEqual(best.data, game)
        self.assertEqual(len(every), 1)

    def test_tags_must_end_with_end(self):
        bad = fws()[:-2] + tag(1)  # the last tag is not End
        self.assertIsNone(ex.read_at(bad, 0))
        self.assertIsNotNone(ex.read_at(fws(), 0))


class Command(unittest.TestCase):
    def test_write_and_list(self):
        game = cws(fws(payload=b"game" * 50))
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "Game.exe"
            exe.write_bytes(projector(game))
            out = Path(tmp) / "out" / "game.swf"
            with contextlib.redirect_stdout(io.StringIO()) as said:
                self.assertEqual(ex.main([str(exe), str(out)]), 0)
            self.assertEqual(out.read_bytes(), game)
            self.assertIn("CWS version 10", said.getvalue())
            with contextlib.redirect_stdout(io.StringIO()):
                self.assertEqual(ex.main([str(exe), str(out), "--fws"]), 0)
            self.assertEqual(out.read_bytes(), fws(payload=b"game" * 50))
            with contextlib.redirect_stdout(io.StringIO()) as said:
                self.assertEqual(ex.main([str(exe), "--list"]), 0)
            self.assertIn("<- the game", said.getvalue())

    def test_nothing_found(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "Other.exe"
            exe.write_bytes(player())
            with contextlib.redirect_stderr(io.StringIO()):
                self.assertEqual(ex.main([str(exe), str(Path(tmp) / "x.swf")]), 1)
            self.assertFalse((Path(tmp) / "x.swf").exists())


if __name__ == "__main__":
    unittest.main()
