"""tools/clean_runs.py: what a new run makes again goes, a log, a play, a save or a recording of Flash Player never does"""
import contextlib
import gzip
import io
import os
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import clean_runs  # noqa: E402

GO = ("run1/frame_00100_stage.png", "run1/frame_00100_top.png", "cmp/40000/pictures.tmp", "odd/x-64/frames/00100.png","eng/build/a.obj", "farm_a/w0/sdmc/3ds/x/x.3dsx", "farm_a/w0/shot.bmp")
STAY = ("run1/runtime.log", "run1/said.txt", "run1/trace.csv", "run1/plays/3/play.txt", "run1/save.sol", "run1/sheet_00.png", "try.py", "copy/original/images/249.png","oldgames/x.3dsx",
        "kept_logs/frame_00100_top.png", "ask15/flash/frame_00100.png", "film1/frame_00100_stage.png", "farm_a/w0/sdmc/3ds/x/runtime.log")


class CleanRuns(unittest.TestCase):
    def run_in(self, tmp, *args, old=True, names=GO + STAY):
        for name in names:
            p = tmp / name
            p.parent.mkdir(parents=True, exist_ok=True)
            p.write_bytes(b"x" * 100)
            if old:
                os.utime(p, (1, 1))
        with contextlib.redirect_stdout(io.StringIO()):
            clean_runs.main([str(tmp), *args])
        return {p.relative_to(tmp).as_posix() for p in tmp.rglob("*") if p.is_file()}

    def test_what_goes_and_what_stays(self):
        with tempfile.TemporaryDirectory() as d:
            self.assertEqual(self.run_in(Path(d), "--do"), set(STAY))

    def test_nothing_goes_unasked(self):
        with tempfile.TemporaryDirectory() as d:
            self.assertEqual(self.run_in(Path(d)), set(GO + STAY))

    def test_a_run_that_goes_on_is_left_alone(self):
        with tempfile.TemporaryDirectory() as d:
            self.assertEqual(self.run_in(Path(d), "--do", old=False), set(GO + STAY))

    def test_a_large_log_is_packed_whole(self):
        with tempfile.TemporaryDirectory() as d, mock.patch.object(clean_runs, "PACK_OVER", 50):
            left = self.run_in(Path(d), "--do", names=("a/runtime.log",))
            self.assertEqual(left, {"a/runtime.log.gz"})
            self.assertEqual(gzip.open(Path(d) / "a/runtime.log.gz").read(), b"x" * 100)

    def test_never_in_a_repository(self):
        with tempfile.TemporaryDirectory() as d, self.assertRaises(SystemExit), contextlib.redirect_stderr(io.StringIO()):
            (Path(d) / ".git").mkdir()
            self.run_in(Path(d), "--do")


if __name__ == "__main__":
    unittest.main()
