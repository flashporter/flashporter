"""tools/as2c/tests/pick_tests.py: the tests a change needs"""
import pathlib
import sys
import tempfile
import unittest
from unittest import mock

ENGINE = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ENGINE / "tools" / "as2c" / "tests"))
import pick_tests as pt  # noqa: E402

CODE = """#define ROOM(n) \\
	((n) + 4)
static int depth_of(int a)
{
	if (a) {
		return 1;
	}

	return ROOM(a);
}

static const int table[] = {
	1, 2,
};
int List_find(void *l)
{
	return depth_of(1);
}
void Sound_play(void) { }
"""


class Pieces(unittest.TestCase):
    def test_names(self):
        found = [n for names, _ in pt.pieces(CODE) for n in names]
        for name in ("ROOM", "depth_of", "table", "List_find", "Sound_play"):
            self.assertIn(name, found)

    def test_a_function_is_one_piece(self):
        with_line = [t for n, t in pt.pieces(CODE) if "depth_of" in n]
        self.assertIn("return ROOM(a);", with_line[0])


class Pick(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.TemporaryDirectory()
        root = pathlib.Path(self.dir.name)
        for d in ("as3", "flash", "platform", "gen", "tools/as2c/tests/cases"):
            (root / d).mkdir(parents=True)
        (root / "as3" / "a.c").write_text(CODE)
        (root / "tools" / "port_override.py").write_text("x = 1\n")
        (root / "tools/as2c/tests/cases/T_Sound.as").write_text("class T_Sound {}\n")
        (root / "gen" / "T_List.c").write_text("void T_List_run(void) { List_find(0); }\n")
        (root / "gen" / "T_Sound.c").write_text("void T_Sound_run(void) { Sound_play(); }\n")
        self.root = root
        self.patches = [mock.patch.object(pt, "ENGINE", root), mock.patch.object(pt, "KEPT", root / "out" / "kept.json")]
        for p in self.patches:
            p.start()

    def tearDown(self):
        for p in self.patches:
            p.stop()
        self.dir.cleanup()

    def pick(self):
        return pt.pick(self.root / "gen", ["T_List", "T_Sound"])

    def test_nothing_to_compare_with(self):
        self.assertIsNone(self.pick())

    def test_changes(self):
        pt.keep(self.root / "gen")
        self.assertEqual(self.pick(), ([], [], []))
        # a function that a case reaches through another one
        (self.root / "as3" / "a.c").write_text(CODE.replace("return 1;", "return 2;"))
        wanted, groups, _ = self.pick()
        self.assertEqual(wanted, ["T_List"])
        self.assertIn("pool", groups)
        (self.root / "as3" / "a.c").write_text(CODE)
        # the translator writes one case differently
        (self.root / "gen" / "T_Sound.c").write_text("void T_Sound_run(void) { Sound_play(); Sound_play(); }\n")
        self.assertEqual(self.pick()[:2], (["T_Sound"], []))
        pt.keep(self.root / "gen")
        # a case's own file; a tool
        (self.root / "tools/as2c/tests/cases/T_Sound.as").write_text("class T_Sound { }\n")
        (self.root / "tools" / "port_override.py").write_text("x = 2\n")
        self.assertEqual(self.pick()[:2], (["T_Sound"], ["override", "tools"]))


class ChosenGroupsRun(unittest.TestCase):
    """2026-12-24: --changed named the groups it chose (pool, headers, api) and ran none of them: they were looked for in the command line"""

    def test_every_group_is_looked_for_in_what_was_chosen(self):
        text = pathlib.Path(pt.__file__).with_name("run_tests.py").read_text(encoding="utf-8")
        for group in ("pool", "headers", "api", "standalone", "roots", "tools", "only"):
            self.assertIn('(not wanted or "%s" in wanted)' % group, text)
        self.assertNotIn("in args)):", text)


if __name__ == "__main__":
    unittest.main()
