"""Regression tests for as2c exact GC codegen, AST walking, and port_override merging."""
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
