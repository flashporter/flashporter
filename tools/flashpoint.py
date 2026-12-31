"""A Flashpoint content zip (Data/Games/*.zip): which of its SWFs is the game, the address it was published at, and what the game loads
beside itself. A game that asks where it runs, or waits for a file of its site, gets both answers before it is played once.

    p = read("....zip")     p.title  p.url  p.main (its name in the zip)  p.movies {address: name}  p.files {path beside the SWF: name}
                            p.elsewhere [names on other sites]
    python tools/flashpoint.py THE.zip ...

The zip holds copies of other sites and hacked ones too, so the largest SWF is not always the game: Flashpoint's own launch command
says which (Data/flashpoint.sqlite, next to Data/Games). Without the database: the largest.
"""
import re
import sqlite3
import sys
import zipfile
from dataclasses import dataclass, field
from pathlib import Path
from urllib.parse import unquote, urlsplit

ROOT = "content/"
NO_SITE = ("localflash",)  # Flashpoint's own host for a file whose address is not known
NOT_LOADED = (".html", ".htm", ".js", ".css", ".php", ".aspx", ".ico", ".ds_store", ".htaccess", "crossdomain.xml")


@dataclass
class Pack:
    title: str = ""
    film: bool = False  # in Flashpoint's library of animations ("theatre")
    main: str = None
    url: str = None
    movies: dict = field(default_factory=dict)
    files: dict = field(default_factory=dict)
    elsewhere: list = field(default_factory=list)


def launch(path):
    """-> (title, launch command, library) from Flashpoint's database, ("", "", "") without it"""
    db = Path(path).resolve().parents[1] / "flashpoint.sqlite"
    if not db.is_file():
        return "", "", ""
    con = sqlite3.connect("file:%s?mode=ro" % db.as_posix().replace("?", "%3f").replace("#", "%23"), uri=True)
    try:
        row = con.execute("select g.title, d.launchCommand, g.launchCommand, g.library from game_data d join game g on g.id = d.gameId "
                          "where d.path like ? limit 1", ("%" + Path(path).name,)).fetchone()
        if row is None:  # an older or newer zip of the game: its name begins with the game's id
            row = con.execute("select title, launchCommand, (select launchCommand from game_data where gameId = game.id and "
                              "launchCommand <> '' limit 1), library from game where id = ?", (Path(path).name[:36],)).fetchone()
    except sqlite3.Error:
        return "", "", ""
    finally:
        con.close()
    return (row[0] or "", row[1] or row[2] or "", row[3] or "") if row else ("", "", "")


def address(name):
    """a file's address from its place in the zip: [<id>/]content/<host>/<path>"""
    at = name.find(ROOT)
    return "http://" + name[at + len(ROOT):] if at >= 0 else None


def plain(url):
    """an address without its scheme and what follows '?', to compare two"""
    s = urlsplit(url if "://" in url else "http://" + url)
    return (s.netloc + unquote(s.path)).lower()


def read(path):
    title, command, library = launch(path)
    p = Pack(title=title, film=library == "theatre")
    with zipfile.ZipFile(path) as z:
        size = {i.filename: i.file_size for i in z.infolist() if not i.is_dir() and address(i.filename)}
        movies = {n for n in size if n.lower().endswith(".swf")}
        if not movies:
            return p
        by = {plain(address(n)): n for n in size}
        words = re.findall(r'"([^"]*)"|(\S+)', command)
        for url in (a or b for a, b in words):
            n = by.get(plain(url))
            if n in movies:
                p.main = n
            elif n is not None:  # a page: the first of the zip's movies that it names
                text = z.read(n).decode("utf-8", errors="replace").lower()
                named = [(text.find(Path(m).name.lower()), m) for m in movies]
                p.main = min(((at, m) for at, m in named if at >= 0), default=(0, None))[1]
            if p.main:
                break
        p.main = p.main or max(movies, key=lambda n: size[n])
    url = address(p.main)
    if urlsplit(url).netloc not in NO_SITE:
        p.url = url
    folder = p.main.rpartition("/")[0] + "/"
    for n in sorted(size):
        if n == p.main or n.lower().endswith(NOT_LOADED):
            continue
        if n.startswith(folder):
            (p.movies if n in movies else p.files)[n[len(folder):]] = n
        elif n in movies:
            p.movies[address(n)] = n
        else:
            p.elsewhere.append(n)
    return p


def main(paths):
    for path in paths:
        p = read(path)
        print("%s\n  game  %s\n  url   %s" % (p.title or Path(path).name, p.main, p.url))
        for what, d in (("movie", p.movies), ("file ", p.files)):
            for k in list(d)[:12]:
                print("  %s %s" % (what, k))
            if len(d) > 12:
                print("  ... %d more" % (len(d) - 12))
        for n in p.elsewhere[:6]:
            print("  other %s" % n)


if __name__ == "__main__":
    main(sys.argv[1:])
