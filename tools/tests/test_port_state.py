#!/usr/bin/env python3
"""Tests of tools/port.py port_state_c: PortHooks_state by the translated C names when gen.h has them (2026-12-10),
by name (dyn_get) when it does not.

    python -m unittest discover tools/tests
"""
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from port import port_state_c  # noqa: E402

HOOKS = {"state": {"class": "FlxG", "member": "state", "game": "_game"}}


class PortStateTest(unittest.TestCase):
    def test_getter_by_its_c_name(self):
        gen_h = "extern FlxGame *FlxG__game;\nFlxState *FlxG_get_state(void);\n"
        c = port_state_c(HOOKS, gen_h)
        self.assertIn("if (FlxG__game == NULL) {", c)
        self.assertIn("return any_obj(FlxG_get_state());", c)
        self.assertNotIn("dyn_get", c)

    def test_static_variable_by_its_c_name(self):
        gen_h = "extern FlxGame *FlxG__game;\nextern FlxState *FlxG_state;\n"
        c = port_state_c(HOOKS, gen_h)
        self.assertIn("return any_obj(FlxG_state);", c)
        self.assertNotIn("dyn_get", c)

    def test_without_the_names_by_name(self):
        c = port_state_c(HOOKS, "")
        self.assertIn('dyn_get(any_class(stateClass), "state")', c)
        # the game variable missing: no direct read of the state without its guard
        c = port_state_c(HOOKS, "FlxState *FlxG_get_state(void);\n")
        self.assertIn("dyn_get", c)

    def test_no_state_configured(self):
        self.assertIn("return ANY_NULL;", port_state_c({}, "FlxState *FlxG_get_state(void);\n"))


if __name__ == "__main__":
    unittest.main()
