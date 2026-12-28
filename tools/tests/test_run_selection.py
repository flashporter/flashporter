"""A PowerShell @name can disappear before Python starts. Never translate or run the suite by default."""
import contextlib
import importlib.util
import io
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch, Mock

SCRIPT = Path(__file__).resolve().parents[1] / "as2c/tests/run_tests.py"
SPEC = importlib.util.spec_from_file_location("as2c_runner", SCRIPT)
runner = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(runner)


class RunSelection(unittest.TestCase):
    def test_missing_or_invalid_selection_stops_before_build(self):
        for args in ([], ["--no-asan"], ["--web"], ["--3ds"], ["--al"], ["--check"], ["@"],
                     ["--all", "@tile"], ["--all", "--changed"], ["--check", "tile", "T_Xml"]):
            with self.subTest(args=args), tempfile.TemporaryDirectory() as tmp, patch.object(runner, "WORK", Path(tmp)), \
                    patch.object(sys, "argv", [str(SCRIPT), *args]), contextlib.redirect_stderr(io.StringIO()) as err, \
                    patch.object(runner, "translate", side_effect=AssertionError("unexpected build")):
                with self.assertRaises(SystemExit) as stopped:
                    runner.main()
                self.assertEqual(stopped.exception.code, 2)
                self.assertIn("--all", err.getvalue())
                self.assertEqual(list(Path(tmp).iterdir()), [])

    def test_explicit_selection(self):
        self.assertTrue(runner.selection(["--all", "--web"]).all)
        self.assertTrue(runner.selection(["--3ds-compile"]).compile_only)
        self.assertEqual(runner.selection(["T_Xml", "pool"]).names, ["T_Xml", "pool"])
        self.assertEqual(runner.selection(["@tile_thrift"]).names, ["@tile_thrift"])
        self.assertEqual(runner.selection(["--check", "tile", "--check", "avm1"]).names, ["@tile", "@avm1"])

    def test_changed_without_baseline_never_becomes_all(self):
        with tempfile.TemporaryDirectory() as tmp, patch.object(runner, "WORK", Path(tmp)), \
                patch.object(sys, "argv", [str(SCRIPT), "--changed"]), contextlib.redirect_stderr(io.StringIO()) as err, \
                patch.dict(sys.modules, {"pick_tests": Mock(KEPT=Path(tmp) / "missing", pick=Mock(return_value=None))}), \
                patch.object(runner, "translate", return_value=""), patch.object(runner, "ahead", side_effect=AssertionError("unexpected suite")):
            with self.assertRaises(SystemExit) as stopped:
                runner.main()
            self.assertNotEqual(stopped.exception.code, 0)
            self.assertIn("--all", str(stopped.exception) + err.getvalue())
