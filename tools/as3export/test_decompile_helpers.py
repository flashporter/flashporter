'''Regression tests for as3export.decompile Value and expression helpers.

    python tools/as3export/test_decompile_helpers.py
'''
import sys
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(HERE.parent / "abcdump"))
sys.path.insert(0, str(HERE.parent / "avm1"))

from decompile import (  # noqa: E402
    EFFECT_KINDS,
    P_ATOM,
    P_EQ,
    P_MEMBER,
    P_REL,
    P_UNARY,
    UNKNOWN,
    Value,
    _NEGATED,
    _flip_comparison,
    binary,
    debug_names,
    has_effect,
    not_value,
    paren,
    strip_bool,
)

_MISSING = object()


class DebugNamesTest(unittest.TestCase):
    def test_invalid_names_are_ignored(self):
        # 2026-12-19: Doodle God's debug opcodes name locals with qualified names/paths (ArrayUtil.as:
        # "/Users/mesh/src/as3corelib/..."): they cannot be AS3 identifiers (export_as3/as3names.is_name)
        import types
        strings = {1: "flash.display:Number", 2: "count", 3: "return"}
        abc = types.SimpleNamespace(string=lambda i: strings.get(i, ""))
        debug = lambda index, reg: types.SimpleNamespace(
            name="debug", operands=[(0, 1), (0, index), (0, reg), (0, 0)])
        names = debug_names(abc, [debug(1, 0), debug(2, 1), debug(3, 2)], 5)
        self.assertEqual(names, {2: "count"})

    def test_a_name_the_body_looks_up_is_no_local(self):
        # a scrambled SWF names a local like the class the method makes (Battle Panic: `var _7__:BitmapData;` and
        # `new _7__(...)`): written so, the text makes an object of the local
        import types
        abc = types.SimpleNamespace(string=lambda i: {1: "Hero", 2: "count"}.get(i, ""), pool=types.SimpleNamespace(
            multinames=[None, types.SimpleNamespace(kind=0x07, name=1)]))
        op = lambda name, *v: types.SimpleNamespace(name=name, operands=[(0, x) for x in v])
        code = [op("debug", 1, 1, 0, 0), op("debug", 1, 2, 1, 0), op("findpropstrict", 1)]
        self.assertEqual(debug_names(abc, code, 5), {2: "count"})


class ValueHelpersTest(unittest.TestCase):
    def assert_value(self, v, text, prec, kind='value', raw=None,
                     bin_value=_MISSING, effect=_MISSING):
        self.assertEqual(v.text, text)
        self.assertEqual(v.prec, prec)
        self.assertEqual(v.kind, kind)
        self.assertEqual(v.raw, raw)
        if bin_value is _MISSING:
            self.assertFalse(hasattr(v, 'bin'))
        else:
            self.assertEqual(v.bin, bin_value)
        if effect is _MISSING:
            self.assertFalse(hasattr(v, 'effect'))
        else:
            self.assertIs(v.effect, effect)

    def test_has_effect_for_effect_kinds(self):
        for kind in EFFECT_KINDS:
            with self.subTest(kind=kind):
                self.assertTrue(has_effect(Value('x', kind=kind)))
        self.assertTrue(has_effect(Value('f()', kind='call')))
        self.assertTrue(has_effect(Value('new C()', kind='new')))
        self.assertTrue(has_effect(Value('x = 1', kind='assign')))

    def test_has_effect_flag_and_plain_values(self):
        flagged = Value('x')
        flagged.effect = True
        self.assertTrue(has_effect(flagged))
        self.assertFalse(has_effect(Value('x')))
        self.assertFalse(has_effect(Value('x', kind='local')))

    def test_paren_precedence_boundaries(self):
        v = Value('x', P_MEMBER)
        self.assertEqual(paren(v, P_MEMBER - 1), 'x')
        self.assertEqual(paren(v, P_MEMBER), 'x')
        self.assertEqual(paren(v, P_MEMBER + 1), '(x)')

    def test_binary_parenthesization_boundaries(self):
        a = Value('a', 4)
        b = Value('b', 5)
        self.assert_value(binary(a, '+', b, 4), 'a + b', 4,
                          bin_value=(a, '+', b))
        self.assertEqual(binary(Value('a', 3), '*', b, 4).text, '(a) * b')
        self.assertEqual(binary(a, '*', Value('b', 4), 4).text, 'a * (b)')
        self.assertEqual(binary(a, '*', b, 3).text, 'a * b')

    def test_binary_effect_propagation(self):
        plain = Value('p', 10)
        left = Value('l', 10)
        left.effect = True
        right = Value('r', 10, kind='call')
        left_result = binary(left, '+', plain, 1)
        self.assertEqual(left_result.bin, (left, '+', plain))
        self.assertIs(left_result.effect, True)
        right_result = binary(plain, '+', right, 1)
        self.assertEqual(right_result.bin, (plain, '+', right))
        self.assertIs(right_result.effect, True)
        plain_result = binary(plain, '+', Value('q', 10), 1)
        self.assertFalse(hasattr(plain_result, 'effect'))

    def test_not_value_double_negation(self):
        self.assert_value(not_value(Value('!x', P_UNARY)), 'x', P_UNARY)
        self.assert_value(not_value(Value('!(x)', P_UNARY)), 'x', P_UNARY)
        self.assert_value(not_value(Value('!(a == b)', P_UNARY)), 'a != b', P_EQ)

    def test_not_value_flips_every_negated_pair(self):
        for op, neg in _NEGATED:
            with self.subTest(op=op):
                self.assert_value(
                    not_value(Value('a %s b' % op, P_EQ)), 'a %s b' % neg, P_EQ)

    def test_not_value_comparison_and_fallback(self):
        self.assert_value(not_value(Value('a < b', P_REL)), 'a >= b', P_REL)
        self.assert_value(not_value(Value('x', P_ATOM)), '!(x)', P_UNARY)
        self.assert_value(not_value(Value('a.b', P_MEMBER)), '!(a.b)', P_UNARY)
        self.assert_value(not_value(Value('a == b', P_ATOM)), '!(a == b)', P_UNARY)

    def test_flip_comparison_requires_exactly_one_comparison(self):
        self.assertEqual(_flip_comparison('a == b'), 'a != b')
        self.assertEqual(_flip_comparison('a < b'), 'a >= b')
        self.assertEqual(_flip_comparison('a === b'), 'a !== b')
        self.assertEqual(_flip_comparison('a == b < c'), 'a == b < c')
        self.assertEqual(_flip_comparison('a == b == c'), 'a == b == c')
        self.assertEqual(_flip_comparison('plain'), 'plain')

    def test_strip_bool_unwraps_nested_boolean(self):
        self.assert_value(strip_bool(Value('Boolean(Boolean(x))', P_ATOM)),
                          'x', P_MEMBER)
        self.assert_value(strip_bool(Value('Boolean(x)', P_ATOM)), 'x', P_MEMBER)

    def test_strip_bool_passes_through_non_boolean(self):
        original = Value('x + 1', P_ATOM)
        self.assertIs(strip_bool(original), original)
        self.assert_value(strip_bool(Value('Boolean(x) + y', P_ATOM)),
                          'Boolean(x) + y', P_ATOM)
        self.assert_value(strip_bool(Value('Boolean(x', P_ATOM)),
                          'Boolean(x', P_ATOM)

    def test_eight_value_fixtures_exact_fields(self):
        self.assert_value(Value('x'), 'x', P_ATOM)
        self.assert_value(UNKNOWN, '/*?*/', P_ATOM, kind='unknown')
        self.assert_value(Value('x', 3, kind='local', raw='r'), 'x', 3,
                          kind='local', raw='r')
        self.assert_value(not_value(Value('a == b', P_EQ)), 'a != b', P_EQ)
        self.assert_value(not_value(Value('x', P_ATOM)), '!(x)', P_UNARY)
        self.assert_value(strip_bool(Value('Boolean(Boolean(x))', P_ATOM)),
                          'x', P_MEMBER)
        a, b = Value('a', 4), Value('b', 5)
        self.assert_value(binary(a, '+', b, 4), 'a + b', 4,
                          bin_value=(a, '+', b))
        call, other = Value('f()', 10, kind='call'), Value('b', 11)
        self.assert_value(binary(call, '+', other, 2), 'f() + b', 2,
                          bin_value=(call, '+', other), effect=True)


if __name__ == '__main__':
    unittest.main()
