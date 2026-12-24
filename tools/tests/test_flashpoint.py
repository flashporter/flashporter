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
    def pack(self, files, command="", data_command="", name=ID + "-1.zip", known=None):
        root = Path(tempfile.mkdtemp())
        (root / "Games").mkdir()
        con = sqlite3.connect(root / "flashpoint.sqlite")
        con.execute("create table game (id, title, launchCommand)")
        con.execute("create table game_data (gameId, path, launchCommand)")
        con.execute("insert into game values (?, 'The Game', ?)", (ID, command))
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

    def test_only_a_movie_that_the_code_names(self):
        self.assertTrue(swf2game.named_in('load("part.swf")', "part.swf"))
        self.assertTrue(swf2game.named_in('u = "http://agi.a.com/x/agi.swf";', "http://agi.a.com/x/AGI.swf"))
        self.assertFalse(swf2game.named_in('u = "apart.swf"', "part.swf"))


if __name__ == "__main__":
    unittest.main()
