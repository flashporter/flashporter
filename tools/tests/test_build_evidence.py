#!/usr/bin/env python3
"""Tests of tools/build_evidence.py: records tied to a build's SHA-256 in the game's tests/evidence.json.

    python -m unittest discover tools/tests
"""
import datetime
import io
import json
import sys
import tempfile
import unittest
from contextlib import redirect_stdout
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import build_evidence as be  # noqa: E402

DAY = datetime.datetime(2026, 12, 16, 12, 0, tzinfo=datetime.timezone.utc)


class EvidenceTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.game = Path(self.tmp.name) / "game"
        (self.game / "release").mkdir(parents=True)
        (self.game / "port.json").write_text(json.dumps({"name": "mygame"}), encoding="utf-8")
        self.build = self.game / "release" / "mygame.3dsx"
        self.build.write_bytes(b"first build")

    def tearDown(self):
        self.tmp.cleanup()

    def run_main(self, *args):
        with redirect_stdout(io.StringIO()) as out:
            try:
                code = be.main(["--game", str(self.game)] + list(args))
            except SystemExit as e:
                code = e.code
        return code, out.getvalue()

    def test_record_and_show(self):
        rec = be.record(self.game, "azahar", "pass", note="level 1 to 3", now=DAY)
        self.assertEqual(rec["file"], "release/mygame.3dsx")
        self.assertEqual(rec["date"], "2026-12-16T12:00:00Z")
        self.assertEqual(rec["size"], len(b"first build"))
        stored = json.loads((self.game / "tests" / "evidence.json").read_text(encoding="utf-8"))
        self.assertEqual(stored["version"], 1)
        self.assertEqual(len(stored["records"]), 1)
        st = be.status(self.game)
        self.assertEqual(st["places"]["azahar"]["result"], "pass")
        self.assertIsNone(st["places"]["3ds"])

    def test_a_new_build_needs_a_new_run(self):
        be.record(self.game, "azahar", "pass", now=DAY)
        self.build.write_bytes(b"second build")
        st = be.status(self.game)
        self.assertIsNone(st["places"]["azahar"])
        self.assertEqual(st["older_builds"], 1)
        code, out = self.run_main("check")
        self.assertEqual(code, 1)
        self.assertIn("no pass for this build on azahar", out)

    def test_check(self):
        be.record(self.game, "azahar", "pass", now=DAY)
        self.assertEqual(self.run_main("check")[0], 0)
        code, out = self.run_main("check", "--need", "azahar,3ds")
        self.assertEqual(code, 1)
        self.assertIn("3ds", out)
        be.record(self.game, "3ds", "pass", by="Furkan", now=DAY)
        self.assertEqual(self.run_main("check", "--need", "azahar,3ds")[0], 0)

    def test_newest_record_counts(self):
        be.record(self.game, "3ds", "pass", by="Furkan", now=DAY)
        be.record(self.game, "3ds", "fail", by="Furkan", note="crash in level 2", now=DAY + datetime.timedelta(hours=1))
        self.assertEqual(be.status(self.game)["places"]["3ds"]["result"], "fail")
        self.assertEqual(self.run_main("check", "--need", "3ds")[0], 1)

    def test_newest_of_the_same_second_counts(self):
        """dates have whole seconds: of two records in one second the later one is the newest"""
        be.record(self.game, "azahar", "fail", note="crash", now=DAY)
        be.record(self.game, "azahar", "pass", note="ran again", now=DAY)
        self.assertEqual(be.status(self.game)["places"]["azahar"]["result"], "pass")
        be.record(self.game, "azahar", "fail", note="crash again", now=DAY)
        self.assertEqual(be.status(self.game)["places"]["azahar"]["result"], "fail")

    def test_3ds_needs_a_person(self):
        code, out = self.run_main("record", "--where", "3ds", "--result", "pass")
        self.assertEqual(code, 1)
        self.assertIn("--by", out)
        self.assertFalse((self.game / "tests" / "evidence.json").exists())

    def test_other_file_and_missing_build(self):
        cia = self.game / "release" / "mygame.cia"
        cia.write_bytes(b"cia")
        rec = be.record(self.game, "azahar", "untested", given=str(cia), now=DAY)
        self.assertEqual(rec["file"], "release/mygame.cia")
        self.build.unlink()
        code, out = self.run_main("show")
        self.assertEqual(code, 1)
        self.assertIn("build it first", out)

    def test_show_json(self):
        be.record(self.game, "azahar", "fail", note="no sound", now=DAY)
        code, out = self.run_main("show", "--json")
        self.assertEqual(code, 0)
        self.assertEqual(json.loads(out)["places"]["azahar"]["note"], "no sound")


if __name__ == "__main__":
    unittest.main()
