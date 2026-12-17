#!/usr/bin/env python3
"""Tests of tools/compare_exports.py: two export folders file by file.

    python -m unittest discover tools/tests
"""
import contextlib
import io
import json
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import compare_exports as ce  # noqa: E402


class CompareExportsTest(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.a, self.b = self.root / "a", self.root / "b"
        for name, a, b in (("scripts/_assets/1_pic.png", b"p", b"p"), ("scripts/Main.as", b"x\n", b"x\r\n"),
                           ("only_a.bin", b"a", None), ("deep/only_b.bin", None, b"b")):
            for base, data in ((self.a, a), (self.b, b)):
                if data is not None:
                    (base / name).parent.mkdir(parents=True, exist_ok=True)
                    (base / name).write_bytes(data)

    def test_a_name_the_console_cannot_hold(self):
        # stdout in cp1252 (Windows, redirected): the name ended the run with a UnicodeEncodeError
        (self.a / "\u0416.as").write_bytes(b"x")
        out = io.TextIOWrapper(io.BytesIO(), encoding="cp1252")
        with contextlib.redirect_stdout(out):
            self.assertEqual(ce.main([str(self.a), str(self.b)]), 1)
        out.flush()
        self.assertIn(rb"\u0416.as", out.buffer.getvalue())

    def test_compare(self):
        m = ce.compare(self.a, self.b)
        self.assertEqual((m["schema"], m["hash"]), (1, "sha256"))
        self.assertEqual([(r["name"], r["status"]) for r in m["records"]],
                         [("deep/only_b.bin", "only_b"), ("only_a.bin", "only_a"),
                          ("scripts/Main.as", "differs"), ("scripts/_assets/1_pic.png", "same")])
        same = m["records"][3]
        self.assertEqual(same["a"], same["b"])
        self.assertEqual(len(same["a"]), 64)
        self.assertIsNone(m["records"][0]["a"])
        self.assertEqual([ce.exit_code({"records": [r]}) for r in m["records"]], [1, 1, 1, 0])
        self.assertEqual(ce.exit_code({"records": []}), 2)

    @unittest.skipUnless(hasattr(__import__("os"), "symlink"), "no symbolic links")
    def test_a_broken_link_is_listed(self):
        # a link whose target is gone was left out (is_file() is False for it): a folder with it and one with
        # the file were reported "same", or "only in B" where B had the file
        try:
            (self.a / "scripts/Gone.as").symlink_to(self.root / "nowhere.as")
        except OSError as e:
            self.skipTest("cannot make a symbolic link here: %s" % e)
        (self.b / "scripts/Gone.as").write_bytes(b"x")
        m = ce.compare(self.a, self.b)
        gone = [r for r in m["records"] if r["name"] == "scripts/Gone.as"]
        self.assertEqual(len(gone), 1)
        self.assertEqual(gone[0]["status"], "broken")
        self.assertIsNone(gone[0]["a"])
        self.assertEqual(len(gone[0]["b"]), 64)
        with contextlib.redirect_stdout(io.StringIO()) as printed:
            self.assertEqual(ce.main([str(self.a / "scripts"), str(self.b / "scripts")]), 1)
        self.assertIn("broken link Gone.as", printed.getvalue())
        self.assertEqual(printed.getvalue().splitlines()[-1], "1 same, 1 differs, 0 only_a, 0 only_b, 1 broken")

    def test_command(self):
        out = self.root / "report" / "manifest.json"
        with contextlib.redirect_stdout(io.StringIO()) as printed:
            self.assertEqual(ce.main([str(self.a), str(self.b), "--out", str(out)]), 1)
        self.assertEqual(printed.getvalue().splitlines()[-1], "1 same, 1 differs, 1 only_a, 1 only_b")
        self.assertIn("only in B  deep/only_b.bin", printed.getvalue())
        self.assertEqual(len(json.loads(out.read_text(encoding="utf-8"))["records"]), 4)
        with contextlib.redirect_stdout(io.StringIO()):
            self.assertEqual(ce.main([str(self.a / "scripts/_assets"), str(self.b / "scripts/_assets")]), 0)
        empty = self.root / "empty"
        empty.mkdir()
        with contextlib.redirect_stderr(io.StringIO()):
            self.assertEqual(ce.main([str(empty), str(empty)]), 2)
            with self.assertRaises(SystemExit):
                ce.main([str(self.a), str(self.root / "none")])


if __name__ == "__main__":
    unittest.main()
