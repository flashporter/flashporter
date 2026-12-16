#!/usr/bin/env python3
"""Draw one shape or sprite of a SWF, without the Free Flash Decompiler:

    python tools/swfdraw/draw.py INPUT.swf --id 42 --frame 0 --out out.png
    python tools/swfdraw/draw.py INPUT.swf --symbol Name --out out.png --argb out.argb

--id is a character id, --symbol a name of the SWF's export table (ExportAssets
or SymbolClass); with neither, the root timeline's frame is drawn. A morph
character drawn on its own uses its start shape (ratio 0). --frame is
0-based (0 is the first frame). The picture is the character's own bounds at
--scale (1 = one SWF pixel a pixel), anti-aliased with --ss supersampling.

--out writes a PNG; --argb writes the runtime's picture (flash/flash.c
embed_read: palette, run-length and deflate as tools/port.py convert_png makes
them). Unsupported characters and tags are an error with the reason, exit 1.
"""
import argparse
import math
import sys
from pathlib import Path

import display
import movie
import output
import raster
from swfread import IDENTITY, IDENTITY_CX, apply, compose

MAX_PIXELS = 16 * 1024 * 1024
MAX_SIDE = 8192


class DrawError(ValueError):
    pass


def render(m, char_id=None, frame=0, scale=1.0, ss=4, winding="auto"):
    """-> (width, height, RGBA bytes): one character, or the root timeline at frame."""
    errors = []
    background = None
    if char_id is None:
        items = display.play(m.root, frame + 1, errors)
        top = display.expand(m, items, frame + 1, errors=errors)
        background = display.background(m, frame + 1)
        sxmin, sxmax, symin, symax = m.stage
        if sxmax > sxmin and symax > symin:
            xmin, ymin, xmax, ymax = sxmin, symin, sxmax, symax  # the stage, as FFDec's frame
        elif top:
            xmin, ymin, xmax, ymax = _bounds(top)
        else:
            xmin, ymin, xmax, ymax = 0.0, 0.0, 20.0, 20.0  # an empty movie: a 1x1 picture
    else:
        if char_id in m.shapes:
            top = [display.Layer("shape", m.shapes[char_id], IDENTITY, IDENTITY_CX)]
            xmin, ymin, xmax, ymax = _bounds(top)
        elif char_id in m.morphshapes:
            # A character drawn on its own has no placement ratio: show its start shape.
            top = [display.Layer("shape", m.morphshapes[char_id][0], IDENTITY, IDENTITY_CX)]
            xmin, ymin, xmax, ymax = _bounds(top)
        elif char_id in m.bitmaps:
            top = [display.Layer("bitmap", m.bitmaps[char_id], IDENTITY, IDENTITY_CX)]
            xmin, ymin, xmax, ymax = _bounds(top)
        elif char_id in m.sprites:
            items = display.play(m.sprites[char_id], frame + 1, errors)
            top = display.expand(m, items, frame + 1, errors=errors)
            xmin, ymin, xmax, ymax = _placed_bounds(m, items, top, frame + 1, errors)
        elif char_id in m.buttons:
            items = [display.Placed(char_id, 1)]
            top = display.expand(m, items, 1, errors=errors)
            xmin, ymin, xmax, ymax = _placed_bounds(m, items, top, 1, errors)
        else:
            why = m.unsupported.get(char_id, "not in the SWF")
            raise DrawError("character %d is not drawn: %s" % (char_id, why))
    if errors:
        for e in errors[:10]:
            print("warning: %s" % e, file=sys.stderr)

    s = scale / 20.0  # twips -> pixels
    w = max(1, int(math.ceil((xmax - xmin) * s - 1e-9)))
    h = max(1, int(math.ceil((ymax - ymin) * s - 1e-9)))
    if w > MAX_SIDE or h > MAX_SIDE or w * h > MAX_PIXELS:
        raise DrawError("the picture would be %dx%d (--scale %.3f): too big" % (w, h, scale))
    root = (s, 0.0, 0.0, s, -xmin * s, -ymin * s)
    _map_to_device(top, root, set())
    layers = display.raster_layers(m, top, w, h, ss, winding)
    img = raster.render(w, h, layers, ss=ss)
    if background is not None:
        img = _under(img, background)
    return w, h, img


def _under(rgba, rgb):
    """the picture over an opaque background colour -> RGBA, every alpha 255"""
    out = bytearray(len(rgba))
    r, g, b = rgb
    for i in range(0, len(rgba), 4):
        a = rgba[i + 3] / 255.0
        out[i] = int(rgba[i] * a + r * (1 - a) + 0.5)
        out[i + 1] = int(rgba[i + 1] * a + g * (1 - a) + 0.5)
        out[i + 2] = int(rgba[i + 2] * a + b * (1 - a) + 0.5)
        out[i + 3] = 255
    return bytes(out)


def _map_to_device(layers, root, seen):
    """The root matrix on every layer, masks included (a mask list is shared: once)"""
    for layer in layers:
        if id(layer) in seen:
            continue
        seen.add(id(layer))
        layer.matrix = compose(root, layer.matrix)
        for mask in layer.masks:
            _map_to_device(mask, root, seen)


def _placed_bounds(m, items, top, frame, errors):
    """A sprite's (or button's) canvas: every placed character's room, else what is drawn."""
    pts = display.scene_points(m, items, frame)
    if pts:
        return _points_bounds(pts)
    if top:
        return _bounds(top)
    raise DrawError("nothing to draw%s" % ("" if not errors else ": " + "; ".join(errors[:3])))


def _points_bounds(pts):
    """(xmin, ymin, xmax, ymax) of transformed corners, checked"""
    xs = [p[0] for p in pts]
    ys = [p[1] for p in pts]
    if not all(math.isfinite(v) for v in xs + ys):
        raise DrawError("a placement matrix gives no finite point")
    if max(xs) <= min(xs) or max(ys) <= min(ys):
        raise DrawError("the character has an empty bounds")
    return min(xs), min(ys), max(xs), max(ys)


def _bounds(layers):
    """The union of the layers' character bounds through their matrices, twips."""
    xmin = ymin = math.inf
    xmax = ymax = -math.inf
    for layer in layers:
        if layer.kind == "shape":
            x0, x1, y0, y1 = layer.data.bounds
            pts = ((x0, y0), (x1, y0), (x0, y1), (x1, y1))
        else:
            bm = layer.data
            pts = ((0, 0), (bm.width * 20, 0), (0, bm.height * 20), (bm.width * 20, bm.height * 20))
        for x, y in pts:
            px, py = apply(layer.matrix, x, y)
            if not (math.isfinite(px) and math.isfinite(py)):
                raise DrawError("a placement matrix gives no finite point")
            xmin, xmax = min(xmin, px), max(xmax, px)
            ymin, ymax = min(ymin, py), max(ymax, py)
    if xmin == math.inf or xmax <= xmin or ymax <= ymin:
        raise DrawError("the character has an empty bounds")
    return xmin, ymin, xmax, ymax


def main(argv=None):
    ap = argparse.ArgumentParser(description="Draw a SWF shape or sprite to PNG / the runtime .argb.")
    ap.add_argument("input", type=Path, help="the SWF (FWS, CWS or ZWS)")
    ap.add_argument("--id", type=int, help="a character id")
    ap.add_argument("--symbol", help="a name of the export table (ExportAssets / SymbolClass)")
    ap.add_argument("--frame", type=int, default=0, help="the frame to draw, 0-based (default 0)")
    ap.add_argument("--out", type=Path, help="the PNG to write")
    ap.add_argument("--argb", type=Path, help="the runtime picture to write")
    ap.add_argument("--scale", type=float, default=1.0, help="pixels a SWF pixel (default 1)")
    ap.add_argument("--ss", type=int, default=4, help="supersampling for anti-aliasing (default 4)")
    ap.add_argument("--winding", choices=("auto", "nonzero", "evenodd"), default="auto",
                    help="the fill rule (auto: Shape4's flag, else even-odd as Flash does)")
    args = ap.parse_args(argv)
    if args.out is None and args.argb is None:
        ap.error("--out or --argb is needed")
    if args.id is not None and args.symbol is not None:
        ap.error("--id or --symbol, not both")
    if args.frame < 0:
        ap.error("--frame starts at 0")
    if args.scale <= 0:
        ap.error("--scale must be positive")
    if not 1 <= args.ss <= 8:
        ap.error("--ss is 1..8")
    try:
        m = movie.read_movie(args.input)
        cid = args.id
        if args.symbol is not None:
            cid = _symbol_id(m, args.symbol)
            if cid is None:
                names = sorted(set(m.exports.values()))
                raise DrawError("symbol %r is not in the SWF's export table%s" % (
                    args.symbol, "" if not names else " (%s)" % ", ".join(names[:10])))
        w, h, rgba = render(m, cid, args.frame, args.scale, args.ss, args.winding)
        what = "root" if cid is None else "character %d" % cid
        print("%s frame %d: %dx%d" % (what, args.frame, w, h))
        if args.out is not None:
            args.out.parent.mkdir(parents=True, exist_ok=True)
            args.out.write_bytes(output.png_bytes(w, h, rgba))
            print("  PNG  %s" % args.out)
        if args.argb is not None:
            data = output.argb_bytes(w, h, rgba)
            args.argb.parent.mkdir(parents=True, exist_ok=True)
            args.argb.write_bytes(data)
            print("  ARGB %s (%d bytes)" % (args.argb, len(data)))
        for place, msg in m.errors[:10]:
            print("warning: %s: %s" % (place, msg), file=sys.stderr)
        return 0
    except Exception as e:  # a broken SWF is a message, not a traceback
        print("FAILED: %s" % e, file=sys.stderr)
        return 1


def _symbol_id(m, symbol):
    for cid, name in m.exports.items():
        if cid and (name == symbol or name.rsplit(".", 1)[-1] == symbol):
            return cid
    return None


if __name__ == "__main__":
    sys.exit(main())
