#!/usr/bin/env python3
"""port.py keep_logs: no run deletes the log of an earlier one (2026-12-17: a test in Azahar deleted the log of a person's
play that the game had not yet put into its folder).

    python tools/tests/test_keep_logs.py
"""
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import port  # noqa: E402

PERSON = "GAME; new3ds=1; autotest=0\nframes 600"
TEST = "GAME; new3ds=1; autotest=1\nframes 60"


class KeepLogs(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.sd = Path(self.tmp.name)

    def write(self, **files):
        for name, text in files.items():
            (self.sd / name.replace("_", ".")).write_text(text)

    def test_a_persons_play_goes_to_its_folder(self):
        for n in ("0009", "0010"):
            (self.sd / "plays" / n).mkdir(parents=True)
        self.write(runtime_log=PERSON, stderr_txt="", crash_txt="pc 1234")
        port.keep_logs(self.sd)
        play = self.sd / "plays/0010"
        self.assertEqual((play / "runtime.log").read_text(), PERSON)
        self.assertEqual((play / "crash.txt").read_text(), "pc 1234")
        self.assertIn("crash", (play / "problem.txt").read_text())
        self.assertFalse((self.sd / "runtime.log").exists())

    def test_runs_without_a_folder_are_numbered(self):
        play = self.sd / "plays/0001"
        play.mkdir(parents=True)
        (play / "runtime.log").write_text("its own")
        for text in (TEST, PERSON, TEST + "2"):
            self.write(runtime_log=text, stderr_txt="")
            port.keep_logs(self.sd)
        self.assertEqual((play / "runtime.log").read_text(), "its own")
        self.assertEqual([p.read_text() for p in sorted((self.sd / "logs").iterdir())], [TEST, PERSON, TEST + "2"])

    def test_a_tests_log_is_not_the_persons(self):
        (self.sd / "plays/0001").mkdir(parents=True)
        self.write(runtime_log=TEST)
        port.keep_logs(self.sd)
        self.assertEqual(list((self.sd / "plays/0001").iterdir()), [])
        self.assertTrue((self.sd / "logs/0001_runtime.log").exists())


if __name__ == "__main__":
    unittest.main()
