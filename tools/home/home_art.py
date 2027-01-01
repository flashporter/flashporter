#!/usr/bin/env python3
"""The HOME menu pictures of a game: home/3ds/icon.png (48x48) and banner.png (256x128), composed from the game's own art.

  python tools/home/home_art.py ../<name> [...]          (or:  port.py --game ../<name> icon)
  python tools/home/home_art.py --sheet out.png ../anodyne ../mode     one picture with the icons and banners of several games

home/3ds/art.json in the game folder says how: {"icon": [layers], "banner": [layers]}, drawn in order. Every place is
in pixels of the picture; "at" is the CENTRE of the thing. Colours are "#rrggbb" or "#rrggbbaa". A layer is one of

  {"fill": "#102030"}  or  {"fill": ["#top", "#bottom"], "box": [x, y, w, h]}     a colour or a vertical gradient
  {"pic": "original/a.png", "crop": [x, y, w, h], "at": [x, y], "scale": 2}       a picture (a file of the game folder)
       or "size": [w, h] in place of "scale"; "flip": true, "rotate": degrees, "color": "#fff" (tints white art),
       "key": "#ff00ff" (this colour is transparent), "smooth": true (painted art; the default keeps pixels hard)
  {"text": "Mode", "at": [x, y], "scale": 3, "color": "#fff" or ["#f00", ...]}    Flixel's pixel font; one colour a letter
  {"rects": [[x, y, w, h, "#color", degrees], ...]}                               plain boxes (degrees may be left out)
  {"map": ["##..", "#..#"], "cell": 8, "at": [x, y], "colors": {"#": "#9acfcf"}}  a small map of boxes

pic, text and rects also take "outline": "#color" and "shadow": "#color" (with "shadow_by": [dx, dy]).
A top-level "frame" is the colour of the banner's edge. The banner's corners are round and transparent.

A top-level "sound" is what the HOME menu plays when the installed game is chosen: {"file": "original/start.mp3", "from": 0.5,
"seconds": 2}: a part of one of the game's own sounds (from: its start, else 0; seconds: 3 at most, else what there is of
3). It is played once. home/3ds/banner.wav is made from it with ffmpeg; without it the menu stays silent.
"""
import argparse
import json
import shutil
import subprocess
import sys
import wave
from pathlib import Path

import numpy as np
from PIL import Image, ImageChops, ImageColor, ImageDraw, ImageFilter, ImageFont

TOOLS = Path(__file__).resolve().parents[1]
FONT = TOOLS / "flixel_src/2.55/org/flixel/data/nokiafc22.ttf"
ICON, BANNER = (48, 48), (256, 128)
KINDS = ("fill", "pic", "text", "rects", "map")
SOUND_RATE, SOUND_MOST = 32728, 3  # the sound processor's rate; the HOME menu plays no longer sound


def rgba(c):
    return ImageColor.getcolor(c, "RGBA")


def stamp(canvas, im, xy, layer, grow=1):
    """im on the canvas with its shadow and its outline below it"""
    pad = 4
    big = Image.new("RGBA", (im.width + 2 * pad, im.height + 2 * pad))
    big.paste(im, (pad, pad))
    x, y = xy[0] - pad, xy[1] - pad
    alpha = big.getchannel("A")
    if layer.get("outline"):
        alpha = alpha.point(lambda v: 255 if v >= 128 else 0)
        for _ in range(grow):
            alpha = alpha.filter(ImageFilter.MaxFilter(3))
    for name, by in (("shadow", layer.get("shadow_by", [2, 2])), ("outline", [0, 0])):
        if layer.get(name):
            r, g, b, a = rgba(layer[name])
            flat = Image.new("RGBA", big.size, (r, g, b, 0))
            flat.putalpha(alpha.point(lambda v, a=a: v * a // 255))
            canvas.alpha_composite(clip(flat, canvas, x + by[0], y + by[1]))
    canvas.alpha_composite(clip(big, canvas, x, y))


def clip(im, canvas, x, y):
    """im moved to x, y on an empty canvas (it may hang over the edges)"""
    out = Image.new("RGBA", canvas.size)
    out.paste(im, (int(x), int(y)))
    return out


def draw_fill(canvas, la, _root):
    x, y, w, h = la.get("box", [0, 0, *canvas.size])
    top, bottom = la["fill"] if isinstance(la["fill"], list) else (la["fill"], la["fill"])
    a, b = rgba(top), rgba(bottom)
    col = Image.new("RGBA", (1, h))
    for i in range(h):
        t = i / max(1, h - 1)
        col.putpixel((0, i), tuple(round(p + (q - p) * t) for p, q in zip(a, b)))
    canvas.alpha_composite(clip(col.resize((w, h)), canvas, x, y))


def draw_pic(canvas, la, root):
    im = Image.open(root / la["pic"]).convert("RGBA")
    if la.get("key"):
        r, g, b, _a = rgba(la["key"])
        diff = ImageChops.difference(im.convert("RGB"), Image.new("RGB", im.size, (r, g, b)))
        dr, dg, db = diff.split()
        same = ImageChops.lighter(ImageChops.lighter(dr, dg), db)
        im.putalpha(ImageChops.darker(im.getchannel("A"), same.point(lambda v: 255 if v else 0)))
    if la.get("crop"):
        x, y, w, h = la["crop"]
        im = im.crop((x, y, x + w, y + h))
    if la.get("color"):
        im = ImageChops.multiply(im, Image.new("RGBA", im.size, rgba(la["color"])))
    if la.get("flip"):
        im = im.transpose(Image.Transpose.FLIP_LEFT_RIGHT)
    size = la.get("size") or [max(1, round(v * la.get("scale", 1))) for v in im.size]
    im = im.resize(size, Image.LANCZOS if la.get("smooth") else Image.NEAREST)
    if la.get("rotate"):
        im = im.rotate(la["rotate"], Image.BICUBIC if la.get("smooth") else Image.NEAREST, expand=True)
    cx, cy = la.get("at", [canvas.width / 2, canvas.height / 2])
    stamp(canvas, im, (round(cx - im.width / 2), round(cy - im.height / 2)), la)


def draw_text(canvas, la, _root):
    font = ImageFont.truetype(str(FONT), 8)
    colors = la.get("color", "#ffffff")
    colors = colors if isinstance(colors, list) else [colors]
    im = Image.new("RGBA", (int(font.getlength(la["text"])) + 8, 16))
    d = ImageDraw.Draw(im)
    d.fontmode = "1"
    x = n = 0
    for ch in la["text"]:
        d.text((x, 2), ch, font=font, fill=rgba(colors[n % len(colors)]))
        x += int(font.getlength(ch))
        n += ch != " "
    im = im.crop(im.getbbox())
    k = la.get("scale", 1)
    im = im.resize((im.width * k, im.height * k), Image.NEAREST)
    cx, cy = la.get("at", [canvas.width / 2, canvas.height / 2])
    stamp(canvas, im, (round(cx - im.width / 2), round(cy - im.height / 2)), la, grow=2 if k > 1 else 1)


def draw_rects(canvas, la, _root):
    for x, y, w, h, color, *turn in la["rects"]:
        if not turn:
            stamp(canvas, Image.new("RGBA", (w, h), rgba(color)), (x, y), la)
            continue
        im = Image.new("RGBA", (w * 4, h * 4), rgba(color)).rotate(turn[0], Image.BICUBIC, expand=True)
        im = im.resize((round(im.width / 4), round(im.height / 4)), Image.BOX)
        stamp(canvas, im, (round(x + w / 2 - im.width / 2), round(y + h / 2 - im.height / 2)), la)


def draw_map(canvas, la, _root):
    c, rows = la["cell"], la["map"]
    im = Image.new("RGBA", (c * max(map(len, rows)), c * len(rows)))
    for j, row in enumerate(rows):
        for i, ch in enumerate(row):
            if ch in la["colors"]:
                im.paste(rgba(la["colors"][ch]), (i * c, j * c, i * c + c, j * c + c))
    cx, cy = la.get("at", [canvas.width / 2, canvas.height / 2])
    stamp(canvas, im, (round(cx - im.width / 2), round(cy - im.height / 2)), la)


def compose(layers, size, root):
    canvas = Image.new("RGBA", size)
    for la in layers:
        kind = [k for k in KINDS if k in la]
        if len(kind) != 1:
            raise ValueError("a layer needs exactly one of %s: %s" % (", ".join(KINDS), la))
        {"fill": draw_fill, "pic": draw_pic, "text": draw_text, "rects": draw_rects, "map": draw_map}[kind[0]](canvas, la, root)
    return canvas


def card(im, edge):
    """the banner as a card: round, smooth corners and an edge of 3 pixels"""
    k = 4
    w, h = im.size
    mask = Image.new("L", (w * k, h * k))
    ImageDraw.Draw(mask).rounded_rectangle((k, k, (w - 1) * k - 1, (h - 1) * k - 1), 11 * k, fill=255)
    inner = Image.new("L", (w * k, h * k))
    ImageDraw.Draw(inner).rounded_rectangle((4 * k, 4 * k, (w - 4) * k - 1, (h - 4) * k - 1), 8 * k, fill=255)
    mask, inner = (m.resize((w, h), Image.BOX) for m in (mask, inner))
    out = Image.composite(im, Image.new("RGBA", (w, h), rgba(edge)), inner)
    out.putalpha(mask)
    return out


def sound(spec, game, out):
    """art.json's "sound" -> banner.wav: 16 bits and both channels also for a mono sound (the menu stays silent with one channel),
    its last tenth of a second fades out, so that a part cut out of a song does not end with a click"""
    unknown = sorted(set(spec) - {"file", "from", "seconds"})
    if unknown or "file" not in spec:
        raise ValueError("art.json sound: file, from, seconds%s" % (", not " + ", ".join(unknown) if unknown else ""))
    source, start, seconds = game / spec["file"], spec.get("from", 0), spec.get("seconds", SOUND_MOST)
    if not source.is_file():
        raise ValueError("art.json sound: %s is not there" % source)
    if start < 0 or not 0 < seconds <= SOUND_MOST:
        raise ValueError("art.json sound: from 0 on, and more than 0 and at most %d seconds" % SOUND_MOST)
    ffmpeg = shutil.which("ffmpeg")
    if ffmpeg is None:
        raise ValueError("art.json sound: ffmpeg is not on PATH")
    r = subprocess.run([ffmpeg, "-loglevel", "error", "-ss", str(start), "-t", str(seconds), "-i", str(source), "-vn", "-f", "s16le",
                        "-acodec", "pcm_s16le", "-ac", "2", "-ar", str(SOUND_RATE), "-"], capture_output=True)
    data = np.frombuffer(r.stdout[:int(seconds * SOUND_RATE) * 4], "<i2").reshape(-1, 2).astype(np.float64)
    if r.returncode or not data.any():
        raise ValueError("art.json sound: nothing to hear in %s from %s s on %s" % (source, start, r.stderr.decode(errors="replace")[-300:]))
    fade = min(len(data), SOUND_RATE // 10)
    data[len(data) - fade:] *= np.linspace(1, 0, fade)[:, None]
    with wave.open(str(out), "wb") as w:
        w.setnchannels(2)
        w.setsampwidth(2)
        w.setframerate(SOUND_RATE)
        w.writeframes(data.round().astype("<i2").tobytes())


def make(game):
    """home/3ds/art.json -> icon.png, banner.png and, when it names a sound, banner.wav. False when the game has no art.json"""
    game = Path(game)
    home = game / "home/3ds"
    spec = home / "art.json"
    if not spec.exists():
        return False
    art = json.loads(spec.read_text(encoding="utf-8"))
    icon = compose(art["icon"], ICON, game)
    if icon.getchannel("A").getextrema()[0] < 255:
        raise ValueError("%s: the icon is not filled (start with a fill or a picture)" % spec)
    icon.convert("RGB").save(home / "icon.png")
    card(compose(art["banner"], BANNER, game), art.get("frame", "#ffffff")).save(home / "banner.png")
    if "sound" in art:
        sound(art["sound"], game, home / "banner.wav")
    return True


def sheet(games, out):
    W = 3
    im = Image.new("RGB", (W * 430, (len(games) + W - 1) // W * 160), (205, 208, 214))
    d = ImageDraw.Draw(im)
    for i, g in enumerate(games):
        x, y = i % W * 430 + 10, i // W * 160 + 18
        d.text((x, y - 14), g.name, fill="black")
        for f, at, k in (("home/3ds/icon.png", (x, y), 2), ("home/3ds/icon.png", (x + 100, y), 1), ("home/3ds/banner.png", (x + 160, y), 1)):
            if (g / f).exists():
                a = Image.open(g / f).convert("RGBA")
                a = a.resize((a.width * k, a.height * k), Image.NEAREST)
                im.paste(a, at, a)
    im.save(out)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("games", nargs="+", type=Path)
    ap.add_argument("--sheet", type=Path)
    a = ap.parse_args()
    bad = 0
    for g in a.games:
        if not make(g):
            print("%s: no home/3ds/art.json" % g)
            bad = 1
    if a.sheet:
        sheet(a.games, a.sheet)
    return bad


if __name__ == "__main__":
    sys.exit(main())
