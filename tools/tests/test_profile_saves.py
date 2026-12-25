"""tools/azahar/azahar_profile.py plays a script on the player's own card: the saves are there afterwards as they were, also when the
run before was stopped in the middle.

    python -m unittest tools.tests.test_profile_saves
"""
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "azahar"))
import azahar_profile  # noqa: E402


class Saves(unittest.TestCase):
    def setUp(self):
        self.at = tempfile.TemporaryDirectory()
        self.sd, self.kept = Path(self.at.name) / "sd", Path(self.at.name) / "kept"
        self.sd.mkdir()
        (self.sd / "a.sol").write_bytes(b"player")

    def tearDown(self):
        self.at.cleanup()

    def test_put_back(self):
        with azahar_profile.saves_kept(self.sd, self.kept):
            (self.sd / "a.sol").write_bytes(b"script")
            (self.sd / "b.sol").write_bytes(b"script")
        self.assertEqual((self.sd / "a.sol").read_bytes(), b"player")
        self.assertFalse((self.sd / "b.sol").exists())
        self.assertFalse(self.kept.exists())

    def test_a_run_that_was_stopped(self):
        azahar_profile.saves_kept(self.sd, self.kept).__enter__()
        (self.sd / "a.sol").write_bytes(b"script")
        with azahar_profile.saves_kept(self.sd, self.kept):
            self.assertEqual((self.sd / "a.sol").read_bytes(), b"player")
        self.assertEqual((self.sd / "a.sol").read_bytes(), b"player")


if __name__ == "__main__":
    unittest.main()
