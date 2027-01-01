#!/usr/bin/env python3
"""The HOME menu's sound of an installed game: art.json's "sound" -> home/3ds/banner.wav -> what bannertool is given.
What this cannot show: bannertool itself, and the menu.

    python -m unittest discover tools/tests
"""
import json
import math
import shutil
import struct
import sys
import tempfile
import unittest
import wave
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from home import cia, home_art  # noqa: E402

LAYERS = [{"fill": "#203040"}]


def write(path, seconds, channels=1, rate=22050, quiet=0.0):
    with wave.open(str(path), "wb") as w:
        w.setnchannels(channels)
        w.setsampwidth(2)
        w.setframerate(rate)
        w.writeframes(b"".join(struct.pack("<h", 0 if i < quiet * rate else int(9000 * math.sin(i / 8))) * channels
                               for i in range(int(seconds * rate))))


def read(path):
    with wave.open(str(path), "rb") as w:
        return w.getparams(), struct.unpack("<%dh" % (w.getnframes() * w.getnchannels()), w.readframes(w.getnframes()))


class BannerSound(unittest.TestCase):
    def setUp(self):
        self.folder = tempfile.TemporaryDirectory()
        self.addCleanup(self.folder.cleanup)
        self.game = Path(self.folder.name)
        self.home = self.game / "home/3ds"
        self.home.mkdir(parents=True)

    def art(self, **sound):
        art = {"icon": LAYERS, "banner": LAYERS}
        if sound:
            art["sound"] = sound
        (self.home / "art.json").write_text(json.dumps(art), encoding="utf-8")
        return home_art.make(self.game)

    def given(self):
        """-> the sound that bannertool would be given for this game's banner"""
        work, seen = self.game / "work", []
        work.mkdir(exist_ok=True)

        def call(cmd):
            cmd = [str(c) for c in cmd]
            if "makebanner" in cmd:
                seen.append(read(cmd[cmd.index("-a") + 1]))
            else:
                Path(cmd[cmd.index("-o") + 1]).write_bytes(b"cia")

        with patch.object(cia, "find_tool", lambda name: name), patch.object(cia, "call", call), patch.object(cia, "home_smdh"):
            cia.make(self.game / "x.cia", "x.elf", "x.smdh", "romfs", self.home / "banner.png", work, "x", "X", "me", {})
        return seen[0]

    @unittest.skipIf(shutil.which("ffmpeg") is None, "no ffmpeg")
    def test_a_part_of_a_mono_sound(self):
        write(self.game / "long.wav", 5, quiet=1)
        self.art(file="long.wav", **{"from": 1, "seconds": 2})
        params, samples = self.given()
        self.assertEqual((params.nchannels, params.sampwidth, params.framerate), (2, 2, 32728))
        self.assertAlmostEqual(params.nframes / params.framerate, 2, delta=0.01)
        self.assertEqual(samples[0::2], samples[1::2])
        self.assertGreater(max(samples[:2000]), 5000)  # (from: the quiet second is left out)
        self.assertLess(max(map(abs, samples[-8:])), 100)  # (no click at its end)

    @unittest.skipIf(shutil.which("ffmpeg") is None, "no ffmpeg")
    def test_never_longer_than_the_menu_plays(self):
        write(self.game / "long.wav", 5)
        self.art(file="long.wav")
        params, _samples = self.given()
        self.assertLessEqual(params.nframes, 3 * params.framerate)
        for wrong in ({"seconds": 4}, {"from": 9}, {"from": -1}, {"loop": True}):
            with self.assertRaises(ValueError, msg=wrong):
                self.art(file="long.wav", **wrong)
        with self.assertRaises(ValueError):
            self.art(file="none.wav")

    def test_silence_without_one(self):
        self.art()
        params, samples = self.given()
        self.assertEqual((params.nchannels, params.nframes, any(samples)), (2, 16364, False))

    def test_a_sound_the_menu_would_not_play(self):
        self.art()
        for seconds, channels in ((1, 1), (3.5, 2)):
            write(self.home / "banner.wav", seconds, channels)
            with self.assertRaises(cia.CiaError):
                self.given()
        write(self.home / "banner.wav", 1, 2)  # one that somebody made by hand
        self.assertTrue(any(self.given()[1]))


if __name__ == "__main__":
    unittest.main()
