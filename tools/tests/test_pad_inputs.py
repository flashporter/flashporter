"""The Circle Pad and D-pad may have separate actions on the same axis."""
from pathlib import Path
import sys
import unittest
from unittest.mock import patch


class PadInputTest(unittest.TestCase):
    def test_split_directions(self):
        tools = Path(__file__).resolve().parents[1]
        with patch.object(sys, "path", [str(tools)] + sys.path):
            import port
        buttons = [prefix + key for prefix in ("CPAD_", "DPAD_") for key in ("UP", "DOWN", "LEFT", "RIGHT")]
        source = port.flash_game_c("test", "Main", 400, 240, 0, 32,
                                   [[name, 32 + i, None, None] for i, name in enumerate(buttons)])
        table = (tools.parent / "platform/common/buttons.h").read_text(encoding="utf8")
        hw = (tools.parent / "platform/flash/main_3ds.c").read_text(encoding="utf8")
        for i, name in enumerate(buttons):
            self.assertIn("PORT_BTN_%s, %d," % (name, 32 + i), source)
            self.assertIn('{"%s", PORT_BTN_%s}' % (name, name), table)
            self.assertIn("KEY_%s, PORT_BTN_%s" % (name.replace("DPAD_", "D"), name), hw)
