#!/usr/bin/env python3
"""Tests for as3export: small ABCs built in memory, read by abcdump's parser,
exported to AS3 text and checked line by line, plus the summary counts, the
P-code fallback and the bad-input paths.

    python tools/as3export/test_export_as3.py
    python -m unittest discover -s tools/as3export
"""
import contextlib
import io
import json
import re
import struct
import sys
import tempfile
import types
import unittest
import unittest.mock
from pathlib import Path
from types import SimpleNamespace

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(HERE.parent / "abcdump"))
sys.path.insert(0, str(HERE.parent / "avm1"))

import abcdump  # noqa: E402
import body  # noqa: E402
import export_as3  # noqa: E402
from abcfile import parse  # noqa: E402
from as3names import Names, number_text, quote, rename_classes  # noqa: E402
from decompile import MethodEmitter  # noqa: E402

# opcodes used below
GETLOCAL_0, PUSHSCOPE, RETURNVOID = 0xD0, 0x30, 0x47
PUSHBYTE, GETPROPERTY, SETPROPERTY, IFFALSE, JUMP = 0x24, 0x66, 0x61, 0x12, 0x10
DUP, CONVERTB, IFTRUE, POP, RETURNVALUE = 0x2A, 0x76, 0x11, 0x29, 0x48
SETLOCAL_1, SETLOCAL_2, SETLOCAL_3 = 0xD5, 0xD6, 0xD7
GETLOCAL_1, GETLOCAL_2, GETLOCAL_3 = 0xD1, 0xD2, 0xD3
NEXTVALUE, COERCE, HASNEXT2, NEWCATCH = 0x23, 0x80, 0x32, 0x5A
INCREMENT_I, CONVERTI, LESSTHAN, IFLT = 0xC0, 0x73, 0xAD, 0x15


def u30(n):
    out = bytearray()
    while True:
        b = n & 0x7F
        n >>= 7
        if n:
            out.append(b | 0x80)
        else:
            out.append(b)
            return bytes(out)


def utf8(s):
    data = s.encode("utf-8")
    return u30(len(data)) + data


def ins(name, offset):
    return SimpleNamespace(name=name, offset=offset)


class ComputeDepthsTest(unittest.TestCase):
    def make(self, instructions, targets, shapes, exception_targets=()):
        emitter = object.__new__(MethodEmitter)
        emitter.ins = instructions
        emitter.targets = targets
        emitter.exception_targets = set(exception_targets)
        emitter.shape = lambda item: shapes[item.name]
        return emitter

    def test_two_underflows_sorted_by_offset(self):
        # Worklist reaches +3 before +2.
        emitter = self.make(
            [ins("jump", 0), ins("nop", 1), ins("pop", 2),
             ins("pop", 3), ins("jump", 4)],
            {0: [3], 4: [2]},
            {"jump": (0, 0), "nop": (0, 0), "pop": (1, 0)},
        )
        depths, notes = emitter._compute_depths()
        self.assertEqual(depths, {0: 0, 3: 0, 4: 0, 2: 0})
        self.assertEqual(notes, ["negative stack depth at +2",
                                 "negative stack depth at +3"])

    def test_mismatched_branch_depths_keep_first_arrival(self):
        # +2 is reached at depth 0 first, then at depth 1 through push1.
        emitter = self.make(
            [ins("lookupswitch", 0), ins("push1", 1),
             ins("nop", 2), ins("nop", 3)],
            {0: [2, 1]},
            {"lookupswitch": (0, 0), "push1": (0, 1), "nop": (0, 0)},
        )
        depths, notes = emitter._compute_depths()
        self.assertEqual(depths, {0: 0, 2: 0, 1: 0, 3: 0})
        self.assertEqual(notes, ["stack depth 0 vs 1 at +2"])

    def test_exception_target_zero_is_not_a_join(self):
        # setdefault(0, 1) keeps depth 0; it must not report 0 vs 1.
        emitter = self.make(
            [ins("nop", 0), ins("nop", 1)],
            {},
            {"nop": (0, 0)},
            exception_targets={0},
        )
        depths, notes = emitter._compute_depths()
        self.assertEqual(depths, {0: 0, 1: 0})
        self.assertEqual(notes, [])

class AbcBuilder:
    """the smallest ABC writer: pools, methods, one class, scripts, bodies"""

    def __init__(self):
        self.strings = []      # index 0 is implicit
        self.namespaces = []   # (kind, string index), index 0 implicit
        self.ns_sets = []
        self.multinames = []
        self.methods = []
        self.instances = []
        self.classes = []
        self.scripts = []
        self.bodies = []

    def string(self, s):
        self.strings.append(s)
        return len(self.strings)

    def namespace(self, kind, uri=0):
        self.namespaces.append((kind, uri))
        return len(self.namespaces)

    def qname(self, ns, name):
        self.multinames.append(("qname", ns, name))
        return len(self.multinames)

    def multiname(self, kind, *fields):
        """any other kind, its u30 fields as written: QNameA (0x0D, ns, name), RTQName (0x0F, name)"""
        self.multinames.append(("raw", kind, fields))
        return len(self.multinames)

    def typename(self, base, params):
        self.multinames.append(("typename", base, params))
        return len(self.multinames)

    def method(self, name=0, params=(), ret=0, flags=0, optional=(), param_names=()):
        self.methods.append({"name": name, "params": list(params), "ret": ret,
                             "flags": flags, "optional": list(optional),
                             "param_names": list(param_names)})
        return len(self.methods) - 1

    def instance(self, name, super_name=0, flags=0x01, interfaces=(), init=0, traits=()):
        self.instances.append({"name": name, "super": super_name, "flags": flags,
                               "interfaces": list(interfaces), "init": init,
                               "traits": list(traits)})
        return len(self.instances) - 1

    def klass(self, init=0, traits=()):
        self.classes.append({"init": init, "traits": list(traits)})

    def script(self, init, traits=()):
        self.scripts.append({"init": init, "traits": list(traits)})

    def body(self, method, code, max_stack=4, locals_=4, exceptions=()):
        self.bodies.append({"method": method, "code": bytes(code),
                            "max_stack": max_stack, "locals": locals_,
                            "exceptions": list(exceptions)})

    def _pool(self, out, items, write):
        out += u30(len(items) + 1)
        for item in items:
            out += write(item)

    def build(self):
        out = bytearray(struct.pack("<HH", 16, 46))
        out += u30(1)                       # ints
        out += u30(1)                       # uints
        out += u30(1)                       # doubles
        self._pool(out, self.strings, utf8)
        self._pool(out, self.namespaces, lambda ns: bytes([ns[0]]) + u30(ns[1]))
        self._pool(out, self.ns_sets, lambda s: u30(len(s)) + b"".join(u30(x) for x in s))
        def write_mn(mn):
            if mn[0] == "qname":
                return bytes([0x07]) + u30(mn[1]) + u30(mn[2])
            if mn[0] == "raw":
                return bytes([mn[1]]) + b"".join(u30(x) for x in mn[2])
            _kind, base, params = mn
            return bytes([0x1D]) + u30(base) + u30(len(params)) + b"".join(u30(p) for p in params)
        self._pool(out, self.multinames, write_mn)
        out += u30(len(self.methods))
        for m in self.methods:
            out += u30(len(m["params"])) + u30(m["ret"])
            out += b"".join(u30(t) for t in m["params"])
            out += u30(m["name"]) + bytes([m["flags"]])
            if m["flags"] & 0x08:
                out += u30(len(m["optional"]))
                for value, kind in m["optional"]:
                    out += u30(value) + bytes([kind])
            if m["flags"] & 0x80:
                out += b"".join(u30(n) for n in m["param_names"])
        out += u30(0)                       # metadata
        out += u30(len(self.instances))
        for inst in self.instances:
            out += u30(inst["name"]) + u30(inst["super"]) + bytes([inst["flags"]])
            out += u30(len(inst["interfaces"])) + b"".join(u30(x) for x in inst["interfaces"])
            out += u30(inst["init"])
            out += self._traits(inst["traits"])
        for cls in self.classes:          # no count: one class_info per instance
            out += u30(cls["init"]) + self._traits(cls["traits"])
        out += u30(len(self.scripts))
        for script in self.scripts:
            out += u30(script["init"]) + self._traits(script["traits"])
        out += u30(len(self.bodies))
        for body in self.bodies:
            code = body["code"]
            out += (u30(body["method"]) + u30(body["max_stack"]) + u30(body["locals"])
                    + u30(0) + u30(1) + u30(len(code)) + code
                    + u30(len(body["exceptions"])))
            for e in body["exceptions"]:
                out += b"".join(u30(x) for x in e)
            out += u30(0)
        return bytes(out)

    def _traits(self, traits):
        out = u30(len(traits))
        for t in traits:
            kind, name = t[0], t[1]
            flags = {"slot": 0, "method": 1, "getter": 2, "setter": 3, "class": 4, "const": 6}[kind]
            out += u30(name) + bytes([flags])
            if kind in ("slot", "const"):
                _kind, _name, slot, type_mn, value = t
                out += u30(slot) + u30(type_mn) + u30(0)
                if value is not None:
                    raise ValueError("values are not written by this builder")
            else:
                _kind, _name, disp, method = t
                out += u30(disp) + u30(method)
        return out


def base_abc(code_by_method):
    """one class Test (package) with a ctor and the given trait methods"""
    b = AbcBuilder()
    priv = b.namespace(0x05, b.string("Test"))
    foo = b.qname(priv, b.string("foo"))    # multiname 1
    bar = b.qname(0, b.string("bar"))       # 2
    baz = b.qname(0, b.string("baz"))       # 3
    int_name = b.qname(0, b.string("int"))  # 4
    name = b.qname(0, b.string("Test"))     # 5
    m_ctor = b.method()
    b.body(m_ctor, code_by_method.get("ctor", [GETLOCAL_0, PUSHSCOPE, RETURNVOID]))
    m_foo = b.method()
    b.body(m_foo, code_by_method.get("foo", [GETLOCAL_0, PUSHSCOPE, RETURNVOID]))
    m_bar = b.method()
    if "bar" in code_by_method:
        b.body(m_bar, code_by_method["bar"])
    m_decl = b.method()
    b.instance(name, init=m_ctor, traits=[
        ("slot", foo, 1, int_name, None),
        ("method", foo, 1, m_foo),
        ("method", bar, 2, m_bar),
        ("method", baz, 3, m_decl),
    ])
    b.klass(init=m_ctor)
    b.script(init=m_ctor)
    return b


def parse_base(code_by_method):
    return parse(base_abc(code_by_method).build())


class TestClassFile(unittest.TestCase):
    def test_header_class_and_field(self):
        abc = parse_base({})
        text, stats = export_as3.class_file(abc, 0, "Test", None)
        self.assertIn("public class Test", text)
        self.assertIn("private var foo:int;", text)
        self.assertIn("public function Test()", text)
        self.assertNotIn("return;", text)    # the last statement: the method ends there anyway
        self.assertEqual(stats.full, 2)      # ctor and foo
        self.assertEqual(stats.declared, 2)   # m_bar and m_decl have no body

    def test_property_set(self):
        abc = parse_base({"foo": [GETLOCAL_0, PUSHSCOPE, GETLOCAL_0, PUSHBYTE, 7,
                                  SETPROPERTY, 1, RETURNVOID]})
        text, _stats = export_as3.class_file(abc, 0, "Test", None)
        self.assertIn("this.foo = 7;", text)

    def test_with_statement_is_kept(self):
        # 2026-12-19: with (o) { x = 1; } (Death vs Monstars' main menu handlers; Flex's with scopes):
        # pushwith ... findproperty ... setproperty ... popscope was dropped, leaving bare x = 1
        PUSHWITH, POPSCOPE, FINDPROPERTY, SETLOCAL = 0x1C, 0x1D, 0x5E, 0x63
        code = [GETLOCAL_0, PUSHSCOPE, GETLOCAL_0, DUP, SETLOCAL, 3, PUSHWITH,
                FINDPROPERTY, 1, PUSHBYTE, 7, SETPROPERTY, 1, POPSCOPE, RETURNVOID]
        abc = parse_base({"foo": code})
        text, _stats = export_as3.class_file(abc, 0, "Test", None)
        self.assertIn("with (_loc3_)", text)
        self.assertIn("foo = 7;", text)

    def test_initialisers_follow_the_constructor_order(self):
        # 2026-12-19: field declarations came in trait order, not the order the constructor initialises them
        # (Time 4 Cat: _dx361 = Bitmap(new _md153()).bitmapData was declared before _md153 = Time4Cat__md153,
        # so it ran while _md153 was still null)
        INITPROPERTY, FINDPROPERTY = 0x68, 0x5E
        b = AbcBuilder()
        first = b.qname(0, b.string("first"))
        second = b.qname(0, b.string("second"))
        int_name = b.qname(0, b.string("int"))
        name = b.qname(0, b.string("Test"))
        m_ctor = b.method()
        b.body(m_ctor, [GETLOCAL_0, PUSHSCOPE,
                        FINDPROPERTY, second, PUSHBYTE, 1, INITPROPERTY, second,
                        FINDPROPERTY, first, PUSHBYTE, 2, INITPROPERTY, first, RETURNVOID], locals_=2)
        b.instance(name, init=m_ctor, traits=[
            ("slot", first, 1, int_name, None),
            ("slot", second, 2, int_name, None),
        ])
        b.klass(init=m_ctor)
        b.script(m_ctor)
        text, stats = export_as3.class_file(parse(b.build()), 0, "Test", None)
        self.assertEqual(stats.failed, 0, text)
        self.assertLess(text.index("var second"), text.index("var first"), text)

    def test_a_constructors_own_assignments_stay_in_it(self):
        # 2026-12-25: `this.first = speed` (a parameter with a name of its own, or a copy of one: Demons vs Fairyland's Soldat, whose
        # constructor calls super() last) became the field's initialiser, where there is no such name: no soldier could be made.
        # What comes after a statement that stays is not moved in front of it either (`second = first + 1`)
        INITPROPERTY, FINDPROPERTY, ADD, GETLOCAL_1 = 0x68, 0x5E, 0xA0, 0xD1
        b = AbcBuilder()
        zero, first, second = (b.qname(0, b.string(n)) for n in ("zero", "first", "second"))
        int_name = b.qname(0, b.string("int"))
        name = b.qname(0, b.string("Test"))
        m_ctor = b.method(params=(int_name,), param_names=(b.string("speed"),), flags=0x80)
        b.body(m_ctor, [GETLOCAL_0, PUSHSCOPE,
                        FINDPROPERTY, zero, PUSHBYTE, 1, INITPROPERTY, zero,
                        FINDPROPERTY, first, GETLOCAL_1, INITPROPERTY, first,
                        FINDPROPERTY, second, GETLOCAL_0, GETPROPERTY, first, PUSHBYTE, 1, ADD, INITPROPERTY, second, RETURNVOID], locals_=2)
        m_init = b.method()
        b.body(m_init, [RETURNVOID], locals_=1)
        b.instance(name, init=m_ctor, traits=[("slot", zero, 1, int_name, None), ("slot", first, 2, int_name, None),
                                              ("slot", second, 3, int_name, None)])
        b.klass(init=m_init)
        b.script(m_init)
        text, stats = export_as3.class_file(parse(b.build()), 0, "Test", None)
        self.assertEqual(stats.failed, 0, text)
        self.assertIn("function Test(speed:int)", text)
        self.assertIn("var zero:int = 1;", text)
        self.assertIn("var first:int;", text)
        self.assertIn("var second:int;", text)
        self.assertLess(text.index("first = speed;"), text.index("second = "), text)

    def test_field_initialiser_wins_over_trait_default(self):
        # 2026-12-19: a field with both a trait default (null) and an initialiser in the constructor before
        # super() (Shopping Cart Hero 3's Cow: mCow = new cow(); mCow.getChildByName...; super(...)): the
        # initialiser was dropped and the field stayed null
        abc = parse_base({"ctor": [GETLOCAL_0, PUSHSCOPE, GETLOCAL_0, PUSHBYTE, 7,
                                  SETPROPERTY, 1, RETURNVOID]})
        abc.instances[0].traits[0].value = (0, 0x0C)  # the trait's default: null
        text, stats = export_as3.class_file(abc, 0, "Test", None)
        self.assertEqual(stats.failed, 0, text)
        self.assertIn("var foo:int = 7;", text)
        self.assertNotIn("var foo:int = null;", text)

    def test_if_branch(self):
        # if (this.foo) { this.bar = 1; }
        code = [GETLOCAL_0, PUSHSCOPE, GETLOCAL_0, GETPROPERTY, 1,
                IFFALSE, 5, 0, 0, GETLOCAL_0, PUSHBYTE, 1, SETPROPERTY, 2, RETURNVOID]
        abc = parse_base({"foo": code})
        text, _stats = export_as3.class_file(abc, 0, "Test", None)
        self.assertIn("if (this.foo)\n", text)
        self.assertIn("this.bar = 1;", text)
        self.assertNotIn("goto", text)

    def test_pcode_comment_fallback(self):
        abc = parse_base({"foo": [GETLOCAL_0, PUSHSCOPE, 0xFE]})
        text, stats = export_as3.class_file(abc, 0, "Test", None)
        self.assertIn("// ERROR: the code could not be read: unknown opcode 0xFE", text)
        self.assertEqual(stats.partial, 0)
        self.assertEqual(stats.failed, 1)

    def test_one_bad_method_does_not_stop_the_class(self):
        abc = parse_base({"foo": [0xFE], "bar": [GETLOCAL_0, PUSHSCOPE, RETURNVOID]})
        text, stats = export_as3.class_file(abc, 0, "Test", None)
        self.assertIn("public function bar()", text)
        self.assertEqual(stats.failed, 1)    # foo: unknown opcode, nothing emitted
        self.assertEqual(stats.full, 2)      # ctor and bar

    def test_jump_target_counts_from_the_end(self):
        # jump +2: from its end (offset 6) to 8, not from its start to 4
        code = [GETLOCAL_0, PUSHSCOPE, JUMP, 2, 0, 0, PUSHBYTE, 7, RETURNVOID]
        abc = parse_base({"foo": code})
        text, _stats = export_as3.class_file(abc, 0, "Test", None)
        # the pushbyte it jumps over is dead: nothing is written, and no goto
        self.assertNotIn("goto", text)
        self.assertNotIn("7", text.split("function foo")[1])

    def test_max_method_lines(self):
        sets = []
        for n in range(4):
            sets += [GETLOCAL_0, PUSHBYTE, n, SETPROPERTY, 1]
        abc = parse_base({"foo": [GETLOCAL_0, PUSHSCOPE] + sets + [RETURNVOID]})
        text, stats = export_as3.class_file(abc, 0, "Test", 2)
        self.assertIn("more lines cut by --max-method-lines", text)
        self.assertEqual(stats.partial, 1)

    def test_type_name_vector(self):
        b = AbcBuilder()
        vector = b.qname(0, b.string("Vector"))
        int_name = b.qname(0, b.string("int"))
        vec = b.typename(vector, [int_name])
        name = b.qname(0, b.string("Test"))
        m = b.method(ret=vec)
        b.body(m, [GETLOCAL_0, PUSHSCOPE, RETURNVOID])
        b.instance(name, init=m, traits=[("slot", b.qname(0, b.string("items")), 1, vec, None)])
        b.klass(init=m)
        b.script(init=m)
        abc = parse(b.build())
        text, _stats = export_as3.class_file(abc, 0, "Test", None)
        self.assertIn("Vector.<int>", text)


class TestNumberText(unittest.TestCase):
    def test_negative_zero(self):
        self.assertEqual(number_text(-0.0), "-0.0")
        self.assertEqual(number_text(0.0), "0")
        self.assertEqual(number_text(-2.0), "-2")
        self.assertEqual(number_text(float("inf")), "Infinity")


class TestQuote(unittest.TestCase):
    def test_line_separator_escaping(self):
        self.assertEqual(quote("a\u2028b\u2029c"), '"a\\u2028b\\u2029c"')
        self.assertEqual(quote("\u0131\u011f\u00fc\x01"), '"\u0131\u011f\u00fc\\x01"')
        self.assertEqual(quote("\\u2028"), '"\\\\u2028"')


class TestPackageAndImports(unittest.TestCase):
    def test_no_import_of_a_type_name(self):
        # a QName whose name holds a type parameter ("Vector.<flash.geom.Point>", in package
        # __AS3__.vec) is no class to import: "import __AS3__.vec.Vector.<flash.geom.Point>;" did not parse
        b = AbcBuilder()
        pkg = b.namespace(0x16, b.string("com.example"))
        sprite_pkg = b.namespace(0x16, b.string("flash.display"))
        vec_pkg = b.namespace(0x16, b.string("__AS3__.vec"))
        name = b.qname(pkg, b.string("Thing"))
        sup = b.qname(sprite_pkg, b.string("Sprite"))
        points = b.qname(vec_pkg, b.string("Vector.<flash.geom.Point>"))
        m = b.method()
        b.body(m, [GETLOCAL_0, PUSHSCOPE, RETURNVOID])
        b.instance(name, super_name=sup, init=m,
                   traits=[("slot", b.qname(0, b.string("items")), 1, points, None)])
        b.klass(init=m)
        b.script(init=m)
        text, _stats = export_as3.class_file(parse(b.build()), 0, "com/example/Thing", None)
        imports = [line for line in text.splitlines() if line.strip().startswith("import ")]
        self.assertFalse([line for line in imports if "<" in line], imports)
        self.assertIn("import flash.display.Sprite;", text)

    def test_package_path_and_import(self):
        b = AbcBuilder()
        pkg = b.namespace(0x16, b.string("com.example"))
        sprite_pkg = b.namespace(0x16, b.string("flash.display"))
        name = b.qname(pkg, b.string("Thing"))
        sup = b.qname(sprite_pkg, b.string("Sprite"))
        m = b.method()
        b.body(m, [GETLOCAL_0, PUSHSCOPE, RETURNVOID])
        b.instance(name, super_name=sup, init=m)
        b.klass(init=m)
        b.script(init=m)
        abc = parse(b.build())
        text, _stats = export_as3.class_file(abc, 0, "com/example/Thing", None)
        self.assertIn("package com.example", text)
        self.assertIn("import flash.display.Sprite;", text)
        self.assertIn("public class Thing extends Sprite", text)


class TestTheTestRunsOnce(unittest.TestCase):
    """2026-12-24, found by exporting made-up programs and running both"""

    def test_the_call_of_an_and_with_an_assignment(self):
        # if (this.bar() && (x = this.baz()) > 3) { this.foo = 1; }: written `_stack1_ = this.bar(); if (this.bar())`,
        # so the call ran twice
        code = bytes.fromhex(
            "D0 30 D0 460200 76"        # 0: this.bar(), convertb
            "2A 120B0000 29"            # 7: dup; iffalse 23; pop
            "D0 460300 73 2A D5"        # 13: x = this.baz(), the value kept
            "2403 AF"                   # 20: > 3
            "12050000 D0 2401 6101"     # 23: iffalse 32; this.foo = 1
            "47")
        text, stats = export_as3.class_file(parse_base({"foo": code}), 0, "Test", None)
        self.assertEqual(stats.full, 2, text)
        self.assertEqual(text.count("this.bar()"), 1, text)
        self.assertEqual(text.count("this.baz()"), 1, text)

    def test_what_lies_under_a_test_is_evaluated_before_it(self):
        # this.bar(x++, x > 3 ? (this.foo = 7) : 1): the x++ was written after the test, which then read the old x
        code = bytes.fromhex(
            "D0 30 D0"
            "D1 2A C0 D5"               # 3: x++ as a value
            "D1 2403 0E060000"          # 7: x, 3; ifngt 20
            "2401 100A0000"             # 14: 1; jump 30
            "D0 2407 2A D6 6101 D2 0802"    # 20: this.foo = 7 as a value
            "4F0202 47")                # 30: this.bar(.., ..)
        text, stats = export_as3.class_file(parse_base({"foo": code}), 0, "Test", None)
        self.assertEqual(stats.full, 2, text)
        self.assertEqual(text.count("_loc1_++"), 1, text)
        self.assertLess(text.index("_loc1_++"), text.index("if ("), text)


class TestCoerceString(unittest.TestCase):
    def test_null_stays_null(self):
        # `var s:String = o.name` is coerce_s: null stays null. Written String(o.name) it was "null", which is true
        # (Relic of War: the name() of an XML text; no music was found and the game stopped)
        text = export_as3.class_file(parse_base({"foo": [
            GETLOCAL_0, PUSHSCOPE, GETLOCAL_0, 0x66, 1, 0x82, 0x85, SETLOCAL_1, 0xD1, 0x48]}), 0, "Test", None)[0]
        self.assertNotIn("String(", text)
        self.assertRegex(text, r"var _loc1_:String;")


class TestOpenPackages(unittest.TestCase):
    def test_a_name_goes_to_the_package_that_has_it(self):
        # Flash's compiler lets a name look in every package of the player: the first one was taken for all
        b = AbcBuilder()
        sets = [b.namespace(0x16, b.string(p)) for p in ("adobe.utils", "flash.display", "flash.events", "flash.utils")]
        game = b.namespace(0x16, b.string("game"))
        b.ns_sets.append(sets)
        flash_only = len(b.ns_sets)
        b.ns_sets.append(sets + [game])
        with_game = len(b.ns_sets)
        names = {n: b.multiname(0x09, b.string(n), flash_only) for n in ("Event", "MovieClip", "getTimer", "addFrameScript")}
        vector = b.multiname(0x09, b.string("Vector"), with_game)
        own = b.multiname(0x09, b.string("Hero"), with_game)
        m = b.method()
        b.body(m, [GETLOCAL_0, PUSHSCOPE, RETURNVOID])
        b.script(init=m)
        found = export_as3.Names(parse(b.build()))
        self.assertEqual({n: found.ref(i) for n, i in names.items()},
                         {"Event": "flash.events.Event", "MovieClip": "flash.display.MovieClip",
                          "getTimer": "flash.utils.getTimer", "addFrameScript": "addFrameScript"})
        self.assertEqual(found.ref(own), "game.Hero")
        self.assertEqual(found.ref(vector), "Vector")  # the language has it, no package (it was game.Vector)

    def test_a_member_of_a_class_has_no_package(self):
        # Demons vs Fairyland's MochiInventory: `ERROR`, its own static, was written `$5eB.ERROR`, its package's
        b = base_abc({})
        b.ns_sets.append([b.namespace(0x16, b.string("game"))])
        bar = b.multiname(0x09, b.string("bar"), len(b.ns_sets))
        other = b.multiname(0x09, b.string("Hero"), len(b.ns_sets))
        found = export_as3.Names(parse(b.build()))
        self.assertEqual((found.ref(bar), found.ref(other)), ("bar", "game.Hero"))

    def test_a_class_keeps_its_package_beside_a_local_of_its_name(self):
        # Battle Panic: `var _7__:BitmapData;` and `new _7__(...)`, which made an object of the variable
        text = "var Hero:int;\nx = new game.Hero(); y = new game.Foe();"
        found = types.SimpleNamespace(references={"game.Hero", "game.Foe"})
        self.assertEqual(export_as3.shorten(text, export_as3.short_names(found, "", "Test", export_as3.local_names_in(text))),
                         "var Hero:int;\nx = new game.Hero(); y = new Foe();")


def export_to_dir(abc, outdir, block_name="Test"):
    summary = export_as3.Summary(input="test")
    block = abcdump.AbcBlock(0, 82, "root", 0, name=block_name)
    export_as3.export_block(abc, block, Path(outdir), summary, None, None, set())
    return summary


class TestSummary(unittest.TestCase):
    def test_counts(self):
        abc = parse_base({"foo": [GETLOCAL_0, PUSHSCOPE, 0xFE],
                          "bar": []})   # an empty body: failed
        with tempfile.TemporaryDirectory() as d:
            summary = export_to_dir(abc, d)
            self.assertTrue((Path(d) / "Test.as").exists())
        self.assertEqual(summary.classes, 1)
        self.assertEqual(summary.methods, 3)   # ctor, foo, bar (baz has no body)
        self.assertEqual(summary.full, 1)      # ctor
        self.assertEqual(summary.partial, 0)
        self.assertEqual(summary.failed, 2)    # foo (unknown opcode), bar (empty)
        self.assertEqual(summary.declared, 1)  # baz
        self.assertAlmostEqual(summary.percent(), 100.0 * summary.full / summary.methods)

    def test_methods_of_a_file(self):
        abc = parse_base({})
        with tempfile.TemporaryDirectory() as d:
            summary = export_to_dir(abc, d)
        self.assertEqual(summary.files, 1)
        stats = summary.per_file[0]
        self.assertEqual((stats.name, stats.kind), ("Test", "class"))
        self.assertEqual((stats.full, stats.partial, stats.failed, stats.declared),
                         (2, 0, 0, 2))


class TestScriptFile(unittest.TestCase):
    def test_package_function(self):
        b = AbcBuilder()
        pkg = b.namespace(0x16, b.string("pkg"))
        fn = b.qname(pkg, b.string("hello"))
        m = b.method(name=b.string("hello"))
        b.body(m, [GETLOCAL_0, PUSHSCOPE, RETURNVOID])
        init = b.method()
        b.body(init, [GETLOCAL_0, PUSHSCOPE, RETURNVOID])
        b.script(init, traits=[("method", fn, 1, m)])
        abc = parse(b.build())
        text, stats = export_as3.script_file(abc, "pkg/hello", None)
        self.assertIn("package pkg", text)
        self.assertIn("public function hello()", text)
        self.assertNotIn("$init", text)    # the trivial script initializer is not shown
        self.assertEqual(stats.full, 1)


class TestLogicalChains(unittest.TestCase):
    def test_or_chain(self):
        # a || b: a, dup, convertb, iftrue L, pop, b, L
        code = [GETLOCAL_0, PUSHSCOPE, PUSHBYTE, 0, DUP, CONVERTB, IFTRUE, 3, 0, 0,
                POP, PUSHBYTE, 1, RETURNVALUE]
        abc = parse_base({"foo": code})
        text, stats = export_as3.class_file(abc, 0, "Test", None)
        self.assertIn("return 0 || 1;", text)
        self.assertEqual(stats.partial, 0)

    def test_and_chain(self):
        code = [GETLOCAL_0, PUSHSCOPE, PUSHBYTE, 0, DUP, CONVERTB, IFFALSE, 3, 0, 0,
                POP, PUSHBYTE, 1, RETURNVALUE]
        abc = parse_base({"foo": code})
        text, stats = export_as3.class_file(abc, 0, "Test", None)
        self.assertIn("return 0 && 1;", text)
        self.assertEqual(stats.partial, 0)

    def test_nested_or_chain(self):
        # ((0 || 1) || 2)
        code = [GETLOCAL_0, PUSHSCOPE,
                PUSHBYTE, 0, DUP, CONVERTB, IFTRUE, 3, 0, 0, POP,
                PUSHBYTE, 1, DUP, CONVERTB, IFTRUE, 3, 0, 0, POP,
                PUSHBYTE, 2, RETURNVALUE]
        abc = parse_base({"foo": code})
        text, _stats = export_as3.class_file(abc, 0, "Test", None)
        self.assertIn("return 0 || 1 || 2;", text)
        self.assertEqual(text.count("0 || 1"), 1)   # the inner value is not written (run) twice


    def test_or_of_calls_made_boolean_first(self):
        # 2026-12-23, Armor Games' AGI.swf: a(), convertb, dup, convertb, iftrue L, pop, b(), convertb, L. The copy the
        # pop drops was written as a statement of its own: a() ran three times, and an E4X filter was not folded
        FINDPROPSTRICT, CALLPROPERTY = 0x5D, 0x46
        code = [GETLOCAL_0, PUSHSCOPE, FINDPROPSTRICT, 2, CALLPROPERTY, 2, 0, CONVERTB, DUP, CONVERTB, IFTRUE, 7, 0, 0,
                POP, FINDPROPSTRICT, 3, CALLPROPERTY, 3, 0, CONVERTB, RETURNVALUE]
        text, stats = export_as3.class_file(parse_base({"foo": code}), 0, "Test", None)
        self.assertIn("return Boolean(bar()) || Boolean(baz());", text)
        self.assertNotIn("_stack", text)
        self.assertEqual((stats.failed, stats.partial), (0, 0))


class TestElseOfAnEarlyEnd(unittest.TestCase):
    def test_the_rest_stays_in_the_else(self):
        # 2026-12-23, Demons vs Fairyland Level: `if (a) { x; } else { if (b) { continue; } y; } z;` was written
        # `if (a) { x; } else if (b) { continue; } y; z;`: y ran after x too, and the level never opened
        CALLPROPVOID, JUMP = 0x4F, 0x10
        code = [GETLOCAL_0, PUSHSCOPE,
                GETLOCAL_0, GETPROPERTY, 2, IFFALSE, 8, 0, 0,
                GETLOCAL_0, CALLPROPVOID, 2, 0, JUMP, 12, 0, 0,
                GETLOCAL_0, GETPROPERTY, 3, IFFALSE, 1, 0, 0, RETURNVOID,
                GETLOCAL_0, CALLPROPVOID, 3, 0,
                GETLOCAL_0, CALLPROPVOID, 2, 0, RETURNVOID]
        text, stats = export_as3.class_file(parse_base({"foo": code}), 0, "Test", None)
        self.assertEqual((stats.failed, stats.partial), (0, 0), text)
        self.assertIn("if (this.bar) { this.bar(); } else { if (this.baz) { return; } this.baz(); } this.bar();",
                      " ".join(text.split()))


class TestDupOfAssignment(unittest.TestCase):
    def test_a_copied_assignment_runs_once(self):
        # 2026-12-10, Blocks Cometh GTween.staticTick: `v; dup; dup; setlocal` in a block that ends in a test
        # printed `(_loc1_ = this.bar())` in both copies: the call twice. Now `_loc1_ = this.bar();` once.
        CALLPROPERTY, ASTYPELATE = 0x46, 0x87
        code = [GETLOCAL_0, PUSHSCOPE, GETLOCAL_0, CALLPROPERTY, 2, 0, DUP, SETLOCAL_2,
                GETLOCAL_0, ASTYPELATE, DUP, DUP, SETLOCAL_1,
                GETPROPERTY, 1, GETLOCAL_1, GETPROPERTY, 3, IFFALSE, 0, 0, 0, SETPROPERTY, 3, RETURNVOID]
        abc = parse_base({"foo": code})
        text, stats = export_as3.class_file(abc, 0, "Test", None)
        self.assertEqual(stats.failed, 0, text)
        self.assertEqual(text.count("this.bar()"), 1, text)
        self.assertEqual(text.count("_loc2_ ="), 1, text)


class TestRuntimeAndAttributeNames(unittest.TestCase):
    def with_names(self, code, extra):
        """base_abc plus extra multinames (indexes from 6 on), foo's code given"""
        b = base_abc({"foo": code})
        for make in extra:
            make(b)
        return parse(b.build())

    def test_attribute_name(self):
        # 2026-12-10, Blocks Cometh JSONEncoder: `classInfo.@name` was written `classInfo.name` (QNameA lost its @)
        abc = self.with_names([GETLOCAL_0, PUSHSCOPE, GETLOCAL_0, GETPROPERTY, 6, RETURNVALUE],
                              [lambda b: b.multiname(0x0D, 0, b.string("id"))])
        text, stats = export_as3.class_file(abc, 0, "Test", None)
        self.assertIn("return this.@id;", text)

    def test_rtqname_takes_its_namespace(self):
        # 2026-12-10, LevelUp ResourceBundle: findpropstrict and getproperty of `mx_internal::backup` (RTQName) each
        # take the namespace from the stack; the stack depths differed and the method failed
        GETLEX, FINDPROPSTRICT = 0x60, 0x5D
        abc = self.with_names([GETLOCAL_0, PUSHSCOPE, GETLEX, 7, FINDPROPSTRICT, 6, GETLEX, 7, GETPROPERTY, 6,
                               RETURNVALUE],
                              [lambda b: b.multiname(0x0F, b.string("backup")),
                               lambda b: b.qname(0, b.string("mx_internal"))])
        text, stats = export_as3.class_file(abc, 0, "Test", None)
        self.assertEqual(stats.failed, 0, text)
        self.assertIn("return mx_internal::backup;", text)

    def test_the_domain_memory_opcodes_are_calls(self):
        # Samorost 1 (2026-12-22): ASC 2.0's li8(..) / si32(..) were `// pcode:` lines and a hole in the statement,
        # which as2c cannot read. return li8(5) after si16(300, 5): what is read before a write stays before it
        LI8, SI16, SXI8 = 0x35, 0x3B, 0x51
        abc = parse_base({"foo": [GETLOCAL_0, PUSHSCOPE, PUSHBYTE, 5, LI8, SXI8, PUSHBYTE, 30, PUSHBYTE, 6, SI16,
                                  RETURNVALUE]})
        text, stats = export_as3.class_file(abc, 0, "Test", None)
        self.assertNotIn("pcode", text)
        self.assertIn("import avm2.intrinsics.memory.li8;", text)
        self.assertRegex(text, r"(\w+) = sxi8\(li8\(5\)\);\s+si16\(30, 6\);\s+return \1;")

    def test_a_class_gets_a_name_that_source_can_have(self):
        # Samorost 1 (2026-12-22): the class Flash made for "0A.png"; `new 0A_png$3f-14()` is no source
        b = AbcBuilder()
        bad = b.qname(0, b.string("0A_png$3f-14"))
        taken = b.qname(0, b.string("_0A_png$3f_14"))
        base = b.qname(0, b.string("Object"))
        abc = parse(b.build())
        abc.scripts = [SimpleNamespace(traits=[SimpleNamespace(name=bad), SimpleNamespace(name=taken)])]
        self.assertEqual(rename_classes([abc]), {"0A_png$3f-14": "_0A_png$3f_14_"})
        self.assertEqual([Names(abc).short(n) for n in (bad, taken, base)], ["_0A_png$3f_14_", "_0A_png$3f_14", "Object"])
        self.assertIn("0A_png$3f-14", abc.pool.strings)   # (a text of the program that says it stays)

    def test_members_and_packages_get_names_that_source_can_have(self):
        # Demons vs Fairyland (2026-12-22): a scrambler's members `1+`, `1#`, `finally` and package `1M`: 87 files did not
        # parse. The same name in every SWF: one calls the other's. A key no definition has stays (`o["a b"]`)
        b = AbcBuilder()
        plus, sharp = b.qname(0, b.string("1+")), b.qname(0, b.string("1#"))
        word, key = b.qname(0, b.string("finally")), b.qname(0, b.string("a b"))
        abc = parse(b.build())
        abc.pool.strings.append("1M.gui")
        abc.pool.namespaces.append(SimpleNamespace(kind=0x16, name=len(abc.pool.strings) - 1))
        abc.scripts = []
        abc.instances = [SimpleNamespace(traits=[SimpleNamespace(name=plus), SimpleNamespace(name=sharp)])]
        abc.classes = [SimpleNamespace(traits=[SimpleNamespace(name=word)])]
        self.assertEqual(rename_classes([abc]), {"1+": "_1$2b", "1#": "_1$23", "finally": "_finally", "1M": "_1M"})
        self.assertEqual([Names(abc).short(n) for n in (plus, sharp, word, key)], ["_1$2b", "_1$23", "_finally", "a b"])
        self.assertEqual(abc.string(abc.pool.namespaces[-1].name), "_1M.gui")

    def test_a_renamed_package_with_a_sign_is_a_package(self):
        # `[E` became `$5bE`, and a namespace with a $ was taken for a class's own: `package [E` was written
        b = AbcBuilder()
        thing = b.qname(b.namespace(0x16, b.string("[E")), b.string("Thing"))
        abc = parse(b.build())
        abc.scripts = [SimpleNamespace(traits=[SimpleNamespace(name=thing)])]
        self.assertEqual(rename_classes([abc]), {"[E": "$5bE"})
        self.assertEqual(Names(abc).ref(thing), "$5bE.Thing")

    def test_this_called_in_a_static_method_is_the_class(self):
        # 2026-12-10, LevelUp ResourceBundle.getResourceBundle: `ResourceBundle(x)` in a static method is
        # getlocal_0, getscopeobject 0, getlocal_1, call 1; it was written `this(_loc1_)`
        GETSCOPEOBJECT, CALL = 0x65, 0x41
        abc = parse_base({"foo": [GETLOCAL_0, PUSHSCOPE, GETLOCAL_0, GETSCOPEOBJECT, 0, GETLOCAL_1, CALL, 1,
                                  RETURNVALUE]})
        text, stats = export_as3.class_file(abc, 0, "Test", None)
        self.assertIn("return Test(_loc1_);", text)
        self.assertNotIn("this(", text)


class TestWithThatReturns(unittest.TestCase):
    def test_a_with_whose_body_returns(self):
        # 2026-12-24: with (o) { return foo; }: the compiler leaves its `popscope; kill` behind the return and no code after
        # it, and the method was only `ERROR: the code runs off its end`
        code = bytes.fromhex("D0 30 D0 2A D5 1C"    # with (o)
                             "6001 48"              # return foo
                             "1D 0801")             # never reached
        text, stats = export_as3.class_file(parse_base({"foo": code}), 0, "Test", None)
        self.assertEqual(stats.full, 2, text)
        lines = [line.strip() for line in text.split("\n")]
        at = lines.index("with (_loc1_) {")
        self.assertEqual(lines[at + 1:at + 3], ["return foo;", "}"], text)
        self.assertEqual(text.count("{"), text.count("}"), text)

    def test_code_that_runs_off_its_end_is_still_an_error(self):
        text, stats = export_as3.class_file(parse_base({"foo": [GETLOCAL_0, PUSHSCOPE]}), 0, "Test", None)
        self.assertEqual(stats.failed, 1)
        self.assertIn("// ERROR: the code runs off its end", text)


class TestStaticThis(unittest.TestCase):
    """register 0 of static code is the class itself: Flex's mx.core.EdgeMetrics has
    `public static const EMPTY:EdgeMetrics = new EdgeMetrics(0, 0, 0, 0)`, which mxmlc compiles to getlocal_0;
    construct in the class initializer. It was written `new this(0, 0, 0, 0)`, and as2c turned that `this`
    into a `self` the static C function does not have (gcc: 'self' undeclared)"""

    def build(self, cinit, static_method):
        FINDPROPERTY, CONSTRUCT, INITPROPERTY = 0x5E, 0x42, 0x68
        b = AbcBuilder()
        name = b.qname(0, b.string("Test"))      # 1
        empty = b.qname(0, b.string("EMPTY"))    # 2
        make = b.qname(0, b.string("make"))      # 3
        m_ctor = b.method()
        b.body(m_ctor, [GETLOCAL_0, PUSHSCOPE, RETURNVOID])
        m_cinit = b.method()
        b.body(m_cinit, [GETLOCAL_0, PUSHSCOPE, FINDPROPERTY, empty, GETLOCAL_0, CONSTRUCT, 0,
                         INITPROPERTY, empty, RETURNVOID] if cinit else [GETLOCAL_0, PUSHSCOPE, RETURNVOID])
        m_make = b.method(ret=name)
        b.body(m_make, [GETLOCAL_0, PUSHSCOPE, GETLOCAL_0, CONSTRUCT, 0, RETURNVALUE] if static_method
               else [GETLOCAL_0, PUSHSCOPE, GETLOCAL_0, RETURNVALUE])
        b.instance(name, init=m_ctor)
        b.klass(init=m_cinit, traits=[("const", empty, 1, name, None), ("method", make, 2, m_make)])
        b.script(init=m_ctor)
        return parse(b.build())

    def test_new_this_in_the_class_initializer(self):
        text, stats = export_as3.class_file(self.build(True, False), 0, "Test", None)
        self.assertEqual(stats.failed, 0, text)
        self.assertIn("new Test()", text)
        self.assertNotIn("new this", text)

    def test_new_this_in_a_static_method(self):
        text, stats = export_as3.class_file(self.build(False, True), 0, "Test", None)
        self.assertEqual(stats.failed, 0, text)
        self.assertIn("return new Test();", text)
        self.assertNotIn("this", text)

    def test_an_instance_method_keeps_this(self):
        b = base_abc({"foo": [GETLOCAL_0, PUSHSCOPE, GETLOCAL_0, RETURNVALUE]})
        text, _stats = export_as3.class_file(parse(b.build()), 0, "Test", None)
        self.assertIn("return this;", text)


class TestCompoundAssignment(unittest.TestCase):
    def test_plus_equals(self):
        # 2026-12-10, Robot Wants Kitty FlxTilemap.render: FFDec writes `_p.x += _tileSize;`, we wrote
        # `_p.x = _p.x + _tileSize;`; the generated C differed from the one the game's port/ override was made from
        ADD = 0xA0
        code = [GETLOCAL_0, PUSHSCOPE, GETLOCAL_0, GETLOCAL_0, GETPROPERTY, 2, PUSHBYTE, 5, ADD, SETPROPERTY, 2,
                RETURNVOID]
        abc = parse_base({"foo": code})
        text, _stats = export_as3.class_file(abc, 0, "Test", None)
        self.assertIn("this.bar += 5;", text)


class TestScopeInRegister(unittest.TestCase):
    def test_post_increment_of_a_name(self):
        # 2026-12-10, Canabalt NameUtil.createUniqueName `return s + counter++;`: findpropstrict counter; dup;
        # setlocal kept the scope object in a register, written `(_loc2_ = bar).bar` (as2c read bar's own `bar`:
        # a null error when the game ran), and the old value was read after the store
        FINDPROPSTRICT = 0x5D
        code = [GETLOCAL_0, PUSHSCOPE, FINDPROPSTRICT, 2, DUP, SETLOCAL_2, GETPROPERTY, 2, DUP, INCREMENT_I,
                SETLOCAL_3, GETLOCAL_2, GETLOCAL_3, SETPROPERTY, 2, RETURNVALUE]
        abc = parse_base({"foo": code})
        text, stats = export_as3.class_file(abc, 0, "Test", None)
        self.assertEqual(stats.failed, 0, text)
        self.assertNotIn(").bar", text)
        self.assertNotIn("_loc2_ =", text)
        m = re.search(r"(_tmp\d+_) = bar;", text)
        self.assertIsNotNone(m, text)
        self.assertLess(text.index(m.group(0)), text.index("bar = _loc3_;"), text)
        self.assertIn("return %s;" % m.group(1), text)


class TestForIn(unittest.TestCase):
    def test_for_in_that_runs_once(self):
        # 2026-12-10, Snailiad EmbeddedFontRegistry: `for (k in o) { x = k; break; }` has no back edge and was
        # written `if (hasNext(o, i)) { k = nextName(o, i); ... }`, which as2c cannot translate
        NEXTNAME = 0x1E
        code = [PUSHBYTE, 0, SETLOCAL_1, HASNEXT2, 2, 1, IFFALSE, 6, 0, 0,
                GETLOCAL_2, GETLOCAL_1, NEXTNAME, COERCE, 4, SETLOCAL_3, RETURNVOID]
        abc = parse_base({"foo": code})
        text, stats = export_as3.class_file(abc, 0, "Test", None)
        self.assertIn("for (_loc3_ in _loc2_)", text)
        self.assertIn("break;", text)
        self.assertNotIn("hasNext", text)

    def test_a_copy_of_a_local_has_its_type(self):
        # Samorost 1 (2026-12-22): its compiler wrote small getters in place, `(_loc10_ = _loc8_).mFilter` with no
        # coerce for the copy. `var _loc10_:*` made the private field a name looked up at run time, and not found.
        PUSHNULL = 0x20
        code = [GETLOCAL_0, PUSHSCOPE, PUSHBYTE, 7, COERCE, 4, SETLOCAL_1,
                PUSHNULL, SETLOCAL_2, GETLOCAL_1, SETLOCAL_2, GETLOCAL_2, SETLOCAL_3, RETURNVOID]
        text, stats = export_as3.class_file(parse_base({"foo": code}), 0, "Test", None)
        self.assertIn("var _loc1_:int;", text)
        self.assertIn("var _loc2_:*;", text)     # null and an int: no one type
        self.assertIn("var _loc3_:int;", text)   # what _loc2_ holds there
        code = [GETLOCAL_0, PUSHSCOPE, PUSHBYTE, 7, COERCE, 4, SETLOCAL_1,
                GETLOCAL_1, SETLOCAL_2, GETLOCAL_2, SETLOCAL_3, GETLOCAL_3, SETLOCAL_2, RETURNVOID]
        text, stats = export_as3.class_file(parse_base({"foo": code}), 0, "Test", None)
        self.assertIn("var _loc2_:int;", text)
        self.assertIn("var _loc3_:int;", text)

    def test_a_call_whose_value_nobody_takes(self):
        # Samorost 1 (2026-12-22): Starling.requestContext3D ends in `requestNextProfile();`, written as getlex,
        # getglobalscope, call, returnvoid: no pop before the end. The call was not in our text, and no 3D context
        # was ever asked for. Before a returned value the same: the call comes first.
        CALL, RETURNVALUE = 0x41, 0x48
        for end, last in (([RETURNVOID], None), ([GETLOCAL_3, RETURNVALUE], "return _loc3_;")):
            code = [GETLOCAL_0, PUSHSCOPE, GETLOCAL_2, GETLOCAL_0, CALL, 0] + end
            text, stats = export_as3.class_file(parse_base({"foo": code}), 0, "Test", None)
            self.assertEqual(text.count("_loc2_.call(this);"), 1, text)
            if last:
                self.assertLess(text.index("_loc2_.call(this);"), text.index(last))

    def test_a_step_outside_a_loop_is_a_library_call(self):
        # Samorost 1 (2026-12-22): Starling's TouchProcessor, a state machine with `if (hasNext(..))`: no such function
        code = [PUSHBYTE, 0, SETLOCAL_1, HASNEXT2, 2, 1, IFFALSE, 6, 0, 0,
                GETLOCAL_2, GETLOCAL_1, NEXTVALUE, COERCE, 4, SETLOCAL_3, RETURNVOID]
        with unittest.mock.patch.object(body.Body, "structured", side_effect=body.Unstructured("a test")), \
                unittest.mock.patch.object(body.Body, "read_again", return_value=None):
            text, stats = export_as3.class_file(parse_base({"foo": code}), 0, "Test", None)
        self.assertIn("if (!((_loc1_ = nextIndex(_loc2_, _loc1_)) != 0))", text)
        self.assertIn("_loc3_ = valueAt(_loc2_, _loc1_);", text)
        self.assertIn("import avm2.intrinsics.loops.nextIndex;", text)
        self.assertNotIn("hasNext", text)

    def test_for_each(self):
        # jump to the condition, nextvalue into local 3, hasnext2 2, 1, iftrue back
        code = [PUSHBYTE, 0, SETLOCAL_1, JUMP, 8, 0, 0,
                GETLOCAL_2, GETLOCAL_1, NEXTVALUE, COERCE, 4, SETLOCAL_3,
                GETLOCAL_3, POP,
                HASNEXT2, 2, 1, IFTRUE, 0xF1, 0xFF, 0xFF, RETURNVOID]
        abc = parse_base({"foo": code})
        text, stats = export_as3.class_file(abc, 0, "Test", None)
        self.assertIn("for each (_loc3_ in _loc2_)", text)
        self.assertIn("var _loc3_:int;", text)
        self.assertNotIn("hasNext", text)
        self.assertEqual(stats.partial, 0)

    def node_loop(self, inside):
        """for each (_loc4_ in this.bar) with (_loc4_) { inside }, the node stored and read back before pushwith"""
        SETLOCAL, GETLOCAL, PUSHWITH, POPSCOPE, FINDPROPSTRICT = 0x63, 0x62, 0x1C, 0x1D, 0x5D
        PUSHSTRING, CONSTRUCT = 0x2C, 0x42
        b = base_abc({})
        empty, xml_list = b.string(""), b.qname(0, b.string("XMLList"))
        b.ns_sets.append([1])
        b.multiname(0x1B, 1)        # MultinameL: r[i], number 7
        step = [GETLOCAL_2, GETLOCAL_1, NEXTVALUE, SETLOCAL, 4, GETLOCAL, 4, DUP, SETLOCAL, 5, PUSHWITH] + inside + [POPSCOPE]
        back = (-(len(step) + 7)) & 0xFFFFFF
        b.bodies[1]["code"] = bytes(
            [GETLOCAL_0, PUSHSCOPE, PUSHBYTE, 0, SETLOCAL_1, GETLOCAL_0, GETPROPERTY, 2, SETLOCAL_2,
             FINDPROPSTRICT, xml_list, GETPROPERTY, xml_list, PUSHSTRING, empty, CONSTRUCT, 1, SETLOCAL_3,
             JUMP, len(step), 0, 0] + step
            + [HASNEXT2, 2, 1, IFTRUE, back & 0xFF, back >> 8 & 0xFF, back >> 16, RETURNVOID])
        b.bodies[1]["locals"], b.bodies[1]["max_stack"] = 6, 5
        text, stats = export_as3.class_file(parse(b.build()), 0, "Test", None)
        self.assertEqual((stats.failed, stats.partial), (0, 0), text)
        return text

    def test_filter_whose_node_is_read_back(self):
        # 2026-12-23, Armor Games' AGI.swf: `nextvalue, setlocal v, getlocal v, dup, setlocal w, pushwith`; the
        # getlocal made x.(cond) a source's `with`, and the names of its condition were found nowhere
        EQUALS, GETLOCAL = 0xAB, 0x62
        text = self.node_loop([0x5D, 3, GETPROPERTY, 3, PUSHBYTE, 7, EQUALS, IFFALSE, 6, 0, 0,
                               GETLOCAL_3, GETLOCAL_1, GETLOCAL, 4, SETPROPERTY, 7])
        self.assertIn("this.bar.(baz == 7);", text)
        self.assertNotIn("with (", text)

    def test_a_with_in_a_for_each_is_kept(self):
        # the same start, but the body is not a filter's: for each (v in o) with (v) { foo = 7; }
        text = self.node_loop([0x5E, 1, PUSHBYTE, 7, SETPROPERTY, 1])
        self.assertIn("with (_loc5_)", text)
        self.assertIn("foo = 7;", text)

    def test_for_in_keys(self):
        code = [PUSHBYTE, 0, SETLOCAL_1, JUMP, 8, 0, 0,
                GETLOCAL_2, GETLOCAL_1, 0x1E, COERCE, 4, SETLOCAL_3,
                GETLOCAL_3, POP,
                HASNEXT2, 2, 1, IFTRUE, 0xF1, 0xFF, 0xFF, RETURNVOID]
        abc = parse_base({"foo": code})
        text, _stats = export_as3.class_file(abc, 0, "Test", None)
        self.assertIn("for (_loc3_ in _loc2_)", text)
        self.assertIn("var _loc3_:int;", text)


class TestTryCatch(unittest.TestCase):
    def test_try_catch(self):
        b = AbcBuilder()
        foo = b.qname(0, b.string("foo"))
        name = b.qname(0, b.string("Test"))
        error = b.qname(0, b.string("Error"))
        var_e = b.qname(0, b.string("e"))
        m = b.method()
        init = b.method()
        b.body(init, [GETLOCAL_0, PUSHSCOPE, RETURNVOID])
        # try { this.foo = 1; } catch (e:Error) { }
        code = [GETLOCAL_0, PUSHSCOPE, GETLOCAL_0, PUSHBYTE, 1, SETPROPERTY, 1,
                JUMP, 14, 0, 0,
                GETLOCAL_0, PUSHSCOPE, NEWCATCH, 0, DUP, SETLOCAL_1, DUP, PUSHSCOPE,
                0x2B, 0x6D, 1, 0x1D, 0x08, 1, RETURNVOID]
        b.body(m, code, exceptions=[(0, 7, 11, error, var_e)])
        b.instance(name, init=m, traits=[("slot", foo, 1, 0, None)])
        b.klass(init=init)
        b.script(init=init)
        abc = parse(b.build())
        text, stats = export_as3.class_file(abc, 0, "Test", None)
        self.assertIn("try", text)
        self.assertIn("catch (e:Error)", text)
        self.assertIn("this.foo = 1;", text)
        self.assertNotIn("// exception:", text)
        self.assertEqual(stats.partial, 0)


class TestCallsByNumber(unittest.TestCase):
    """2026-12-24: the numbers of the calls that are not made by name"""

    def methods(self, code):
        out = []
        for engine in ("body", "old"):
            with unittest.mock.patch.dict(export_as3.CONTEXT, {"engine": engine}):
                out.append(export_as3.class_file(parse_base({"foo": code}), 0, "Test", None)[0])
        return out

    def test_super_calls_in_both_engines(self):
        # super.bar(); return super.baz(7);  (the old engine wrote super.$method2())
        for text in self.methods([GETLOCAL_0, PUSHSCOPE, GETLOCAL_0, 0x4E, 2, 0,
                                  GETLOCAL_0, PUSHBYTE, 7, 0x45, 3, 1, RETURNVALUE]):
            self.assertIn("super.bar();", text)
            self.assertIn("return super.baz(7);", text)

    def test_callstatic_takes_its_receiver(self):
        # return 5 + this.m3(7): the receiver stayed on the stack and was taken as the left side of the +
        for text in self.methods([GETLOCAL_0, PUSHSCOPE, PUSHBYTE, 5, GETLOCAL_0, PUSHBYTE, 7, 0x44, 3, 1, 0xA0,
                                  RETURNVALUE]):
            self.assertIn("return 5 + this.$method3(7);", text)

    def test_callmethod_is_no_method_index(self):
        for text in self.methods([GETLOCAL_0, PUSHSCOPE, GETLOCAL_0, 0x43, 1, 0, RETURNVALUE]):
            self.assertIn("return this.$disp1();", text)


class TestActivation(unittest.TestCase):
    def test_activation_slots_are_named(self):
        # newactivation; ...; activation.slot1 = local2; return activation.slot1
        code = [GETLOCAL_0, PUSHSCOPE, 0x57, DUP, SETLOCAL_1, PUSHSCOPE,
                0x65, 1, GETLOCAL_2, 0x6D, 1,
                0x65, 1, 0x6C, 1, RETURNVALUE]
        abc = parse_base({"foo": code})
        body = abc.bodies[1]
        emitter = MethodEmitter(Names(abc), abc, body, abc.methods[1],
                                ["this", "arg1"], {1: "captured"})
        lines, status, _info = emitter.run()
        text = "\n".join(lines)
        self.assertIn("captured = local2;", text)
        self.assertIn("return captured;", text)
        self.assertNotIn("newactivation", text)
        self.assertEqual(status, "full")


class TestLoops(unittest.TestCase):
    def test_while(self):
        # jump Lcond; Lbody: i = 1; Lcond: if (i < 2) goto Lbody
        code = [JUMP, 3, 0, 0,
                PUSHBYTE, 1, SETLOCAL_1,
                GETLOCAL_1, PUSHBYTE, 2, LESSTHAN, IFTRUE, 0xF5, 0xFF, 0xFF,
                RETURNVOID]
        abc = parse_base({"foo": code})
        text, stats = export_as3.class_file(abc, 0, "Test", None)
        self.assertIn("while (_loc1_ < 2)", text)
        self.assertIn("_loc1_ = 1;", text)
        self.assertEqual(stats.partial, 0)

    def test_for_with_increment(self):
        # jump Lcond; Lbody: local2 = 5; i = i + 1; Lcond: if (i < 2) goto Lbody
        code = [JUMP, 7, 0, 0,
                PUSHBYTE, 5, SETLOCAL_2,
                GETLOCAL_1, INCREMENT_I, CONVERTI, SETLOCAL_1,
                GETLOCAL_1, PUSHBYTE, 2, LESSTHAN, IFTRUE, 0xF1, 0xFF, 0xFF,
                RETURNVOID]
        abc = parse_base({"foo": code})
        text, stats = export_as3.class_file(abc, 0, "Test", None)
        self.assertIn("while (_loc1_ < 2)", text)
        self.assertIn("_loc2_ = 5;", text)
        self.assertIn("_loc1_++;", text)
        self.assertEqual(stats.partial, 0)

    def test_do_while(self):
        # do { i = i + 1; } while (i < 3)
        code = [GETLOCAL_1, PUSHBYTE, 1, 0xA0, SETLOCAL_1,
                GETLOCAL_1, PUSHBYTE, 3, LESSTHAN, IFTRUE, 0xF3, 0xFF, 0xFF,
                RETURNVOID]
        abc = parse_base({"foo": code})
        text, stats = export_as3.class_file(abc, 0, "Test", None)
        self.assertIn("do", text)
        self.assertIn("while (_loc1_ < 3);", text)
        self.assertEqual(stats.partial, 0)


class TestScrambledNames(unittest.TestCase):
    def names(self, *lists):
        abc = SimpleNamespace(methods=[SimpleNamespace(param_names=list(n)) for n in lists])
        return export_as3.drop_scrambled_param_names(abc), [m.param_names for m in abc.methods]

    def test_names_that_repeat_everywhere_are_dropped(self):
        self.assertEqual(self.names([1, 1], [2, 2, 2], [3], [4, 4], [5, 6]), (True, [[]] * 5))

    def test_a_few_repeats_keep_the_names(self):
        lists = [[1, 1], [2, 3], [3], [4, 5], [5, 6]]
        self.assertEqual(self.names(*lists), (False, lists))

    def test_the_file_keeps_a_leading_underscore(self):
        self.assertEqual([export_as3.safe_name(n) for n in ("_-0h", "_ModPlayer", "a/b", "", "..", "Main")],
                         ["_-0h", "_ModPlayer", "a_b", "script", "script", "Main"])


class TestScrambled(unittest.TestCase):
    """the false branches of a code scrambler (opaque.py; Big Pixel Racing's Arrow, 2026-12-22)"""

    PUSHTRUE, PUSHFALSE = 0x26, 0x27
    # pushfalse; pushtrue; setlocal_2; jump over junk; setlocal_3: register 2 is true and 3 false
    HEAD = [PUSHFALSE, PUSHTRUE, SETLOCAL_2, JUMP, 2, 0, 0, 0xA0, 0xA3, SETLOCAL_3, GETLOCAL_0, PUSHSCOPE]

    def text(self, code):
        return export_as3.class_file(parse_base({"foo": code}), 0, "Test", None)

    def test_a_branch_that_never_jumps_is_gone(self):
        # read as real branches: a loop with two ways into it (a state machine)
        code = self.HEAD + [GETLOCAL_2, IFFALSE, 3, 0, 0,          # over the store: never
                            PUSHBYTE, 1, SETLOCAL_1,
                            GETLOCAL_2, IFFALSE, 0xF8, 0xFF, 0xFF,  # back to the store above: never
                            RETURNVOID]
        text, stats = self.text(code)
        self.assertIn("_loc1_ = 1;", text)
        for word in ("_pc_", "while", "if (", "_loc2_", "_loc3_"):
            self.assertNotIn(word, text)
        self.assertEqual(stats.partial, 0)

    def test_the_long_form(self):
        # getlocal_2; dup; iftrue +3; pop; getlocal_3; convertb; iffalse over the store: never jumps
        code = self.HEAD + [GETLOCAL_2, DUP, IFTRUE, 3, 0, 0, POP, GETLOCAL_3, CONVERTB, IFFALSE, 3, 0, 0,
                            PUSHBYTE, 7, SETLOCAL_1, RETURNVOID]
        text, stats = self.text(code)
        self.assertIn("_loc1_ = 7;", text)
        self.assertNotIn("if (", text)
        self.assertEqual(stats.partial, 0)

    def test_a_register_written_again_is_a_real_variable(self):
        code = self.HEAD + [self.PUSHFALSE, SETLOCAL_2, GETLOCAL_2, IFFALSE, 3, 0, 0,
                            PUSHBYTE, 7, SETLOCAL_1, RETURNVOID]
        text, _stats = self.text(code)
        self.assertIn("if (_loc2_)", text)

    def test_a_plain_boolean_is_left_alone(self):
        # var ok = true; if (ok) i = 7: the store stands after pushscope, as compilers write it
        code = [GETLOCAL_0, PUSHSCOPE, self.PUSHTRUE, SETLOCAL_2, GETLOCAL_2, IFFALSE, 3, 0, 0,
                PUSHBYTE, 7, SETLOCAL_1, RETURNVOID]
        text, _stats = self.text(code)
        self.assertIn("if (_loc2_)", text)


class TestNearJoin(unittest.TestCase):
    def test_a_continue_inside_one_arm(self):
        # while (i < 9) { if (a) { a = 5; if (b) { a = 1; continue; } } b = 1; }: the last block was reached twice, and the whole
        # method became a state machine (Doodle God StringUtil.replace, 2026-12-22)
        code = [JUMP, 26, 0, 0,                                # 0 -> test at 30
                GETLOCAL_2, IFFALSE, 15, 0, 0,                 # 4: not a -> 24
                PUSHBYTE, 5, SETLOCAL_2,                       # 9
                GETLOCAL_3, IFFALSE, 7, 0, 0,                  # 12: not b -> 24
                PUSHBYTE, 1, SETLOCAL_2,                       # 17
                JUMP, 6, 0, 0,                                 # 20 -> 30
                PUSHBYTE, 1, SETLOCAL_3,                       # 24
                0x02, 0x02, 0x02,                              # 27
                GETLOCAL_1, PUSHBYTE, 9, IFLT, 0xDF, 0xFF, 0xFF,   # 30 -> 4
                RETURNVOID]
        text, stats = export_as3.class_file(parse_base({"foo": code}), 0, "Test", None)
        self.assertNotIn("_pc_", text)
        self.assertEqual(text.count("_loc3_ = 1;"), 1)
        self.assertIn("continue;", text)
        self.assertEqual(stats.partial, 0)


class TestCodeThatWasLost(unittest.TestCase):
    """2026-12-24, found by exporting made-up programs and running both"""

    def export(self, code, exceptions=()):
        b = base_abc({"foo": code})
        b.bodies[1]["exceptions"] = list(exceptions)
        text, stats = export_as3.class_file(parse(b.build()), 0, "Test", None)
        self.assertEqual(stats.full, 2, text)
        return text

    def test_a_case_that_another_one_falls_into(self):
        # switch (x) { case 0: if (y) break; foo = 1; case 1: foo = 2; break; default: foo = 3; } foo = 4;
        # the code of case 1 was written at the end of case 0 and `case 1:` got only a `break;`
        text = self.export(bytes.fromhex(
            "D0 30 10230000"                    # 0: jump 41
            "09 D2 12040000 10430000"           # 6: case 0: if (y) break (83)
            "D0 2401 6101"                      # 16: foo = 1
            "09 D0 2402 6101 10340000"          # 21: case 1: foo = 2; break
            "09 D0 2403 6101 102A0000"          # 31: default: foo = 3; break
            "2400 D1 1A060000 2400 100F0000"    # 41: 0 === x ? 0
            "2401 D1 1A060000 2401 10020000"    # 54: 1 === x ? 1
            "2402"                              # 67: 2
            "1B DAFFFF 02 C1FFFF D0FFFF DAFFFF"     # 69: lookupswitch default 31, 6, 21, 31
            "D0 2404 6101 47"))                 # 83: foo = 4
        lines = [line.strip() for line in text.split("\n")]
        case = lines.index("case 1:")
        self.assertEqual(lines[case + 1:case + 3], ["this.foo = 2;", "break;"], text)
        self.assertEqual(lines.count("this.foo = 2;"), 1, text)

    def test_the_step_after_a_try_at_the_end_of_a_loop(self):
        # do { try { this.bar(); } catch (e) { this.foo = 1; } i++; } while (i < 3): the catch ended in a `continue`, which
        # goes to the test of a do-while and past the i++: the loop did not end
        text = self.export(bytes.fromhex(
            "D0 30 09"
            "D0 4F0200 10130000"                # 3: this.bar(); jump 30
            "D0 30 5A00 2A D6 2A 30 2B 6D01"    # 11: the catch
            "D0 2401 6101 1D 0802"              # 22: this.foo = 1
            "C201 D1 2403 15DBFFFF 47"),        # 30: i++; if (i < 3) goto 2
            [(3, 7, 11, 0, 0)])
        self.assertIn("do\n", text)
        self.assertIn("_loc1_++;", text)
        self.assertNotIn("continue;", text)

    def test_the_code_after_a_try_that_returns(self):
        # if (x) { try { this.bar(); return; } catch (e) { this.foo = 1; } } if (y) { this.foo = 2; } this.baz();
        # `ERROR: block 7 reached twice, and the body has exception handlers`: the whole method was lost
        text = self.export(bytes.fromhex(
            "D0 30 D1 121C0000"                 # 0: if (!x) goto 35
            "D0 4F0200 47 10130000"             # 7: this.bar(); return; jump 35
            "D0 30 5A00 2A D6 2A 30 2B 6D01"    # 16: the catch
            "D0 2401 6101 1D 0802"              # 27: this.foo = 1
            "D3 12050000 D0 2402 6101"          # 35: if (y) this.foo = 2
            "D0 4F0300 47"),                    # 45: this.baz()
            [(7, 12, 16, 0, 0)])
        for line in ("this.bar();", "return;", "this.foo = 1;", "this.foo = 2;", "this.baz();"):
            self.assertEqual(text.count(line), 1, text)


class TestSharedBlock(unittest.TestCase):
    def test_a_small_block_of_two_paths_is_written_twice(self):
        # while (i < 9) { if (a) { a = 5; if (b) { a = 1; } else { b = 1; } } else { b = 1; } c = 2; }: one `b = 1`
        code = [JUMP, 26, 0, 0,                                # 0 -> test at 30
                GETLOCAL_2, IFFALSE, 15, 0, 0,                 # 4: not a -> 24
                PUSHBYTE, 5, SETLOCAL_2,                       # 9
                GETLOCAL_3, IFFALSE, 7, 0, 0,                  # 12: not b -> 24
                PUSHBYTE, 1, SETLOCAL_2,                       # 17
                JUMP, 3, 0, 0,                                 # 20 -> 27
                PUSHBYTE, 1, SETLOCAL_3,                       # 24
                PUSHBYTE, 2, SETLOCAL_1,                       # 27
                GETLOCAL_1, PUSHBYTE, 9, IFLT, 0xDF, 0xFF, 0xFF,   # 30 -> 4
                RETURNVOID]
        text, stats = export_as3.class_file(parse_base({"foo": code}), 0, "Test", None)
        self.assertNotIn("_pc_", text)
        self.assertEqual(text.count("_loc3_ = 1;"), 2)
        self.assertEqual(text.count("_loc1_ = 2;"), 1)
        self.assertEqual(stats.partial, 0)

    def test_a_literal_test_into_a_loop(self):
        # pushtrue; iffalse into the middle of the loop (Battle Panic): two ways in, unless the test is read
        code = [0x26, IFFALSE, 3, 0, 0,                        # 0: never -> 8
                PUSHBYTE, 1, SETLOCAL_1,                       # 5
                PUSHBYTE, 2, SETLOCAL_2,                       # 8
                GETLOCAL_3, IFFALSE, 0xF5, 0xFF, 0xFF,         # 11 -> 5
                RETURNVOID]
        text, stats = export_as3.class_file(parse_base({"foo": code}), 0, "Test", None)
        self.assertNotIn("_pc_", text)
        self.assertIn("while (!_loc3_);", text)
        self.assertEqual(stats.partial, 0)


class TestClosure(unittest.TestCase):
    def test_nested_function_expression(self):
        b = AbcBuilder()
        foo = b.qname(0, b.string("foo"))
        hi = b.string("hi")
        name = b.qname(0, b.string("Test"))
        outer = b.method()
        nested = b.method()
        b.body(nested, [0x2C, hi, RETURNVALUE])
        b.body(outer, [GETLOCAL_0, PUSHSCOPE, GETLOCAL_0,
                       0x40, nested,          # newfunction
                       SETPROPERTY, 1, RETURNVOID])
        b.instance(name, init=outer, traits=[("slot", foo, 1, 0, None)])
        b.klass(init=outer)
        b.script(init=outer)
        abc = parse(b.build())
        text, stats = export_as3.class_file(abc, 0, "Test", None)
        self.assertIn("this.foo = function() : *", text)
        self.assertIn('return "hi";', text)
        self.assertNotIn("foo = foo;", text)
        self.assertNotIn("pcode", text)
        self.assertEqual(stats.partial, 0)

    def test_the_script_s_names_in_a_nested_function(self):
        # 2026-12-23, Kulkis: getglobalscope; getslot 1 there was written `/*global scope*/.slot1`, which does not parse
        b = AbcBuilder()
        name, foo = b.qname(0, b.string("Test")), b.qname(0, b.string("foo"))
        outer, nested = b.method(), b.method()
        b.body(nested, [0x64, 0x6C, 1, RETURNVALUE])
        b.body(outer, [GETLOCAL_0, PUSHSCOPE, GETLOCAL_0, 0x40, nested, SETPROPERTY, foo, RETURNVOID])
        b.instance(name, init=outer, traits=[("slot", foo, 1, 0, None)])
        b.klass(init=outer)
        b.script(init=outer, traits=[("class", name, 1, 0)])
        text, _stats = export_as3.class_file(parse(b.build()), 0, "Test", None)
        self.assertIn("return Test;", text)
        self.assertNotIn("global scope", text)


class TestGapsOfTheScan(unittest.TestCase):
    """2026-12-23: what 128 games' code had that the translator could not read"""

    def test_a_function_under_the_package(self):
        # Away3D's Debug.as: `function dotrace(..)` below the class was lost, `dotrace(..)` in the class had no function
        b = AbcBuilder()
        pub = b.namespace(0x16, b.string(""))
        name, fn = b.qname(pub, b.string("Test")), b.qname(b.namespace(0x05, b.string("Test$1")), b.string("dotrace"))
        ctor, nested, init = b.method(), b.method(), b.method()
        b.body(ctor, [GETLOCAL_0, PUSHSCOPE, RETURNVOID])
        b.body(nested, [PUSHBYTE, 7, RETURNVALUE])
        b.body(init, [GETLOCAL_0, PUSHSCOPE, 0x65, 0, 0x40, nested, 0x68, fn, RETURNVOID])
        b.instance(name, init=ctor)
        b.klass(init=ctor)
        b.script(init=init, traits=[("class", name, 1, 0)])
        with tempfile.TemporaryDirectory() as d:
            export_to_dir(parse(b.build()), Path(d))
            text = "\n".join(f.read_text(encoding="utf-8") for f in Path(d).rglob("*.as"))
        self.assertIn("\nfunction dotrace(", text)
        self.assertIn("return 7;", text)

    def test_a_step_of_a_loop_in_a_method_of_its_own(self):
        # Haxe's iterators (Run 3): next() is `nextvalue` alone, hasNext() is another method
        code = [GETLOCAL_2, GETLOCAL_1, NEXTVALUE, SETLOCAL_3, RETURNVOID]
        text, _stats = export_as3.class_file(parse_base({"foo": code}), 0, "Test", None)
        self.assertIn("valueAt(_loc2_, _loc1_)", text)
        self.assertNotIn("nextValue", text)

    def test_a_key_made_at_run_time(self):
        code = [GETLOCAL_1, PUSHBYTE, 5, 0x55, 1, SETLOCAL_3, RETURNVOID]
        text, _stats = export_as3.class_file(parse_base({"foo": code}), 0, "Test", None)
        self.assertRegex(text, r"\{\(.*_loc1_.*\): 5\}")


class TestSwap(unittest.TestCase):
    def test_a_value_that_sets_the_receiver(self):
        # 2026-12-22, Samorost 1: ASC 2.0 writes a small setter in place; the receiver's register is set inside the
        # value (a test's first block), and `_loc1_.last = (_loc1_ = this).size == ...` read it before that
        b = AbcBuilder()
        pub = b.namespace(0x16, b.string(""))
        name, size = b.qname(pub, b.string("Node")), b.qname(pub, b.string("size"))
        last, int_name = b.qname(pub, b.string("last")), b.qname(pub, b.string("int"))
        ctor, run = b.method(), b.method()
        b.body(ctor, [GETLOCAL_0, PUSHSCOPE, RETURNVOID])
        # this; dup; setlocal 1; .size; getlocal 1; .size; ifeq +5; pushbyte 7; jump +3; getlocal 1; .size
        # getlocal 1; swap; setproperty last
        b.body(run, [GETLOCAL_0, PUSHSCOPE, GETLOCAL_0, 0x2A, 0xD5, 0x66, size, 0xD1, 0x66, size, 0x13, 6, 0, 0,
                     0x24, 7, 0x10, 3, 0, 0, 0xD1, 0x66, size, 0xD1, 0x2B, 0x61, last, RETURNVOID])
        b.instance(name, init=ctor, traits=[("slot", size, 1, int_name, None), ("slot", last, 2, int_name, None),
                                            ("method", b.qname(pub, b.string("run")), 3, run)])
        b.klass(init=ctor)
        b.script(init=ctor)
        with tempfile.TemporaryDirectory() as d:
            export_to_dir(parse(b.build()), d, "Node")
            text = "".join(f.read_text(encoding="utf-8") for f in Path(d).rglob("*.as"))
        self.assertIn("_loc1_.last = _tmp1_;", text)
        self.assertLess(text.index("_loc1_ = this"), text.index("_loc1_.last"))


class TestMemberTypes(unittest.TestCase):
    """2026-12-22, Samorost 1: ASC 2.0 writes a small getter in place with copies that have no coerce. Their types come
    from the members of the SWF's own classes (membertypes.py)"""

    def test_a_copy_of_a_member_has_its_type(self):
        b = AbcBuilder()
        pub = b.namespace(0x16, b.string(""))
        name = b.qname(pub, b.string("Node"))
        following = b.qname(pub, b.string("next"))
        size = b.qname(pub, b.string("size"))
        int_name = b.qname(pub, b.string("int"))
        ctor, walk = b.method(), b.method()
        b.body(ctor, [GETLOCAL_0, PUSHSCOPE, RETURNVOID])
        # _loc1_ = this.next; _loc2_ = _loc1_.next; _loc3_ = _loc2_.size
        b.body(walk, [GETLOCAL_0, PUSHSCOPE, GETLOCAL_0, 0x66, following, 0xD5, 0xD1, 0x66, following, 0xD6,
                      0xD2, 0x66, size, 0xD7, RETURNVOID])
        b.instance(name, init=ctor, traits=[("slot", following, 1, name, None), ("slot", size, 2, int_name, None),
                                            ("method", b.qname(pub, b.string("walk")), 3, walk)])
        b.klass(init=ctor)
        b.script(init=ctor)
        with tempfile.TemporaryDirectory() as d:
            export_to_dir(parse(b.build()), d, "Node")
            text = "".join(f.read_text(encoding="utf-8") for f in Path(d).rglob("*.as"))
        self.assertIn("var _loc1_:Node;", text)
        self.assertIn("var _loc2_:Node;", text)
        self.assertIn("var _loc3_:int;", text)

    def test_the_class_in_a_static_method(self):
        # Global.onItemDrag: `_loc2_ = Global` was declared `_loc2_:Global`, an object of it (the 3DS compiler refused it)
        b = AbcBuilder()
        pub = b.namespace(0x16, b.string(""))
        name = b.qname(pub, b.string("Node"))
        ctor, run = b.method(), b.method()
        b.body(ctor, [GETLOCAL_0, PUSHSCOPE, RETURNVOID])
        b.body(run, [GETLOCAL_0, PUSHSCOPE, GETLOCAL_0, 0xD5, RETURNVOID])
        b.instance(name, init=ctor)
        b.klass(init=ctor, traits=[("method", b.qname(pub, b.string("run")), 1, run)])
        b.script(init=ctor)
        with tempfile.TemporaryDirectory() as d:
            export_to_dir(parse(b.build()), d, "Node")
            text = "".join(f.read_text(encoding="utf-8") for f in Path(d).rglob("*.as"))
        self.assertIn("var _loc1_:Class;", text)

    def test_a_bare_name_of_the_class_above(self):
        # Start: `_loc11_ = _layerBoky`, a static of Scene, which Start extends
        b = AbcBuilder()
        pub = b.namespace(0x16, b.string(""))
        base, name = b.qname(pub, b.string("Scene")), b.qname(pub, b.string("Start"))
        layer = b.qname(pub, b.string("layer"))
        ctor, run = b.method(), b.method()
        b.body(ctor, [GETLOCAL_0, PUSHSCOPE, RETURNVOID])
        b.body(run, [GETLOCAL_0, PUSHSCOPE, 0x60, layer, 0xD5, RETURNVOID])
        b.instance(base, init=ctor)
        b.klass(init=ctor, traits=[("slot", layer, 1, base, None)])
        b.instance(name, super_name=base, init=ctor, traits=[("method", b.qname(pub, b.string("run")), 1, run)])
        b.klass(init=ctor)
        b.script(init=ctor)
        with tempfile.TemporaryDirectory() as d:
            export_to_dir(parse(b.build()), d, "Start")
            text = "".join(f.read_text(encoding="utf-8") for f in Path(d).rglob("*.as"))
        self.assertIn("_loc1_ = layer;", text)
        self.assertIn("var _loc1_:Scene;", text)

    def test_a_register_used_for_an_object_and_a_number(self):
        # Memory.free: `_loc8_ = block; _loc2_ = _loc8_.mHead; ... _loc8_ = i;` the member is read from the class
        b = AbcBuilder()
        pub = b.namespace(0x16, b.string(""))
        name = b.qname(pub, b.string("Block"))
        head = b.qname(pub, b.string("head"))
        int_name = b.qname(pub, b.string("int"))
        ctor, free = b.method(), b.method()
        b.body(ctor, [GETLOCAL_0, PUSHSCOPE, RETURNVOID])
        # _loc1_ = this; _loc2_ = _loc1_.head; if (_loc2_) { _loc1_.head = 3; } _loc1_ = 7
        b.body(free, [GETLOCAL_0, PUSHSCOPE, GETLOCAL_0, 0xD5, 0xD1, 0x66, head, 0xD6,
                      0xD2, IFFALSE, 5, 0, 0, 0xD1, PUSHBYTE, 3, 0x61, head, PUSHBYTE, 7, 0xD5, RETURNVOID])
        b.instance(name, init=ctor, traits=[("slot", head, 1, int_name, None),
                                            ("method", b.qname(pub, b.string("free")), 2, free)])
        b.klass(init=ctor)
        b.script(init=ctor)
        with tempfile.TemporaryDirectory() as d:
            export_to_dir(parse(b.build()), d, "Block")
            text = "".join(f.read_text(encoding="utf-8") for f in Path(d).rglob("*.as"))
        self.assertIn("var _loc1_:*;", text)
        self.assertIn("var _loc2_:int;", text)
        self.assertIn("_loc2_ = Block(_loc1_).head;", text)
        self.assertIn("Block(_loc1_).head = 3;", text)


class TestBadInput(unittest.TestCase):
    def test_truncated_swf_is_handled(self):
        with tempfile.TemporaryDirectory() as d:
            bad = Path(d) / "bad.swf"
            bad.write_bytes(b"FWS")
            err = io.StringIO()
            with contextlib.redirect_stderr(err):
                code = export_as3.main([str(bad), str(Path(d) / "out")])
        self.assertEqual(code, 2)
        self.assertIn("bad.swf", err.getvalue())

    def test_abc_out_of_range(self):
        with tempfile.TemporaryDirectory() as d:
            abc = base_abc({}).build()
            swf = Path(d) / "one.swf"
            # a SWF with one DoABC tag
            doabc = tag(82, struct.pack("<I", 1) + b"t\0" + abc)
            body = b"\x00" + struct.pack("<HH", 0x1800, 1) + doabc + tag(0, b"")
            swf.write_bytes(b"FWS" + bytes([10]) + struct.pack("<I", 8 + len(body)) + body)
            err = io.StringIO()
            with contextlib.redirect_stderr(err):
                code = export_as3.main([str(swf), str(Path(d) / "out"), "--abc", "3"])
        self.assertEqual(code, 2)
        self.assertIn("--abc 3", err.getvalue())


def tag(code, body):
    n = len(body)
    if n < 63:
        return struct.pack("<H", (code << 6) | n) + body
    return struct.pack("<HI", (code << 6) | 63, n) + body


class TestJson(unittest.TestCase):
    def test_summary_json_shape(self):
        abc = parse_base({})
        with tempfile.TemporaryDirectory() as d:
            summary = export_to_dir(abc, d)
            doc = json.loads(json.dumps(summary.as_json()))
        self.assertEqual(doc["methods"]["total"], 2)   # ctor and foo
        self.assertEqual(doc["per_file"][0]["name"], "Test")


class TestEntryScript(unittest.TestCase):
    """the top-level code of a block's entry script that defines nothing (a hand-made SWF): run() of a class"""

    def entry_abc(self, code):
        b = AbcBuilder()
        init = b.method()
        b.body(init, code)
        b.script(init)
        return parse(b.build())

    def export(self, abc, flags):
        with tempfile.TemporaryDirectory() as d:
            summary = export_as3.Summary(input="test")
            block = abcdump.AbcBlock(0, 82, "root", 0, flags=flags, name="probe")
            export_as3.export_block(abc, block, Path(d), summary, None, None, set())
            files = {p.name: p.read_text(encoding="utf-8") for p in Path(d).glob("*.as")}
        return summary, files

    def test_the_code_is_a_static_run(self):
        summary, files = self.export(self.entry_abc([GETLOCAL_0, PUSHSCOPE, PUSHBYTE, 5, POP, RETURNVOID]), 0)
        self.assertEqual(summary.entries, ["probe_script"])
        self.assertIn("public class probe_script", files["probe_script.as"])
        self.assertIn("public static function run()", files["probe_script.as"])

    def test_a_lazy_block_runs_nothing_at_load(self):
        summary, files = self.export(self.entry_abc([GETLOCAL_0, PUSHSCOPE, PUSHBYTE, 5, POP, RETURNVOID]), 1)
        self.assertEqual((summary.entries, files), ([], {}))

    def test_an_empty_entry_is_not_written(self):
        summary, files = self.export(self.entry_abc([GETLOCAL_0, PUSHSCOPE, RETURNVOID]), 0)
        self.assertEqual((summary.entries, files), ([], {}))

    def test_a_script_with_classes_keeps_its_code_out(self):
        abc = parse_base({})
        summary, files = self.export(abc, 0)
        self.assertEqual(summary.entries, [])
        self.assertEqual(sorted(files), ["Test.as"])


if __name__ == "__main__":
    unittest.main(verbosity=2)
