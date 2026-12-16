#!/usr/bin/env python3
"""Tests of tools/game_sync.py: the players' bug form that sync writes in a game (2026-12-16).

    python -m unittest discover tools/tests
"""
import sys
import tempfile
import unittest
from pathlib import Path

ENGINE = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ENGINE / "tools"))
import game_sync  # noqa: E402

FORM = ".github/ISSUE_TEMPLATE/bug_report.yml"


def synced(cfg):
    """the bug form sync writes in a new game folder with this port.json"""
    with tempfile.TemporaryDirectory() as d:
        game = Path(d) / "demo"
        (game / "generated/game/gen").mkdir(parents=True)
        (game / "assets").mkdir()
        game_sync.sync(game, ENGINE, "demo", "Demo Game", cfg)
        return (game / FORM).read_text(encoding="utf-8")


class BugFormTest(unittest.TestCase):
    def test_written_with_the_data_folder(self):
        form = synced({})
        self.assertTrue(form.startswith(game_sync.WRITTEN_BY.decode()))
        self.assertIn("SD:/3ds/demo/plays/", form)
        for left in ("@DATA@", "@NAME@", "@TITLE@"):
            self.assertNotIn(left, form)

    def test_data_root_of_port_json(self):
        form = synced({"data_root": "sdmc:/3ds/demo-tr"})
        self.assertIn("SD:/3ds/demo-tr/plays/", form)
        self.assertNotIn("SD:/3ds/demo/plays/", form)

    def test_publish_commits_it(self):
        self.assertIn(FORM, game_sync.written_paths())

    def test_data_folder(self):
        self.assertEqual(game_sync.data_folder({}, "anodyne"), "SD:/3ds/anodyne")
        self.assertEqual(game_sync.data_folder({"data_root": "sdmc:/x"}, "anodyne"), "SD:/x")
        self.assertEqual(game_sync.data_folder({"data_root": "romfs:/y"}, "anodyne"), "romfs:/y")


if __name__ == "__main__":
    unittest.main()
