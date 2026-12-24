#!/usr/bin/env python3
"""Tests of tools/as2export/export_as2.py.

    python tools/as2export/test_export_as2.py
    python -m unittest discover tools/as2export
"""
import struct
import sys
import tempfile
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(HERE.parent / "avm1"))

import assemble  # noqa: E402
import export_as2  # noqa: E402
from bytecode import decode_block  # noqa: E402
from swf import read  # noqa: E402


def export(code):
    return export_as2.export_block("root frame 1 DoAction", code)


class ExportAs2Test(unittest.TestCase):
    def test_negative_zero(self):
        self.assertEqual(export_as2.num(-0.0), "-0.0")
        self.assertEqual(export_as2.num(0.0), "0")
        self.assertEqual(export_as2.num(-2.0), "-2")
        self.assertEqual(export_as2.num(float("-inf")), "-Infinity")

    def test_line_separator_escaping(self):
        self.assertEqual(export_as2.quote("a\u2028b\u2029c"), '"a\\u2028b\\u2029c"')
        self.assertEqual(export_as2.quote("\u0131\u011f\u00fc\x01"), '"\u0131\u011f\u00fc\\x01"')
        self.assertEqual(export_as2.quote("\\u2028"), '"\\\\u2028"')

    def test_literal_escaping(self):
        text, errors = export(assemble.push("x", 'he said "hi"\\\n') + assemble.op("setVariable"))
        self.assertEqual(errors, [])
        self.assertIn('x = "he said \\"hi\\"\\\\\\n";', text)

    def test_literals(self):
        code = b""
        for v in (2.5, 3, True, None, assemble.UNDEF):
            code += assemble.push(v) + assemble.op("trace")
        text, errors = export(code)
        self.assertEqual(errors, [])
        for line in ("trace(2.5);", "trace(3);", "trace(true);", "trace(null);", "trace(undefined);"):
            self.assertIn(line, text)

    def test_push_set_variable(self):
        text, errors = export(assemble.push("x", "hi") + assemble.op("setVariable"))
        self.assertEqual(errors, [])
        self.assertIn('x = "hi";', text)

    def test_constant_pool(self):
        code = (assemble.constant_pool("hi") +
                assemble.push("x", ("const", 0)) + assemble.op("setVariable"))
        text, errors = export(code)
        self.assertEqual(errors, [])
        self.assertIn('x = "hi";', text)

    def test_cut_constant_pool_keeps_its_first_strings(self):
        body = struct.pack("<H", 3) + b"hi\0" + b"cut"      # 3 strings said, the 2nd has no end
        pool = bytes([0x88]) + struct.pack("<H", len(body)) + body
        code = pool + assemble.push("x", ("const", 0)) + assemble.op("setVariable")
        actions, errors = decode_block(code)
        self.assertEqual(actions[0].parsed["strings"], ["hi"])
        self.assertEqual(actions[0].parsed["poolMissing"], 2)
        self.assertEqual(len(errors), 1)
        self.assertIn("ConstantPool: 1 of 3 strings", errors[0][1])
        self.assertEqual([a.name for a in actions[1:]], ["Push", "SetVariable"])
        text, errors = export(code)
        self.assertEqual(len(errors), 1)
        self.assertIn('x = "hi";', text)

    def test_constant_pool_longer_than_its_action(self):
        # 5 Minutes to Kill: the action says 246 bytes, its 65 strings take 324; Flash reads on
        body = struct.pack("<H", 3) + b"hi\0there\0you\0"
        code = bytes([0x88]) + struct.pack("<H", len(body) - 6) + body
        code += assemble.push("x", ("const", 2)) + assemble.op("setVariable")
        actions, errors = decode_block(code)
        self.assertEqual(errors, [])
        self.assertEqual(actions[0].parsed["strings"], ["hi", "there", "you"])
        self.assertEqual([a.name for a in actions[1:]], ["Push", "SetVariable"])

    def test_member_assignment(self):
        code = (assemble.push("obj") + assemble.op("getVariable") +
                assemble.push("x", "hi") + assemble.op("setMember"))
        text, errors = export(code)
        self.assertEqual(errors, [])
        self.assertIn('obj.x = "hi";', text)

    def test_get_property_pop_order(self):
        # Flash pushes the target, then the property index (as3/avm1.c 0x22).
        code = (assemble.push("mc") + assemble.op("getVariable") + assemble.push(0) +
                assemble.op("getProperty") + assemble.op("trace"))
        text, errors = export(code)
        self.assertEqual(errors, [])
        self.assertIn("trace(mc._x);", text)

    def test_get_property_unknown_index(self):
        index = len(export_as2.PROPERTIES)
        code = (assemble.push("mc") + assemble.op("getVariable") + assemble.push(index) +
                assemble.op("getProperty") + assemble.op("trace"))
        text, errors = export(code)
        self.assertEqual(errors, [])
        self.assertIn("trace(getProperty(mc, %d));" % index, text)

    def test_set_property_pop_order(self):
        # target, index, value (as3/avm1.c 0x23).
        code = (assemble.push("mc") + assemble.op("getVariable") + assemble.push(0, 42) +
                assemble.op("setProperty"))
        text, errors = export(code)
        self.assertEqual(errors, [])
        self.assertIn("mc._x = 42;", text)

    def test_set_property_unknown_index(self):
        index = len(export_as2.PROPERTIES)
        code = (assemble.push("mc") + assemble.op("getVariable") + assemble.push(index, 42) +
                assemble.op("setProperty"))
        text, errors = export(code)
        self.assertEqual(errors, [])
        self.assertIn("setProperty(mc, %d, 42);" % index, text)

    def test_call_function(self):
        code = assemble.push("a", 1, "foo") + assemble.op("callFunction") + assemble.op("pop")
        text, errors = export(code)
        self.assertEqual(errors, [])
        self.assertIn('foo("a");', text)

    def test_function_definition(self):
        body = (assemble.push("a") + assemble.op("getVariable") +
                assemble.push("b") + assemble.op("getVariable") +
                assemble.op("add2") + assemble.op("return"))
        text, errors = export(assemble.define_function("add", ["a", "b"], body))
        self.assertEqual(errors, [])
        self.assertIn("function add(a, b) {", text)
        self.assertIn("    return a + b;", text)

    def test_store_register_keeps_the_value(self):
        # r1 = 5; x = r1; and the 5 is still there for the assignment (it was popped: class constructors were lost, 2026-12-22)
        text, errors = export(assemble.push("x", 5) + struct.pack("<BHB", 0x87, 1, 1) + assemble.op("setVariable"))
        self.assertEqual(errors, [])
        self.assertIn("r1 = 5;", text)
        self.assertIn("x = r1;", text)
        self.assertNotIn("stack empty", text)

    def test_while(self):
        lines = ["r2 = 0;", "L5:", "if (r2 < 3) {", "    r2 = r2 + 1;", "    goto L5;", "}", "stop();"]
        self.assertEqual(export_as2.while_loops(lines), ["r2 = 0;", "while (r2 < 3) {", "    r2 = r2 + 1;", "}", "stop();"])
        twice = lines[:4] + ["    goto L5;"] + lines[4:]
        self.assertEqual(export_as2.while_loops(twice), twice)  # (a second goto: left as it is)

    def test_if_else(self):
        then = assemble.push("yes") + assemble.op("trace")
        other = assemble.push("no") + assemble.op("trace")
        code = (assemble.push(True) + assemble.op("not") + assemble.if_(len(then) + 5) + then +
                assemble.jump(len(other)) + other)
        text, errors = export(code)
        self.assertEqual(errors, [])
        self.assertIn("if (true) {", text)
        self.assertIn('    trace("yes");', text)
        self.assertIn("} else {", text)
        self.assertIn('    trace("no");', text)

    def test_goto_label(self):
        loop = assemble.push("again") + assemble.op("trace")
        code = loop + assemble.jump(-(len(loop) + 5))
        text, errors = export(code)
        self.assertEqual(errors, [])
        self.assertIn("goto L0;", text)
        self.assertIn("L0:", text)

    def test_unknown_action(self):
        text, errors = export(assemble.op_with(0x98, b"\x01\x02"))
        self.assertEqual(errors, [])
        self.assertIn("// action Unknown(0x98) 0102", text)

    def test_malformed_block(self):
        text, errors = export_as2.export_block("root frame 9 DoAction", b"\x88\xff\xff\x01")
        self.assertTrue(errors)
        self.assertIn("// ERROR", text)

    def test_malformed_movie_does_not_crash(self):
        with tempfile.TemporaryDirectory() as tmp:
            swf_path = Path(tmp) / "bad.swf"
            swf_path.write_bytes(assemble.swf(b"\x88\xff\xff\x01"))
            movie = read(swf_path)
            summary = export_as2.export_movie(movie, Path(tmp) / "out")
            self.assertEqual(summary.blocks, 1)
            self.assertEqual(summary.files, 1)
            self.assertGreaterEqual(summary.errors, 1)
            self.assertEqual(len(list((Path(tmp) / "out").glob("*.as"))), 1)

    def test_place_names(self):
        self.assertEqual(export_as2.slug("root frame 3 DoAction"), "root_frame3")
        self.assertEqual(export_as2.slug("sprite 12 frame 1 DoAction"), "sprite12_frame1")
        self.assertEqual(export_as2.slug("root DoInitAction of 12"), "root_init12")
        self.assertEqual(export_as2.parse_place("button 5").id, 5)
        self.assertEqual(export_as2.parse_place("sprite 12 frame 1 DoAction").frame, 1)


if __name__ == "__main__":
    unittest.main()
