#!/usr/bin/env python3
"""Contact sheets of a game's pictures, to LOOK for words drawn in them (guide 7.4: "PRESS X", "click to start").

No tool can tell a word in a picture from a drawing; a person (or an agent with an image viewer) has to look. This puts
every picture of the game's sources once (the same bytes in two folders count once) on a few large sheets, each with its
file name, on grey so that white and transparent can be told apart:

    python tools/pictures/picture_sheets.py ../<game> [--out DIR] [--cols 6] [--rows 6]

It reads <game>/original_swf, <game>/original and <game>/port/assets (png, jpg, gif) and writes DIR/sheet_00.png ... (default
<game>/build/picture_sheets). A picture with words in it is then copied, the words changed, to
port/lang/pictures/<code>/<its path under assets/> (guide 7.4).
"""
import argparse
import hashlib
import sys
from pathlib import Path

from PIL import Image, ImageDraw

SOURCES = ("original_swf", "original", "port/assets")
SUFFIXES = (".png", ".jpg", ".jpeg", ".gif")
CELL_W, CELL_H = 260, 200
INSET = (2, 14)  # where a picture begins in its cell: the name is above it


def game_pictures(game):
    """[(path, image)] of every picture of the game's sources, each content once; pictures under 16 x 6 are left out"""
    seen, out = set(), []
    for sub in SOURCES:
        d = game / sub
        if not d.is_dir():
            continue
        for p in sorted(d.rglob("*")):
            if p.suffix.lower() not in SUFFIXES or not p.is_file():
                continue
            digest = hashlib.md5(p.read_bytes()).hexdigest()
            if digest in seen:
                continue
            seen.add(digest)
            try:
                im = Image.open(p)
                im.load()
            except OSError:
                continue
            if im.width < 16 or im.height < 6:
                continue
            out.append((p, im))
    return out


def fitted(size, cell):
    """how much larger a picture of this size is on a sheet: small ones up to 4 times, whole pixels; large ones smaller, to fit the cell"""
    scale = min((cell[0] - 4) / size[0], (cell[1] - 16) / size[1], 4)
    return int(scale) if scale >= 1 else scale


def write_sheets(pictures, out, cols=6, rows=6, cell=(CELL_W, CELL_H)):
    """the pictures on sheets of cols x rows cells; returns the sheet files"""
    out.mkdir(parents=True, exist_ok=True)
    per = cols * rows
    files = []
    for start in range(0, len(pictures), per):
        sheet = Image.new("RGB", (cols * cell[0], rows * cell[1]), (255, 0, 255))
        draw = ImageDraw.Draw(sheet)
        for i, (p, im) in enumerate(pictures[start:start + per]):
            x, y = (i % cols) * cell[0], (i // cols) * cell[1]
            im = im.convert("RGBA")
            im = Image.alpha_composite(Image.new("RGBA", im.size, (128, 128, 128, 255)), im)
            scale = fitted(im.size, cell)
            im = im.resize((max(1, int(im.width * scale)), max(1, int(im.height * scale))), Image.NEAREST)
            sheet.paste(im.convert("RGB"), (x + INSET[0], y + INSET[1]))
            draw.rectangle((x, y, x + cell[0] - 1, y + 12), fill=(0, 0, 0))
            draw.text((x + 2, y), p.name[:40], fill=(255, 255, 0))
        path = out / ("sheet_%02d.png" % (start // per))
        sheet.save(path)
        files.append(path)
    return files


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("game", help="the game folder (../<name>)")
    ap.add_argument("--out", help="where the sheets go (default <game>/build/picture_sheets)")
    ap.add_argument("--cols", type=int, default=6)
    ap.add_argument("--rows", type=int, default=6)
    a = ap.parse_args(argv)
    game = Path(a.game).resolve()
    out = Path(a.out) if a.out else game / "build" / "picture_sheets"
    for old in out.glob("sheet_*.png") if out.is_dir() else ():
        old.unlink()  # the last run's: fewer pictures now must not leave an old sheet behind
    pictures = game_pictures(game)
    files = write_sheets(pictures, out, a.cols, a.rows)
    print("%d pictures on %d sheets in %s" % (len(pictures), len(files), out))
    return 0


if __name__ == "__main__":
    sys.exit(main())
