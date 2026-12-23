"""tools/swftimeline/symbols.py: the class table a game with a timeline gets (flash.display.SwfSymbols)."""
import struct
import sys
import tempfile
import unittest
from pathlib import Path

TOOLS = Path(__file__).resolve().parents[1]
for folder in ("swfdraw", "swftimeline"):
    sys.path.insert(0, str(TOOLS / folder))
import symbols  # noqa: E402
import test_draw as fx  # noqa: E402


class TestSwfSymbols(unittest.TestCase):
    def make(self, links, sources):
        movie = [fx.sprite(2, [fx.show_frame()]), fx.sprite(3, [fx.show_frame()]), fx.symbol_class(links),
                 fx.show_frame()]
        with tempfile.TemporaryDirectory() as tmp:
            swf = Path(tmp) / "a.swf"
            swf.write_bytes(fx.swf(movie))
            for name, text in sources.items():
                (Path(tmp) / name).write_text(text, encoding="utf-8")
            return symbols.source(swf, tmp)

    def test_a_subclass_is_asked_before_its_parent(self):
        text = self.make([(2, "ui.Base"), (3, "ui.Child"), (0, "Main")],
                         {"Child.as": "package ui { public class Child extends Base {} }"})
        self.assertLess(text.index("o is §ui§.§Child§) return 3;"), text.index("o is §ui§.§Base§) return 2;"))
        self.assertLess(text.index("return 2;"), text.index("o is §Main§) return 0;"))
        self.assertIn("case 3: return new §ui§.§Child§();", text)
        self.assertNotIn("case 0:", text)  # the program makes the document class itself
        self.assertIn("import §ui§.§Base§;", text)
        # 2026-12-19: a timeline-placed symbol's constructor has its parent (DisplayObject.adoptingParent:
        # SwfTimeline.create asks symbolClass for the class before it makes the object)
        self.assertIn("SwfTimeline.symbolClass = classOf;", text)
        self.assertIn("case 3: return §ui§.§Child§;", text)
        self.assertIn("case 2: return §ui§.§Base§;", text)
        self.assertNotIn("case 0: return", text)

    def test_every_class_of_the_swf_is_linked(self):
        # a sound's class is named only by a string (getDefinitionByName): the Flash compiler had it in the SWF
        text = self.make([(9, "thud1"), (0, "Main")], {"thud1.as": "package { public class thud1 extends Sound {} }"})
        self.assertIn("[§thud1§]", text)
        self.assertNotIn("is §thud1§", text)

    def test_the_table_is_walked_once_for_a_class(self):
        text = self.make([(2, "Base"), (0, "Main")], {})
        asked = text[text.index("function idOf("):text.index("function find(")]
        self.assertIn("_ids[made]", asked)
        self.assertNotIn("o is ", asked)

    def test_many_classes_are_asked_in_pieces(self):
        # 900 questions in one function took a C compiler 20 s (Relic of War)
        links = [(k, "C%d" % k) for k in range(2, 160)] + [(0, "Main")]
        with tempfile.TemporaryDirectory() as tmp:
            swf = Path(tmp) / "a.swf"
            swf.write_bytes(fx.swf([fx.sprite(k, [fx.show_frame()]) for k in range(2, 160)] + [fx.symbol_class(links), fx.show_frame()]))
            text = symbols.source(swf, tmp)
        self.assertEqual(text.count("(o is "), 159)
        self.assertLess(max(part.count("(o is ") for part in text.split("function ")), 61)
        self.assertLess(text.index("id = find0(o);"), text.index("id = find2(o);"))

    def test_embedded_movies(self):
        # an embedded SWF's classes join the table, its document too; a class the game has already stays the game's
        with tempfile.TemporaryDirectory() as tmp:
            game, child = Path(tmp) / "game.swf", Path(tmp) / "child.bin"
            game.write_bytes(fx.swf([fx.sprite(2, [fx.show_frame()]), fx.symbol_class([(2, "Hero"), (0, "Main")]), fx.show_frame()]))
            child.write_bytes(fx.swf([fx.sprite(2, [fx.show_frame()]), fx.sprite(3, [fx.show_frame()]),
                                      fx.symbol_class([(2, "Hero"), (3, "Orc"), (0, "ChildMain")]), fx.show_frame()]))
            for folder in ("a", "b"):
                (Path(tmp) / folder).mkdir()
            text = symbols.source(game, Path(tmp) / "a", more=[(child, 10, Path(tmp) / "b")])
        self.assertIn("Loader.swfCreate = SwfTimeline.create;", text)
        self.assertIn("case 13: return new §Orc§();", text)
        self.assertIn("case 10: return new §ChildMain§();", text)
        self.assertIn("case 2: return new §Hero§();", text)
        self.assertNotIn("case 12:", text)
        self.assertNotIn("case 0:", text)

    def test_no_linked_class_no_table(self):
        self.assertIsNone(self.make([], {}))


class TestMovieHooks(unittest.TestCase):
    """a SWF the game loads (port.json "translated": {"movies"}): its wrapper class hooks its own timeline in, with
    its ids moved by the movie's part (symbols.movie_hooks, SwfTimeline.addMovie)"""

    def hooks(self, links, sources, movie=2):
        tags = [fx.sprite(2, [fx.show_frame()]), fx.sprite(3, [fx.show_frame()])]
        tags += [fx.symbol_class(links)] if links else []
        with tempfile.TemporaryDirectory() as tmp:
            swf = Path(tmp) / "child.swf"
            swf.write_bytes(fx.swf(tags + [fx.show_frame()]))
            for name, text in sources.items():
                (Path(tmp) / name).write_text(text, encoding="utf-8")
            imports, body = symbols.movie_hooks(swf, tmp, "Child", movie, "_swf/movies/x/")
        return "\n".join(imports), "\n".join(body)

    def test_ids_are_the_movies_own(self):
        imports, body = self.hooks([(2, "ui.Base"), (3, "ui.Child"), (0, "Child")],
                                   {"Child.as": "package ui { public class Child extends Base {} }"})
        self.assertIn('SwfTimeline.addMovie(2, "_swf/movies/x/", swfIdOf, swfCreate);', body)
        self.assertLess(body.index("o is §ui§.§Child§) return 131075;"), body.index("o is §ui§.§Base§) return 131074;"))
        self.assertIn("o is §Child§) return 131072;", body)
        self.assertIn("case 131074: return new §ui§.§Base§();", body)
        self.assertNotIn("case 131072:", body)  # Loader makes the wrapper itself
        self.assertIn("import §ui§.§Base§;", imports)
        self.assertIn("import flash.display.SwfTimeline;", imports)

    def test_no_document_class_in_the_table_is_the_document_class(self):
        # Flash plays the root timeline for the document object
        _imports, body = self.hooks([(2, "Base")], {})
        self.assertIn("o is §Child§) return 131072;", body)
        _imports, body = self.hooks([], {})
        self.assertIn("o is §Child§) return 131072;", body)


class TestRootClass(unittest.TestCase):
    """a SWF that links no class to character 0: its root timeline is a plain MovieClip (symbols.root_source)"""

    def write(self, tags, links, root=True, entries=()):
        with tempfile.TemporaryDirectory() as tmp:
            swf = Path(tmp) / "a.swf"
            swf.write_bytes(fx.swf(tags + ([fx.symbol_class(links)] if links else []) + [fx.show_frame()],
                                   width=4000, height=3000))
            out = Path(tmp) / "out"
            folder = symbols.write(swf, tmp, out, root, entries)
            root_file = out / (symbols.ROOT_CLASS + ".as")
            return (folder is not None,
                    root_file.read_text(encoding="utf-8") if root_file.exists() else None,
                    (out / "flash/display/SwfSymbols.as").read_text(encoding="utf-8") if folder else None)

    def test_the_root_gets_a_document_class_from_the_header(self):
        made, root, table = self.write([fx.tag(9, bytes((0x12, 0x34, 0x56)))], [])
        self.assertTrue(made)
        self.assertIn('[SWF(width="200", height="150", backgroundColor="#123456", frameRate="12")]', root)
        self.assertIn("public class SwfRoot extends MovieClip", root)
        self.assertIn("o is §SwfRoot§) return 0;", table)
        self.assertNotIn("case 0:", table)

    def test_no_background_colour_is_white(self):
        _made, root, _table = self.write([], [])
        self.assertIn('backgroundColor="#FFFFFF"', root)

    def test_a_linked_document_class_is_kept(self):
        _made, root, table = self.write([], [(0, "Main")])
        self.assertIsNone(root)
        self.assertIn("o is §Main§) return 0;", table)
        self.assertNotIn("SwfRoot", table)

    def test_the_entry_scripts_run_first(self):
        _made, root, _table = self.write([], [], entries=["probe_script", "a.b.Other_script"])
        self.assertIn("import a.b.Other_script;", root)
        self.assertLess(root.index("super();"), root.index("probe_script.run();"))
        self.assertLess(root.index("probe_script.run();"), root.index("Other_script.run();"))

    def test_only_when_the_sources_have_no_document_class(self):
        made, root, _table = self.write([], [], root=False)
        self.assertFalse(made)
        self.assertIsNone(root)


if __name__ == "__main__":
    unittest.main()
