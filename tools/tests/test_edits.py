"""tools/edits.py: several files changed together, or none of them"""
import contextlib
import io
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import edits  # noqa: E402


class Edits(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.root = Path(self.tmp.name)
        (self.root / "tests").mkdir()
        (self.root / "a.c").write_bytes(b"one\r\ntwo\r\ntwo\r\n")
        (self.root / "b.h").write_bytes(b"three\n")
        (self.root / "tests/t.py").write_bytes(b"x = 1\n")

    def run_it(self, files, *options):
        with contextlib.redirect_stdout(io.StringIO()):
            edits.main(files, [str(self.root), *options])

    def files(self):
        return {p.relative_to(self.root).as_posix(): p.read_bytes() for p in self.root.rglob("*") if p.is_file()}

    def refused(self, files, words):
        before = self.files()
        with self.assertRaises(SystemExit) as e:
            self.run_it(files)
        self.assertIn(words, str(e.exception.code))
        self.assertEqual(self.files(), before)

    def test_all_of_them(self):
        self.run_it({"a.c": [("one\ntwo", "1\n2"), ("two", "zwei")], "b.h": [("three", "3")], "new/n.txt": "n\n"})
        have = self.files()
        self.assertEqual((have["a.c"], have["b.h"], have["new/n.txt"]), (b"1\r\n2\r\nzwei\r\n", b"3\n", b"n\n"))

    def test_the_second_file_does_not_fit(self):  # 2026-12-25: as3/avm1.c was changed, as3/avm1.h was not
        self.refused({"a.c": [("one", "1")], "b.h": [("four", "4")]}, "b.h, edit 1")

    def test_every_misfit_is_named(self):
        self.refused({"a.c": [("two", "2")], "b.h": [("four", "4")]}, "a.c, edit 1: there 2 times, not 1")
        self.refused({"a.c": [("two", "2")], "b.h": [("four", "4")]}, "b.h, edit 1: there 0 times")

    def test_other_refusals(self):
        self.refused({"b.h": "again"}, "is there already")
        self.refused({"c.c": [("a", "b")]}, "no such file")
        self.refused({"tests/t.py": [("x = 1", "x = (")]}, "would not parse")
        self.refused({"b.h": [("", "x")]}, "edit 1")

    def test_only_the_tests(self):
        self.run_it({"b.h": [("three", "3")], "tests/t.py": [("1", "2")]}, "--tests")
        self.assertEqual((self.files()["b.h"], self.files()["tests/t.py"]), (b"three\n", b"x = 2\n"))

    def test_dry(self):
        before = self.files()
        self.run_it({"b.h": [("three", "3")]}, "--dry")
        self.assertEqual(self.files(), before)

    def test_a_write_that_fails_puts_back(self):
        before, real = self.files(), Path.write_bytes

        def held(path, data):
            if path.name == "b.h" and data == b"3\n":
                raise PermissionError("held open")
            return real(path, data)
        with mock.patch.object(Path, "write_bytes", held), self.assertRaises(PermissionError):
            self.run_it({"a.c": [("one", "1")], "b.h": [("three", "3")]})
        self.assertEqual(self.files(), before)


if __name__ == "__main__":
    unittest.main()
