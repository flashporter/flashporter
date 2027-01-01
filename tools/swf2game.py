#!/usr/bin/env python3
"""A game folder from one published SWF, with nothing written by hand.

    python tools/swf2game.py THE.swf|THE.zip ../<name> [--name NAME] [--title TITLE] [--force] [--no-export]

It copies the SWF into <name>/original/ and writes port.json (docs/PORTING_GUIDE.md section 2) for the
kind of movie it is:

  AS3 (a DoABC tag): the code is exported with tools/as3export into original_swf/scripts, which is
      what gets translated; the stage and the timeline come from the SWF (port.json "timeline").
  AS1/AS2 (no DoABC): the movie is played by the AVM1 player (port.json "avm1"), from a small
      document class written into src/Movie.as with the stage size, colour and frame rate of the SWF.

A Flashpoint content zip (tools/flashpoint.py) also gives the title, the address the game was published at (port.json
"url": a game that only runs on its own site) and what it loads: the SWFs its code names ("movies") and the files beside it
(port/files). What the code asks for beyond that is told at the end by the translator (tools/as2c/faults.py), before anything is built.

Then the usual steps build and run it:

    python tools/port.py --game ../<name> gen
    python tools/port.py --game ../<name> assets
    python tools/port.py --game ../<name> host
    python tools/port.py --game ../<name> run

--no-export leaves original_swf/scripts to another exporter (FFDec, AGENTS.md 8.1). Only the folder it is given is
written. An existing port.json is kept unless --force is given.
"""
import argparse
import json
import re
import shutil
import struct
import subprocess
import sys
import zipfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE / "avm1"))
import swf as swf_reader  # noqa: E402
sys.path.insert(1, str(HERE))
import flashpoint  # noqa: E402
sys.path.insert(2, str(HERE / "swfedit"))
import link_imports  # noqa: E402

AVM1_DOCUMENT = "Movie"


def program_name(text):
    """a name port.py can use for the program and its SD folder: lower case letters, digits, '_'"""
    name = re.sub(r"[^a-z0-9]+", "_", text.lower()).strip("_")[:30]
    return name or "movie"


def header(path):
    """-> dict: version, width, height (pixels, at least 1), frameRate, color ('#RRGGBB'), as3 (bool)"""
    data = Path(path).read_bytes()
    if len(data) < 8 or data[1:3] != b"WS" or data[:1] not in (b"F", b"C", b"Z"):
        raise ValueError("%s: not a SWF (no FWS, CWS or ZWS header)" % path)
    body = swf_reader.decompress(data, path)
    w, h, at = swf_reader.read_rect(body, 0)
    rate = struct.unpack_from("<H", body, at)[0] / 256.0
    color, as3 = "#FFFFFF", False
    for t in swf_reader.tag_stream(body[at + 4:]):
        if t.code == 0:
            break
        if t.code == 69 and t.body:  # FileAttributes: bit 3 is ActionScript3
            as3 = as3 or bool(t.body[0] & 0x08)
        elif t.code in (72, 82):  # DoABC, DoABC2
            as3 = True
        elif t.code == 9 and len(t.body) >= 3 and color == "#FFFFFF":  # SetBackgroundColor: the first one
            color = "#%02X%02X%02X" % tuple(t.body[:3])
    # a header RECT with xmax below xmin (hand-made SWFs) gives a negative size: the stage is at least 1 x 1
    return {"version": data[3], "width": max(1, int(round(w))), "height": max(1, int(round(h))),
            "frameRate": rate if rate > 0 else 24, "color": color, "as3": as3}


def avm1_document(head):
    """the AS3 document class an AVM1 movie is played from: the stage of the SWF, its timelines deferred to the
    AVM1 player, and picture(id) for the player's library characters"""
    rate = ("%g" % head["frameRate"])
    return """package {
\timport flash.display.DisplayObject;
\timport flash.display.Sprite;
\timport flash.display.SwfTimeline;

\t// written by tools/swf2game.py: the stage of the SWF; the movie itself is played by the AVM1 player
\t[SWF(width="%d", height="%d", backgroundColor="%s", frameRate="%s")]
\tpublic class %s extends Sprite {
\t\tpublic function %s() { }
\t\tpublic static function picture(id:int):DisplayObject { return SwfTimeline.create(id); }
\t}
}
""" % (head["width"], head["height"], head["color"], rate, AVM1_DOCUMENT, AVM1_DOCUMENT)


def port_json(head, name, title, swf_rel):
    cfg = {"name": name, "title": title, "description": "%s (from %s)" % (title, Path(swf_rel).name),
           "author": "unknown", "timeline": swf_rel}
    if head["as3"]:
        cfg["asset_root"] = "original_swf/scripts"
        cfg["translated"] = {"libraries": [], "embedded": True}  # (the SWFs in its code too: port.py embedded_movies)
    else:
        cfg["asset_root"] = "src"
        cfg["avm1"] = {"source": swf_rel, "player": True}
        cfg["translated"] = {"src": "src", "libraries": []}
    return cfg


def named_in(text, address):
    """does the code name this file? (its whole address, or its name)"""
    name = address.rpartition("/")[2].lower()
    return ("/" in address and address.lower() in text) or '"%s' % name in text or "/" + name in text


def made_in(text, address):
    """does the code make this file's name of parts? "cell" + n + ".swf": the letters its name begins with and an end that
    is not a whole name are both there"""
    name = address.rpartition("/")[2].lower()[:-4]
    letters = re.match(r"[a-z_-]*", name)[0]
    return (len(letters) > 1 or name[len(letters):].isdigit()) and '".swf' in text and '"%s"' % letters in re.sub(r'(?<=")[^"a-z_]*/', "", text)


def movies_wanted(code, movies, text_of):
    """the addresses that the code names, or that a movie so found names; text_of(address): that movie's code"""
    found, todo = [], [code]
    while todo:
        text = todo.pop()
        new = [a for a in movies if a not in found and (named_in(text, a) or ("://" not in a and made_in(text, a)))]
        found += new
        todo += [text_of(a) for a in new]
    return [a for a in movies if a in found]


def swf_text(data, name):
    """the texts of an AS2 movie's code, each ended by a quote"""
    try:
        return swf_reader.decompress(data, name).decode("latin-1").replace("\0", '"').lower()
    except ValueError:  # (no SWF, or a damaged one)
        return ""


def linked(z, name):
    """the zip's SWF with the fonts, pictures and sounds it imports from another of the zip's SWFs in it (link_imports.py)"""
    def get(url):
        end = "/" + url.rpartition("/")[2].lower()
        near = [n for n in z.namelist() if n.lower().endswith(end)]
        return z.read(min(near, key=len)) if near else None
    try:
        data, left = link_imports.link(z.read(name), get)
    except (ValueError, IndexError, struct.error):  # (a damaged SWF stays as it is)
        return z.read(name)
    for url, what in left:
        print("swf2game: %s takes %s from %s: not linked" % (name.rpartition("/")[2], what, url), file=sys.stderr)
    return data


def from_zip(path, game, cfg, pack):
    """what the zip knows beside the SWF -> port.json's part, the files in their places"""
    code = ""
    if pack.url:
        cfg["translated"]["url"] = pack.url
    if pack.film:
        cfg["3ds"] = {"film": True}
    if "avm1" in cfg:  # (an AS2 game's texts are in its SWF, each ended by a 0)
        code = swf_text((game / cfg["timeline"]).read_bytes(), cfg["timeline"])
    else:
        code = "\n".join(f.read_text(encoding="utf-8", errors="replace") for f in sorted((game / "original_swf/scripts").rglob("*.as"))).lower()
    movies = {}
    with zipfile.ZipFile(path) as z:
        # (an AS3 movie's code is compressed into its classes: only what the game's own scripts name)
        for address in movies_wanted(code, pack.movies, lambda a: swf_text(z.read(pack.movies[a]), a) if "avm1" in cfg else ""):
            rel = "original/movies/" + re.sub(r"[^\w./-]+", "_", address.partition("://")[2] or address)
            (game / rel).parent.mkdir(parents=True, exist_ok=True)
            (game / rel).write_bytes(linked(z, pack.movies[address]))
            movies[address] = rel
        for rel, name in pack.files.items():
            to = (game / "port/files" / rel).resolve()
            if (game / "port/files").resolve() in to.parents and not to.exists() and (named_in(code, rel) or "avm1" in cfg):
                to.parent.mkdir(parents=True, exist_ok=True)
                to.write_bytes(z.read(name))
    if movies:
        cfg["translated"]["movies"] = movies
    return cfg


def make(swf_path, game, name=None, title=None, force=False, export=True):
    """-> the port.json written. Raises FileExistsError when game/port.json exists and force is False."""
    swf_path, game = Path(swf_path), Path(game)
    pack = None
    if swf_path.suffix.lower() == ".zip":
        if (game / "port.json").exists() and not force:
            raise FileExistsError("%s exists: give --force to write it again" % (game / "port.json"))
        pack, zip_path = flashpoint.read(swf_path), swf_path
        if pack.main is None:
            raise ValueError("%s: no SWF in content/ (not a Flashpoint content zip)" % swf_path)
        title = title or pack.title
        swf_path = game / "original" / re.sub(r"[^\w.-]+", "_", Path(pack.main).name)
        swf_path.parent.mkdir(parents=True, exist_ok=True)
        with zipfile.ZipFile(zip_path) as z:
            swf_path.write_bytes(linked(z, pack.main))
    head = header(swf_path)
    if (game / "port.json").exists() and not force:
        raise FileExistsError("%s exists: give --force to write it again" % (game / "port.json"))
    name = program_name(name or game.resolve().name)
    title = title or game.resolve().name
    (game / "original").mkdir(parents=True, exist_ok=True)
    swf_rel = "original/" + swf_path.name
    if swf_path.resolve() != (game / swf_rel).resolve():
        shutil.copyfile(swf_path, game / swf_rel)
    if head["as3"]:
        if export:
            scripts = game / "original_swf" / "scripts"
            subprocess.run([sys.executable, str(HERE / "as3export" / "export_as3.py"), str(game / swf_rel),
                            str(scripts)], check=True)
    else:
        (game / "src").mkdir(exist_ok=True)
        (game / "src" / (AVM1_DOCUMENT + ".as")).write_text(avm1_document(head), encoding="utf-8")
    cfg = port_json(head, name, title, swf_rel)
    if pack is not None:
        cfg = from_zip(zip_path, game, cfg, pack)
    (game / "port.json").write_text(json.dumps(cfg, indent=2) + "\n", encoding="utf-8")
    return cfg


def main(argv=None):
    p = argparse.ArgumentParser(description="a game folder (port.json and the sources to translate) from one SWF")
    p.add_argument("swf")
    p.add_argument("game", help="the game folder to write, next to flashporter")
    p.add_argument("--name", help="the program's name (default: the folder's name)")
    p.add_argument("--title", help="the title on the HOME menu (default: the folder's name)")
    p.add_argument("--force", action="store_true", help="write port.json again when it exists")
    p.add_argument("--no-export", action="store_true",
                   help="AS3: leave original_swf/scripts alone (for scripts exported with FFDec, AGENTS.md 8.1)")
    a = p.parse_args(argv)
    try:
        cfg = make(a.swf, a.game, a.name, a.title, a.force, export=not a.no_export)
    except (FileExistsError, ValueError) as e:
        print("swf2game: %s" % e, file=sys.stderr)
        return 1
    kind = "AS1/AS2, played by the AVM1 player" if "avm1" in cfg else "AS3, exported with tools/as3export"
    print("%s: %s (%s)" % (a.game, cfg["name"], kind))
    if not a.no_export:
        subprocess.run([sys.executable, str(HERE / "port.py"), "--game", a.game, "faults"], stdin=subprocess.DEVNULL)
    for step in ("gen", "assets", "host", "run"):
        print("  python %s --game %s %s" % (Path(__file__).with_name("port.py"), a.game, step))
    return 0


if __name__ == "__main__":
    sys.exit(main())
