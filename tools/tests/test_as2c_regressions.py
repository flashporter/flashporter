"""Regression tests for as2c exact GC codegen, AST walking, and port_override merging."""
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
TOOLS = ROOT / "tools"
AS2C = TOOLS / "as2c"


class As2cRegressions(unittest.TestCase):
    def test_gc_exact_refs_and_static_const_codegen(self):
        with tempfile.TemporaryDirectory() as folder:
            src = Path(folder) / "src"
            out = Path(folder) / "gen"
            src.mkdir()
            (src / "NumOnly.as").write_text(
                "package {\n"
                "  public class NumOnly {\n"
                "    public static const LIMIT:int = 7;\n"
                "    public var x:Number = 0;\n"
                "    public var n:int = 0;\n"
                "    public var ok:Boolean = false;\n"
                "  }\n"
                "}\n",
                encoding="utf-8",
            )
            (src / "BaseRef.as").write_text(
                "package {\n"
                "  public class BaseRef {\n"
                "    public var id:int = 0;\n"
                "    public var label:String = \"\";\n"
                "    public var extra:* = null;\n"
                "  }\n"
                "}\n",
                encoding="utf-8",
            )
            (src / "SubRef.as").write_text(
                "package {\n"
                "  public class SubRef extends BaseRef {\n"
                "    public static const TAG:String = \"ok\";\n"
                "    public var weight:Number = 0;\n"
                "    public var items:Array = null;\n"
                "  }\n"
                "}\n",
                encoding="utf-8",
            )
            (src / "DynExact.as").write_text(
                "package {\n"
                "  public dynamic class DynExact {\n"
                "    public var count:int = 0;\n"
                "  }\n"
                "}\n",
                encoding="utf-8",
            )
            (src / "NativeChild.as").write_text(
                "package {\n"
                "  import flash.utils.Dictionary;\n"
                "  public dynamic class NativeChild extends Dictionary {\n"
                "    public var tag:String = \"\";\n"
                "  }\n"
                "}\n",
                encoding="utf-8",
            )

            res = subprocess.run(
                [sys.executable, str(AS2C / "as2c.py"),
                 "--src", str(src), "--out", str(out), "--engine", str(ROOT)],
                capture_output=True, text=True,
            )
            self.assertEqual(res.returncode, 0, res.stderr + "\n" + res.stdout)

            c_files = {p.name: p.read_text(encoding="utf-8") for p in out.glob("*.c")}
            joined = "\n".join(c_files.values())

            num_c = c_files.get("NumOnly.c", joined)
            self.assertIn("as3_alloc_class_obj(sizeof *self)", num_c)
            self.assertIn("as3_gc_no_refs", num_c)

            sub_c = c_files.get("SubRef.c", joined)
            self.assertIn("as3_alloc_class_obj(sizeof *self)", sub_c)
            self.assertIn("offsetof(SubRef, label)", sub_c)
            self.assertIn("offsetof(SubRef, extra)", sub_c)
            self.assertIn("offsetof(SubRef, items)", sub_c)
            self.assertNotIn("offsetof(SubRef, id)", sub_c)
            self.assertNotIn("offsetof(SubRef, weight)", sub_c)

            dyn_c = c_files.get("DynExact.c", joined)
            self.assertIn("as3_alloc_class_obj(sizeof *self)", dyn_c)
            self.assertIn("offsetof(DynExact, _dyn)", dyn_c)

            nat_c = c_files.get("NativeChild.c", joined)
            self.assertIn("as3_alloc_obj(sizeof *self)", nat_c)
            self.assertNotIn("as3_alloc_class_obj(sizeof *self)", nat_c)

    def test_missing_reflection_arguments(self):
        # A malformed or decompiled call must not index an empty argument list.
        with tempfile.TemporaryDirectory() as folder:
            src = Path(folder) / "src"
            src.mkdir()
            (src / "EmptyArgs.as").write_text(
                "package { import flash.utils.describeType; public class EmptyArgs { "
                "public static function run():void { trace(XML(), describeType()); } } }",
                encoding="utf-8")
            out = Path(folder) / "gen"
            r = subprocess.run([sys.executable, str(AS2C / "as2c.py"), "--src", str(src),
                                "--out", str(out), "--strict"], capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stderr + r.stdout[-450:])
            code = (out / "EmptyArgs.c").read_text(encoding="utf-8")
            self.assertIn('Xml_parse("")', code)
            self.assertIn("as3_describeType(ANY_UNDEF)", code)

    def test_trace_makes_no_text_when_off(self):
        # trace("x " + n) with the trace output off made its String every time; only an argument that does something
        # (a call, a getter, an assignment) is evaluated then, and what stands before it
        with tempfile.TemporaryDirectory() as folder:
            src = Path(folder) / "src"
            src.mkdir()
            (src / "Tr.as").write_text(
                "package { public class Tr { public var n:int = 0; public function get g():int { return n++; } "
                "public function a():void { trace('x ' + n, n); } public function b():void { trace(n, n++); } "
                "public function c():void { trace(g); } public function d():void { trace(n++, n); } } }",
                encoding="utf-8")
            out = Path(folder) / "gen"
            r = subprocess.run([sys.executable, str(AS2C / "as2c.py"), "--src", str(src), "--out", str(out), "--strict"],
                               capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stderr + r.stdout[-450:])
            code = (out / "Tr.c").read_text(encoding="utf-8")
            lines = [l.strip() for l in code.splitlines() if "As3_traceOn" in l]
            self.assertEqual(len(lines), 4, lines)
            before = [l[:l.index("As3_traceOn")].count(" = ") for l in lines]
            self.assertTrue(lines[0].startswith("As3_traceOn ?"), lines[0])  # nothing before the test
            self.assertGreaterEqual(before[1], 2, lines[1])  # n is read before n++
            self.assertGreaterEqual(before[2], 1, lines[2])  # the getter runs
            self.assertGreaterEqual(before[3], 1, lines[3])

    def test_config_number_values_are_c_numbers(self):
        # 2026-12-16, found by reading the translator (audit CODE_REVIEW_TOOLS_C 2026-12-08): a CONFIG::
        # value of NaN or Infinity was written into the C as it was (`return Infinity;`), which is no C
        # name, and 010 became an octal 8 in C. run_tests.py passes no --config, so the check is here.
        with tempfile.TemporaryDirectory() as folder:
            src = Path(folder) / "src"
            out = Path(folder) / "gen"
            src.mkdir()
            (src / "Cfg.as").write_text(
                "package {\n"
                "  public class Cfg {\n"
                "    public static function a():Number { return CONFIG::a; }\n"
                "    public static function b():Number { return CONFIG::b; }\n"
                "    public static function c():Number { return CONFIG::c; }\n"
                "    public static function d():Number { return CONFIG::d; }\n"
                "    public static function e():Number { return -CONFIG::e; }\n"
                "    public static function f():Number { return CONFIG::f; }\n"
                "    public static function g():Number { CONFIG::g { return 1; } return 2; }\n"
                "  }\n"
                "}\n",
                encoding="utf-8",
            )
            res = subprocess.run(
                [sys.executable, str(AS2C / "as2c.py"),
                 "--src", str(src), "--out", str(out), "--engine", str(ROOT),
                 "--config", "a=NaN", "--config", "b=Infinity", "--config", "c=-Infinity", "--config", "d=010",
                 "--config", "e=-5", "--config", "f=0x10", "--config", "g=0.0"],
                capture_output=True, text=True,
            )
            self.assertEqual(res.returncode, 0, res.stderr + "\n" + res.stdout)
            c = (out / "Cfg.c").read_text(encoding="utf-8")
            # the first return of each function (the tool adds a `return NAN;` after the body)
            first = {name: re.search(r"return [^;]*;", c[c.index("Number Cfg_%s(void)" % name):]).group(0) for name in "abcdefg"}
            self.assertEqual(first, {"a": "return NAN;", "b": "return INFINITY;", "c": "return (-INFINITY);",
                                     "d": "return 10.0;", "e": "return (-(-5.0));", "f": "return 16.0;",
                                     "g": "return 2;"})  # g: a CONFIG:: block of 0.0 is left out

    def test_walk_nodes_preorder_and_skip(self):
        sys.path.insert(0, str(AS2C))
        from parse import Node
        from emit_base import walk_nodes

        leaf_a = Node("Leaf", 1, name="a")
        leaf_b = Node("Leaf", 2, name="b")
        skipped_child = Node("Leaf", 3, name="hidden")
        func_node = Node("Func", 4, body=skipped_child)
        root = Node("Block", 0, items=[leaf_a, (func_node, leaf_b)])

        all_kinds = [n.kind for n in walk_nodes(root)]
        self.assertEqual(all_kinds, ["Block", "Leaf", "Func", "Leaf", "Leaf"])

        filtered = [getattr(n, "name", n.kind) for n in walk_nodes(root, skip=("Func",))]
        self.assertEqual(filtered, ["Block", "a", "b"])

    def test_port_override_no_pp_inserts_include(self):
        sys.path.insert(0, str(TOOLS))
        import port_override as po

        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            gen_c = root / "Sample.c"
            port_c = root / "Sample_port.c"
            gen_c.write_text("int Sample_run(void) {\n\treturn 1;\n}\n", encoding="utf-8")
            port_c.write_text("#include \"extra.h\"\n", encoding="utf-8")

            pitems, _ = po.scan(port_c.read_text(encoding="utf-8"), str(port_c))
            incs = [it for it in pitems if it.kind == "pp"]
            problems = []
            merged = po._merge_one(gen_c, [(port_c, incs, [], {})], problems)
            self.assertEqual(problems, [])
            self.assertIsNotNone(merged)
            self.assertIn("extra.h", merged)
            self.assertLess(merged.index("extra.h"), merged.index("Sample_run"))

    def test_c_float_to_boolean_is_false_for_nan(self):
        # an engine field of C type double or float read as a Boolean: NaN is false in AS3, and `(x != 0)`
        # is true for NaN, so it goes through as3_truthy as a Number does (audit CODE_REVIEW_TOOLS_C 2026-12-08)
        sys.path.insert(0, str(AS2C))
        try:
            import emit
            from emit_base import E
        finally:
            sys.path.remove(str(AS2C))
        em = object.__new__(emit.Emitter)
        for ct in ("Number", "double", "float"):
            self.assertEqual(em.conv(E("x", "Number", ct), "Boolean", "bool"), "as3_truthy(x)")
        self.assertEqual(em.conv(E("x", "int", "int32_t"), "Boolean", "bool"), "(x != 0)")

    def test_tokenizer_error_names_its_file(self):
        # a character the tokenizer does not know: its error named no file ("line 3: unexpected character"),
        # so with --roots it was taken for an unlinked file and dropped, and --strict passed with the class
        # missing (audit CODE_REVIEW_TOOLS_B 2026-12-08, parse.py:168)
        with tempfile.TemporaryDirectory() as folder:
            src = Path(folder) / "src"
            out = Path(folder) / "gen"
            src.mkdir()
            (src / "Main.as").write_text(
                "package {\n"
                "  public class Main {\n"
                "    public static function run():void { trace(Bad.x()); }\n"
                "  }\n"
                "}\n",
                encoding="utf-8",
            )
            (src / "Bad.as").write_text(
                "package {\n"
                "  public class Bad {\n"
                "    public static function x():int { return 1 ` 2; }\n"
                "  }\n"
                "}\n",
                encoding="utf-8",
            )
            res = subprocess.run(
                [sys.executable, str(AS2C / "as2c.py"), "--src", str(src), "--out", str(out),
                 "--engine", str(ROOT), "--roots", "Main", "--strict"],
                capture_output=True, text=True,
            )
            self.assertEqual(res.returncode, 1, res.stderr + "\n" + res.stdout)
            report = (out / "gen_report.txt").read_text(encoding="utf-8")
            self.assertIn("Bad.as:3: unexpected character '`'", report)
            # in an included file: the error names the including file first, whose class --roots links
            (src / "Bad.as").write_text(
                "package {\n"
                "  public class Bad {\n"
                "    include \"BadPart.as\"\n"
                "  }\n"
                "}\n",
                encoding="utf-8",
            )
            (src / "BadPart.as").write_text("public static function x():int { return 1 ` 2; }\n", encoding="utf-8")
            res = subprocess.run(
                [sys.executable, str(AS2C / "as2c.py"), "--src", str(src), "--out", str(out),
                 "--engine", str(ROOT), "--roots", "Main", "--strict"],
                capture_output=True, text=True,
            )
            self.assertEqual(res.returncode, 1, res.stderr + "\n" + res.stdout)
            report = (out / "gen_report.txt").read_text(encoding="utf-8")
            self.assertIn("Bad.as:3: include: ", report)
            self.assertIn("BadPart.as:1: unexpected character '`'", report)

    def test_config_empty_value_is_not_true(self):
        # --config NAME= (port.py's form of a port.json value of "") is the empty text, false in a CONFIG::
        # block; NAME alone stays true (audit CODE_REVIEW_TOOLS_B 2026-12-08, as2c.py:186-188)
        with tempfile.TemporaryDirectory() as folder:
            src = Path(folder) / "src"
            out = Path(folder) / "gen"
            src.mkdir()
            (src / "Cfg.as").write_text(
                "package {\n"
                "  public class Cfg {\n"
                "    public static function e():int { CONFIG::e { return 1; } return 2; }\n"
                "    public static function t():int { CONFIG::t { return 1; } return 2; }\n"
                "  }\n"
                "}\n",
                encoding="utf-8",
            )
            res = subprocess.run(
                [sys.executable, str(AS2C / "as2c.py"), "--src", str(src), "--out", str(out),
                 "--engine", str(ROOT), "--config", "e=", "--config", "t"],
                capture_output=True, text=True,
            )
            self.assertEqual(res.returncode, 0, res.stderr + "\n" + res.stdout)
            c = (out / "Cfg.c").read_text(encoding="utf-8")
            first = {name: re.search(r"return [^;]*;", c[c.index("Cfg_%s(void)" % name):]).group(0) for name in "et"}
            self.assertEqual(first, {"e": "return 2;", "t": "return 1;"})

    def test_roots_with_no_known_class_fail(self):
        # a misspelt --roots name linked nothing: the output came out nearly empty and as2c exited 0
        # (audit CODE_REVIEW_TOOLS_B 2026-12-08, as2c.py:235-241). An unknown name beside a known one is
        # reported and left out.
        with tempfile.TemporaryDirectory() as folder:
            src = Path(folder) / "src"
            src.mkdir()
            (src / "Main.as").write_text(
                "package {\n"
                "  public class Main { public static function run():void { trace(1); } }\n"
                "}\n",
                encoding="utf-8",
            )

            def run(*roots):
                return subprocess.run(
                    [sys.executable, str(AS2C / "as2c.py"), "--src", str(src), "--out", str(Path(folder) / "gen"),
                     "--engine", str(ROOT), "--roots", *roots],
                    capture_output=True, text=True,
                )
            res = run("Mian")
            self.assertNotEqual(res.returncode, 0, res.stdout)
            self.assertIn("--roots: no such class: Mian", res.stderr)
            res = run("Main", "Nope")
            self.assertEqual(res.returncode, 0, res.stderr + "\n" + res.stdout)
            self.assertIn("--roots: no such class, left out: Nope", res.stdout)
            self.assertTrue((Path(folder) / "gen" / "Main.c").exists())

    def test_embed_from_root_reports_no_case_fix_of_another_file(self):
        # [Embed(source="/img/A.png")] is from the source root; it was first looked up in the class's own
        # folder too, and com/game/img/a.png there went into the report as a letter-case fix that was not
        # made (audit CODE_REVIEW_TOOLS_C 2026-12-08, emit_classes.py:22-24)
        with tempfile.TemporaryDirectory() as folder:
            src = Path(folder) / "src"
            out = Path(folder) / "gen"
            (src / "com" / "game" / "img").mkdir(parents=True)
            (src / "img").mkdir()
            (src / "com" / "game" / "img" / "a.png").write_bytes(b"")
            (src / "img" / "A.png").write_bytes(b"")
            (src / "com" / "game" / "X.as").write_text(
                "package com.game {\n"
                "  import flash.utils.ByteArray;\n"
                "  [Embed(source=\"/img/A.png\", mimeType=\"application/octet-stream\")]\n"
                "  public class X extends ByteArray { }\n"
                "}\n",
                encoding="utf-8",
            )
            (src / "Main.as").write_text(
                "package {\n"
                "  import com.game.X;\n"
                "  public class Main { public static function run():void { trace(new X().length); } }\n"
                "}\n",
                encoding="utf-8",
            )
            res = subprocess.run(
                [sys.executable, str(AS2C / "as2c.py"), "--src", str(src), "--out", str(out), "--engine", str(ROOT)],
                capture_output=True, text=True,
            )
            self.assertEqual(res.returncode, 0, res.stderr + "\n" + res.stdout)
            self.assertNotIn("letter case", (out / "gen_report.txt").read_text(encoding="utf-8"))
            self.assertIn('As3Bytes_loadEmbedded((As3Bytes *)self, "img/A.png");', (out / "X.c").read_text(encoding="utf-8"))


    def test_computed_lookup_reports_its_own_line(self):
        # the report's line of a getDefinitionByName(name) call: a block comment above it was counted as one
        # line (audit CODE_REVIEW_TOOLS_B 2026-12-08, as2c.py:128-132)
        sys.path.insert(0, str(AS2C))
        try:
            import as2c
        finally:
            sys.path.remove(str(AS2C))
        from types import SimpleNamespace
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "Finder.as"
            path.write_text(
                "package {\n"
                "  /* one\n"
                "     two\n"
                "     three */\n"
                "  public class Finder {\n"
                "    public function find(name:String):Object { return getDefinitionByName(name); }\n"
                "  }\n"
                "}\n",
                encoding="utf-8",
            )
            self.assertEqual(as2c.computed_class_lookups([SimpleNamespace(path=path)]),
                             ["Finder.as:6: public function find(name:String):Object { return getDefinitionByName(name); }"])


    def test_stray_closing_brace_is_a_parse_error(self):
        # a `}` with no block open at the top of a file: parse_file called block_items again and again,
        # which stopped at it each time, and as2c never ended (audit CODE_REVIEW_TOOLS_B 2026-12-08)
        code = ("import sys; sys.path.insert(0, %r); import parse\n"
                "try:\n"
                "    parse.Parser('package { }\\n}\\n', 'Stray.as').parse_file()\n"
                "except parse.ParseError as e:\n"
                "    print(e)\n") % str(AS2C)
        res = subprocess.run([sys.executable, "-c", code], capture_output=True, text=True, timeout=60)
        self.assertEqual(res.stdout.strip(), "Stray.as:2: unexpected '}'", res.stderr)


    def test_config_constants_outside_functions(self):
        # CONFIG::name before a member or a class, or around several (T_ConfigMembers has the false ones): true keeps them
        source = ("package { CONFIG::a class One { } CONFIG::b class One { }\n"
                  "class C { CONFIG::a { var x:int; CONFIG::b var both:int; } CONFIG::b const X:int = 2; CONFIG::a const X:int = 1; } }")
        code = ("import sys; sys.path.insert(0, %r); import parse, emit_config\n"
                "f = parse.Parser(%r, 't').parse_file(); emit_config.drop_unset(f, {'a': 'true', 'b': 'false'})\n"
                "print([c.name for c in f.classes], [m.name for m in f.classes[1].members], f.classes[1].members[1].init.text)\n"
                ) % (str(AS2C), source)
        res = subprocess.run([sys.executable, "-c", code], capture_output=True, text=True, timeout=60)
        self.assertEqual(res.stdout.strip(), "['One', 'C'] ['x', 'X'] 1", res.stderr)

    def test_this_in_static_code_is_the_class(self):
        # `this` in a static method or a static initializer: mxmlc refuses it (error 1042), but bytecode
        # reconstructed by a decompiler has it (FFDec wrote mx.core.EdgeMetrics's
        # `static const EMPTY:EdgeMetrics = new this(0, 0, 0, 0)`). It became `self`, which a static C
        # function does not have, and the C did not compile (#215). So this is a translator check, not a
        # case in tests/cases, whose expected output has to come from Flash.
        with tempfile.TemporaryDirectory() as folder:
            src = Path(folder) / "src"
            out = Path(folder) / "gen"
            src.mkdir()
            (src / "Edges.as").write_text(
                "package {\n"
                "  public class Edges {\n"
                "    public static const EMPTY:Edges = new this(1, 2);\n"
                "    public var a:int;\n"
                "    public var b:int;\n"
                "    public function Edges(a:int, b:int) { this.a = a; this.b = b; }\n"
                "    public static function make(n:int):Edges { return new this(n, n * 2); }\n"
                "    public static function same():Boolean { return this == Edges; }\n"
                "    public function own():int { return this.a; }\n"
                "  }\n"
                "}\n",
                encoding="utf-8",
            )
            res = subprocess.run(
                [sys.executable, str(AS2C / "as2c.py"),
                 "--src", str(src), "--out", str(out), "--engine", str(ROOT)],
                capture_output=True, text=True,
            )
            self.assertEqual(res.returncode, 0, res.stderr + "\n" + res.stdout)
            c = (out / "Edges.c").read_text(encoding="utf-8")
            body = lambda name: c[c.index(name):c.index("\n}\n", c.index(name))]
            self.assertIn("Edges_EMPTY = Edges_new(1, 2);", body("void Edges_static_init(void)"))
            self.assertIn("return Edges_new(n,", body("Edges *Edges_make(int32_t n)"))
            self.assertIn("&Edges_class == &Edges_class", body("bool Edges_same(void)"))
            for name in ("void Edges_static_init(void)", "Edges *Edges_make(int32_t n)", "bool Edges_same(void)"):
                self.assertNotIn("self", body(name), name)
            self.assertIn("self->a", body("int32_t Edges_own(Edges *self)"))


    def test_callback_object_holding_a_function_pointer(self):
        # a method value given where C takes a callback: e.c is "obj, (void *)Class_m", and obj may itself
        # hold ", (void *)" (a callback in a `new`, as method_call says); split() gave three parts and as2c
        # stopped with a ValueError (audit CODE_REVIEW_TOOLS_C 2026-12-08, emit_calls.py:180)
        sys.path.insert(0, str(AS2C))
        try:
            import emit
            from emit_base import E
        finally:
            sys.path.remove(str(AS2C))
        em = object.__new__(emit.Emitter)
        e = E("A_new(AS3_FN(b, (void *)B_f)), (void *)A_go", "Function", kind="method")
        self.assertEqual(em.callback(e, "fnptr", None), "(void *)A_go")


    def test_only_leaves_out_what_it_does_not_reach(self):
        # --only X as --roots: a file X does not reach that did not parse is listed, not an error for --strict;
        # an engine class (C declarations, NativeText) is no class to translate (audit CODE_REVIEW_TOOLS_B
        # 2026-12-08, as2c.py:251-261)
        with tempfile.TemporaryDirectory() as folder:
            src = Path(folder) / "src"
            out = Path(folder) / "gen"
            src.mkdir()
            (src / "Main.as").write_text(
                "package {\n  public class Main { public static function run():void { trace(1); } }\n}\n",
                encoding="utf-8",
            )
            (src / "Broken.as").write_text("package {\n  public class Broken { function ( }\n}\n", encoding="utf-8")
            base = [sys.executable, str(AS2C / "as2c.py"), "--src", str(src), "--out", str(out), "--engine", str(ROOT)]
            res = subprocess.run(base + ["--only", "Main", "--strict"], capture_output=True, text=True)
            self.assertEqual(res.returncode, 0, res.stderr + "\n" + res.stdout)
            report = (out / "gen_report.txt").read_text(encoding="utf-8")
            self.assertIn("parse errors: 0", report)
            self.assertIn("Broken.as", report.split("classes not linked")[1])
            res = subprocess.run(base + ["--only", "NativeText"], capture_output=True, text=True)
            self.assertEqual(res.returncode, 1, res.stdout)
            self.assertIn("--only: no such class: NativeText", res.stderr)


    def test_missing_src_and_bad_skip_stop_with_a_message(self):
        # a --src that is not there gave an empty port with exit 0; a --skip that is no regular expression
        # stopped with a traceback (audit CODE_REVIEW_TOOLS_B 2026-12-08, as2c.py:201-217)
        with tempfile.TemporaryDirectory() as folder:
            out = Path(folder) / "gen"
            res = subprocess.run(
                [sys.executable, str(AS2C / "as2c.py"), "--src", str(Path(folder) / "nothing"), "--out", str(out),
                 "--engine", str(ROOT)],
                capture_output=True, text=True,
            )
            self.assertEqual(res.returncode, 1, res.stdout)
            self.assertIn("is not a folder", res.stderr)
            src = Path(folder) / "src"
            src.mkdir()
            res = subprocess.run(
                [sys.executable, str(AS2C / "as2c.py"), "--src", str(src), "--out", str(out), "--engine", str(ROOT),
                 "--skip", "("],
                capture_output=True, text=True,
            )
            self.assertEqual(res.returncode, 1, res.stdout)
            self.assertIn("--skip '(' is not a regular expression", res.stderr)
            self.assertNotIn("Traceback", res.stderr)
            res = subprocess.run(
                [sys.executable, str(AS2C / "as2c.py"), "--src", str(src), "--out", str(out), "--engine", str(ROOT),
                 "--lang", str(Path(folder) / "no_lang")],
                capture_output=True, text=True,
            )
            self.assertEqual(res.returncode, 1, res.stdout)
            self.assertIn("--lang", res.stderr)


    def test_flash_api_registry_of_another_shape_is_none(self):
        # flash_api.json that is not {"classes": {...}}: registry() raised TypeError or gave a list, which
        # emit.missing_api's reg.get() could not use (audit CODE_REVIEW_TOOLS_B 2026-12-08, flash_api.py:20-22)
        sys.path.insert(0, str(AS2C))
        try:
            import flash_api
        finally:
            sys.path.remove(str(AS2C))
        saved = flash_api._PATH, flash_api._registry, flash_api._loaded
        try:
            with tempfile.TemporaryDirectory() as folder:
                path = Path(folder) / "flash_api.json"
                flash_api._PATH = path
                for text in ("[]", '"x"', '{"classes": []}', "{not json"):
                    path.write_text(text, encoding="utf-8")
                    flash_api._loaded = False
                    self.assertIsNone(flash_api.registry(), text)
                path.write_text('{"classes": {"Sprite": {"status": "done"}}}', encoding="utf-8")
                flash_api._loaded = False
                self.assertEqual(flash_api.registry(), {"Sprite": {"status": "done"}})
        finally:
            flash_api._PATH, flash_api._registry, flash_api._loaded = saved


    def test_included_text_counts_as_the_include_line(self):
        # the tokens of an `include`d file kept its own lines (from 1) under the including file's name: an
        # error in it named a line of the including file it is not on (audit CODE_REVIEW_TOOLS_B 2026-12-08,
        # parse.py:218-229)
        sys.path.insert(0, str(AS2C))
        try:
            import parse
        finally:
            sys.path.remove(str(AS2C))
        with tempfile.TemporaryDirectory() as folder:
            (Path(folder) / "Part.as").write_text("public var a:int = 1;\npublic var b:int = ;\n", encoding="utf-8")
            outer = Path(folder) / "Outer.as"
            source = "package {\n  public class Outer {\n\n\n    include \"Part.as\"\n  }\n}\n"
            with self.assertRaises(parse.ParseError) as caught:
                parse.Parser(source, str(outer)).parse_file()
            message = str(caught.exception)
            self.assertTrue(message.startswith(str(outer) + ":5: "), message)
            self.assertTrue(message.endswith("(%s:2)" % (Path(folder) / "Part.as")), message)
