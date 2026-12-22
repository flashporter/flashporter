"""Tests of export_as3's helpers: file and package names, the files it writes, the class query,
import lines, short names and the package wrapper (2026-12-17). The expected values are what the code
does today: they pin the FFDec file layout these helpers make.

    python tools/as3export/test_export_as3_helpers.py
"""
import sys
import tempfile
import unittest
from pathlib import Path
from types import SimpleNamespace

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))

import export_as3  # noqa: E402


def names(*references):
    return SimpleNamespace(references=list(references))


class BlockPartsTest(unittest.TestCase):
    def test_slash_and_empty_names(self):
        self.assertEqual(export_as3.block_parts("starling/core/Starling"), ("starling.core", "Starling"))
        self.assertEqual(export_as3.block_parts("starling/core/"), ("starling.core", ""))
        self.assertEqual(export_as3.block_parts("Solo"), ("", "Solo"))
        self.assertEqual(export_as3.block_parts(""), ("", "script"))


class SafeNameTest(unittest.TestCase):
    def test_sanitizes_and_falls_back(self):
        self.assertEqual(export_as3.safe_name("Hello  World/again"), "Hello_World_again")
        self.assertEqual(export_as3.safe_name("a.b-c$d"), "a.b-c$d")
        self.assertEqual(export_as3.safe_name("_x."), "_x")   # its own underscore (Microputt _-0h)
        self.assertEqual(export_as3.safe_name("..."), "script")
        self.assertEqual(export_as3.safe_name(""), "script")


class ParamNameTest(unittest.TestCase):
    def test_invalid_debug_names_fall_back_to_paramN(self):
        # 2026-12-19: Doodle God's Flex debug names in method_info (and debug opcodes) can be qualified
        # strings such as "flash.display:InteractiveObject:Event" or source paths; AS3 cannot parse them
        strings = {1: "flash.display:InteractiveObject:Event", 2: "/Users/mesh/src/a.as", 3: "event",
                   4: "class", 5: "param7"}
        abc = SimpleNamespace(string=lambda i: strings.get(i, ""))
        m = SimpleNamespace(param_names=[1, 2, 3, 4, 5])
        self.assertEqual([export_as3.param_name(abc, m, k) for k in range(5)],
                         ["param1", "param2", "event", "param4", "param7"])

    def test_signature_uses_the_debug_opcode_names_of_parameters(self):
        # Flex writes "args" for every parameter in method_info and their real names in the debug opcodes
        # (MochiScores.submit: score, name, callbackObj, callbackMethod; the body uses those names)
        import unittest.mock as mock
        abc = SimpleNamespace(string=lambda i: "args")
        names = SimpleNamespace(type=lambda i: "Object")
        m = SimpleNamespace(param_count=2, param_types=[1, 2], optional=[], flags=0, param_names=[1, 2])
        with mock.patch.object(export_as3, "local_names", return_value=["this", "score", "name"]):
            self.assertEqual(export_as3.param_list(abc, names, m), "score:Object, name:Object")

    def test_repeated_method_info_param_names_take_the_debug_names(self):
        # Flex repeats one valid identifier for every parameter (Doodle God's Tween classes:
        # SimpleTimeline.renderTime(timeline, timeline, timeline) => duplicate C parameters); the debug
        # opcodes name the registers: time, suppressEvents, force
        import types
        import unittest.mock as mock
        strings = {1: "timeline", 2: "time", 3: "suppressEvents", 4: "force"}
        abc = SimpleNamespace(string=lambda i: strings.get(i, ""))
        m = SimpleNamespace(param_count=3, param_names=[1, 1, 1], body=0, flags=0)
        body = SimpleNamespace(code=b"", local_count=4)
        abc.bodies = [body]
        ins = lambda idx, reg: types.SimpleNamespace(name="debug", operands=[(0, 1), (0, idx), (0, reg), (0, 0)])
        with mock.patch.object(export_as3, "disassemble", return_value=([ins(2, 0), ins(3, 1), ins(4, 2)], [])):
            self.assertEqual(export_as3.local_names(abc, m), ["this", "time", "suppressEvents", "force"])

    def test_repeated_closure_param_names_take_the_debug_names(self):
        # a nested function too (Doodle God Document's closure: method_info says indexOf, indexOf; the debug
        # opcodes name the registers i and s, and the body uses i / s)
        import types
        import unittest.mock as mock
        import body as body_mod
        strings = {1: "indexOf", 2: "i", 3: "s"}
        abc = types.SimpleNamespace(string=lambda i: strings.get(i, ""),
                                    bodies=[types.SimpleNamespace(code=b"", local_count=3)])
        m = types.SimpleNamespace(param_count=2, param_names=[1, 1], body=0, flags=0)
        ins = lambda idx, reg: types.SimpleNamespace(name="debug", operands=[(0, 1), (0, idx), (0, reg), (0, 0)])
        with mock.patch.object(body_mod, "disassemble", return_value=([ins(2, 0), ins(3, 1)], [])):
            self.assertEqual(body_mod.param_names_of(abc, m), ["i", "s"])


class WriteFileTest(unittest.TestCase):
    def test_nested_package_writes_folders_and_text(self):
        with tempfile.TemporaryDirectory() as tmp:
            outdir, used = Path(tmp), set()
            path = export_as3.write_file(outdir, "com.example", "Thing", "class Thing {}", used)
            self.assertEqual(path, outdir / "com" / "example" / "Thing.as")
            self.assertEqual(path.read_text(encoding="utf-8"), "class Thing {}")
            self.assertEqual(used, {path})

    def test_sanitizes_package_parts_and_file_name(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = export_as3.write_file(Path(tmp), "com.ex ample", "My Class", "x", set())
            self.assertEqual(path, Path(tmp) / "com" / "ex_ample" / "My_Class.as")

    def test_duplicate_names_use_used_set_for_2_and_3(self):
        with tempfile.TemporaryDirectory() as tmp:
            outdir, used = Path(tmp), set()
            paths = [export_as3.write_file(outdir, "pkg", "Thing", str(n), used) for n in (1, 2, 3)]
            self.assertEqual([p.name for p in paths], ["Thing.as", "Thing_2.as", "Thing_3.as"])
            self.assertEqual(paths[1].read_text(encoding="utf-8"), "2")
            self.assertEqual(len(used), 3)


class ClassMatchesTest(unittest.TestCase):
    def test_all_query_forms(self):
        for query in ("", "Starling", "starling.core.Starling", "starling.core::Starling", "Starling.as", " Starling "):
            self.assertTrue(export_as3.class_matches(query, "starling.core", "Starling"), query)
        self.assertTrue(export_as3.class_matches("Solo.as", "", "Solo"))

    def test_other_names_do_not_match(self):
        self.assertFalse(export_as3.class_matches("Other", "starling.core", "Starling"))
        self.assertFalse(export_as3.class_matches("pkg::Solo", "", "Solo"))


class ImportLinesTest(unittest.TestCase):
    def test_groups_excludes_own_package_and_comments_clashes(self):
        refs = names(
            "starling.core.Starling", "flash.display.Sprite", "flash.display.Sprite",
            "flash.events.Event", "a.Thing", "b.Thing", "Thing", "flash.Vector<Thing>",
        )
        self.assertEqual(
            export_as3.import_lines(refs, "starling.core"),
            [
                "import flash.events.Event;",
                "import flash.display.Sprite;",
                "// not imported (name clash): a.Thing, b.Thing",
            ],
        )


class ShortNamesTest(unittest.TestCase):
    def test_duplicate_member_and_own_class_exclusions(self):
        refs = names(
            "flash.display.Sprite", "flash.events.Event", "a.Thing", "b.Thing",
            "other.pkg.Starling", "starling.core.Helper",
        )
        self.assertEqual(
            export_as3.short_names(refs, "starling.core", "starling.core.Starling", {"Event"}),
            {"flash.display.Sprite": "Sprite", "starling.core.Helper": "Helper"},
        )


class ShortenTest(unittest.TestCase):
    def test_skips_imports_package_comments_and_strings(self):
        text = "\n".join([
            "package com.example",
            "{",
            "import flash.display.Sprite;",
            "    // flash.display.Sprite",
            "    var plain:Sprite = flash.display.Sprite;",
            '    var lookup = getDefinitionByName("flash.display.Sprite");',
            "    var container:flash.display.SpriteContainer = null;",
            "}",
        ])
        table = {"flash.display.Sprite": "Sprite", "flash.display.SpriteContainer": "SpriteContainer"}
        self.assertEqual(
            export_as3.shorten(text, table),
            "\n".join([
                "package com.example",
                "{",
                "import flash.display.Sprite;",
                "    // flash.display.Sprite",
                "    var plain:Sprite = Sprite;",
                '    var lookup = getDefinitionByName("flash.display.Sprite");',
                "    var container:SpriteContainer = null;",
                "}",
            ]),
        )

    def test_longest_reference_is_replaced_first(self):
        self.assertEqual(export_as3.shorten("x = a.B.C;", {"a.B": "B", "a.B.C": "C"}), "x = C;")


class OutsidePackageTest(unittest.TestCase):
    def test_dedents_and_removes_public(self):
        text = "\n".join([
            "package com.example",
            "{",
            "    import flash.display.Sprite;",
            "",
            "    public class Thing extends Base",
            "    {",
            "        public function Thing()",
            "        {",
            "            super();",
            "        }",
            "    }",
            "}",
        ])
        self.assertEqual(
            export_as3.outside_package(text),
            "\n".join([
                "import flash.display.Sprite;",
                "",
                "class Thing extends Base",
                "{",
                "    public function Thing()",
                "    {",
                "        super();",
                "    }",
                "}",
            ]) + "\n",
        )


class IsPrivateNameTest(unittest.TestCase):
    def abc(self, multiname_kind, namespace_kind, ns=0):
        return SimpleNamespace(pool=SimpleNamespace(
            multinames=[SimpleNamespace(kind=multiname_kind, ns=ns)],
            namespaces=[SimpleNamespace(kind=namespace_kind)],
        ))

    def test_private_namespace_multinames(self):
        self.assertTrue(export_as3.is_private_name(self.abc(0x07, 0x05), 0))
        self.assertTrue(export_as3.is_private_name(self.abc(0x0D, 0x05), 0))

    def test_non_private_or_other_kinds(self):
        self.assertFalse(export_as3.is_private_name(self.abc(0x07, 0x16), 0))
        self.assertFalse(export_as3.is_private_name(self.abc(0x09, 0x05), 0))

    def test_out_of_range_indices(self):
        abc = self.abc(0x07, 0x05, ns=5)
        self.assertFalse(export_as3.is_private_name(abc, -1))
        self.assertFalse(export_as3.is_private_name(abc, 1))
        self.assertFalse(export_as3.is_private_name(abc, 0))


if __name__ == "__main__":
    unittest.main()
