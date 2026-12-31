"""tools/flashpoint.py and tools/swf2game.py with a Flashpoint content zip: the game among the SWFs, its address, what it loads"""
import sqlite3
import sys
import tempfile
import unittest
import zipfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
import flashpoint  # noqa: E402
import swf2game  # noqa: E402
import test_swf2game as fx  # noqa: E402

ID = "12345678-1234-1234-1234-123456789abc"


class FlashpointTest(unittest.TestCase):
    def pack(self, files, command="", data_command="", name=ID + "-1.zip", known=None, library="arcade"):
        root = Path(tempfile.mkdtemp())
        (root / "Games").mkdir()
        con = sqlite3.connect(root / "flashpoint.sqlite")
        con.execute("create table game (id, title, launchCommand, library)")
        con.execute("create table game_data (gameId, path, launchCommand)")
        con.execute("insert into game values (?, 'The Game', ?, ?)", (ID, command, library))
        con.execute("insert into game_data values (?, ?, ?)", (ID, known or name, data_command))
        con.commit()
        con.close()
        path = root / "Games" / name
        with zipfile.ZipFile(path, "w") as z:
            for n, d in files.items():
                z.writestr(n, d)
        return path

    FILES = {"content/www.a.com/games/the.swf": b"1", "content/hacked.com/the_hacked.swf": b"12345", "content/www.a.com/games/data/level.xml": b"<a/>",
             "content/www.a.com/games/part.swf": b"1", "content/www.a.com/crossdomain.xml": b"", "content/x.com/ad.png": b"1"}

    def test_the_launch_command_says_which_not_the_size(self):
        for how in ({"data_command": "http://www.a.com/games/the.swf"}, {"command": "http://www.a.com/games/the.swf?x=1"},
                    {"data_command": "http://www.a.com/games/the.swf", "known": "an_older.zip"}):
            p = flashpoint.read(self.pack(self.FILES, **how))
            self.assertEqual((p.title, p.main, p.url), ("The Game", "content/www.a.com/games/the.swf", "http://www.a.com/games/the.swf"))
        self.assertEqual(p.movies, {"http://hacked.com/the_hacked.swf": "content/hacked.com/the_hacked.swf", "part.swf": "content/www.a.com/games/part.swf"})
        self.assertEqual(p.files, {"data/level.xml": "content/www.a.com/games/data/level.xml"})
        self.assertEqual(p.elsewhere, ["content/x.com/ad.png"])

    def test_an_animation_is_a_film(self):
        self.assertTrue(flashpoint.read(self.pack(self.FILES, library="theatre")).film)
        self.assertFalse(flashpoint.read(self.pack(self.FILES)).film)

    def test_a_page_names_its_movie(self):
        files = dict(self.FILES, **{"content/www.a.com/play.html": b'<embed src="games/THE.swf">'})
        self.assertEqual(flashpoint.read(self.pack(files, "http://www.a.com/play.html")).main, "content/www.a.com/games/the.swf")

    def test_unknown_the_largest_and_no_address(self):
        files = {"content/localflash/a.swf": b"1", "content/localflash/b.swf": b"12"}
        p = flashpoint.read(self.pack(files))
        self.assertEqual((p.main, p.url), ("content/localflash/b.swf", None))
        self.assertIsNone(flashpoint.read(self.pack({"content/a/a.txt": b""})).main)

    def test_a_game_folder_from_a_zip(self):
        movie = fx.movie([fx.tag(9, b"\x00\x80\xff")])
        path = self.pack({"content/www.a.com/games/the.swf": movie, "content/www.a.com/games/data/level.xml": b"<a/>"}, "http://www.a.com/games/the.swf")
        game = path.parent / "the_game"
        cfg = swf2game.make(path, game)
        self.assertEqual((cfg["title"], cfg["translated"]["url"]), ("The Game", "http://www.a.com/games/the.swf"))
        self.assertEqual((game / "original/the.swf").read_bytes(), movie)
        self.assertEqual((game / "port/files/data/level.xml").read_bytes(), b"<a/>")
        with self.assertRaises(FileExistsError):
            swf2game.make(path, game)

    def test_an_as2_game_gets_the_movies_its_code_names(self):
        """(2026-12-24) an AS2 game's code is in its SWF, not in exported scripts: no loaded SWF was ever found"""
        code = b"\x96\x0a\x00\x00part.swf\x00\x00"
        files = {"content/www.a.com/games/the.swf": fx.movie([fx.tag(12, code)]), "content/www.a.com/games/part.swf": fx.movie([]),
                 "content/www.a.com/games/other.swf": fx.movie([])}
        path = self.pack(files, "http://www.a.com/games/the.swf")
        cfg = swf2game.make(path, path.parent / "the_game")
        self.assertEqual(cfg["translated"]["movies"], {"part.swf": "original/movies/part.swf"})

    def test_a_movie_that_a_loaded_movie_names(self):
        """(2026-12-25) Death in Sakkara: the game names its episodes, an episode makes the names of its rooms ("cell" + n + ".swf"), a room
        names one more; the rooms were not found"""
        def says(*words):
            text = b"".join(b"\x00" + w + b"\x00" for w in words)
            return fx.movie([fx.tag(12, b"\x96" + len(text).to_bytes(2, "little") + text + b"\x00")])
        at = "content/www.a.com/games/"
        files = {at + "the.swf": says(b"_ep1/episode1.swf"), at + "_ep1/episode1.swf": says(b"cell", b".swf"), at + "_ep1/cell1.swf": says(b"_ep1/safe.swf"),
                 at + "_ep1/cell3a.swf": says(), at + "_ep1/safe.swf": says(), at + "_ep1/old.swf": says(), at + "unlocked.swf": says()}
        path = self.pack(files, "http://www.a.com/games/the.swf")
        cfg = swf2game.make(path, path.parent / "the_game")
        self.assertEqual(sorted(cfg["translated"]["movies"]), ["_ep1/cell1.swf", "_ep1/cell3a.swf", "_ep1/episode1.swf", "_ep1/safe.swf"])

    def test_an_imported_font_comes_in(self):
        """(2026-12-25) Death in Sakkara's texts are in a font of its shared.swf (ImportAssets); a sprite stays an import"""
        def names(*pairs):
            return len(pairs).to_bytes(2, "little") + b"".join(i.to_bytes(2, "little") + n + b"\x00" for i, n in pairs)
        shared = fx.movie([fx.tag(48, b"\x02\x00the font"), fx.tag(88, b"\x02\x00its name"), fx.tag(48, b"\x03\x00other"), fx.tag(39, b"\x04\x00\x01\x00\x00\x00"),
                           fx.tag(56, names((2, b"Hand"), (4, b"Ball")))])
        main = fx.movie([fx.tag(57, b"shared.swf\x00" + names((65, b"Hand"), (66, b"Ball"), (67, b"None"))), fx.tag(12, b"\x00")])
        path = self.pack({"content/www.a.com/the.swf": main, "content/www.a.com/shared.swf": shared}, "http://www.a.com/the.swf")
        game = path.parent / "the_game"
        swf2game.make(path, game)
        body = swf2game.swf_reader.decompress((game / "original/the.swf").read_bytes(), "the.swf")
        _w, _h, at = swf2game.swf_reader.read_rect(body, 0)
        self.assertEqual([(t.code, t.body) for t in swf2game.swf_reader.tag_stream(body[at + 4:])],
                         [(48, b"\x41\x00the font"), (88, b"\x41\x00its name"), (57, b"shared.swf\x00" + names((66, b"Ball"), (67, b"None"))),
                          (12, b"\x00"), (1, b""), (0, b"")])

    def test_a_name_of_one_letter_and_a_number(self):
        self.assertTrue(swf2game.made_in('"r"+n+".swf"', "r12.swf"))
        self.assertFalse(swf2game.made_in('"r"+n+".swf"', "rest.swf"))

    def test_only_a_movie_that_the_code_names(self):
        self.assertTrue(swf2game.named_in('load("part.swf")', "part.swf"))
        self.assertTrue(swf2game.named_in('u = "http://agi.a.com/x/agi.swf";', "http://agi.a.com/x/AGI.swf"))
        self.assertFalse(swf2game.named_in('u = "apart.swf"', "part.swf"))


if __name__ == "__main__":
    unittest.main()
