# -*- coding: utf-8 -*-
"""Depth maps for the 3D slider, made by iw3 (platform/common/relief.h shows them).

  python tools/pictures/relief.py depth <folder with .png> <folder for .npy>    depth maps of pictures (needs iw3, a GPU helps)

The rest is for a game's own script, which knows the game's pictures; it writes grey PNG files into the game's port/depth/ (0 far ..
255 near, one value for every pixel). THE MAPS ARE USED AS THE MODEL MADE THEM: no steps, no smaller size. (Until 2026-12-05
they were cut into 8 steps and the edges of the steps were to be seen; the player of the games asked for the maps as they are.)

ONE PICTURE (a painted scene, an ending, the frames of an animation): the model sees the scene as the player does, with what lies
behind and before it, and picture_depths() writes it; examples: snailiad/port/make_depth.py, fearless/port/make_depth.py. A thing
that sinks into what is behind it (a black monster in a dark room) is cut out, shown to the model alone() and lit, and gets a
range of its own: things().

THE ROOMS OF A MAP seen from above (anodyne/port/make_heights.py is the example):
  1. a picture of every room, all layers as the player sees them          (the script)
  2. depth_maps(): the depth of every room                                 (iw3, Depth Anything V2 L)
  3. solve(): what one unit of depth is in each room
     A model gives each picture its own zero, tilt and scale. But a tile is the same thing in every room, so
       depth of a room = floor(x, y) + scale * height(tile, pixel)
     has one answer: floors and scales belong to the rooms, the heights to the tiles. Hundreds of rooms vote.
  4. room_heights(): the room's own map without its floor, over its scale: the floor is 0 in every room, and a tree is as high in
     one as in the other
  5. ground() in it: everything grows out of the floor. Seen from above, a thing that stands is drawn upwards from its foot; so its
     foot lies on the floor and every row above is nearer by `rise`, as the sprites do it (Stereo_stand). The model knows
     that a tree is near, not where it stands: without this the trees and the walls floated over the floor.

Look at the maps before you believe them: show() for pictures, rooms_sheet() for rooms, tiles_sheet() for what the functions below took each
tile for. Then look at the game itself: python tools/pictures/compare_pictures.py eyes --only <game>

iw3 is looked for in the variable IW3, then in %LOCALAPPDATA%\\Programs\\iw3."""
import os
import subprocess
import sys
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw


def iw3_home():
    for p in (os.environ.get("IW3"), os.path.join(os.environ.get("LOCALAPPDATA", ""), "Programs", "iw3")):
        if p and (Path(p) / "nunif/iw3").is_dir():
            return Path(p)
    sys.exit("iw3 was not found: set the variable IW3 to its folder (the one with nunif and python in it)")


def depth_maps(src, out, model="Any_V2_L"):
    home = iw3_home()
    env = dict(os.environ, TORCH_HOME=str(home / "cache/torch"), HF_HOME=str(home / "cache/huggingface"))
    subprocess.run([str(home / "python/python.exe"), str(Path(__file__).resolve().parent / "iw3_depth.py"), str(Path(src).resolve()),
                    str(Path(out).resolve()), model], cwd=home / "nunif", env=env, check=True)


def write(folder, name, frames):
    """port/depth/<name>@<height>.png: the frames (0 .. 255) below each other; None: this one has no depth map"""
    folder = Path(folder)
    folder.mkdir(parents=True, exist_ok=True)
    shape = next(f.shape for f in frames if f is not None)
    a = np.concatenate([np.zeros(shape, np.uint8) if f is None else np.clip(np.round(f), 0, 255).astype(np.uint8) for f in frames])
    for old in folder.glob(name + "@*.png"):
        old.unlink()
    path = folder / ("%s@%d.png" % (name, shape[0]))
    Image.fromarray(a).save(path, optimize=True)
    print("%s: %d frames, %d bytes" % (path.name, len(frames), path.stat().st_size))


def show(path, frames, depths):
    """the pictures over their depth maps, to look at"""
    h, w = depths[0].shape
    im = Image.new("RGB", (w * len(depths), h * 2), (90, 0, 90))
    for i, (f, d) in enumerate(zip(frames, depths)):
        f = Image.fromarray(np.asarray(f).astype(np.uint8), "RGBA")
        im.paste(f, (i * w, 0), f)
        im.paste(Image.fromarray(np.clip(d, 0, 255).astype(np.uint8)), (i * w, h))
    im.save(path)


def around(a, r):
    """the pixels around each one, edge pixels going on: yields (dy, dx, the array moved)"""
    p = np.pad(a, [(r, r), (r, r)] + [(0, 0)] * (a.ndim - 2), mode="edge")
    for dy in range(-r, r + 1):
        for dx in range(-r, r + 1):
            yield dy, dx, p[r + dy:r + dy + a.shape[0], r + dx:r + dx + a.shape[1]]


def nearer_rim(D, r):
    """a thing takes r pixels around it with it: the model's edges are soft, and half of an outline would stay behind"""
    for _ in range(r):
        D = np.max([d for _y, _x, d in around(D, 1)], 0)
    return D


def spread(D, known):
    """the values of the pixels `known` go on over the others, from the nearest ones"""
    D, known = np.where(known, D, 0).astype(float), known.copy()
    while known.any() and not known.all():
        total, n = np.zeros(D.shape), np.zeros(D.shape)
        for _y, _x, q in around(np.stack([D, known], -1), 1):
            total, n = total + q[..., 0] * q[..., 1], n + q[..., 1]
        new = ~known & (n > 0)
        D, known = np.where(new, total / np.maximum(n, 1), D), known | new
    return D


# ---------------------------------------------------------------------------- one picture

def alone(frame, mask, tones=None):
    """the picture for the model of one thing cut out of its frame (mask), before a light ground. A dark thing in a dark room has
    no depth for the model; by itself and lit it has: tones {0xRRGGBB: grey 0 .. 255} repaints its colours"""
    f = np.asarray(frame).astype(int)
    c, out = f[..., 0] << 16 | f[..., 1] << 8 | f[..., 2], np.where(mask[..., None], f[..., :3], 225)
    for k, grey in (tones or {}).items():
        out[mask & (c == k)] = grey
    return Image.fromarray(out.astype(np.uint8))


def one_scale(frames, depths):
    """the frames of an animation, all with the first one's zero and scale (a model gives each picture its own), and what stands
    still has one depth in all of them, or it would flicker"""
    D = [np.asarray(d).astype(float) for d in depths]
    for i in range(1, len(D)):
        same = (frames[i] == frames[0]).all(-1) & (frames[0][..., 3] > 127)
        if same.sum() > same.size * 0.05:
            x, y = D[i][same], D[0][same]
            k = np.clip((x * y).mean() - x.mean() * y.mean(), 1e-6, None) / max(x.var(), 1e-6)
            D[i] = D[i] * k + y.mean() - k * x.mean()
    if len(D) > 1:
        F, A = np.stack(frames), np.stack(D)
        D = [np.where(F[i, ..., 3] > 127, ((F == F[i]).all(-1) * A).sum(0) / np.maximum((F == F[i]).all(-1).sum(0), 1), A[i]) for i in range(len(A))]
    return D


def things(frames, parts, rim=1):
    """the depth maps of a picture (or of the frames of an animation) of several things, each with its own depth maps and its
    own range, so that one never sinks into another: parts = [(a mask for each frame, a depth map for each frame, the value of its
    farthest place, of its nearest)], the masks of a frame do not overlap. A thing's depth maps may come from a picture of
    it alone(). Beside the picture its edge goes on (what is empty moves with it)"""
    frames = [np.asarray(f).astype(int) for f in frames]
    out, whose = [np.zeros(f.shape[:2]) for f in frames], [np.zeros(f.shape[:2], bool) for f in frames]
    for masks, depths, far, near in parts:
        own = [np.where(m[..., None], f, 0) for f, m in zip(frames, masks)]
        D = one_scale(own, depths)
        v = np.concatenate([d[m] for d, m in zip(D, masks)])
        lo, hi = np.percentile(v, 0.5), np.percentile(v, 99.5)
        for o, w, d, m in zip(out, whose, D, masks):
            o[m] = (far + (near - far) * np.clip((d - lo) / max(hi - lo, 1e-6), 0, 1))[m]
            w |= m
    return [nearer_rim(spread(o, w), rim) for o, w in zip(out, whose)]


def picture_depths(work, pictures, folder, flat=None, rim=1, near=255):
    """all of it for pictures that need nothing special: pictures = {name: RGBA picture, or (picture, the scene as the player sees
    it)}. The model's depth maps stay in the folder work (delete it to make them again). flat: {name: [masks]}, what is flat in
    itself (a sign, the letters of a name) has one depth, or its letters would bend. near: more than 255: what is nearer than that share of the way is all at 255"""
    work, scenes = Path(work), {}
    (work / "pictures").mkdir(parents=True, exist_ok=True)
    for k, v in pictures.items():
        pictures[k], scenes[k] = v if isinstance(v, tuple) else (v, v)
        scenes[k].convert("RGB").save(work / "pictures" / (k + ".png"))
    if not (work / "maps").exists():
        depth_maps(work / "pictures", work / "maps")
    for k, im in pictures.items():
        depth = np.load(work / "maps" / (k + ".npy")).astype(float)
        for mask in (flat or {}).get(k, ()):
            depth[mask] = np.median(depth[mask])
        f = np.asarray(im)
        D = things([f], [([f[..., 3] > 127], [depth], 1, near)], rim)
        show(work / (k + "_depth.png"), [im], D)
        write(folder, k, D)


# ---------------------------------------------------------------------------- the rooms of a map

def cut_tiles(sheet, tw, th):
    """an RGBA sheet as tiles[tile][y][x]"""
    a = np.asarray(sheet.convert("RGBA")).astype(int)
    cols = a.shape[1] // tw
    return np.stack([a[t // cols * th:t // cols * th + th, t % cols * tw:t % cols * tw + tw] for t in range(cols * (a.shape[0] // th))])


def top_tiles(tiles, layers):
    """which tile is seen at each pixel of a room (0: none)"""
    n, th, tw = tiles.shape[:3]
    opaque = tiles[..., 3] > 127
    h, w = layers[0].shape[0] * th, layers[0].shape[1] * tw
    yy, xx = np.mgrid[0:h, 0:w]
    top = np.zeros((h, w), int)
    for l in layers:
        t = np.kron(np.where((l >= 0) & (l < n), l, 0), np.ones((th, tw), int))
        top = np.where((t > 0) & opaque[t, yy % th, xx % tw], t, top)
    return top, (top > 0) & (tiles[top, yy % th, xx % tw][..., :3].sum(-1) >= 24), yy % th, xx % tw  # black has no depth


def pieces(mask):
    """the connected parts of a small mask, each as a mask"""
    left = mask.copy()
    while left.any():
        part = np.zeros(mask.shape, bool)
        part[np.unravel_index(np.argmax(left), mask.shape)] = True
        while True:
            more = np.max([q for dy, dx, q in around(part, 1) if not (dy and dx)], 0) & left
            if (more == part).all():
                break
            part = more
        left &= ~part
        yield part


def painted_floor(tiles, flat, below):
    """[tile][y][x]: the floor tile (0: none) that is still to be seen there in a tile one cannot walk on: a rock or a bush is painted over
    the picture of a floor tile, and what is left of that around it is pixel for pixel the same. So a thing's foot is where IT
    ends, not where its tile ends. Without this two rocks one above the other and the wall behind them were one thing with one foot,
    and the upper rock floated (2026-12-05)"""
    n, th, tw = tiles.shape[:3]
    out = np.zeros((n, th, tw), int)
    seen = (tiles[..., 3] > 127) & (tiles[..., :3].sum(-1) >= 24)
    floors = [f for f in range(1, n) if (flat[f] or below[f] == 1) and seen[f].mean() > 0.9]
    floors.sort(key=lambda f: -below[f])  # (a flat tile may show water too, a leaf one can stand on)
    corners = ((0, 0), (0, -1), (-1, 0), (-1, -1))
    for t in range(1, n):
        if flat[t] or below[t] or not seen[t].any():
            continue
        best = 0
        for f in floors:
            same = (tiles[t] == tiles[f]).all(-1) & (tiles[t, ..., :3].sum(-1) >= 80)  # (the dark of a wall is like the dark of any tile)
            if not 0.06 < same.mean() < 0.9:  # (nearly all: one picture for a floor and for a wall)
                continue
            core = np.min([q for _y, _x, q in around(same, 1)], 0)  # (one pixel is the same by chance, nine are not)
            area = np.max([q for _y, _x, q in around(core, 1)], 0) & same
            parts = [q for q in pieces(area) if q.sum() >= 24 or any(q[c] for c in corners)]  # (not a brick like another)
            area = np.any(parts, 0) if parts else area & False
            if area.mean() > max(0.06, best) and (sum(area[c] for c in corners) > 1 or max(q.sum() for q in parts) >= 32):
                out[t], best = np.where(area, f, 0), area.mean()
    return out


def repeated(n, rooms, flat, least=0.3):
    """[tile]: it mostly lies beside, above or below itself: a piece of a wall, a hedge, a row of bushes (a tree is put together from
    different ones), or nearly always at such a piece (a corner, an end). It is as high as a tile, however long it is and
    whatever the model thinks of its other end"""
    def share(beside):
        use, so = np.zeros(n), np.zeros(n)
        for _depth, layers in rooms:
            for l in layers[:2]:
                l = np.where((l > 0) & (l < n), l, 0)
                p = np.pad(l, 1)
                np.add.at(use, l, 1)
                np.add.at(so, l, np.any([beside(q, l) for q in (p[:-2, 1:-1], p[2:, 1:-1], p[1:-1, :-2], p[1:-1, 2:])], 0))
        so[0] = 0
        return so / np.maximum(use, 1)
    out = share(lambda q, l: q == l) > least
    out &= ~flat
    return out | (share(lambda q, l: out[q]) > 0.8) & ~flat


def feet(top, painted):
    """[y][x] of a room: here something has its foot, though what is below it is no floor: it stands behind the next thing. Two rocks, or a
    rock and the wall behind it, touch each other where their tiles meet: there the thing below is as narrow as a top (or the
    one above as narrow as a foot), with floor beside it. A column goes on: its sides are straight there"""
    n, th, tw = painted.shape
    thing = painted == 0
    wide = np.maximum(thing.sum(2), 1)
    most = wide.max(1)
    sides = painted > 0
    head, foot = wide[:, 0] <= 0.75 * most, wide[:, -1] <= 0.75 * most
    up = (sides[:, 0, 0], sides[:, 0, -1])
    down = (sides[:, -1, 0], sides[:, -1, -1])
    straight = (thing[:, :3] == thing[:, :1]).all((1, 2)), (thing[:, -3:] == thing[:, -1:]).all((1, 2))
    alone = up[0] & up[1] & down[0] & down[1]
    cut = np.zeros(top.shape, bool)
    for y in range(th, top.shape[0], th):
        a, b = top[y - 1], top[y]  # (the tile above, the tile below)
        beside = (down[0][a] & up[0][b]) | (down[1][a] & up[1][b])
        goes_on = straight[1][a] & straight[0][b] & (np.abs(wide[a, -1] - wide[b, 0]) <= 2)
        cut[y - 1] = ((alone[b] & head[b]) | (alone[a] & foot[a]) | (beside & head[b] & foot[a])) & ~goes_on
    return cut


def floor_under(r, walk, cell=8):
    """what the model says about the floor, at every pixel: what it is at the floor one sees, below a thing rather than beside or above it
    (there a thing stands). A model bends a floor (a cave is a bowl for it, the picture's sides come nearer); without this a
    wall beside such a floor lay in the ground or high in the air"""
    h, w = r.shape
    gh, gw = h // cell, w // cell
    sums = lambda a: a[:gh * cell, :gw * cell].reshape(gh, cell, gw, cell).sum((1, 3))  # noqa: E731
    n, total = sums(walk.astype(float)), sums(np.where(walk, r, 0))
    gy, gx = [a.ravel() for a in np.mgrid[0:gh, 0:gw]]
    dy, dx = gy[None] - gy[:, None], gx[None] - gx[:, None]  # [for this cell][from that one]
    far = np.where(dy > 0, dy * 0.6, dy * 1.5) ** 2 + dx ** 2.0
    weight = n.ravel()[None] / (far + 0.5) ** 2
    g = ((weight * (total / np.maximum(n, 1)).ravel()[None]).sum(1) / np.maximum(weight.sum(1), 1e-9)).reshape(gh, gw)
    for axis, size in ((0, h), (1, w)):  # between the cells' middles
        at = np.clip((np.arange(size) + 0.5) / cell - 0.5, 0, g.shape[axis] - 1)
        lo = np.minimum(at.astype(int), g.shape[axis] - 2)
        t = (at - lo).reshape((-1, 1) if axis == 0 else (1, -1))
        g = np.take(g, lo, axis) * (1 - t) + np.take(g, lo + 1, axis) * t
    return g


def solve(tiles, rooms, flat):
    """rooms: (depth [h][w], [layers of tile numbers, the lowest first]); flat[tile]: one walks there. Returns the heights
    (tile, y, x), 0 = the floor; how many pixels of rooms said something about each tile; and for every room what its map is
    without its floor and over its scale (None: too little floor to know)"""
    n, th, tw = tiles.shape[:3]
    data, rest = [], []
    for depth, layers in rooms:
        h, w = depth.shape
        yy, xx = np.mgrid[0:h, 0:w]
        A = np.stack([np.ones(h * w), xx.ravel() / w - 0.5, yy.ravel() / h - 0.5], 1)
        top, seen, py, px = top_tiles(tiles, layers)
        use = seen.ravel()
        floor = use & flat[top.ravel()]
        if floor.sum() < h * w * 0.06:
            rest.append(None)
            continue
        d, f = depth.astype(float).ravel(), floor
        for _ in range(3):  # the floor's plane, without what stands out of it
            c = np.linalg.lstsq(A[f], d[f], rcond=None)[0]
            r = d - A @ c
            near = floor & (np.abs(r) < 1.5 * np.std(r[f]) + 1e-6)
            f = near if near.sum() >= h * w * 0.03 else floor
        r = (r.reshape(h, w) - floor_under(r.reshape(h, w), floor.reshape(h, w))).ravel()
        rest.append((r.reshape(h, w), len(data)))
        data.append(((top * th * tw + py * tw + px).ravel()[use], r[use], np.percentile(np.abs(r[use]), 90) + 1e-3))
    H, count = np.zeros(n * th * tw), np.zeros(n * th * tw)
    s = np.array([d[2] for d in data])
    if data:
        for _ in range(30):
            s /= np.median(s)
            num, den = np.zeros_like(H), np.zeros_like(H)
            for k, (i, r, _s) in enumerate(data):
                np.add.at(num, i, s[k] * r)
                np.add.at(den, i, s[k] * s[k])
            H = num / np.maximum(den, 1e-9)
            for k, (i, r, _s) in enumerate(data):
                s[k] = max(0.15, (H[i] * r).sum() / max((H[i] ** 2).sum(), 1e-9))
        for i, r, _s in data:
            np.add.at(count, i, 1)
    return H.reshape(n, th, tw), count.reshape(n, -1).max(1), [r and r[0] / s[r[1]] for r in rest]


def unit_of(tiles, H, count, flat, below):
    """how much height is one pixel of shift: a third of what most things of this map are high, or a fifth where some are very
    high (a forest). below[tile]: 1 water, 2 a hole, 0 neither"""
    n = len(H)
    seen = (tiles[..., 3] > 127) & (tiles[..., :3].sum(-1) >= 24)
    mean = np.array([np.median(H[t][seen[t]]) if seen[t].sum() > 20 else 0 for t in range(n)])
    up = mean[(count > 0) & ~flat & (below == 0) & (mean > 3)]
    tall = np.percentile(up, 85) if len(up) else 0
    return max(4.0, tall / 5 if tall > 75 else tall / 3)


def soft(mask, r=2):
    """a mask with an edge of 2r pixels"""
    m = np.pad(mask.astype(float), r, mode="edge")
    for axis in (0, 1):
        c = np.cumsum(np.concatenate([np.zeros_like(np.take(m, [0], axis)), m], axis), axis)
        k = 2 * r + 1
        m = (np.take(c, range(k, c.shape[axis]), axis) - np.take(c, range(0, c.shape[axis] - k), axis)) / k
    return m


def upright(walk, solid, rise, most, cut=None):
    """how high a wall is at least: from its foot, where the floor ends, every row is nearer by `rise`, up to `most`; where one walks
    above it too (a ledge) it leans back to that floor, and it goes on to the sides without an edge (where no foot is to be seen). cut: feet()"""
    cut = np.zeros(walk.shape, bool) if cut is None else cut
    def rows(order):
        n = np.zeros(walk.shape)
        for y, under in order:
            n[y] = np.where(solid[y], np.where(cut[y] & (under > y), 1, np.where(walk[under] | (n[under] > 0), n[under] + 1, 0)), 0)
        return n
    last = walk.shape[0] - 1
    up = rows([(y, y + 1) for y in range(last - 1, -1, -1)])
    down = rows([(y, y - 1) for y in range(1, last + 1)])
    h = np.minimum(np.where(down > 0, np.minimum(up, down), up) * rise, most)
    for xs in (range(1, h.shape[1]), range(h.shape[1] - 2, -1, -1)):
        step = 1 if xs.step > 0 else -1
        for x in xs:
            h[:, x] = np.where(solid[:, x], np.maximum(h[:, x], h[:, x - step] - rise / 2), h[:, x])
    return soft(h, 1)


def room_heights(h, tiles, layers, flat, below, over=None, doors=(), rise=3 / 16, wall=(3 / 16, 2.0), still=(0.8, 2.0), waves=0.75, painted=None, walls=None):
    """the heights of a room in pixels of shift (its map without floor and scale) -> the same, with what the game knows:
      - black has no depth of its own, it goes on from what is beside it; the darker, the less high is believed
      - the waves that the model sees on the floor, up to still[0], are none, and none is higher than `waves`: who walks there does
        not bob
      - water lies 1 below the floor, a hole 2, the sky 3 (the model takes a dark hole for a thing that stands there)
      - what one cannot walk on (a wall, a tree, the side of a cliff) is not under the floor: a ledge would hang before the cliff
      - walls (repeated()) are as high as a tile, not as they are long
      - a wall stands: upright(*wall). The model takes the face of a cliff for the ground, and a dark wall for a hole
      - a black place in a door, or where one walks, is an opening (a cave, a gate): its foot is on the floor, and it goes in
    painted: painted_floor(), the floor around a thing in its own tile. over: a layer of tiles that hangs over who walks (a tree's crown); it is no floor. doors: their tiles (x, y)"""
    th, tw = tiles.shape[1:3]
    top, seen, py, px = top_tiles(tiles, layers)
    h = spread(h, seen) if seen.any() else h * 0
    again = np.zeros(h.shape, bool)
    if walls is not None:
        again = walls[top] & ~flat[top]
    light = soft(np.clip((tiles[top, py, px][..., :3].sum(-1) - 24) / 72, 0, 1), 3)
    h = np.minimum(h, 2 + 5 * light)
    cut = None
    if painted is not None:
        cut = feet(top, painted)
        top = np.where(painted[top, py, px] > 0, painted[top, py, px], top)
    walk = flat[top]
    if over is not None:
        walk &= top_tiles(tiles, [over])[0] == 0
    for x, y in doors:
        walk[y * th:y * th + th, x * tw:x * tw + tw] = True
    cave = np.zeros(h.shape, bool)  # (the wall goes on over it)
    for x, y in doors:
        tile = np.s_[y * th:y * th + th, x * tw:x * tw + tw]
        cave[tile] = (~seen[tile]).mean() > 0.3
    walk &= ~cave
    solid = ~walk & (below[top] == 0)
    stands = upright(walk, solid, *wall, cut)
    again = soft(again & solid, 2)
    h = h * (1 - again) + np.minimum(h, th * rise) * again
    solid = soft(solid, 1)
    h = h * (1 - solid) + np.maximum(h, stands) * solid
    a = np.clip((np.abs(h) - still[0]) / (still[1] - still[0]), 0, 1)
    w = soft(walk)
    h = h * (1 - w) + np.clip(h * a * a * (3 - 2 * a), -waves / 3, waves) * w
    h = ground(h, rise, cut)
    black = np.clip(soft((walk | cave) & ~seen & (below[top] == 0), 2) * 2 - 0.6, 0, 1)
    deep = np.zeros(h.shape)
    for y in range(h.shape[0] - 1, -1, -1):
        deep[y] = np.minimum((deep[y + 1] if y + 1 < h.shape[0] else 0) + 3 / 16, 2) * (black[y] > 0)
    h = h * (1 - black) - deep * black
    for level in (1, 2, 3):
        at = soft(below[top] == level, 1)
        h = h * (1 - at) + np.clip(h, -level - 0.25, -level) * at
    return h


def roof(h, tiles, layer, height):
    """a layer that hangs over everything and stands on nothing in the picture (the leaves of a deep forest, seen from above): all of it at
    one height. The model takes it for a hole in one room and for the nearest thing in the next"""
    top, _seen, py, px = top_tiles(tiles, [layer])
    w = soft((top > 0) & (tiles[top, py, px][..., 3] > 127), 1)
    return h * (1 - w) + height * w


def ground(h, rise, cut=None):
    """everything grows out of the floor: going up the picture, no pixel is higher than the one below it (or beside that: a crown is wider
    than its trunk) by more than `rise`. What ends at the picture's lower side may be as high there as it is; the floor behind a hole is the floor. cut: feet()"""
    h = h.copy()
    for y in range(h.shape[0] - 2, -1, -1):
        under = np.pad(np.where(cut[y], 0, np.maximum(h[y + 1], 0)) if cut is not None else np.maximum(h[y + 1], 0), 1, mode="edge")
        h[y] = np.minimum(h[y], np.maximum(np.maximum(under[:-2], under[2:]), under[1:-1]) + rise)
    return h


# ---------------------------------------------------------------------------- to look at

def colours(h):
    """heights in pixels of shift as colours: grey is the floor, blue below it, green, yellow, orange up to 3, red and pink above"""
    at = [-3, -1, 0, 1, 2, 3, 4, 6]
    rgb = np.array([(0, 0, 90), (60, 90, 255), (110, 110, 110), (60, 170, 90), (190, 220, 60), (255, 190, 0), (255, 80, 0), (255, 220, 220)], float)
    return np.stack([np.interp(h, at, rgb[:, i]) for i in range(3)], -1).astype(np.uint8)


def rooms_sheet(path, rooms, across=3, size=240):
    """rooms = [(name, its picture, the model's depth map, its heights)], each as picture | model | colours(heights)"""
    W = Image.new("RGB", (across * (3 * size + 22), -(-len(rooms) // across) * (size + 16)), (60, 0, 60))
    for i, (name, picture, depth, h) in enumerate(rooms):
        d = np.asarray(depth).astype(float)
        d = (d - d.min()) / (np.ptp(d) + 1e-6) * 255
        X, Y = i % across * (3 * size + 22), i // across * (size + 16)
        for k, p in enumerate((picture, Image.fromarray(d.astype(np.uint8)), Image.fromarray(colours(np.asarray(h))))):
            W.paste(p.convert("RGB").resize((size, size), Image.NEAREST), (X + k * (size + 4), Y + 13))
        ImageDraw.Draw(W).text((X, Y), name, fill="yellow")
    W.save(path)


def tiles_sheet(path, tiles, used, flat, below, painted=None, walls=None, across=14):
    """what each tile was taken for: its number, f = floor, w = a piece of a wall (repeated()), -1 .. -3 = below the floor; beside it the floor
    that is painted in it (painted_floor()) in magenta"""
    used = [int(t) for t in used if 0 < t < len(tiles)]
    W = Image.new("RGB", (across * 76, -(-len(used) // across) * 48), (60, 0, 60))
    for i, t in enumerate(used):
        X, Y, a = i % across * 76, i // across * 48, np.where(tiles[t][..., 3:] > 127, tiles[t][..., :3], 0).astype(np.uint8)
        seen = a if painted is None else np.where(painted[t][..., None] > 0, (255, 0, 255), a).astype(np.uint8)
        for k, p in enumerate((a, seen)):
            W.paste(Image.fromarray(p).resize((34, 34), Image.NEAREST), (X + k * 36, Y + 12))
        note = "%d %s%s%s" % (t, "f" if flat[t] else "", "w" if walls is not None and walls[t] else "", -below[t] if below[t] else "")
        ImageDraw.Draw(W).text((X, Y), note, fill="yellow")
    W.save(path)


if __name__ == "__main__":
    if len(sys.argv) != 4 or sys.argv[1] != "depth":
        sys.exit(__doc__)
    depth_maps(sys.argv[2], sys.argv[3])
