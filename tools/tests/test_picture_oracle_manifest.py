"""Tests for tools/pictures/oracle_manifest.py.

    python -m unittest discover tools/tests
"""
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "pictures"))

from oracle_manifest import make_record, validate_record  # noqa: E402

SHA_A = "a" * 64
SHA_B = "0123456789abcdef" * 4
VERSION_ERROR = "player_version: expected 'major.minor.build' or 'major.minor.build.revision'"


class OracleManifestTests(unittest.TestCase):
    def test_valid_available_record(self):
        record = make_record(
            "flash-9",
            {"swf": "movie.swf", "frame": 3},
            "9.0.280",
            {"movie.swf": SHA_A},
            files=["movie.swf"],
        )
        self.assertEqual(record["files"], ["movie.swf"])
        self.assertEqual(validate_record(record), [])

    def test_valid_available_record_defaults_files(self):
        record = make_record("flash-10", {}, "10.2.159", {"player": SHA_B})
        self.assertEqual(record["files"], [])
        self.assertTrue(record["available"])
        self.assertEqual(validate_record(record), [])

    def test_valid_unavailable_record(self):
        record = make_record("no-player", {}, "11.1.102", {}, available=False)
        self.assertFalse(record["available"])
        self.assertEqual(record["files"], [])
        self.assertEqual(validate_record(record), [])

    def test_non_dict_record(self):
        self.assertEqual(validate_record([]), ["record: expected a dict"])

    def test_missing_fields_are_reported_in_order(self):
        self.assertEqual(
            validate_record({}),
            [
                "name: missing",
                "inputs: missing",
                "hashes: missing",
                "player_version: missing",
                "available: missing",
                "files: missing",
            ],
        )

    def test_empty_name(self):
        record = make_record("", {}, "1.0.0", {})
        self.assertEqual(validate_record(record), ["name: expected a non-empty string"])

    def test_inputs_must_be_a_dict(self):
        record = make_record("x", [], "1.0.0", {})
        self.assertEqual(validate_record(record), ["inputs: expected a dict"])

    def test_hashes_must_be_a_dict(self):
        record = make_record("x", {}, "1.0.0", [])
        self.assertEqual(validate_record(record), ["hashes: expected a dict"])

    def test_hash_must_be_sha256_hex(self):
        record = make_record("x", {}, "1.0.0", {"player.swf": "abc"})
        self.assertEqual(
            validate_record(record),
            ["hashes[player.swf]: expected a sha256 hex digest"],
        )

    def test_hash_keys_must_be_strings(self):
        record = make_record("x", {}, "1.0.0", {7: SHA_A})
        self.assertEqual(validate_record(record), ["hashes: keys must be strings"])

    def test_player_version_grammar(self):
        for version in ("1.2", "1.2.3.4.5", "1.2.x", "v1.2.3", "1..3", "32.0.0.", ""):
            with self.subTest(version=version):
                record = make_record("x", {}, version, {})
                self.assertEqual(validate_record(record), [VERSION_ERROR])

    def test_four_part_player_version(self):
        # what Flash Player reports itself, e.g. 32.0.0.465
        record = make_record("flash-32", {}, "32.0.0.465", {})
        self.assertEqual(validate_record(record), [])

    def test_available_must_be_bool(self):
        record = make_record("x", {}, "1.0.0", {}, available="yes")
        self.assertEqual(validate_record(record), ["available: expected a bool"])

    def test_files_must_be_a_list_of_strings(self):
        record = make_record("x", {}, "1.0.0", {}, files="player.swf")
        self.assertEqual(validate_record(record), ["files: expected a list of strings"])

    def test_file_entries_must_be_strings(self):
        record = make_record("x", {}, "1.0.0", {}, files=["ok.swf", 3])
        self.assertEqual(validate_record(record), ["files: expected a list of strings"])

    def test_unavailable_player_must_not_bundle_files(self):
        record = make_record("x", {}, "1.0.0", {}, available=False, files=["player.swf"])
        self.assertEqual(
            validate_record(record),
            ["files: an unavailable player must not bundle files"],
        )

    def test_multiple_errors_are_deterministic(self):
        record = {
            "name": "",
            "inputs": [],
            "hashes": {"b": "bad", "a": "also-bad"},
            "player_version": "1.2",
            "available": "no",
            "files": [1],
        }
        self.assertEqual(
            validate_record(record),
            [
                "name: expected a non-empty string",
                "inputs: expected a dict",
                "hashes[a]: expected a sha256 hex digest",
                "hashes[b]: expected a sha256 hex digest",
                VERSION_ERROR,
                "available: expected a bool",
                "files: expected a list of strings",
            ],
        )


if __name__ == "__main__":
    unittest.main()
