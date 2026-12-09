#!/usr/bin/env python3
"""Tests of tools/controls_report.py: the keys found in a game's sources and the 3DS mapping.

    python -m unittest discover tools/tests
"""
import json
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import controls_report  # noqa: E402


def make_game(files, port=None):
    """a temporary game folder: port.json and the given {relative path: text} files"""
    tmp = tempfile.TemporaryDirectory()
    root = Path(tmp.name) / "game"
    root.mkdir()
    (root / "port.json").write_text(json.dumps(port or {"name": "testgame"}), encoding="utf-8")
    for name, text in files.items():
        path = root / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, encoding="utf-8")
    return tmp, root


class ControlsReportTest(unittest.TestCase):
    def test_keys_and_constants(self):
        tmp, root = make_game({
            "original_swf/scripts/Player.as": """
                class Player {
                    public static const DEFAULT_JUMP_KEY:String = "Z";
                    public static var JUMP_KEY:String = DEFAULT_JUMP_KEY;
                    function update():void {
                        if (Key.isDown(Key.UP)) { moveUp(); }
                        if (FlxG.keys.justPressed(JUMP_KEY)) { jump(); }
                        if (FlxG.keys.justPressed("X")) { shoot(); }
                    }
                }
            """,
        })
        try:
            report = controls_report.analyze(root)
        finally:
            tmp.cleanup()
        observed = report["observed"]
        self.assertIn("UP", observed["keys"])
        self.assertIn("Z", observed["keys"])  # through JUMP_KEY -> DEFAULT_JUMP_KEY
        self.assertIn("X", observed["keys"])
        self.assertIn(38, observed["flash_key_codes"])
        self.assertEqual(report["recommendation"]["confidence"], "high")
        buttons = {row[0] for row in report["recommendation"]["keys"]}
        self.assertIn("UP", buttons)

    def test_mouse_and_labels(self):
        tmp, root = make_game({
            "original_swf/scripts/Title.as": """
                class Title {
                    function go() {
                        button.onPress = function () { start(); };
                        addEventListener(MouseEvent.CLICK, onClick);
                    }
                }
            """,
            "original_swf/scripts/Text.as": """
                class Text {
                    var hint = "click to start, press space to jump";
                }
            """,
        })
        try:
            report = controls_report.analyze(root)
        finally:
            tmp.cleanup()
        self.assertGreater(report["observed"]["mouse_events"], 0)
        self.assertIn("SPACE", report["observed"]["label_keys"])
        self.assertTrue(report["recommendation"]["touch"])  # a mouse game: the touch note
        self.assertTrue(any("stylus" in w for w in report["warnings"]))

    def test_text_input_is_not_a_control(self):
        letters = " || ".join('FlxG.keys.justPressed("%s")' % c for c in "ABCDEFGHIJKLMNOPQRSTUVWXYZ")
        tmp, root = make_game({"original_swf/scripts/NameEntry.as": "if (%s) { type(); }" % letters})
        try:
            report = controls_report.analyze(root)
        finally:
            tmp.cleanup()
        self.assertIn("A", report["observed"]["text_input_keys"])
        self.assertNotIn("A", report["observed"]["script_keys"])

    def test_wasd_directions_only_without_arrows(self):
        rec = controls_report.recommend({"W", "A", "S", "D"}, {"W", "A", "S", "D"}, set(), False)
        rows = {row[0]: row[1] for row in rec["keys"]}
        self.assertEqual(rows["UP"], ord("W"))
        self.assertEqual(rows["LEFT"], ord("A"))
        # an arrow key wins: WASD does not move the D-pad
        rec = controls_report.recommend({"UP", "W"}, {"UP", "W"}, set(), False)
        self.assertEqual({row[0]: row[1] for row in rec["keys"]}["UP"], 38)

    def test_apply_keeps_other_fields_and_rows(self):
        port = {"name": "testgame", "3ds": {
            "focus": {"state": "PlayState", "object": "player"},
            "keys": [["LEFT", 37, None, None], ["SELECT", 81, "MenuState", None]],
        }}
        tmp, root = make_game({"original_swf/scripts/A.as": "if (Key.isDown(Key.UP)) {}"}, port=port)
        try:
            report = controls_report.analyze(root)
            changed = controls_report.apply_recommendation(root, report)
            written = json.loads((root / "port.json").read_text(encoding="utf-8"))
            again = controls_report.apply_recommendation(root, report)
        finally:
            tmp.cleanup()
        self.assertTrue(changed)
        self.assertFalse(again)  # the same report twice writes nothing
        self.assertEqual(written["3ds"]["focus"], port["3ds"]["focus"])
        self.assertIn(["SELECT", 81, "MenuState", None], written["3ds"]["keys"])  # not in the recommendation

    def test_apply_keeps_the_file_as_written(self):
        # port.json is written by hand: only the keys array changes, the rest stays line for line
        text = ('{\n  "_about": "Ünlü harfler",\n  "name": "testgame",\n\n'
                '  "3ds": {\n    "focus": {"state": "PlayState", "object": "player"},\n'
                '    "keys": [["LEFT", 37, null, null]]\n  }\n}\n')
        tmp, root = make_game({"original_swf/scripts/A.as": "if (Key.isDown(Key.UP)) {}"})
        try:
            (root / "port.json").write_text(text, encoding="utf-8")
            report = controls_report.analyze(root)
            self.assertTrue(controls_report.apply_recommendation(root, report))
            written = (root / "port.json").read_text(encoding="utf-8")
        finally:
            tmp.cleanup()
        head = text[:text.index('"keys"')]
        self.assertTrue(written.startswith(head))  # the comment, the blank line, the one-line focus
        self.assertTrue(written.endswith("\n  }\n}\n"))
        self.assertEqual(json.loads(written)["3ds"]["keys"], report["recommendation"]["keys"])

    def test_apply_adds_keys_where_there_are_none(self):
        text = '{\n  "name": "testgame",\n  "title": "T"\n}\n'
        tmp, root = make_game({"original_swf/scripts/A.as": "if (Key.isDown(Key.UP)) {}"})
        try:
            (root / "port.json").write_text(text, encoding="utf-8")
            report = controls_report.analyze(root)
            controls_report.apply_recommendation(root, report)
            written = (root / "port.json").read_text(encoding="utf-8")
        finally:
            tmp.cleanup()
        self.assertTrue(written.startswith('{\n  "name": "testgame",\n  "title": "T",\n  "3ds": {'))
        self.assertEqual(json.loads(written)["3ds"]["keys"], report["recommendation"]["keys"])

    def test_translated_src(self):
        tmp, root = make_game({
            "my_src/Game.as": "if (FlxG.keys.pressed(\"C\")) {}",
        }, port={"name": "testgame", "translated": {"src": "my_src"}})
        try:
            report = controls_report.analyze(root)
        finally:
            tmp.cleanup()
        self.assertIn("C", report["observed"]["keys"])
        self.assertTrue(report["sources"][0].endswith("my_src"))

    def test_nothing_found_keeps_the_default(self):
        tmp, root = make_game({"original_swf/scripts/Empty.as": "class Empty {}"})
        try:
            report = controls_report.analyze(root)
        finally:
            tmp.cleanup()
        self.assertEqual(report["recommendation"]["confidence"], "low")
        self.assertTrue(report["recommendation"]["default_covers_all"])

    def test_key_code_names(self):
        self.assertEqual(controls_report.key_code("UP"), 38)
        self.assertEqual(controls_report.key_code("ONE"), 49)
        self.assertEqual(controls_report.key_code("Z"), 90)
        self.assertEqual(controls_report.key_code("F1"), 0)
        self.assertEqual(controls_report.code_name(32), "SPACE")


if __name__ == "__main__":
    unittest.main()
