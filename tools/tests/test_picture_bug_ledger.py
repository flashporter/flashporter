"""Tests for tools/pictures/bug_ledger.py.

    python -m unittest discover tools/tests
"""
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "pictures"))

import bug_ledger  # noqa: E402


def make_entry(**changes):
    entry = {
        "id": "pic-001",
        "reference": "ffdec",
        "repro": "render asset 12",
        "expected": "a 20x20 red square",
        "actual": "a 20x20 blue square",
        "parity_criterion": "ffdec",
        "workaround": {
            "flag": "ffdec_compat",
            "default_policy": "flashporter",
        },
        "regression_link": "https://example.invalid/bugs/1",
    }
    entry.update(changes)
    return entry


VALID_ENTRIES = (
    make_entry(),
    make_entry(
        id="pic-002",
        reference="flashplayer",
        parity_criterion="flashplayer",
        workaround={"flag": "flash_compat", "default_policy": "flashporter"},
    ),
    make_entry(
        id="pic-003",
        reference="ruffle",
        repro="render sprite 9 frame 4",
        expected="opaque background",
        actual="transparent background",
        regression_link="https://example.invalid/bugs/3",
    ),
)


class ValidateEntryTests(unittest.TestCase):
    def test_three_valid_entries_have_no_messages(self):
        for entry in VALID_ENTRIES:
            with self.subTest(entry=entry["id"]):
                self.assertEqual([], bug_ledger.validate_entry(entry))

    def test_missing_top_level_fields_are_reported_in_order(self):
        entry = make_entry()
        del entry["expected"]
        del entry["workaround"]
        self.assertEqual(
            ["missing field: expected", "missing field: workaround"],
            bug_ledger.validate_entry(entry),
        )

    def test_missing_workaround_fields_are_reported(self):
        self.assertEqual(
            ["missing field: workaround.flag",
             "missing field: workaround.default_policy"],
            bug_ledger.validate_entry(make_entry(workaround={})),
        )

    def test_unknown_fields_are_reported(self):
        entry = make_entry(
            extra="top level",
            workaround={"flag": "x", "default_policy": "flashporter",
                        "note": "nested"},
        )
        self.assertEqual(
            ["unknown field: extra", "unknown field: workaround.note"],
            bug_ledger.validate_entry(entry),
        )

    def test_invalid_values_are_reported(self):
        entry = make_entry(
            id="",
            reference="gnash",
            repro=3,
            parity_criterion="ruffle",
            regression_link=None,
            workaround={"flag": 1, "default_policy": None},
        )
        self.assertEqual(
            [
                "id must be a non-empty string",
                "reference must be one of: ffdec, flashplayer, ruffle",
                "repro must be a string",
                "regression_link must be a string",
                "parity_criterion must be one of: ffdec, flashplayer",
                "workaround.flag must be a string",
                "workaround.default_policy must be a string",
            ],
            bug_ledger.validate_entry(entry),
        )

    def test_workaround_must_be_a_dict(self):
        self.assertEqual(
            ["workaround must be a dict"],
            bug_ledger.validate_entry(make_entry(workaround="ffdec_compat")),
        )

    def test_non_dict_entry(self):
        self.assertEqual(["entry must be a dict"],
                         bug_ledger.validate_entry(None))


class PolicyForTests(unittest.TestCase):
    def test_matching_compat_flag_selects_workaround(self):
        entry = VALID_ENTRIES[0]
        self.assertEqual("ffdec_compat",
                         bug_ledger.policy_for(entry, "ffdec_compat"))

    def test_non_matching_flag_uses_flashporter(self):
        entry = VALID_ENTRIES[0]
        for compat_flag in ("flash_compat", None, ""):
            with self.subTest(compat_flag=compat_flag):
                self.assertEqual("flashporter",
                                 bug_ledger.policy_for(entry, compat_flag))

    def test_default_policy_is_not_used_as_a_fallback(self):
        entry = make_entry(
            workaround={"flag": "ffdec_compat",
                        "default_policy": "flash_compat"},
        )
        self.assertEqual("flashporter",
                         bug_ledger.policy_for(entry, "flash_compat"))


if __name__ == "__main__":
    unittest.main()
