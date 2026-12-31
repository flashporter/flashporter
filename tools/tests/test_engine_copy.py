#!/usr/bin/env python3
"""A game's own copy of the engine builds a game that has a timeline. The copy had no tools/avm1, which port.py asks there: Microputt and Growcube could not be
built on GitHub from 2026-12-31 on, and beside FlashPorter nobody saw it (2027-01-01).

    python -m unittest discover tools/tests
"""
import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ENG = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ENG / "tools"))
import game_sync  # noqa: E402

# a movie of one frame: 100x100 twips, 30 frames a second, ShowFrame, End
BODY = bytes([0x38, 0x03, 0x20, 0x06, 0x40]) + bytes([0, 30, 1, 0]) + bytes([0x40, 0, 0, 0])
SWF = b"FWS\x09" + (8 + len(BODY)).to_bytes(4, "little") + BODY
ASK = ("import sys; sys.path.insert(0, 'engine/tools'); import port; port.set_game('.'); "
       "print(port.avm1_player(), port.include_roots() != [], port.timeline_warning())")


class EngineCopyTest(unittest.TestCase):
    def test_a_game_with_a_timeline(self):
        with tempfile.TemporaryDirectory() as folder:
            game = Path(folder)
            for name, data in game_sync.engine_files(ENG).items():
                if name.startswith("tools/"):
                    (game / "engine" / name).parent.mkdir(parents=True, exist_ok=True)
                    (game / "engine" / name).write_bytes(data)
            (game / "movie.swf").write_bytes(SWF)
            (game / "port.json").write_text(json.dumps({"name": "test", "timeline": "movie.swf"}), encoding="utf-8")
            r = subprocess.run([sys.executable, "-B", "-c", ASK], cwd=game, capture_output=True, text=True)
            self.assertEqual((r.returncode, r.stdout.strip()), (0, "False True None"), r.stderr[-600:])


if __name__ == "__main__":
    unittest.main()
