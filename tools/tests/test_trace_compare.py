#!/usr/bin/env python3
"""Tests of tools/trace_compare.py: two text traces, exactly or with a tolerance on numbers.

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
from trace_compare import compare_traces, main  # noqa: E402


class CompareTracesTest(unittest.TestCase):
    def test_line_endings(self):
        self.assertEqual(compare_traces("a\r\nb\r\n", "a\nb\n"),
                         {"ok": True, "mismatches": [], "missing": [], "extra": [], "max_delta": 0.0})
        self.assertTrue(compare_traces("a\rb", "a\nb")["ok"])
        self.assertTrue(compare_traces("a\n", "a")["ok"])
        self.assertEqual(compare_traces("a\n\n", "a")["missing"], [""])

    def test_missing_and_extra_lines(self):
        report = compare_traces("a\nb\nc\n", "a\nb\n")
        self.assertEqual((report["ok"], report["missing"], report["extra"]), (False, ["c"], []))
        report = compare_traces("a\n", "a\nb\n")
        self.assertEqual((report["ok"], report["missing"], report["extra"]), (False, [], ["b"]))

    def test_exact(self):
        report = compare_traces("move 10\nstop\n", "move 10.0\nstop\n")
        self.assertEqual(report["mismatches"], [{"line": 1, "expected": "move 10", "actual": "move 10.0"}])

    def test_numbers_within_epsilon(self):
        report = compare_traces("move 10 20\n", "move 10.05 20.5\n", epsilon=0.5)
        self.assertTrue(report["ok"])
        self.assertAlmostEqual(report["max_delta"], 0.5)
        report = compare_traces("move 10\n", "move 11\n", epsilon=0.5)
        self.assertFalse(report["ok"])
        self.assertEqual(len(report["mismatches"]), 1)
        self.assertAlmostEqual(report["mismatches"][0]["delta"], 1.0)

    def test_words_must_match(self):
        report = compare_traces("goto label_a\n", "goto label_b\n", epsilon=100)
        self.assertEqual(report["mismatches"],
                         [{"line": 1, "token": 2, "expected": "label_a", "actual": "label_b", "delta": None}])
        self.assertEqual(report["max_delta"], 0.0)
        self.assertFalse(compare_traces("x nan\n", "x 1\n", epsilon=100)["ok"])  # NaN is a word here

    def test_a_token_one_side_lacks(self):
        report = compare_traces("a 1\n", "a 1 2\n", epsilon=0)
        self.assertEqual(report["mismatches"],
                         [{"line": 1, "token": 3, "expected": None, "actual": "2", "delta": None}])
        report = compare_traces("a 1 2\n", "a 1\n", epsilon=0)
        self.assertEqual(report["mismatches"][0]["expected"], "2")


class CommandTest(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)

    def write(self, name, text):
        (self.root / name).write_bytes(text.encode("utf-8"))
        return str(self.root / name)

    def run_main(self, args):
        with contextlib.redirect_stdout(io.StringIO()) as out:
            code = main(args)
        return code, json.loads(out.getvalue())

    def test_exit_codes(self):
        a, b = self.write("a.txt", "x 1\r\n"), self.write("b.txt", "x 1.2\n")
        self.assertEqual(self.run_main([a, b])[0], 1)
        code, report = self.run_main([a, b, "--epsilon", "0.5"])
        self.assertEqual((code, report["ok"]), (0, True))

    def test_bad_arguments(self):
        a = self.write("a.txt", "x\n")
        for args in ([a, a, "--epsilon", "-1"], [a, a, "--epsilon", "nan"], [a, str(self.root / "none.txt")]):
            with self.subTest(args), contextlib.redirect_stderr(io.StringIO()), self.assertRaises(SystemExit):
                main(args)


if __name__ == "__main__":
    unittest.main()
