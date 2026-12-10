"""port.py known_goldens: tests/golden/known.json, differences from an approved picture that a person explained"""
import json
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import port  # noqa: E402


class KnownGoldens(unittest.TestCase):
    def test_none(self):
        with tempfile.TemporaryDirectory() as d:
            self.assertEqual(port.known_goldens(Path(d)), {})

    def test_read(self):
        with tempfile.TemporaryDirectory() as d:
            (Path(d) / "known.json").write_text(json.dumps({"night": {"max": 45, "why": "old letterboxed golden"}}))
            self.assertEqual(port.known_goldens(Path(d))["night"]["max"], 45)

    def test_reason_needed(self):
        with tempfile.TemporaryDirectory() as d:
            (Path(d) / "known.json").write_text(json.dumps({"night": {"max": 45, "why": " "}}))
            with self.assertRaises(SystemExit):
                port.known_goldens(Path(d))

    def test_max_needed(self):
        with tempfile.TemporaryDirectory() as d:
            (Path(d) / "known.json").write_text(json.dumps({"night": {"why": "old golden"}}))
            with self.assertRaises(SystemExit):
                port.known_goldens(Path(d))

    def test_bad_json(self):
        with tempfile.TemporaryDirectory() as d:
            (Path(d) / "known.json").write_text("{night")
            with self.assertRaises(SystemExit):
                port.known_goldens(Path(d))


if __name__ == "__main__":
    unittest.main()
