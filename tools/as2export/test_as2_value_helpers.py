"""AS2 export value/place helper regression tests.

    python tools/as2export/test_as2_value_helpers.py
"""

import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

from export_as2 import (P_ATOM, P_MEMBER, P_UNARY, Place, Value, binary,  # noqa: E402
                        call_value, member_of, negate, new_value, num,
                        paren, parse_place, quote, slug, var_ref)


class ValueHelperTests(unittest.TestCase):
    def test_quote(self):
        self.assertEqual(quote('a"b\\c\nd\x01'), '"a\\"b\\\\c\\nd\\x01"')
        self.assertEqual(quote("\u2028"), '"\\u2028"')

    def test_num(self):
        self.assertEqual(num(7), "7")
        self.assertEqual(num(3.0), "3")
        self.assertEqual(num(-2.5), "-2.5")
        self.assertEqual(num(-0.0), "-0.0")
        self.assertEqual(num(1e16), "1e+16")
        self.assertEqual(num(1e-7), "1e-07")
        self.assertEqual(num(123456789012345.0), "123456789012345")
        self.assertEqual(num(float("nan")), "NaN")
        self.assertEqual(num(float("inf")), "Infinity")
        self.assertEqual(num(float("-inf")), "-Infinity")

    def test_paren(self):
        self.assertEqual(paren(Value("x", 1), 2), "(x)")
        self.assertEqual(paren(Value("x", 2), 2), "x")
        self.assertEqual(paren(Value("x", P_MEMBER), P_MEMBER + 1), "(x)")

    def test_negate(self):
        self.assertEqual(negate(Value("!x", P_UNARY)), "x")
        self.assertEqual(negate(Value("!!x", P_UNARY)), "!x")
        self.assertEqual(negate(Value("a == b", P_UNARY - 1)), "!(a == b)")

    def test_binary(self):
        self.assertEqual(binary(Value("a", 1), "+", Value("b", 1), 2).text,
                         "(a) + (b)")
        self.assertEqual(binary(Value("a", 2), "+", Value("b", 2), 2).text,
                         "a + (b)")
        self.assertEqual(binary(Value("a", 3), "+", Value("b", 3), 2).text,
                         "a + b")

    def test_call_new_member(self):
        v = call_value(Value("f", P_MEMBER), [Value("a", P_ATOM)])
        self.assertEqual((v.text, v.prec, v.kind), ("f(a)", P_MEMBER, "call"))
        v = new_value(Value("C", P_MEMBER), [])
        self.assertEqual((v.text, v.prec, v.kind), ("new C()", P_MEMBER, "new"))
        v = member_of(Value("o", P_MEMBER), "name")
        self.assertEqual((v.text, v.prec, v.kind),
                         ("o.name", P_MEMBER, "member"))
        self.assertEqual(member_of(Value("o", P_MEMBER), "1bad").text,
                         'o["1bad"]')

    def test_var_ref(self):
        v = var_ref("foo")
        self.assertEqual((v.text, v.prec, v.kind, v.raw),
                         ("foo", P_ATOM, "var", "foo"))
        v = var_ref("bad name")
        self.assertEqual((v.text, v.prec, v.kind, v.raw),
                         ('this["bad name"]', P_MEMBER, "member", "bad name"))

    def test_parse_place_and_slug(self):
        self.assertEqual(parse_place("button 7"),
                         Place("button 7", "button", 7))
        p = parse_place("root frame 3 DoAction")
        self.assertEqual((p.kind, p.id, p.frame), ("root", 0, 3))
        p = parse_place("sprite 12 frame 4 DoAction")
        self.assertEqual((p.kind, p.id, p.frame), ("sprite", 12, 4))
        p = parse_place("sprite 5 DoInitAction of 9")
        self.assertEqual((p.kind, p.id, p.init), ("init", 9, 9))
        p = parse_place("sprite 2 frame 5 depth 3 myClip clip event 0x04")
        self.assertEqual((p.kind, p.id, p.frame, p.depth, p.name, p.event),
                         ("sprite", 2, 5, 3, "myClip", 4))
        p = parse_place("root frame 1 depth 0 clip event 0x10")
        self.assertEqual((p.kind, p.id, p.frame, p.depth, p.name, p.event),
                         ("root", 0, 1, 0, None, 16))
        self.assertEqual(slug("root frame 3 DoAction"), "root_frame3")


if __name__ == "__main__":
    unittest.main()
