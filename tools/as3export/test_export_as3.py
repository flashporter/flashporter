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
import unittest
from pathlib import Path
from types import SimpleNamespace

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(HERE.parent / "abcdump"))
sys.path.insert(0, str(HERE.parent / "avm1"))

import abcdump  # noqa: E402
import export_as3  # noqa: E402
from abcfile import parse  # noqa: E402
from as3names import Names, number_text, quote  # noqa: E402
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
            flags = {"slot": 0, "method": 1, "getter": 2, "setter": 3, "const": 6}[kind]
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

    def test_this_called_in_a_static_method_is_the_class(self):
        # 2026-12-10, LevelUp ResourceBundle.getResourceBundle: `ResourceBundle(x)` in a static method is
        # getlocal_0, getscopeobject 0, getlocal_1, call 1; it was written `this(_loc1_)`
        GETSCOPEOBJECT, CALL = 0x65, 0x41
        abc = parse_base({"foo": [GETLOCAL_0, PUSHSCOPE, GETLOCAL_0, GETSCOPEOBJECT, 0, GETLOCAL_1, CALL, 1,
                                  RETURNVALUE]})
        text, stats = export_as3.class_file(abc, 0, "Test", None)
        self.assertIn("return Test(_loc1_);", text)
        self.assertNotIn("this(", text)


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
