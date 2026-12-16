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
