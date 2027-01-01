#!/usr/bin/env python3
"""FlashPorter: a Flash game's own code, with the framework it brings, on the 3DS. Run it in the flashporter folder,
for a game folder next to it (its ActionScript, assets and port.json):

  python tools/port.py --game ../<name> inspect-swf  audit an AVM1 source without generating a game
  python tools/port.py --game ../<name> gen      as2c -> generated/game/gen
  python tools/port.py --game ../<name> faults   what will be slow, missing or unlike Flash, from the code alone (gen tells it too)
  python tools/port.py --game ../<name> check    gen + rules + assets + PC build + run -> build/translated/out/*.png
  python tools/port.py --game ../<name> build    3DS build -> release/<name>.3dsx
  python tools/port.py --game ../<name> web      browser build (Emscripten) -> build/translated/web/index.html
  python tools/port.py --game ../<name> cia      the last build as release/<name>.cia (HOME menu; tools/home/cia.py)
  python tools/port.py --game ../<name> sync     this engine, the workflows and flashporter.lock into the game (tools/game_sync.py)
  python tools/port.py --game ../<name> verify   engine/, generated/ and assets/ are what FlashPorter wrote
  python tools/port.py --game ../<name> deploy   copy it to the Azahar emulator's SD card (sdmc/3ds/)
  python tools/port.py --game ../<name> azahar   run it in Azahar, picture and runtime.log
  python tools/port.py --game ../<name> controls what the game's code asks of the controls: a report, and
                                                the 3DS key mapping it suggests (--apply writes port.json)
  (also: doctor, assets, host, run, debug, rules, icon, all, override-accept)

A game's folder holds a copy of this file and of the runtime (engine/): `python engine/tools/port.py build` there builds
the game from generated/ and assets/ alone. Translating (gen, assets, check, sync) is done in FlashPorter only.

Per-game C function overrides (tools/port_override.py): port/common/X.c, port/3ds/X.c, port/pc/X.c replace
single functions of the generated generated/game/gen/X.c in the 3DS build (common + 3ds) and the PC build
host / run / debug (common + pc). `check` builds the plain generated C (and only checks the overrides).

Everything is written in the game's generated/, assets/, build/translated/ and release/. The name, title and SD
folder come from port.json. (`--mode translated` is accepted and means nothing more.)

Every setting comes from port.json in the game folder (see docs/PORTING_GUIDE.md, section 2).
Exit code 0 = success, 1 = something failed (read the message, fix it, run again).
"""
import argparse
import base64
import hashlib
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import time
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]  # the game folder (see --game)
ENG = ROOT  # the engine's code (as3, flash, platform, vendor, tools): the game's own copy, or with --game the engine
# compiler messages may contain characters the console code page cannot print: never crash on output
for _stream in (sys.stdout, sys.stderr):
    try:
        _stream.reconfigure(errors="replace")
    except Exception:
        pass
CFG_PATH = ROOT / "port.json"
CFG = json.loads(CFG_PATH.read_text(encoding="utf-8")) if CFG_PATH.exists() else {}
NAME = CFG.get("name", "game")
ROMFS = ROOT / "romfs"
BUILD = ROOT / "build"
OUT = ROOT / "out"
DATA_ROOT = CFG.get("data_root", "sdmc:/3ds/" + NAME)
TITLE = CFG.get("title", NAME)
TR = ROOT / "generated"  # game/game.h, game/flash_game.c, game/gen
TCFG = CFG.get("translated", {})  # how the game is translated
PCFG = CFG.get("3ds", {})  # what belongs to this console: keys, focus, touch, screens, cia
LANG = ROOT / "port" / "lang"  # the game's texts by id: the console's wording and other languages (tools/as2c/lang.py)


def set_game(folder):
    """--game <folder>: build that game with THIS engine (the game's copy in engine/ is written by sync only)"""
    global ROOT, CFG_PATH, CFG, NAME, ROMFS, BUILD, OUT, DATA_ROOT, TITLE, TR, TCFG, PCFG, LANG
    ROOT = Path(folder).resolve()
    CFG_PATH = ROOT / "port.json"
    if not CFG_PATH.exists():
        fail("%s has no port.json" % ROOT)
    CFG = json.loads(CFG_PATH.read_text(encoding="utf-8"))
    NAME = CFG.get("name") if isinstance(CFG.get("name"), str) else "game"  # a wrong type is the schema's to report
    ROMFS, BUILD, OUT = ROOT / "romfs", ROOT / "build", ROOT / "out"
    DATA_ROOT = CFG.get("data_root", "sdmc:/3ds/" + NAME)
    TITLE = CFG.get("title") if isinstance(CFG.get("title"), str) else NAME
    TR = ROOT / "generated"
    TCFG = CFG.get("translated", {})
    PCFG = CFG.get("3ds", {})
    LANG = ROOT / "port" / "lang"


def set_translated():
    """the paths of the build (see the docstring)"""
    global NAME, ROMFS, BUILD, OUT, DATA_ROOT, TITLE
    ROMFS = ROOT / "assets"
    BUILD = ROOT / "build" / "translated"
    OUT = BUILD / "out"


DEFAULT_FONT_SIZES = [8, 10, 12, 16, 20, 24, 32, 40, 48, 50, 64]


def fail(msg):
    print("FAILED:", msg)
    sys.exit(1)


def run(cmd, **kw):
    text = " ".join(str(c) for c in cmd)
    print("+", text if len(text) < 300 else text[:300] + " ...")
    r = subprocess.run([str(c) for c in cmd], cwd=kw.pop("cwd", ROOT), **kw)
    if r.returncode != 0:
        fail("command returned %d: %s" % (r.returncode, " ".join(str(c) for c in cmd[:3])))
    return r


def sdk():
    return Path(os.environ.get("DEVKITPRO") or CFG.get("devkitpro", "C:/devkitPro"))


# flash/net_socket.c: Winsock is a library of its own for MinGW (Visual Studio's compiler is told in the source)
SOCKETS = ["-lws2_32"] if os.name == "nt" else []


def exe(p):
    return Path(str(p) + (".exe" if os.name == "nt" else ""))


BASE_ONLY = False  # --base: no port/ overrides in any build


def apply_overrides(platform):
    """the game's port/common + port/<platform> function overrides (tools/port_override.py) merged into
    copies of the generated files under build/translated/port/<platform>. -> {generated path: merged path}"""
    from port_override import OverrideError, merge
    try:
        mapping, report = merge(TR / "game/gen", ROOT / "port", platform, BUILD / "port" / platform, layer_wrappers())
    except OverrideError as e:
        fail("port/ overrides (%s build):\n  %s" % (platform, str(e).replace("\n", "\n  ")))
    for line in report:
        print("OVERRIDE (%s) %s" % (platform, line))
    return mapping


def sources(platform, overrides=False):
    """the C files of one build, in a fixed order. overrides: the generated files with the game's port/
    function overrides of that platform (3DS: common + 3ds; PC and web: common + pc). The translator tests and
    `check` build the plain generated C."""
    files = sorted((ENG / "as3").glob("*.c")) + sorted((ENG / "flash").glob("*.c"))
    gen = sorted((TR / "game/gen").glob("*.c"))
    if overrides and not BASE_ONLY:
        mapping = apply_overrides("3ds" if platform == "3ds" else "pc")
        gen = [mapping.get(f.resolve(), f) for f in gen]
    files += sorted((TR / "game").glob("*.c")) + gen
    files += [ENG / "platform/flash/flash_port.c", ENG / "platform/common/script.c", ENG / "platform/common/pen.c", ENG / "platform/common/mapview.c", ENG / "platform/common/relief.c"]
    if platform == "host":
        files += [ENG / "platform/flash/host_main.c", ENG / "platform/host/media.c", ENG / "platform/host/gcroots.c",
                  ENG / "platform/host/sampler.c", ENG / "platform/host/movieplay.c"]
    elif platform == "web":
        files += [ENG / "platform/web/web_main.c", ENG / "platform/web/web_audio.c",
                  ENG / "platform/web/web_saves.c", ENG / "platform/host/media.c", ENG / "platform/host/gcroots.c"]
    else:
        files += [ENG / "platform/flash/main_3ds.c", ENG / "platform/3ds/media.c", ENG / "platform/3ds/gpu.c",
                  ENG / "platform/3ds/asynclog.c", ENG / "platform/3ds/handles.c", ENG / "platform/3ds/onepage.c", ENG / "platform/3ds/linearcheck.c", ENG / "platform/3ds/plays.c", ENG / "platform/3ds/opendsp.c", ENG / "platform/common/playlog.c"]
    return files


# ---------------------------------------------------------------------------- doctor

def cmd_doctor(_a):
    ok = True

    def line(name, good, hint=""):
        nonlocal ok
        print("  [%s] %s%s" % ("ok" if good else "MISSING", name, "" if good or not hint else "  -> " + hint))
        ok = ok and good

    line("port.json", CFG_PATH.exists(), "copy it from another game and edit it")
    if CFG_PATH.exists():
        import game_schema
        try:
            cfg = json.loads(CFG_PATH.read_text(encoding="utf-8"))
        except ValueError as e:
            line("port.json is JSON", False, str(e))
        else:
            errors, warnings = game_schema.validate(cfg)
            for w in warnings:
                print("  [warn] port.json: " + w)
            line("port.json fields", not errors, "; ".join(errors[:4]))
    try:
        import PIL  # noqa: F401
        line("Python Pillow", True)
    except ImportError:
        line("Python Pillow", False, "pip install pillow")
    try:
        import numpy  # noqa: F401
        has_numpy = True
    except ImportError:
        has_numpy = False
    if list((ROOT / "port/depth").glob("*.png")):  # only port/depth pictures need it (depth_file)
        line("Python NumPy (for port/depth pictures)", has_numpy, "pip install numpy")
    else:
        print("  [%s] Python NumPy (for port/depth pictures)" % ("ok" if has_numpy else "not there"))
    line("ffmpeg (sound conversion)", shutil.which("ffmpeg") is not None, "install ffmpeg and put it on PATH")
    line("devkitARM compiler", exe(sdk() / "devkitARM/bin/arm-none-eabi-gcc").exists(), "install devkitPro (3ds-dev)")
    line("citro2d", (sdk() / "libctru/include/citro2d.h").exists(), "dkp-pacman -S 3ds-dev")
    line("3dsxtool", exe(sdk() / "tools/bin/3dsxtool").exists(), "dkp-pacman -S 3ds-dev")
    line("PC compiler (MSVC or gcc)", host_compiler() is not None, "install Visual Studio Build Tools or gcc")
    from home import cia
    for tool in ("makerom", "bannertool"):  # only for .cia files
        print("  [%s] %s (for .cia files)" % ("ok" if cia.find_tool(tool) else "not there", tool))
    sd = azahar_sdmc()
    line("Azahar SD folder %s" % sd, sd.exists(), "start Azahar once, or set azahar_sdmc in port.json")
    sys.exit(0 if ok else 1)


# ---------------------------------------------------------------------------- assets

ARGB_RLE = 0x80000000  # set in the width word: the pixels are run-length coded (rle_pixels)


def rle_pixels(px):
    """pixels (ints) -> tokens: 0x80000000|n then one pixel = n copies; n then n pixels = literals.
    Fear Less!'s 8.8 MB sprite sheets read from romfs at a level start took 4 s on Azahar; coded they
    are 5-10x smaller and decode as fast as a fill (flash/flash.c embed_read)."""
    out = []
    lit = []
    i, n = 0, len(px)
    while i < n:
        j = i + 1
        p = px[i]
        while j < n and px[j] == p:
            j += 1
        if j - i >= 3:
            if lit:
                out.append(len(lit))
                out.extend(lit)
                lit = []
            out.append(ARGB_RLE | (j - i))
            out.append(p)
        else:
            lit.extend(px[i:j])
        i = j
    if lit:
        out.append(len(lit))
        out.extend(lit)
    return out


# PALETTE images (translated games): a picture of 256 colours or fewer is kept as its colours and one
# byte a pixel, the form flash.h calls PACKED; the game loads it so and never makes its 32-bit pixels
# unless it writes into it. Snailiad: 167 of 168 pictures, 15.4 MB of 32-bit pixels -> 3.9 MB; Anodyne
# 27.2 -> 6.8 MB (2026-11-23). File: width | ARGB_PALETTE | ARGB_CHECKED, height, the number of colours,
# the colours (ARGB), the index bytes (flash/flash.c embed_read).
ARGB_PALETTE = 0x40000000
ARGB_CHECKED = 0x20000000  # written by a converter that tries the palette: older files are made again
# DEFLATE (translated games): what follows the header and the palette (the index bytes, or the run-length
# codes) is [u32 deflated bytes][u32 bytes][raw deflate]. Palette files of the 23 games 23.7 -> 1.4 MB,
# 32-bit ones 5.8 -> 1.2 MB: less to read from a real SD card at a level start (2026-11-23).
ARGB_DEFLATE = 0x10000000


# more than 256 colours, but no more in any square of 32x32 pixels: PALETTE and RLE together, a palette for each square
# (tools/argb_squares.py, flash.h PACKED_SQUARES). Big Pixel Racing's track: 25.5 -> 6.7 MB in memory (2026-12-22)
ARGB_SQUARES = ARGB_RLE | ARGB_PALETTE
ARGB_TRIED = 0x08000000  # written by a converter that tries the squares and marks OPAQUE: older files are made again
# the picture's file has no alpha: Flash's bitmap is not transparent (a PNG of RGB, a JPEG; Big Pixel Racing's track)
ARGB_OPAQUE = 0x04000000


def argb_squares():
    if str(ENG / "tools") not in sys.path:
        sys.path.insert(0, str(ENG / "tools"))
    import argb_squares as squares
    return squares


# at least this many pixels of more than 256 colours: deflated without the run-length codes, whose block (as large as the
# pixels) the game needed beside them for the reading: Lume found no room for it at 64 MB (2026-12-22)
ARGB_DIRECT = 16384


def deflated(data):
    import zlib
    c = zlib.compressobj(9, zlib.DEFLATED, -15, 9)
    z = c.compress(data) + c.flush()
    return struct.pack("<II", len(z), len(data)) + z


def convert_png(src: Path, dst: Path, rle: bool = False, palette: bool = False, deflate: bool = False):
    from PIL import Image
    img = Image.open(src)
    opaque = img.mode not in ("RGBA", "LA", "PA", "RGBa", "La") and "transparency" not in img.info
    img = img.convert("RGBA")
    w, h = img.size
    raw = img.tobytes()
    px = [(raw[i + 3] << 24) | (raw[i] << 16) | (raw[i + 1] << 8) | raw[i + 2] for i in range(0, len(raw), 4)]
    colours = {}
    if palette:
        for p in px:
            if p not in colours:
                if len(colours) == 256:
                    colours = None
                    break
                colours[p] = len(colours)
    checked = (ARGB_CHECKED if palette else 0) | ARGB_TRIED | (ARGB_OPAQUE if opaque else 0)
    pack = deflated if deflate else (lambda b: b)
    flag = ARGB_DEFLATE if deflate else 0
    if palette and colours is not None:
        pal = list(colours)
        data = (struct.pack("<III", w | ARGB_PALETTE | checked | flag, h, len(pal)) + struct.pack("<%dI" % len(pal), *pal) +
                pack(bytes(colours[p] for p in px)))
    else:
        block = argb_squares().squares_block(px, w, h) if palette else None
        if block is not None:
            colours = struct.unpack_from("<I", block)[0] & 0x7FFFFFFF
            data = struct.pack("<III", w | ARGB_SQUARES | checked | flag, h, colours) + pack(block)
        elif rle and not (deflate and w * h >= ARGB_DIRECT):
            tokens = rle_pixels(px)
            data = struct.pack("<II", w | ARGB_RLE | checked | flag, h) + pack(struct.pack("<%dI" % len(tokens), *tokens))
        else:
            data = struct.pack("<II", w | checked | flag, h) + pack(struct.pack("<%dI" % len(px), *px))
    dst.parent.mkdir(parents=True, exist_ok=True)
    dst.write_bytes(data)


def write_swz(src: Path, dst: Path):
    """Build-time pre-swizzled Stage3D RGBA8 texture (<embed>.png.swz, S3T1): the exact 8x8 tiled
    morton layout and row flip of platform/3ds/stage3d_pica.inc s3d_upload_face, plus the full
    box-filtered mip chain down to 8x8 (levels generated from the tiled words like
    C3D_TexGenerateMipmap). The PICA texture cache reads it straight into C3D_Tex (level 0 only, or
    the whole chain when the texture opts into mipmapping). Images over 512 px are skipped: the
    runtime falls back to its CPU swizzle and maxSide capping. Enabled by port.json 3ds.swizzle_textures."""
    from PIL import Image
    with Image.open(src) as im:
        im = im.convert("RGBA")
        sw, sh = im.size
        raw = im.tobytes()
    tw = 1 << max(3, (sw - 1).bit_length())
    th = 1 << max(3, (sh - 1).bit_length())
    if tw > 512 or th > 512:
        if dst.exists():
            dst.unlink()
        return
    def morton(x, y):
        return ((x & 1) | ((y & 1) << 1) | ((x & 2) << 1) | ((y & 2) << 2) |
                ((x & 4) << 2) | ((y & 4) << 3))
    def tile_words(words, w, h):
        out = bytearray(w * h * 4)
        tiles_x = w >> 3
        for y in range(h):
            row = y * w
            ty = y >> 3
            ly = y & 7
            for x in range(w):
                idx = (((ty * tiles_x + (x >> 3)) << 6) | morton(x & 7, ly))
                struct.pack_into("<I", out, idx * 4, words[row + x])
        return bytes(out)
    words = [0] * (tw * th)
    for ty in range(th):
        sy = (th - 1 - ty) * sh // th
        dst_row = ty * tw
        src_row = sy * sw * 4
        for tx in range(tw):
            sx = tx * sw // tw
            off = src_row + sx * 4
            r, g, b, a = raw[off], raw[off + 1], raw[off + 2], raw[off + 3]
            words[dst_row + tx] = (r << 24) | (g << 16) | (b << 8) | a
    chunks = [tile_words(words, tw, th)]
    w, h = tw, th
    while min(w, h) > 8:
        w2, h2 = w // 2, h // 2
        nxt = [0] * (w2 * h2)
        for y in range(h2):
            r0 = (y * 2) * w
            r1 = r0 + w
            out_row = y * w2
            for x in range(w2):
                a = words[r0 + x * 2]; b = words[r0 + x * 2 + 1]
                c = words[r1 + x * 2]; d = words[r1 + x * 2 + 1]
                nxt[out_row + x] = (
                    (((a >> 24 & 255) + (b >> 24 & 255) + (c >> 24 & 255) + (d >> 24 & 255)) >> 2) << 24 |
                    (((a >> 16 & 255) + (b >> 16 & 255) + (c >> 16 & 255) + (d >> 16 & 255)) >> 2) << 16 |
                    (((a >> 8 & 255) + (b >> 8 & 255) + (c >> 8 & 255) + (d >> 8 & 255)) >> 2) << 8 |
                    (((a & 255) + (b & 255) + (c & 255) + (d & 255)) >> 2))
        chunks.append(tile_words(nxt, w2, h2))
        words, w, h = nxt, w2, h2
    payload = b"".join(chunks)
    dst.parent.mkdir(parents=True, exist_ok=True)
    # header 16 bytes: magic, tw, th, (mipLevels << 8) | format(0), reserved, payload size
    dst.write_bytes(struct.pack("<4sHHHHI", b"S3T1", tw, th, len(chunks) << 8, 0, len(payload)) + payload)

def depth_file(src: Path, dst: Path):
    """port/depth/<name>.png, grey, 0 far .. 255 near (tools/pictures/relief.py) -> assets/_depth/<name>.depth, which
    platform/common/relief.c reads frame by frame. <name>@<height>.png: its frames lie below each other, each as high as
    that; a black frame is none."""
    try:
        import numpy as np
    except ImportError:
        fail("port/depth/%s needs NumPy: pip install numpy" % src.name)
    from PIL import Image
    a = np.asarray(Image.open(src).convert("L")).astype(np.int16)
    high = int(src.stem.partition("@")[2] or a.shape[0])
    frames = [a[y:y + high] for y in range(0, a.shape[0], high)]
    out, at = [], 12 + 4 * (len(frames) + 1)
    places = [at]
    for f in frames:
        if f.any():
            left = np.concatenate([np.concatenate([[[0]], f[:-1, :1]]), f[:, :-1]], 1)  # (beside the first one: the one above)
            up = np.concatenate([left[:1], f[:-1]])
            corner = np.concatenate([up[:, :1], up[:, :-1]], 1)
            corner[0] = up[0]
            high_, low_ = np.maximum(left, up), np.minimum(left, up)
            promise = np.where(corner >= high_, low_, np.where(corner <= low_, high_, left + up - corner))
            out.append(deflated((f - promise).astype(np.uint8).tobytes())[8:])
        else:
            out.append(b"")
        at += len(out[-1])
        places.append(at)
    dst.parent.mkdir(parents=True, exist_ok=True)
    dst.write_bytes(b"DPTH" + struct.pack("<HHI", a.shape[1], high, len(frames)) + struct.pack("<%dI" % len(places), *places) + b"".join(out))


def is_palette_argb(path: Path):
    try:
        with open(path, "rb") as f:
            head = f.read(4)
        return len(head) == 4 and (struct.unpack("<I", head)[0] & ARGB_PALETTE) != 0
    except OSError:
        return False


def is_current_argb(path: Path, deflate: bool = True):
    """written by this converter (palette and squares tried, opaque marked; deflated when asked: flash.c reads both): else made
    again"""
    try:
        with open(path, "rb") as f:
            head = f.read(8)
        if len(head) != 8:
            return False
        word, high = struct.unpack("<II", head)
        if deflate and word & (ARGB_RLE | ARGB_PALETTE) == ARGB_RLE and (word & 0x03FFFFFF) * high >= ARGB_DIRECT:
            return False  # (run-length codes where convert_png writes none now)
        return (word & ARGB_CHECKED) != 0 and (word & ARGB_TRIED) != 0 and (not deflate or (word & ARGB_DEFLATE) != 0)
    except OSError:
        return False


FONT_MAGIC = 0x544E4F46  # "FONT", the first word of format 2 (flash/text.c)
FONT_VERSION = 2
FINE = 8  # a smooth font's letters are drawn this many times as large first (convert_font)
FONT_VERSION_FINE = 3  # as 2, with the 256ths of a pixel of each letter's width: a smooth font's
DEFAULT_CODEPOINTS = list(range(32, 127))  # ASCII, what a font needed before format 2
# the marks a Flash text has even when the sources spell them another way (Flash3DS's font_whitelist.py list)
TYPOGRAPHIC_CODEPOINTS = (0x0152, 0x0153, 0x2013, 0x2014, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2026, 0x20AC, 0x2122)


def typed_codepoints():
    """the Latin Extended-A letters FontGlyphs can make from a letter and an accent it knows (ş ğ İ ő; not ł or ā),
    ı and œ Œ: what a player may type into an input TextField beyond Latin-1, which no text of the game names"""
    import unicodedata
    codes = {ord("ı"), ord("œ"), ord("Œ")}
    for code in range(0x100, 0x180):
        parts = unicodedata.normalize("NFD", chr(code))
        if len(parts) >= 2 and ord(parts[0]) < 0x80 and parts[0].isalpha() and all(ord(m) in PIXEL_MARKS for m in parts[1:]):
            codes.add(code)
    return codes


def font_codepoints(texts, typed=False):
    """the code points the fonts need: ASCII, Latin-1, the common typographic marks, and every printable
    character of the given texts (the game's strings and data files; Flash3DS's font whitelist idea); with typed
    (the game has an input TextField), the letters typed_codepoints() names too"""
    import unicodedata
    codes = set(DEFAULT_CODEPOINTS) | set(range(160, 256)) | set(TYPOGRAPHIC_CODEPOINTS)
    if typed:
        codes |= typed_codepoints()
    for text in texts:
        for ch in text:
            code = ord(ch)
            if code <= 0x10FFFF and not 0xD800 <= code <= 0xDFFF and (ch.isalnum() or unicodedata.category(ch)[0] in "MPSZ"):
                codes.add(code)
    return sorted(codes)


FONT_SYNTH = 2  # the made letters' version (FontGlyphs): a change makes the fonts again
# accents a font may have as letters of their own, by the combining mark of a letter's decomposition (NFD)
SPACING_MARKS = {0x300: "`", 0x301: "´", 0x302: "^", 0x303: "~", 0x306: "˘", 0x307: "˙", 0x308: "¨",
                 0x30A: "˚", 0x30B: "˝", 0x30C: "ˇ", 0x327: "¸", 0x328: "˛"}
MARKS_BELOW = (0x327, 0x328)
# the same accents as pixels, for a font that has not got them: (x, y) in units of size / 8
PIXEL_MARKS = {0x300: ((0, 0), (1, 1)), 0x301: ((1, 0), (0, 1)), 0x302: ((1, 0), (0, 1), (2, 1)),
               0x303: ((1, 0), (2, 0), (0, 1), (3, 0)), 0x306: ((0, 0), (2, 0), (1, 1)), 0x307: ((0, 0),),
               0x308: ((0, 0), (2, 0)), 0x30A: ((1, 0), (0, 1), (2, 1), (1, 2)), 0x30B: ((1, 0), (0, 1), (3, 0), (2, 1)),
               0x30C: ((0, 0), (2, 0), (1, 1)), 0x327: ((1, 0), (1, 1), (0, 2)), 0x328: ((1, 0), (0, 1), (1, 2), (2, 2))}


class FontGlyphs:
    """the pictures of a font's letters; a letter the font has not got is made from what it has (ADAPTATION: the
    game's own font, for texts of the port's languages): an accented letter from its letter and its accent (the font's
    own, else a few pixels), ı from i without its dot, İ from I and a dot, œ Œ from o e / O E, « » from < >, ß as s s, ¡ ¿ from ! ? turned round"""

    def __init__(self, font, size, smooth=False):
        from PIL import Image, ImageDraw
        self.Image, self.ImageDraw = Image, ImageDraw
        self.font, self.size, self.smooth = font, size, smooth
        self.ascent, self.descent = font.getmetrics()
        self.pad = size  # room above the line for an accent over a capital
        self.unit = max(1, size // 8)
        # what the font draws for a letter it has not got (its .notdef): a private-use code point no font has
        self.missing = self.render("")[0].tobytes(), int(round(font.getlength("")))

    def render(self, ch):
        advance = int(round(self.font.getlength(ch)))
        img = self.Image.new("L", (max(1, advance + 2 * self.size), self.ascent + self.descent + 2 * self.pad), 0)
        draw = self.ImageDraw.Draw(img)
        draw.fontmode = "L" if self.smooth else "1"  # pixel fonts: no smoothing; SWF system fonts: antialiased
        draw.text((0, self.pad), ch, font=self.font, fill=255)
        return img, advance

    def has(self, ch):
        img, advance = self.render(ch)
        return (img.tobytes(), advance) != self.missing or not ch.strip()

    def glyph(self, ch):
        """(picture, advance): the picture has the line's top at y = pad"""
        if self.has(ch):
            return self.render(ch)
        made = self.make(ch)
        return made if made is not None else self.render(ch)

    def paste(self, dst, src, x, y):
        """src's ink onto dst at x, y (the lighter pixel of the two)"""
        from PIL import ImageChops
        layer = self.Image.new("L", dst.size, 0)
        layer.paste(src, (x, y))
        return ImageChops.lighter(dst, layer)

    def make(self, ch):
        import unicodedata
        two = {"œ": "oe", "Œ": "OE", "«": "<<", "»": ">>"}.get(ch)
        if two is not None and all(self.has(c) for c in two):
            a, wa = self.render(two[0])
            b, wb = self.render(two[1])
            step = wa - (self.unit if two[0] in "oO" else max(1, wa // 2))
            return self.paste(a, b, step, 0), step + wb
        if ch == "ß" and self.has("s"):
            a, wa = self.render("s")
            return self.paste(a, a, wa, 0), 2 * wa
        if ch in "¡¿" and self.has("!?"["¡¿".index(ch)]):  # upside down, its top where a small letter's is
            img, advance = self.render("!?"["¡¿".index(ch)])
            box, small = img.getbbox(), self.render("x")[0].getbbox()
            if box is None or small is None:
                return None
            turned = self.Image.new("L", img.size, 0)
            turned.paste(img.crop(box).rotate(180), (box[0], min(small[1], img.size[1] - (box[3] - box[1]))))
            return turned, advance
        if ch == "ı" and self.has("i"):  # dotless i: the i without what is above its first empty row
            img, advance = self.render("i")
            box = img.getbbox()
            if box is None:
                return None
            rows = [any(img.getpixel((x, y)) for x in range(box[0], box[2])) for y in range(box[1], box[3])]
            gap = next((k for k in range(1, len(rows)) if not rows[k] and rows[k - 1]), None)
            if gap is None:
                return img, advance
            ink = next(k for k in range(gap, len(rows)) if rows[k])
            img.paste(0, (0, 0, img.size[0], box[1] + ink))
            return img, advance
        parts = unicodedata.normalize("NFD", "İ" if ch == "İ" else ch)
        if len(parts) < 2 or not self.has(parts[0]):
            return None
        above = any(ord(m) not in MARKS_BELOW for m in parts[1:])
        img, advance = (self.make("ı") if parts[0] == "i" and above else None) or self.render(parts[0])
        for mark in map(ord, parts[1:]):
            if mark not in PIXEL_MARKS:
                return None
            box = img.getbbox() or (0, self.pad, advance, self.pad + self.ascent)
            spacing = SPACING_MARKS.get(mark)
            if spacing is not None and self.has(spacing) and spacing.strip():
                m_img, _a = self.render(spacing)
                mb = m_img.getbbox()
                piece = m_img.crop(mb)
            else:
                u = self.unit
                cells = PIXEL_MARKS[mark]
                w = (max(x for x, _y in cells) + 1) * u
                h = (max(y for _x, y in cells) + 1) * u
                piece = self.Image.new("L", (w, h), 0)
                for x, y in cells:
                    piece.paste(255, (x * u, y * u, x * u + u, y * u + u))
            cx = (box[0] + box[2]) // 2 - piece.size[0] // 2
            if mark in MARKS_BELOW:
                y = box[3] - (self.unit if mark == 0x328 else 0)
            else:
                y = box[1] - self.unit - piece.size[1]
            img = self.paste(img, piece, max(0, cx), max(0, y))
        return img, advance


def convert_font(ttf: Path, name: str, size: int, out_dir: Path, codepoints=None, smooth=False, lines=None):
    """<name>_<size>.font, format 2: ascent, descent, line height, then for every code point (default:
    ASCII 32..126) its glyph as 8-bit alpha, sorted. flash/text.c reads it (and the older format 1).
    smooth: format 3, each width has its 256ths of a pixel too (FONT_VERSION_FINE).
    lines: (ascent, descent) of a line for a size of 1, as the SWF's font names them; else the font file's own."""
    from PIL import ImageFont
    codepoints = sorted(set(DEFAULT_CODEPOINTS if codepoints is None else codepoints))
    font = ImageFont.truetype(str(ttf), size)
    ascent, descent = font.getmetrics()
    # FreeType fits a letter's shape and width to whole pixels, Flash does not: a smooth font is drawn FINE times as large and
    # made smaller, and its widths keep their fraction
    fine = FINE if smooth else 1
    big = ImageFont.truetype(str(ttf), size * fine) if smooth else font
    glyphs = FontGlyphs(big, size * fine, smooth=smooth)

    def width(advance):
        return struct.pack(">H", min(int(round(advance * 256 / fine)), 0xFFFF)) if smooth else struct.pack("<B", min(advance, 255))

    def smaller(img):
        """a FINE times larger picture, its baseline put on a pixel's edge"""
        from PIL import Image
        w, h = img.size[0] // fine + 1, img.size[1] // fine + 2
        whole = Image.new("L", (w * fine, h * fine), 0)
        whole.paste(img, (0, ascent * fine - glyphs.ascent))
        return whole.resize((w, h), Image.BOX)

    up, down = (int(round(m * size)) for m in lines) if lines else (ascent, descent)
    out = bytearray(struct.pack("<IIiiiI", FONT_MAGIC, FONT_VERSION_FINE if smooth else FONT_VERSION, up, down, up + down, len(codepoints)))
    for code in codepoints:
        img, advance = glyphs.glyph(chr(code))
        if smooth:
            img = smaller(img)
        out += struct.pack("<I", code)
        bbox = img.getbbox()
        if bbox is None:
            out += width(advance) + struct.pack("<BBbb", 0, 0, 0, 0)
            continue
        x0, y0, x1, y1 = bbox
        glyph = img.crop(bbox)
        out += width(advance) + struct.pack("<BBbb", x1 - x0, y1 - y0, x0, y0 - glyphs.pad // fine - ascent)
        out += glyph.tobytes()
    out_dir.mkdir(parents=True, exist_ok=True)
    (out_dir / f"{name}_{size}.font").write_bytes(bytes(out))


def convert_audio(src: Path, dst: Path):
    """MP3/WAV -> raw signed 16-bit little-endian mono 22050 Hz (what platform/3ds/media.c plays)"""
    ffmpeg = shutil.which("ffmpeg")
    if ffmpeg is None:
        print("  ffmpeg not found: %s skipped (the game will be silent)" % src.name)
        return
    dst.parent.mkdir(parents=True, exist_ok=True)
    subprocess.run([ffmpeg, "-loglevel", "error", "-y", "-i", str(src), "-f", "s16le", "-acodec", "pcm_s16le",
                    "-ac", "1", "-ar", "22050", str(dst)], check=True)


# The 3DS DSP mixes everything at ~32728 Hz: a sound of that rate is played 1:1 (no resampling on the
# console); a higher rate would only be resampled down there. A source of a lower rate keeps its rate.
DSP_RATE = 32728


def dspenc_tool():
    """tools/dspadpcm (gc-dspadpcm-encode, MIT, + dspenc.c) built for this PC once, into build/tools"""
    srcs = [ENG / "tools/dspadpcm/grok.c", ENG / "tools/dspadpcm/dspenc.c"]
    exe = ENG / "build" / "tools" / ("dspenc.exe" if os.name == "nt" else "dspenc")
    if exe.exists() and all(exe.stat().st_mtime >= s.stat().st_mtime for s in srcs):
        return exe
    exe.parent.mkdir(parents=True, exist_ok=True)
    if os.name == "nt" and vcvars() is not None:
        bat = exe.parent / "dspenc_build.bat"
        bat.write_text('@echo off\ncall "%s" >nul\ncl /nologo /O2 /std:c11 /D_CRT_SECURE_NO_WARNINGS %s /Fe"%s" /Fo"%s\\\\" >"%s" 2>&1\n'
                       % (vcvars(), " ".join('"%s"' % s for s in srcs), exe, exe.parent, exe.parent / "dspenc_build.log"),
                       encoding="utf-8")
        r = subprocess.run([str(bat)], cwd=exe.parent)
    else:
        cc = shutil.which("cc") or shutil.which("gcc") or shutil.which("clang")
        r = subprocess.run([cc, "-O2", "-std=gnu11", "-o", str(exe)] + [str(s) for s in srcs] + ["-lm"])
    if r.returncode != 0 or not exe.exists():
        sys.exit("dspenc (the ADPCM encoder, tools/dspadpcm) did not build: see %s" % (exe.parent / "dspenc_build.log"))
    return exe


def convert_audio_dsp(src: Path, dst: Path):
    """MP3/WAV -> .dsp: DSP-ADPCM (tools/dspadpcm/dspenc.c: the format) at the best the console plays:
    the DSP's own rate (DSP_RATE) or the source's if lower, resampled with soxr at 28 bits; stereo when the
    source is stereo and its two channels differ (each channel is a DSP voice). platform/3ds/media.c plays
    it on the DSP. (convert_audio: the raw .pcm of the translator tests.)"""
    ffmpeg, ffprobe = shutil.which("ffmpeg"), shutil.which("ffprobe")
    if ffmpeg is None or ffprobe is None:
        print("  ffmpeg / ffprobe not found: %s skipped (the game will be silent)" % src.name)
        return
    probe = subprocess.run([ffprobe, "-v", "error", "-select_streams", "a:0", "-show_entries",
                            "stream=sample_rate,channels:format=duration", "-of", "default=nw=1", str(src)],
                           capture_output=True, text=True).stdout
    info = dict(line.split("=", 1) for line in probe.split() if "=" in line)
    try:
        rate = min(DSP_RATE, int(info.get("sample_rate", DSP_RATE)))
        channels = 2 if int(info.get("channels", 1)) >= 2 else 1
    except ValueError:
        rate, channels = DSP_RATE, 1
    dst.parent.mkdir(parents=True, exist_ok=True)
    raw = dst.with_name(dst.name + ".raw")
    subprocess.run([ffmpeg, "-loglevel", "error", "-y", "-i", str(src), "-af", "aresample=resampler=soxr:precision=28",
                    "-f", "s16le", "-acodec", "pcm_s16le", "-ac", str(channels), "-ar", str(rate), str(raw)], check=True)
    if channels == 2:
        import array
        a = array.array("h")
        a.frombytes(raw.read_bytes())
        if a[0::2] == a[1::2]:  # a stereo file with the same sound on both sides: one voice is enough
            channels = 1
            raw.write_bytes(a[0::2].tobytes())
    try:
        subprocess.run([str(dspenc_tool()), str(raw), str(channels), str(rate), str(dst)], check=True)
    finally:
        raw.unlink(missing_ok=True)


def newer(src: Path, dst: Path):
    return (not dst.exists()) or dst.stat().st_mtime < src.stat().st_mtime


class Sources:
    """which files of assets/ are to be made again: those whose source file is not the one they were made from. By
    content (assets/.sources_manifest: "path<tab>SHA-1 of the source"), not by the files' times: a git checkout gives
    them any order."""

    def __init__(self, manifest):
        self.manifest, self.old, self.new = manifest, {}, {}
        if manifest.exists():
            for line in manifest.read_text(encoding="utf-8").splitlines():
                name, _tab, made_from = line.partition("\t")
                if name:
                    self.old[name] = made_from

    def stale(self, dst, *sources, salt=b""):
        """notes that dst is made from these files (and this salt: settings the files do not hold). True: it has to be made now"""
        h = hashlib.sha1()
        h.update(salt)
        for s in sources:
            data = s.read_bytes()
            h.update(data.replace(b"\r\n", b"\n") if s.suffix in (".c", ".as") else data)
        name = dst.relative_to(ROMFS).as_posix()
        self.new[name] = h.hexdigest()
        if not dst.exists():
            return True
        was = self.old.get(name)
        return was != self.new[name] if was else any(newer(s, dst) for s in sources)  # (a manifest without sums)

    def save(self):
        """the sources that are gone leave no file"""
        for name in sorted(set(self.old) - set(self.new)):
            gone = ROMFS / name
            if gone.is_file():
                gone.unlink()
                print("  removed %s (its source is gone or the game does not name it)" % name)
                for up in gone.parents:
                    if up == ROMFS or any(up.iterdir()):
                        break
                    up.rmdir()
        self.manifest.parent.mkdir(parents=True, exist_ok=True)
        self.manifest.write_text("".join("%s\t%s\n" % x for x in sorted(self.new.items())), encoding="utf-8", newline="\n")


def cmd_assets(_a):
    return assets_translated()


# ---------------------------------------------------------------------------- translated mode

def tr_sources():
    """the game's ActionScript (port.json "translated": {"src"}; default original_swf/scripts, the
    decompiled SWF, else asset_root) and its AS3 libraries ("libraries": a list; the old "flixel" is
    still read; default: the framework sources inside the game, else the standard Flixel 2.55)"""
    src = TCFG.get("src")
    if src is None:
        src = "original_swf/scripts" if (ROOT / "original_swf/scripts").exists() else CFG.get("asset_root", "original/src")
    src = ROOT / src
    if not src.exists():
        fail("translated sources %s do not exist (port.json \"translated\": {\"src\": ...})" % src)
    libraries = TCFG.get("libraries")
    if libraries is None and TCFG.get("flixel") is not None:
        libraries = [TCFG["flixel"]]
    if libraries is None:
        found = sorted(src.rglob("FlxG.as"), key=lambda f: len(f.parts))
        # no library named: the framework sources inside the game are used, else the standard Flixel 2.55
        # (tools/flixel_src/README.md). This old default knows Flixel; another framework sets "libraries".
        libraries = [found[0].parent if found else ENG / "tools/flixel_src/2.55/org/flixel"]
    return src, [ROOT / l for l in libraries] + [folder for _file, _base, folder in embedded_movies(src)]


def layer_wrappers():
    """the PortHooks_layer wrappers of port.json "layers" (tools/port_layers.py)"""
    import port_layers
    return port_layers.wrappers(TR / "game/gen", BUILD, CFG.get("layers") or [], fail)


def package_base(folder):
    """as tools/as2c/as2c.py package_base: the folder the package names start from (org/flixel -> above org)"""
    sys.path.insert(0, str(ENG / "tools/as2c"))
    from as2c import package_base as base
    return base(folder)


def class_after(text):
    """the name of the first class declared in text, as the translator keeps it: FFDec writes a name that is no AS3
    identifier between section signs (as3 parse.py section_name)"""
    name = re.search(r"class\s+(§[^§\n]*§|[\w$]+)", text).group(1)
    if not name.startswith("§"):
        return name
    sys.path.insert(0, str(ENG / "tools/as2c"))
    from parse import section_name
    return section_name(name[1:-1])


def swf_roots(src):
    """the classes the Flash compiler starts linking from: the [SWF] class and its [Frame] factoryClass"""
    roots = []
    for f in sorted(src.rglob("*.as")):
        text = f.read_text(encoding="utf-8", errors="replace")
        m = re.search(r"\[SWF\s*\(([^)]*)\)\]", text)
        if not m:
            continue
        roots.append(class_after(text[m.end():]))
        fr = re.search(r'\[Frame\s*\(\s*factoryClass\s*=\s*"([\w.]+)"', text)
        if fr:
            roots.append(fr.group(1).split(".")[-1])
    return roots


def movie_class_name(url):
    """the class Loader.as looks up for a loaded SWF's URL (Loader.movieClassName: the same rule)"""
    while url.startswith("./"):
        url = url[2:]
    return "LoadedMovie_" + "".join(c if c.isascii() and c.isalnum() else "_" for c in url)


_EMBEDDED = {}
_TEXT_MOVIES = {}  # the SWF made from a text -> (the text, whether it was deflated)


def text_movies(folder):
    """the SWFs a program keeps as Base64 text in its own code, deflated or not (Battle Panic's publisher logo): written
    to build/movies/_texts/. The class behind them is the game's: it decodes the text itself (embedded_texts)"""
    out = []
    for f in sorted(folder.rglob("*.as")):
        code = f.read_text(encoding="utf-8", errors="replace")
        for text in re.findall(r'"([A-Za-z0-9+/]{1000,}={0,2})"', code):
            try:
                data = base64.b64decode(text + "=" * (-len(text) % 4))
                deflated = data[:1] == b"\x78"
                if deflated:
                    data = zlib.decompress(data)
            except (ValueError, zlib.error):
                continue
            if data[:3] not in (b"FWS", b"CWS", b"ZWS"):
                continue
            swf = BUILD / "movies" / "_texts" / ("text_%s.swf" % hashlib.sha256(data).hexdigest()[:12])
            if not swf.is_file():
                swf.parent.mkdir(parents=True, exist_ok=True)
                swf.write_bytes(data)
            if swf not in out:
                out.append(swf)
            _TEXT_MOVIES[swf] = (text, deflated)
    return out


def embedded_texts(src):
    """{a text of the code that holds a translated SWF: (the SWF, its base, the text of its stub)}"""
    out = {}
    for f, base, _folder in embedded_movies(src):
        if f in _TEXT_MOVIES:
            import export_timeline
            text, deflated = _TEXT_MOVIES[f]
            data = export_timeline.stub(f, base)
            out[text] = (f, base, base64.b64encode(zlib.compress(data) if deflated else data).decode("ascii"))
    return out


def exported_class(f, folder):
    """the class of an exported source: its first line names it (tools/as3export; the file of a name that is no
    identifier is script.as, script_2.as...), else its path"""
    with open(f, encoding="utf-8", errors="replace") as text:
        first = text.readline()
    m = re.match(r"// (\S+)\s*$", first)
    return m.group(1) if m else ".".join(f.relative_to(folder).with_suffix("").parts)


def embedded_movies(src):
    """port.json "translated": {"embedded": true, or a list of file names}: the SWFs embedded in the game's code
    ([Embed] of a ByteArray; tools/as3export writes them as _assets/<n>_<class>.bin; or a text, text_movies), which Loader.loadBytes loads. Each is
    exported to build/movies/<file name>, one more library, and its characters join the game's timeline. An AVM1 SWF
    (sponsors' intros) is left as it is. -> [(the SWF, what is added to its character ids, its sources)]"""
    wanted = TCFG.get("embedded")
    if not wanted or timeline_swf() is None:
        return []
    if src in _EMBEDDED:
        return _EMBEDDED[src]
    import export_timeline
    found, folders, look = [], [], [src]
    # a class that is there already is used, not the second SWF's of that name (one ApplicationDomain)
    classes = {exported_class(f, src) for f in src.rglob("*.as")}
    names = {f.name for f in src.glob("_assets/*.bin")}
    if isinstance(wanted, list) and set(wanted) - names:
        fail("port.json translated.embedded: no such file in %s/_assets: %s" % (src, ", ".join(sorted(set(wanted) - names))))
    while look:
        here = look.pop(0)
        for f in sorted(here.glob("_assets/*.bin")) + (text_movies(here) if wanted is True else []):
            with open(f, "rb") as file:
                if file.read(3) not in (b"FWS", b"CWS", b"ZWS"):
                    continue
            if (isinstance(wanted, list) and f.name in names and f.name not in wanted) or _swf_is_avm1(f):
                continue
            folder = BUILD / "movies" / f.stem
            export_movie(f, folder)
            for source in sorted(folder.rglob("*.as")):
                name = exported_class(source, folder)
                if name in classes:
                    source.unlink()
                classes.add(name)
            found.append(f)
            folders.append(folder)
            look.append(folder)
    placed = export_timeline.bases([timeline_swf(), *found])[1:] if found else []
    _EMBEDDED[src] = [(f, base, folder) for (f, base), folder in zip(placed, folders)]
    return _EMBEDDED[src]


def export_movie(swf, folder):
    """the SWF's classes in folder, written again when the SWF or tools/as3export changed"""
    stamp = folder / ".exported_from"
    tool = max(p.stat().st_mtime_ns for p in (ENG / "tools/as3export").glob("*.py"))
    key = "%s %d %d %d" % (swf.resolve(), swf.stat().st_size, swf.stat().st_mtime_ns, tool)
    if not stamp.is_file() or stamp.read_text(encoding="utf-8") != key:
        shutil.rmtree(folder, ignore_errors=True)
        run([sys.executable, ENG / "tools/as3export/export_as3.py", swf, folder])
        stamp.write_text(key, encoding="utf-8")


def embedded_stubs(src):
    """{an embedded SWF that was translated: what the game's files have in its place (export_timeline.stub)}"""
    out = {}
    for f, base, _folder in embedded_movies(src):
        import export_timeline
        dst = BUILD / "movies" / "_stubs" / f.name
        data = export_timeline.stub(f, base)
        if not dst.is_file() or dst.read_bytes() != data:
            dst.parent.mkdir(parents=True, exist_ok=True)
            dst.write_bytes(data)
        out[f] = dst
    return out


def movie_list():
    """port.json "translated": {"movies"} as [(number, wrapper class, SWF path)]: the number is the movie's part of
    its character ids (SwfTimeline.MOVIE * number; 0 is the game's own SWF), its timeline is in
    movie_folder(wrapper class)"""
    out = []
    for n, (url, path) in enumerate(sorted((TCFG.get("movies") or {}).items()), 1):
        swf = ROOT / path
        if not swf.is_file():
            fail("port.json translated.movies: %s does not exist" % swf)
        out.append((n, movie_class_name(url), swf))
    return out


def movie_folder(name):
    """where a loaded SWF's timeline.bin, pictures and sounds are in the game's files (SwfTimeline.addMovie)"""
    return "_swf/movies/%s/" % name


def translated_movies():
    """port.json "translated": {"movies": {"url": "path/to/child.swf"}}: SWFs the game loads with Loader.load.
    Each is exported (tools/as3export) to build/movies/<class>, and a class LoadedMovie_<url> is written beside
    them: its static `document` is the SWF's document class, which Loader.load(url) makes as the loaded content,
    and it hooks the SWF's own timeline in (tools/swftimeline/symbols.py movie_hooks), which cmd_assets exports.
    -> [(library folder, root class name)]"""
    movies = movie_list()
    if not movies or avm1_player():  # (an AS2 game's have no classes: avm1_loads)
        return []
    sys.path.insert(0, str(ENG / "tools/swftimeline"))
    import symbols
    loaders = BUILD / "movies" / "_loaders"
    loaders.mkdir(parents=True, exist_ok=True)
    out = [(loaders, None)]
    for number, name, swf in movies:
        scripts = BUILD / "movies" / name
        export_movie(swf, scripts)
        doc = None
        for f in sorted(scripts.rglob("*.as")):
            text = f.read_text(encoding="utf-8", errors="replace")
            m = re.search(r"\[SWF\s*\(([^)]*)\)\]", text)
            if m:
                pkg = re.search(r"package\s*([\w.]*)", text)
                cls = class_after(text[m.end():])
                doc = (pkg.group(1) + "." + cls) if pkg and pkg.group(1) else cls
                break
        if doc is None:
            fail("port.json translated.movies: %s has no document class ([SWF] metadata) after export" % swf)
        short = doc.split(".")[-1]
        hook_imports, hooks = symbols.movie_hooks(swf, scripts, short, number, movie_folder(name))
        imports = (["\timport %s;" % doc] if "." in doc else []) + hook_imports
        # not a subclass of the document class: Loader makes the document class itself, so the content is what
        # Flash gives (getQualifiedClassName(loader.content) is the SWF's class, not LoadedMovie_...)
        wrapper = "\n".join(["// written by port.py from port.json translated.movies: do not edit", "package", "{",
                              *imports, "", "\tpublic class %s" % name, "\t{",
                              "\t\t// the SWF's document class: Loader makes one as the loaded content",
                              "\t\tpublic static var document:Class = %s;" % short, "", *hooks,
                              "\t}", "}", ""])
        write_if_changed(loaders / (name + ".as"), wrapper)
        out.append((scripts, name))
    return out


def avm1_loads(folder):
    """the SWFs an AS2 game loads (loadMovie, MovieClipLoader; port.json "translated": {"movies"}): the tables of each, and
    movie_loads.c with the list of them (as3/avm1.h avm1_loads), in folder"""
    movies = movie_list()
    urls = {movie_class_name(url): url for url in TCFG.get("movies") or {}}
    for number, name, swf in movies:
        run([sys.executable, ENG / "tools/avm1/avm1c.py", swf, "--load", str(number), urls[name], movie_folder(name),
             "--out", folder / ("movie_load%d.c" % number)])
    text = ["/* written by tools/port.py from port.json translated.movies: do not edit */", '#include "avm1.h"', ""]
    text += ["extern const Avm1Load avm1_load_%d;" % number for number, _name, _swf in movies]
    text += ["const Avm1Load *const avm1_loads[] = {%s};" % (", ".join("&avm1_load_%d" % m[0] for m in movies) or "NULL"),
             "const int avm1_loadCount = %d;" % len(movies), ""]
    (folder / "movie_loads.c").write_text("\n".join(text), encoding="utf-8", newline="\n")


def swf_document(src):
    """(document class, width, height, colour, frame rate) from [SWF(...)] and its [Frame(factoryClass)]"""
    for f in sorted(src.rglob("*.as")):
        text = f.read_text(encoding="utf-8", errors="replace")
        m = re.search(r"\[SWF\s*\(([^)]*)\)\]", text)
        if not m:
            continue
        args = dict(re.findall(r'(\w+)\s*=\s*"([^"]*)"', m.group(1)))
        cls = class_after(text[m.end():])
        fr = re.search(r'\[Frame\s*\(\s*factoryClass\s*=\s*"([\w.]+)"', text)
        doc = fr.group(1).split(".")[-1] if fr else cls
        color = args.get("backgroundColor", "#FFFFFF").replace("#", "").replace("0x", "")
        return doc, int(float(args.get("width", 550))), int(float(args.get("height", 400))), int(color, 16), float(args.get("frameRate", 24))
    return None


TR_GAME_H = """/* written by tools/port.py: a translated game */
#ifndef GAME_H
#define GAME_H
#include "as3/as3rt.h"
#include "flash/flash.h"
#include "flash/text.h"
#include "flash/stage3d.h"
#include "flash/pbj.h"
#include "flash/filters.h"
#include "flash/sound_backend.h"
#include "gen/gen.h"
#endif
"""

# generated/game/gen/PortHooks.c: the default per-game hooks (platform/flash/port_hooks.h); a game replaces
# them in port/ (port_override.py) like any generated function
PORT_HOOKS_C = """/* PortHooks.c (written by tools/port.py: the default per-game hooks, platform/flash/port_hooks.h;
   a game replaces them in port/common, port/3ds or port/pc) */
#include "../game.h"
#include "platform/flash/port_hooks.h"

bool PortHooks_drawBottom(BitmapData *dst)
{
	(void)dst;
	return false; /* the lower screen shows the stage */
}

bool PortHooks_layer(void *object, float *depth)
{
	(void)object, (void)depth;
	return true; /* (asked only when the game's port/ has its own: port_hooks.h) */
}

void PortHooks_drawOver(BitmapData *stage)
{
	(void)stage;
}
"""


def port_state_c(hooks, gen_h=""):
    """PortHooks_state's default (port_hooks.h): the game's current state object, from port.json
    "hooks": {"state": {"class": "FlxG", "member": "state", "game": "_game"}}. The platform only asks;
    the framework's names are the game's configuration, never the engine's. gen_h: the translated gen.h; when it
    has the member as a static object variable or getter (and the game one as a variable), they are used by their C
    names: a game's port/ asks for the state for each sprite every frame (PORT_STATE), and the lookup by name was two
    dyn_gets a call (2026-12-10)."""
    h = (hooks or {}).get("state")
    if not h:
        return """
Any PortHooks_state(void)
{
	return ANY_NULL; /* no state configured (port.json "hooks") */
}
"""
    klass, member, game = h["class"], h["member"], h.get("game")
    getter = re.search(r"^\w+ \*%s_get_%s\(void\);$" % (re.escape(klass), re.escape(member)), gen_h, re.M)
    var = re.search(r"^extern \w+ \*%s_%s;$" % (re.escape(klass), re.escape(member)), gen_h, re.M)
    game_var = re.search(r"^extern \w+ \*%s_%s;$" % (re.escape(klass), re.escape(game)), gen_h, re.M) if game else None
    if (getter or var) and (game_var or not game):
        guard = """	if (%s_%s == NULL) {
		return ANY_NULL; /* the framework has no state yet (a preloader) */
	}
""" % (klass, game) if game else ""
        read = "%s_get_%s()" % (klass, member) if getter else "%s_%s" % (klass, member)
        return """
Any PortHooks_state(void)
{
	/* by the translated C names (port.py port_state_c): no lookup by name, it is asked for each sprite */
%s	return any_obj(%s);
}
""" % (guard, read)
    decl = "\tstatic bool looked, hasState%s;\n" % (", hasGame" if game else "")
    game_look = "\t\t\thasGame = dyn_has(any_class(stateClass), any_str(\"%s\"));\n" % game if game else ""
    guard = """	if (hasGame && dyn_get(any_class(stateClass), "%s").tag != ANY_T_OBJ) {
		return ANY_NULL; /* the framework has no state yet (a preloader) */
	}
""" % game if game else ""
    return """
Any PortHooks_state(void)
{
	static const As3Class *stateClass;
%s	if (!looked) {
		looked = true;
		stateClass = as3_class_named("%s");
		if (stateClass != NULL) {
			hasState = dyn_has(any_class(stateClass), any_str("%s"));
%s		}
	}
	if (!hasState) {
		return ANY_NULL;
	}
%s	Any s = dyn_get(any_class(stateClass), "%s");
	return s.tag == ANY_T_OBJ ? s : ANY_NULL;
}
""" % (decl, klass, member, game_look, guard, member)

BUTTON_NAMES = ["A", "B", "X", "Y", "L", "R", "ZL", "ZR", "UP", "DOWN", "LEFT", "RIGHT", "SELECT", "START", "TOUCH",
                "CSTICK_UP", "CSTICK_DOWN", "CSTICK_LEFT", "CSTICK_RIGHT",  # the C-stick: New 3DS only
                "CPAD_UP", "CPAD_DOWN", "CPAD_LEFT", "CPAD_RIGHT",
                "DPAD_UP", "DPAD_DOWN", "DPAD_LEFT", "DPAD_RIGHT"]


def flash_game_c(title, doc, w, h, color, fps, keys, focus=None, touch=None, screens=None, languages=(), url=None, clock=None, network=False, capture=False, film=False):
    """generated/game/flash_game.c: Flash_game (platform/flash/flash_port.h)"""
    lines = ["/* written by tools/port.py --mode translated from the [SWF] metadata and port.json: do not edit */",
             '#include "platform/flash/flash_port.h"', ""]
    key_ref = "NULL"
    if keys:
        rows = []
        def cstr(s):
            return "NULL" if s is None else '"%s"' % s.replace("\\", "\\\\").replace('"', '\\"')
        for row in keys:
            button, code = row[0], row[1]
            state, label = (list(row[2:]) + [None, None])[:2]
            if button.upper() not in BUTTON_NAMES:
                fail("port.json 3ds.keys: unknown button %s (%s)" % (button, " ".join(BUTTON_NAMES)))
            rows.append("\n\t{PORT_BTN_%s, %d, %s, %s}" % (button.upper(), int(code), cstr(state), cstr(label)))
        lines.append("static const FlashKey keys[] = {%s,\n\t{0, 0, NULL, NULL}};" % ",".join(rows))
        key_ref = "keys"
    focus_c = "{NULL, NULL, 0}"
    if focus:
        focus_c = '{"%s", "%s", %d}' % (focus["state"], focus["object"], int(focus.get("dy", 0)))
    touch = touch or {}
    for k in touch:
        if k not in ("click_on_release", "aim", "cursor"):
            fail("port.json 3ds.touch: unknown setting %s (click_on_release, aim, cursor)" % k)
    release = touch.get("click_on_release") or []
    if isinstance(release, str) or not all(isinstance(s, str) for s in release):
        fail('port.json 3ds.touch.click_on_release: a list of FlxState class names, or ["*"]')
    if release:
        lines.append("static const char *const clickOnRelease[] = {%s, NULL};" % ", ".join('"%s"' % s for s in release))
    aim = touch.get("aim") or []
    if isinstance(aim, str) or not all(isinstance(s, str) for s in aim):
        fail('port.json 3ds.touch.aim: a list of FlxState class names, or ["*"]')
    if aim and not any(k[1] == 65536 and (len(k) < 4 or k[3] is None) for k in keys or []):
        fail('port.json 3ds.touch.aim: no button is the mouse button, so nothing could be shot: add ["L", 65536] and ["R", 65536] to 3ds.keys')
    if aim:
        lines.append("static const char *const aimStates[] = {%s, NULL};" % ", ".join('"%s"' % s for s in aim))
    if screens not in (None, "tall"):
        fail('port.json 3ds.screens: "tall" (a portrait stage over both screens) or nothing')
    if screens == "tall" and not (w <= 400 and 240 < h <= 480):
        fail('port.json 3ds.screens "tall": the stage is %dx%d; it must fit 400x480 and be higher than 240' % (w, h))
    if clock not in (None, "frames"):
        fail('port.json 3ds.clock: "frames" (getTimer goes on by one frame a frame) or nothing')
    if languages:
        # port/lang: code, name, ..., NULL (flash_port.h Flash_game.languages)
        lines.append("static const char *const languages[] = {%s, NULL};" % ", ".join(
            "%s, %s" % (c_string(code), c_string(name)) for code, name in languages))
    lines.append('const FlashGame Flash_game = {"%s", "%s", %d, %d, 0x%06X, %r, %s, %s, %s, %s, %s, %s, %s, %s, %s, %s, %s, %s};' % (
        title.replace('"', "'"), doc, w, h, color, float(fps), key_ref, focus_c, "clickOnRelease" if release else "NULL",
        "false" if touch.get("cursor", True) else "true", "true" if screens == "tall" else "false",
        "languages" if languages else "NULL", c_string(url) if url else "NULL", "true" if clock else "false",
        "true" if network else "false", "true" if capture else "false", "true" if film else "false", "aimStates" if aim else "NULL"))
    return "\n".join(lines) + "\n"



def write_if_changed(path, text):
    path.parent.mkdir(parents=True, exist_ok=True)
    if not path.exists() or path.read_bytes() != text.encode("utf-8"):
        path.write_text(text, encoding="utf-8", newline="\n")


def game_url():
    """port.json "translated": {"url"}: the address the game was published at, for a game that only runs on its own site
    (guide 7.1); None: it runs as a local file"""
    url = TCFG.get("url")
    if url is not None and not (isinstance(url, str) and re.match(r"https?://[^/\s]+/\S*$", url)):
        fail('port.json translated.url: the full address of the SWF, "http://www.example.com/games/game.swf" (%r)' % (url,))
    return url


def c_string(text):
    """a C string literal of a text: UTF-8, every byte above ASCII as an octal escape (any compiler's source encoding)"""
    out = []
    for b in text.encode("utf-8"):
        c = chr(b)
        if c in '\\"':
            out.append("\\" + c)
        elif c == "\n":
            out.append("\\n")
        elif 32 <= b < 127:
            out.append(c)
        else:
            out.append("\\%03o" % b)
    return '"%s"' % "".join(out)


LANGUAGE_NAMES = {"en": "English", "fr": "Français", "tr": "Türkçe", "de": "Deutsch", "es": "Español", "it": "Italiano",
                  "pt": "Português", "nl": "Nederlands", "ru": "Русский", "ja": "日本語"}


# the lines platform/flash/flash_port.c PortHooks_languagePicker writes under the picker (their letters go into the fonts)
LANGUAGE_NOTES = ("Restart the game to change the language", "Relancez le jeu pour changer de langue",
                  "Dil, oyun yeniden açılınca değişir", "The choice could not be saved")


def lang_tables():
    """port/lang -> [(code, name, table)]: "en" first (the console's wording of the game's own texts: an empty table
    without en.json), then the other languages by code. table: {"code": {id: text or {"whole": text}}, "keyboard":
    {the same, for a keyboard and a mouse: the web build}, "data": {...}}"""
    if not LANG.is_dir():
        return []
    out = []
    for path in sorted(LANG.glob("*.json")):
        if path.name == "source.json":
            continue
        if not re.match(r"^[a-z]{2,3}$", path.stem):
            fail("port/lang/%s: a language's table is <code>.json, the code two or three small letters (fr, tr)" % path.name)
        try:
            table = json.loads(path.read_text(encoding="utf-8"))
        except ValueError as e:
            fail("port/lang/%s: %s" % (path.name, e))
        out.append((path.stem, table.get("name") or LANGUAGE_NAMES.get(path.stem, path.stem), table))
    if not out:
        return []  # a port/lang of other files only (Anodyne's Turkish scripts)
    if not any(code == "en" for code, _n, _t in out):
        out.append(("en", "English", {}))
    return sorted(out, key=lambda x: (x[0] != "en", x[0]))


def lang_text_line(lid, text):
    return "%s\t%s" % (lid, text.replace("\\", "\\\\").replace("\n", "\\n").replace("\t", "\\t").replace("\r", "\\r"))


PICTURE_SUFFIXES = (".png", ".jpg", ".jpeg", ".gif")


def lang_pictures(code):
    """port/lang/pictures/<code>/<path>: a language's own copy of the game's picture <path> (words drawn in the picture:
    LevelUp's title). {path: file}, en's first and then the language's own (its own win), as for the data files.
    as3rt.c as3_embed_path reads assets/lang/<code>/<path>.argb in place of the game's picture."""
    out = {}
    for c in (["en"] if code != "en" else []) + [code]:
        folder = LANG / "pictures" / c
        if not folder.is_dir():
            continue
        for f in sorted(folder.rglob("*")):
            if not f.is_file():
                continue
            rel = f.relative_to(folder).as_posix()
            if f.suffix.lower() not in PICTURE_SUFFIXES:
                fail("port/lang/pictures/%s/%s: only pictures go here (%s)" % (c, rel, " ".join(PICTURE_SUFFIXES)))
            # a picture of the SWF's timeline has no file name of its own (_swf/249: its character): its copy is
            # _swf/249.png
            bare = rel[:-len(f.suffix)]
            if not (ROMFS / (rel + ".argb")).is_file() and (ROMFS / (bare + ".argb")).is_file():
                rel = bare
            if not (ROMFS / (rel + ".argb")).is_file():
                fail("port/lang/pictures/%s/%s replaces no picture: assets/ has no %s.argb (the path is the game's own, "
                     "as in port/assets/)" % (c, rel, rel))
            out[rel] = f
    return out


def lang_letters(code, table):
    """a table's "letters": {"Ş": 128}: a letter the game's own picture font draws in another cell. ADAPTATION: a game
    that draws its words from a picture of 256 letters, one for each character code (Naya's Quest:
    bfont[charCodeAt(i)]), has no cell for a code above 255 (Ş Ğ İ ı Œ); the language's texts carry the cell's code in
    the letter's place. -> a str.translate table"""
    letters = table.get("letters", {})
    if not isinstance(letters, dict):
        fail("port/lang/%s.json: \"letters\" is {\"letter\": the code of its cell}" % code)
    cells = {}
    for ch, cell in letters.items():
        if len(ch) != 1 or isinstance(cell, bool) or not isinstance(cell, int) or not 0 <= cell <= 0xFFFF:
            fail("port/lang/%s.json: \"letters\": %r: one letter and the code of its cell (0-65535)" % (code, ch))
        cells[ord(ch)] = cell
    return cells


def lang_assets(font_text, made=None):
    """port/lang -> assets/lang/<code>.txt (the code's texts: as3rt.c NativeText_setTable), assets/lang/<code>.keyboard.txt
    (its "keyboard" texts: platform/flash/flash_port.c reads them where Flash_consoleWording is false) and assets/lang/<code>/<file>
    (a data file with its texts replaced: as3rt.c as3_embed_path reads it in place of the game's). A language's file is
    the game's with en's texts and then its own (its own win). The texts go into font_text (the fonts' letters)."""
    sys.path.insert(0, str(ENG / "tools/as2c"))
    import lang
    tables = lang_tables()
    out_dir = ROMFS / "lang"
    wanted = set()
    english = dict(tables[0][2].get("data", {})) if tables else {}
    if len(tables) > 1:
        font_text.extend(LANGUAGE_NOTES)
    for code, name, table in tables:
        font_text.append(name)
        cells = lang_letters(code, table)
        for key, suffix in (("code", ".txt"), ("keyboard", ".keyboard.txt")):
            lines = []
            for lid, v in table.get(key, {}).items():
                text = v["whole"] if isinstance(v, dict) else v
                font_text.append(text)
                lines.append((lid.encode("utf-8"), lang_text_line(lid, text.translate(cells))))
            if lines:
                dst = out_dir / (code + suffix)
                wanted.add(dst)
                write_if_changed(dst, "\n".join(line for _k, line in sorted(lines)) + "\n")
        data = {}
        for rel, texts in english.items():
            data.setdefault(rel, {}).update(texts)
        for rel, texts in table.get("data", {}).items():
            data.setdefault(rel, {}).update(texts)
        for rel, texts in sorted(data.items()):
            src = ROMFS / rel
            if not src.is_file():
                fail("port/lang/%s.json: \"data\" names %s, which is not one of the game's files in assets/" % (code, rel))
            raw = src.read_bytes()
            bom = raw.startswith(b"\xef\xbb\xbf")
            text, missing = lang.xml_translate(raw.decode("utf-8-sig"), texts)
            if missing:
                fail("port/lang: %s has no text at %s (port.py lang-scan lists the ids)" % (rel, ", ".join(missing[:5])))
            font_text.extend(texts.values())
            dst = out_dir / code / rel
            wanted.add(dst)
            body = ("\ufeff" if bom else "") + text
            if not dst.exists() or dst.read_bytes() != body.encode("utf-8"):
                dst.parent.mkdir(parents=True, exist_ok=True)
                dst.write_bytes(body.encode("utf-8"))
        for rel, f in sorted(lang_pictures(code).items()):
            dst = out_dir / code / (rel + ".argb")
            wanted.add(dst)
            stale = made.stale(dst, f, salt=b"lang-picture") if made is not None else \
                (not dst.exists() or dst.stat().st_mtime < f.stat().st_mtime)
            if stale or not is_current_argb(dst):
                dst.parent.mkdir(parents=True, exist_ok=True)
                convert_png(f, dst, rle=True, palette=True, deflate=True)
    if out_dir.is_dir():
        for f in sorted(out_dir.rglob("*"), reverse=True):
            if f.is_file() and f not in wanted:
                f.unlink()
            elif f.is_dir() and not any(f.iterdir()):
                f.rmdir()
    return len(tables)


_AVM1_SWF_CACHE = {}


def _avm1_cfg():
    cfg = CFG.get("avm1")
    return cfg if isinstance(cfg, dict) else {}


def _swf_is_avm1(swf_path):
    key = str(swf_path.resolve())
    if key not in _AVM1_SWF_CACHE:
        avm1_dir = str(ENG / "tools" / "avm1")
        if avm1_dir not in sys.path:
            sys.path.insert(0, avm1_dir)
        from swf import is_avm1_swf
        _AVM1_SWF_CACHE[key] = is_avm1_swf(swf_path)
    return _AVM1_SWF_CACHE[key]


def avm1_player():
    """True when this project runs through the AVM1 player (explicit avm1.player, or auto-detected from timeline SWF)."""
    cfg = _avm1_cfg()
    if "player" in cfg:
        return bool(cfg["player"])
    swf = timeline_swf()
    return bool(swf and _swf_is_avm1(swf))


def avm1_source():
    """The SWF used by the AVM1 player: explicit avm1.source, else port.json timeline."""
    cfg = _avm1_cfg()
    src = cfg.get("source")
    if isinstance(src, str) and src:
        return ROOT / src
    return timeline_swf()


def timeline_swf():
    """port.json "timeline": the SWF whose sprites, buttons and text fields the game is built of, or None"""
    if not CFG.get("timeline"):
        return None
    swf = ROOT / CFG["timeline"]
    if not swf.is_file():
        fail("port.json \"timeline\": %s does not exist" % swf)
    sys.path.insert(0, str(ENG / "tools/swftimeline"))
    return swf


def timeline_tools():
    """the converter's version: a sum over its files (export_timeline._key, what export_once compares)"""
    sys.path.insert(0, str(ENG / "tools/swftimeline"))
    import export_timeline
    return export_timeline._key().hexdigest()


def timeline_noted(book):
    """the timeline's pictures are this converter's now"""
    book.parent.mkdir(parents=True, exist_ok=True)
    book.write_text(timeline_tools(), encoding="utf-8")


def timeline_age(book):
    """None, or a line for the build: the pictures in assets/ are not this converter's (or nothing says whose they are)"""
    if book.is_file() and book.read_text(encoding="utf-8") == timeline_tools():
        return None
    return ("WARNING: the timeline's pictures in assets/ were made by another version of the converter: slower or missing ones are possible. "
            "Run  python tools/port.py --game <the game> assets  and build again")


def timeline_warning():
    """timeline_age for the game that is built; None where there is no converter to compare with (a game's own engine/)"""
    if not timeline_swf() or not (ENG / "tools/swftimeline/export_timeline.py").is_file():
        return None
    return timeline_age(BUILD / "timeline_tools.txt")


def export_entries(src):
    """the classes tools/as3export wrote for the top-level code of a DoABC's entry script (summary.json "entries"),
    which the written document class runs first; [] for sources not exported by it"""
    try:
        data = json.loads((Path(src) / "summary.json").read_text(encoding="utf-8"))
    except (OSError, ValueError):
        return []
    entries = data.get("entries") if isinstance(data, dict) else None
    return [e for e in entries if isinstance(e, str)] if isinstance(entries, list) else []


def as2c_command(src, libraries, out):
    cmd = [sys.executable, ENG / "tools/as2c/as2c.py", "--src", src, "--out", out, "--strict"]
    for k, v in (CFG.get("config") or {}).items():  # CONFIG::name constants
        cmd += ["--config", "%s=%s" % (k, str(v).lower() if isinstance(v, bool) else v)]
    for library in libraries:
        cmd += ["--library", library]
    if TCFG.get("skip"):
        cmd += ["--skip", *TCFG["skip"]]
    texts = {text: again for text, (_f, _base, again) in embedded_texts(src).items()}
    if texts:
        file = BUILD / "movies" / "_texts" / "replace.json"
        file.write_text(json.dumps(texts), encoding="utf-8")
        cmd += ["--replace-texts", file]
    if TCFG.get("allow_undefined"):
        cmd += ["--allow-undefined", *TCFG["allow_undefined"]]
    roots = swf_roots(src)
    for library, root in translated_movies():
        cmd += ["--library", library]
        if root:
            roots.append(root)
    if TCFG.get("document"):
        roots.append(TCFG["document"]["class"])
    if timeline_swf():
        # flash.display.SwfSymbols, from the SWF's SymbolClass table: one more library, and linked itself
        import symbols
        # no [SWF] class in the sources and none named in port.json: a SWF that links no document class gets one
        # (symbols.root_source), as Flash Player plays such a root timeline as a plain MovieClip
        folder = symbols.write(timeline_swf(), src, BUILD / "swf_symbols", root=not roots and not avm1_player(),
                               entries=export_entries(src), allow_load_bytes=not avm1_player(), more=embedded_movies(src))
        if folder:
            cmd += ["--library", folder]
            roots.append("SwfSymbols")
    if avm1_player():
        # AVM1 resolves the class by name. Use the same serializer and save folder as AS3.
        roots += ["SharedObject", "Date", "BlurFilter", "GlowFilter", "DropShadowFilter", "BevelFilter", "ColorMatrixFilter", "Avm1Flash"]
    if roots:
        # port.json "translated": {"keep": [class names]}: classes the original SWF had that the code
        # reaches only by a name made at run time (gen_report.txt lists such lookups)
        cmd += ["--roots", *roots, *TCFG.get("keep", [])]
    return cmd


def document_of(src):
    """(class, width, height, colour, frame rate) of the game, or None (after as2c_command, which may write the class)"""
    if TCFG.get("document"):
        d = TCFG["document"]
        raw_color = d.get("color", "000000")
        if isinstance(raw_color, int) and not isinstance(raw_color, bool):
            color = raw_color & 0xFFFFFF
        else:
            text_color = str(raw_color).strip()
            if text_color.startswith("#"):
                text_color = text_color[1:]
            if text_color.lower().startswith("0x"):
                text_color = text_color[2:]
            try:
                color = int(text_color, 16) & 0xFFFFFF
            except ValueError:
                fail("port.json translated.document.color: not a colour (%r)" % (raw_color,))
        return (d["class"], int(d["width"]), int(d["height"]), color, float(d.get("frameRate", 30)))
    doc = swf_document(src)
    if doc is None and timeline_swf() and (BUILD / "swf_symbols").is_dir():
        # the document class written for a SWF that links none (as2c_command, symbols.root_source)
        doc = swf_document(BUILD / "swf_symbols")
    st = PCFG.get("stage")
    if doc is not None and isinstance(st, list) and len(st) == 2:
        doc = (doc[0], int(st[0]), int(st[1]), doc[3], doc[4])
    return doc


def fault_options(doc, file):
    """as2c.py: tell what will be slow, missing or unlike Flash on the 3DS (tools/as2c/faults.py)"""
    movies = sorted((ROOT / "original").glob("*.swf"))
    return ["--faults", file, "--game", ROOT] + (["--faults-swf"] + movies if movies else []) + (
        ["--stage", "%g,%g,%g" % (doc[1], doc[2], doc[4])] if doc else [])


def avm1_faults(file):
    """the same for an ActionScript 1 or 2 game (tools/avm1/avm1_faults.py)"""
    run([sys.executable, ENG / "tools/avm1/avm1_faults.py", avm1_source(), "--game", ROOT, "--json", file])


def print_faults(file, level, most):
    sys.path.insert(0, str(ENG / "tools/as2c"))
    import faults
    found = faults.read(file)
    print("\n".join([faults.head("faults on the 3DS", found)] + faults.lines(found, level, most)))


def cmd_faults(a):
    """what will be slow, missing or unlike Flash on the 3DS: the translator's report alone, nothing is written into the game"""
    src, libraries = tr_sources()
    file = Path(a.faults_json).resolve() if a.faults_json else BUILD / "faults.json"
    if avm1_player():
        avm1_faults(file)
    else:
        tmp = BUILD / "faults"
        cmd = as2c_command(src, libraries, tmp)
        run(cmd + fault_options(document_of(src), file) + ["--faults-only"])
        shutil.rmtree(tmp, ignore_errors=True)
    print_faults(file, a.level, 0 if a.all else 4)


def cmd_lang_scan(_a):
    """every text of the game's code and of its data files with its id -> build/lang_scan.json (what a table can name);
    port/lang/source.json: the code's text of every id a table names, as it is now (as2c stops when the code changes)"""
    src, libraries = tr_sources()
    tmp = BUILD / "lang_scan_gen"
    shutil.rmtree(tmp, ignore_errors=True)
    scan = BUILD / "lang_scan_code.json"
    run(as2c_command(src, libraries, tmp) + ["--lang-scan", scan])
    shutil.rmtree(tmp, ignore_errors=True)
    code = json.loads(scan.read_text(encoding="utf-8"))
    # the port's own texts (port_hooks.h PORT_TEXT("id", "text") in port/*/*.c): "port.<id>"
    for c in sorted((ROOT / "port").rglob("*.c")):
        text = c.read_text(encoding="utf-8", errors="replace")
        for m in re.finditer(r'PORT_TEXT\(\s*"([A-Za-z0-9_.]+)"\s*,\s*"((?:[^"\\]|\\.)*)"\s*\)', text):
            literal = m.group(2).encode("utf-8").decode("unicode_escape").encode("latin-1").decode("utf-8")
            code["port." + m.group(1)] = {"text": literal, "where": "%s:%d" % (c.relative_to(ROOT).as_posix(),
                                                                          text.count("\n", 0, m.start()) + 1)}
        # PORT_TEXT_ID: the ids written whole ("port.area0"), the texts in a list beside them
        for m in re.finditer(r'"(port\.[A-Za-z0-9_.]+)"', text):
            code.setdefault(m.group(1), {"text": "", "where": "%s:%d" % (c.relative_to(ROOT).as_posix(),
                                                                         text.count("\n", 0, m.start()) + 1)})
    sys.path.insert(0, str(ENG / "tools/as2c"))
    import lang
    data = {}
    for f in sorted(ROMFS.rglob("*")):
        if f.is_file() and f.suffix.lower() in (".xml", ".bin") and "lang" not in f.relative_to(ROMFS).parts[:1]:
            head = f.read_bytes()[:200].lstrip(b"\xef\xbb\xbf \t\r\n")
            if head.startswith(b"<"):
                texts = lang.xml_texts(f.read_bytes().decode("utf-8-sig", errors="replace"))
                if texts:
                    data[f.relative_to(ROMFS).as_posix()] = {lid: text for lid, _s, _e, text in texts}
    out = BUILD / "lang_scan.json"
    out.write_text(json.dumps({"code": code, "data": data}, ensure_ascii=False, indent=1) + "\n", encoding="utf-8")
    named = set()
    for _code, _name, table in lang_tables():
        named.update(table.get("code", {}))
        named.update(table.get("keyboard", {}))
    if named:
        unknown = sorted(n for n in named if n not in code)
        if unknown:
            fail("port/lang names ids the code does not have: %s" % ", ".join(unknown[:8]))
        source = {"why": "the code's text of each id the tables name, written by port.py lang-scan: do not edit",
                  "code": {n: code[n]["text"] for n in sorted(named) if not n.startswith("port.")}}
        write_if_changed(LANG / "source.json", json.dumps(source, ensure_ascii=False, indent=1) + "\n")
    print("lang-scan: %d texts in the code, %d data files -> %s" % (len(code), len(data), out.relative_to(ROOT)))


def cmd_gen(_a):
    """the game and the framework it brings -> generated/game/gen (as2c)"""
    src, libraries = tr_sources()
    gen = TR / "game/gen"
    gen.mkdir(parents=True, exist_ok=True)
    tmp = BUILD / "gen_new"
    shutil.rmtree(tmp, ignore_errors=True)
    tmp.mkdir(parents=True)
    if (ROOT / "port/texts.json").exists():
        print("NOTE port/texts.json is no longer read: its texts are in port/lang/en.json by id (guide 7.4); it can go")
    cmd = as2c_command(src, libraries, tmp)
    if TCFG.get("trace"):
        # C functions that log each top-level statement (Port_note: runtime.log), for a slow or hanging line
        cmd += ["--trace", *TCFG["trace"]]
    if lang_tables():
        # the game's texts by id: the console's wording and other languages (tools/as2c/lang.py; guide 7.2)
        cmd += ["--lang", LANG]
    # the document before anything is put in place: a missing [SWF] failed AFTER the new C was copied
    # into game/gen, which then did not go with the old flash_game.c (audit F3DS-03, 2026-11-26)
    doc = document_of(src)
    found = BUILD / "faults.json"
    run(cmd if avm1_player() else cmd + fault_options(doc, found))
    if doc is None:
        shutil.rmtree(tmp, ignore_errors=True)
        fail("no [SWF] metadata in %s: set port.json \"translated\": {\"document\": {\"class\", \"width\", \"height\", \"color\", \"frameRate\"}}" % src)
    if (tmp / "PortHooks.c").exists():
        shutil.rmtree(tmp, ignore_errors=True)
        fail("the game has a class PortHooks: its C file would be the per-game hooks file (platform/flash/port_hooks.h)")
    import port_hooks_gen
    gen_h = (tmp / "gen.h").read_text(encoding="utf-8", errors="replace") if (tmp / "gen.h").exists() else ""
    (tmp / "PortHooks.c").write_text(PORT_HOOKS_C + port_state_c(CFG.get("hooks"), gen_h) + port_hooks_gen.extra(CFG.get("hooks")), encoding="utf-8", newline="\n")
    header = TR_GAME_H
    if avm1_player():
        source = avm1_source()
        if source is None or timeline_swf() != source:
            fail("The AVM1 player requires the same SWF for its timeline and action tables")
        run([sys.executable, ENG / "tools/avm1/avm1c.py", source, "--symbols", "--native", "--split", "200", "--out", tmp / "movie_actions.c",
             "--loads", *(swf for _number, _name, swf in movie_list())])
        avm1_loads(tmp)
        avm1_faults(found)
        header = "#define FLASH_AVM1_PLAYER 1\n" + header
    # only files whose text changed get a new time: the build compiles only those again
    new = {f.name for f in tmp.iterdir()}
    for f in gen.iterdir():
        if f.name not in new:
            f.unlink()
    for f in tmp.iterdir():
        dst = gen / f.name
        if not dst.exists() or dst.read_bytes() != f.read_bytes():
            shutil.copy2(f, dst)
            os.utime(dst, None)
    shutil.rmtree(tmp, ignore_errors=True)
    write_if_changed(TR / "game/game.h", header)
    # the controls: port.json "3ds": {"keys"}, else Flash_keyMap's default
    keys = PCFG.get("keys")
    if keys and not any(str(k[0]).upper() == "START" for k in keys):
        # START does nothing in this game's map: it is Space and Enter, what a Flash game's title asks for
        # ("Press Space Bar To Start"). The Blocks Cometh had Space only on SELECT: a player pressing START
        # or A on the title screen never got into the game (2026-11-21).
        keys = list(keys) + [("START", 32, None, None), ("START", 13, None, None)]
    # the top-screen window: port.json "3ds": {"focus"}
    focus = PCFG.get("focus")
    write_if_changed(TR / "game/flash_game.c", flash_game_c(TITLE, *doc, keys, focus, PCFG.get("touch"), PCFG.get("screens"), [(c, n) for c, n, _t in lang_tables()], game_url(), PCFG.get("clock"), PCFG.get("network"), PCFG.get("capture"), PCFG.get("film")))
    report = gen / "gen_report.txt"
    todo = sum(f.read_text(encoding="utf-8", errors="replace").count("AS2C_TODO(\"") for f in gen.glob("*.c"))
    print("gen: %d files, document %s %dx%d, %d AS2C_TODO%s" % (len(new), doc[0], doc[1], doc[2], todo,
          "" if not report.exists() else " (see %s)" % report.relative_to(ROOT)))
    print_faults(found, 3, 2)


def own_asset(rel, f):
    """port/assets/<rel>: the game's own copy of the source file <rel> (a font with letters its authors had not
    drawn: Anodyne's Turkish). Else f, the original"""
    mine = ROOT / "port" / "assets" / rel
    return mine if mine.is_file() else f


def swf_symbol_id(path, symbol):
    """the character id the SWF's export table gives `symbol` (ExportAssets tag 56 or SymbolClass 76)"""
    data = path.read_bytes()
    if data[:3] not in (b"FWS", b"CWS", b"ZWS"):
        return None
    avm1 = str(ENG / "tools" / "avm1")
    if avm1 not in sys.path:
        sys.path.insert(0, avm1)
    import lzma
    import zlib
    import swf
    try:
        body = swf.decompress(data, path)
    except (ValueError, EOFError, zlib.error, lzma.LZMAError) as e:
        fail("%s: the SWF cannot be unpacked: %s" % (path, e))
    nbits = body[0] >> 3
    p = (5 + nbits * 4 + 7) // 8 + 4  # the rect, the frame rate, the frame count
    while p + 2 <= len(body):
        code = struct.unpack_from("<H", body, p)[0]
        p += 2
        tag, length = code >> 6, code & 63
        if length == 63:
            length = struct.unpack_from("<I", body, p)[0]
            p += 4
        payload = body[p:p + length]
        p += length
        if tag == 0:
            break
        if tag in (56, 76) and len(payload) >= 2:
            count = struct.unpack_from("<H", payload, 0)[0]
            q = 2
            for _ in range(count):
                if q + 2 > len(payload):
                    break
                ident = struct.unpack_from("<H", payload, q)[0]
                q += 2
                end = payload.find(b"\0", q)
                if end < 0:
                    break
                name = payload[q:end].decode("utf-8", "replace")
                q = end + 1
                if name == symbol or name.rsplit(".", 1)[-1] == symbol:
                    return ident
    return None


def ffdec_tool():
    candidates = (os.environ.get("FFDEC"), shutil.which("ffdec-cli.cmd"), shutil.which("ffdec"),
                  str(Path(os.environ.get("LOCALAPPDATA", "")) / "Programs/FFDec/bin/ffdec-cli.cmd"))
    for candidate in candidates:
        if candidate and Path(candidate).is_file():
            return Path(candidate)
    return None


def extract_swf_symbol(swf, symbol, dst):
    """[Embed(source="x.swf", symbol="Name")]: the symbol as the runtime's picture (.argb), drawn by our
    own rasterizer (tools/swfdraw) first; FFDec only for what it cannot draw cleanly, until it proves itself"""
    ident = swf_symbol_id(swf, symbol)
    if ident is None:
        fail("embedded SWF symbol %s of %s is not in the SWF's export table" % (symbol, swf))
    why = "tools/swfdraw/draw.py is missing"
    drawn = False
    tool = ENG / "tools" / "swfdraw" / "draw.py"
    if tool.is_file():
        if dst.exists():
            dst.unlink()
        r = subprocess.run([sys.executable, str(tool), str(swf), "--id", str(ident), "--argb", str(dst)],
                           capture_output=True, text=True, errors="replace")
        drawn = r.returncode == 0 and dst.is_file()
        lines = [l for l in ((r.stdout or "") + (r.stderr or "")).splitlines() if l.strip()]
        why = lines[-1][:300] if lines else "no output"
        if drawn and not (r.stderr or "").strip():  # no warning: the rasterizer drew everything
            return
    ffdec = ffdec_tool()
    if ffdec is None:
        if drawn:  # a partial drawing is better than none when FFDec is not there
            print("  [warn] %s: drawn with warnings: %s" % (symbol, why))
            return
        fail("embedded SWF symbol %s of %s could not be drawn and FFDec is not installed: %s" % (symbol, swf, why))
    print("  [warn] %s: %s; trying FFDec" % (symbol, why))
    import tempfile
    with tempfile.TemporaryDirectory() as tmp:
        r = subprocess.run([str(ffdec), "-selectId", str(ident), "-export", "sprite", tmp, str(swf)],
                           capture_output=True, text=True, errors="replace")
        pngs = sorted(Path(tmp).rglob("*.png"))
        if r.returncode != 0 or not pngs:
            fail("embedded SWF symbol %s of %s could not be exported: %s" % (symbol, swf, ((r.stdout or "") + (r.stderr or ""))[-300:]))
        convert_png(pngs[0], dst, rle=True, palette=True, deflate=True)


_SYS_FONTS = {
    "arial": "arial.ttf",
    "arial black": "ariblk.ttf",
    "comic sans ms": "comic.ttf",
    "verdana": "verdana.ttf",
    "lucida console": "lucon.ttf",
    "times new roman": "times.ttf",
    "courier new": "cour.ttf",
    "tahoma": "tahoma.ttf",
    "georgia": "georgia.ttf",
    "_sans": "arial.ttf",  # (what Flash takes for its own three names on Windows)
    "_serif": "times.ttf",
    "_typewriter": "cour.ttf",
}


def _find_system_ttf(font_name):
    key = re.sub(r"_\d+pt_st$", "", font_name.strip(), flags=re.I).lower()
    fname = _SYS_FONTS.get(key)
    if not fname:
        return None
    dirs = []
    if os.name == "nt":
        dirs.append(Path(os.environ.get("WINDIR", r"C:\Windows")) / "Fonts")
    else:
        dirs.extend([Path("/usr/share/fonts/truetype/msttcorefonts"), Path("/usr/share/fonts/truetype/liberation"),
                     Path("/usr/share/fonts")])
    for d in dirs:
        p = d / fname
        if p.is_file():
            return p
    return None


def swf_font_names(swf_path: Path):
    """the names of the fonts a SWF has with their letters (DefineFont2/3)"""
    for folder in ("swfdraw", "swffont", "swftimeline", "avm1"):
        if str(ENG / "tools" / folder) not in sys.path:
            sys.path.insert(0, str(ENG / "tools" / folder))
    import export_timeline as et
    c = et.Cursor(et.movie.decompress(swf_path.read_bytes()))
    et.read_rect(c)
    c.u16()
    c.u16()
    names = set()
    for tag in et.tag_stream(c.data[c.pos >> 3:]):
        if tag.code in (48, 75):
            try:
                f = et.parse_font_tag(tag.code, tag.body)
            except Exception:
                continue
            if f.glyphs and f.name.rstrip("\0").strip():
                names.add(f.name.rstrip("\0").strip())
    return names


def from_the_swf(ttf: Path, family, swf_names):
    """is this TTF of the sources a decompiler's copy (<id>_<name>.ttf) of a font the timeline's SWF has? Then the font
    is made from the SWF (_swf_timeline_fonts): its line height and widths, smooth. From the copy Hack Slash Crawl's
    lines of text stood upon each other (2026-12-23)"""
    return family in swf_names and re.match(r"\d+_", ttf.name) is not None


def _swf_timeline_fonts(swf_paths, families: set, font_chars, font_salt: bytes, made, default_sizes, coded=()):
    """Export fonts referenced by DefineEditText in the game's timeline SWFs (system TTF if subsetted, else swffont/ttf.py).
    A name that several of them have is the font with the most letters, in the sizes of all (test_font_lines).
    coded: the names of those the code may use too, at any size (from_the_swf): they get the default sizes as well"""
    for folder in ("swfdraw", "swffont", "swftimeline", "avm1"):
        p = str(ENG / "tools" / folder)
        if p not in sys.path:
            sys.path.insert(0, p)
    import export_timeline as et
    import ttf as swf_ttf
    by_name = {}  # font_name -> [(ascii_count, code, body)]
    has_letters = {}  # font_name -> [has it a glyph?] for each of them
    # font_name -> (ascent, descent) for a size of 1. A line of text is as high as the SWF's font says, not as its letters or the
    # TTF made of them: with those Big Pixel Racing's talks stood line upon line and its HUD was cut at the top (2026-12-22)
    lines = {}
    edits = []  # (the fonts of its SWF by id, a DefineEditText's body)
    exported, entries = [], {}  # (the fonts of its SWF by id, an id, its name in ExportAssets); (id, that SWF): (font_name, its by_name entry)
    for swf_path in swf_paths:
        if not swf_path.is_file():
            continue
        body = et.movie.decompress(swf_path.read_bytes())
        c = et.Cursor(body)
        et.read_rect(c)
        c.u16()
        c.u16()
        fonts, fields = {}, {}
        for tag in et.tag_stream(body[c.pos >> 3:]):
            if tag.code == 56 and len(tag.body) >= 2:  # ExportAssets: an AS2 script asks for a font by the name it is exported under
                at = 2
                for _ in range(struct.unpack_from("<H", tag.body, 0)[0]):
                    end = tag.body.find(b"\0", at + 2)
                    if end < 0:
                        break
                    exported.append((fonts, struct.unpack_from("<H", tag.body, at)[0], tag.body[at + 2:end].decode("utf-8", "replace").strip()))
                    at = end + 1
            if tag.code in (10, 48, 75):
                try:
                    f = et.parse_font_tag(tag.code, tag.body)
                except Exception:
                    continue
                fonts[f.id] = f
                if tag.code in (48, 75):
                    fn = f.name.rstrip("\0").strip()
                    if fn:
                        ascii_n = sum(1 for g in f.glyphs if g.code is not None and 32 <= g.code < 127)
                        by_name.setdefault(fn, []).append((ascii_n, tag.code, tag.body))
                        entries[f.id, id(fonts)] = (fn, by_name[fn][-1])
                        has_letters.setdefault(fn, []).append(bool(f.glyphs))
                    if fn and f.layout and f.layout["ascent"] > 0:
                        lines.setdefault(fn, (f.layout["ascent"] / f.em, f.layout["descent"] / f.em))
            elif tag.code == 37 and len(tag.body) >= 2:
                fields[struct.unpack_from("<H", tag.body, 0)[0]] = tag.body
        edits += [(fonts, ebody) for ebody in fields.values()]
    coded = set(coded)
    for fonts, fid, name in exported:
        fn, entry = entries.get((fid, id(fonts)), (None, None))
        if fn is not None and name and not re.search(r'[\\/:*?"<>|]', name):
            coded.add(name)
            if name != fn:
                by_name.setdefault(name, []).append(entry)
                has_letters.setdefault(name, []).append(bool(fonts[fid].glyphs))
                if fn in lines:
                    lines.setdefault(name, lines[fn])
    needed = {fn: set() for fn in by_name if fn in coded}  # font_name -> set(sizes)
    for fonts, ebody in edits:
        ec = et.Cursor(ebody)
        ec.u16()
        et.read_rect(ec)
        ec.align()
        flags, more = ec.u8(), ec.u8()
        fid = ec.u16() if flags & 0x01 else None
        if more & 0x80:
            ec.cstr()
        fh = ec.u16() / 20.0 if flags & 0x01 else 12.0
        f = fonts.get(fid)
        if f is None:
            continue
        fn = f.name.rstrip("\0").strip()
        if not fn:
            continue
        sz = max(6, min(64, int(round(fh))))
        needed.setdefault(fn, set()).add(sz)
    smooth_salt = font_salt + b" smooth=3"
    ttf_dir = BUILD / "swf_fonts"
    for fn, sizes_set in sorted(needed.items()):
        if fn in families:
            continue
        cands = sorted(by_name.get(fn, []), key=lambda x: x[0], reverse=True)
        ttf_path = None
        if cands and not any(has_letters.get(fn, ())):
            # it only names a font of the player's ("_sans"): made of the computer's own, else none, and text.c takes its font for a
            # name without a file. A file made of the SWF's has a box for every letter (The YuYu's copyright lines, 2026-12-25)
            ttf_path = _find_system_ttf(fn)
            cands = []
        if ttf_path is None and fn in has_letters and not any(has_letters[fn]):
            for old in (ROMFS / "fonts").glob("*.font"):
                if re.fullmatch(re.escape(fn) + r"_\d+\.font", old.name):
                    old.unlink()
            continue
        if cands and cands[0][0] >= 90:
            try:
                ttf_bytes = swf_ttf.from_define_font(cands[0][1], cands[0][2])
                ttf_dir.mkdir(parents=True, exist_ok=True)
                safe = re.sub(r"[^A-Za-z0-9._-]+", "_", fn)
                ttf_path = ttf_dir / f"{safe}.ttf"
                if not ttf_path.is_file() or ttf_path.read_bytes() != ttf_bytes:
                    ttf_path.write_bytes(ttf_bytes)
            except Exception:
                ttf_path = None
        if ttf_path is None:
            ttf_path = _find_system_ttf(fn)
        if ttf_path is None and cands:
            try:
                ttf_bytes = swf_ttf.from_define_font(cands[0][1], cands[0][2])
                ttf_dir.mkdir(parents=True, exist_ok=True)
                safe = re.sub(r"[^A-Za-z0-9._-]+", "_", fn)
                ttf_path = ttf_dir / f"{safe}.ttf"
                if not ttf_path.is_file() or ttf_path.read_bytes() != ttf_bytes:
                    ttf_path.write_bytes(ttf_bytes)
            except Exception:
                ttf_path = None
        if ttf_path is None:
            continue
        families.add(fn)
        export_sizes = sorted(sizes_set | (set(default_sizes) if len(sizes_set) >= 5 or fn in coded else set()))
        for size in export_sizes:
            if made.stale(ROMFS / "fonts" / f"{fn}_{size}.font", ttf_path, salt=smooth_salt + b" lines %r" % (lines.get(fn),)):
                try:
                    convert_font(ttf_path, fn, size, ROMFS / "fonts", font_chars, smooth=True, lines=lines.get(fn))
                except Exception as e:
                    print("  swf font %s: %s" % (fn, e))
                    break


PORT_FILES_TEXT = (".xml", ".json", ".txt", ".csv", ".ini")


def port_files(font_text, sound_jobs):
    """port/files/<path>: a file the published game had next to its SWF and not in its sources (a site's own name and
    messages: Microputt's MicroPuttContent.txt), as the game's own file <path> (URLLoader and Loader read it by a relative
    URL or one of the game's folder, file:///<path>). A picture becomes <path>.argb as the others; a text's letters go into
    the fonts. A sound is converted as the sources' are; _made/sounds/<CRC-32 of the bytes>.mp3 is the sound of an MP3
    the game holds in memory (Sound.loadCompressedDataFromByteArray). A file of the sources is changed in port/assets/,
    not here. -> how many files"""
    folder = ROOT / "port" / "files"
    if not folder.is_dir():
        return 0
    max_tex = int(CFG.get("3ds", {}).get("max_texture", 0) or 0)
    n = 0
    for f in sorted(p for p in folder.rglob("*") if p.is_file()):
        rel = f.relative_to(folder).as_posix()
        suffix = f.suffix.lower()
        if suffix in PICTURE_SUFFIXES:
            raw = ROMFS / rel
            dst = ROMFS / (rel + ".argb")
            src_img = f
            resized = False
            if max_tex > 0:
                from PIL import Image
                with Image.open(f) as im:
                    w, h = im.size
                    nw, nh = w, h
                    while nw > max_tex and nw > 1:
                        nw = max(1, nw // 2)
                    while nh > max_tex and nh > 1:
                        nh = max(1, nh // 2)
                    if nw != w or nh != h:
                        raw.parent.mkdir(parents=True, exist_ok=True)
                        out_im = im.resize((nw, nh), Image.LANCZOS)
                        if suffix in (".jpg", ".jpeg"):
                            out_im.convert("RGB").save(raw, quality=88, optimize=True)
                        else:
                            out_im.save(raw, optimize=True)
                        src_img = raw
                        resized = True
            if resized or not dst.exists() or dst.stat().st_mtime < f.stat().st_mtime or not is_current_argb(dst):
                convert_png(src_img, dst, rle=True, palette=True, deflate=True)
            # Keep raw bytes alongside .argb so binary URLLoader + Loader.loadBytes() can read them too.
            if not resized and (not raw.exists() or raw.read_bytes() != f.read_bytes()):
                raw.parent.mkdir(parents=True, exist_ok=True)
                shutil.copy2(f, raw)
        elif suffix in (".mp3", ".wav"):
            sound_jobs.append((f, rel))
        elif suffix == ".atf":
            copy_atf_asset(f, ROMFS / rel)
        else:
            dst = ROMFS / rel
            if not dst.exists() or dst.read_bytes() != f.read_bytes():
                dst.parent.mkdir(parents=True, exist_ok=True)
                shutil.copy2(f, dst)
            if suffix in PORT_FILES_TEXT:
                font_text.append(f.read_text(encoding="utf-8", errors="replace"))
        n += 1
    return n


def copy_atf_asset(src_file, dst_file, made=None):
    """Copy an .atf file to romfs, transcoding JPEG-XR+LZMA DXT ATF (formats 2/4/12/13, 2D or cubemap)
    into hardware-native ETC1/ETC1A4 ATF via tools/atf/atf.py."""
    raw = src_file.read_bytes()
    sys.path.insert(0, str(ENG / "tools/atf"))
    import atf as atf_mod
    if atf_mod.needs_transcode(raw):
        need = (made.stale(dst_file, src_file) if made is not None else True)
        if not need and dst_file.exists():
            try:
                need = atf_mod.needs_transcode(dst_file.read_bytes()[:32])
            except OSError:
                need = True
        if need:
            dst_file.parent.mkdir(parents=True, exist_ok=True)
            out = atf_mod.transcode(raw)
            dst_file.write_bytes(out)
            print("  atf transcode: %s (%d -> %d KB)" % (src_file.name, len(raw) // 1024, len(out) // 1024))
    else:
        if (made.stale(dst_file, src_file) if made is not None else (not dst_file.exists() or dst_file.read_bytes() != raw)):
            dst_file.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(src_file, dst_file)


def assets_translated():
    """translated mode: every picture, sound and data file under the sources and the Flixel folder,
    at its path relative to the sources (as [Embed(source=...)] names it); fonts (Flixel's nokiafc22 as
    "system" and every .ttf of the game) -> assets. A file in the game's port/assets/ takes the place
    of the source file at the same path (own_asset)"""
    src, libraries = tr_sources()
    mine = ROOT / "port" / "assets"
    unused = {p.relative_to(mine).as_posix() for p in mine.rglob("*") if p.is_file()} if mine.is_dir() else set()
    counts = {"images": 0, "sounds": 0, "text": 0}
    sound_jobs = []  # (source, romfs name): encoded together at the end, in parallel
    made = Sources(ROMFS / ".sources_manifest")
    font_text = []  # the text the fonts must have glyphs for (font_codepoints)
    encoder = ENG / "tools/dspadpcm/dspenc.c"
    src_resolved = src.resolve()
    roots, seen_roots = [src], {src_resolved}
    for lib in sorted(libraries, key=lambda p: len(p.resolve().parts)):
        lr = lib.resolve()
        if any(lr == r or r in lr.parents for r in seen_roots):
            continue
        seen_roots.add(lr)
        roots.append(lib)
    # the SWFs the game loads (port.json "translated": {"movies"}): their exported scripts' embedded pictures,
    # sounds and data (translated_movies writes them to build/movies/<class>)
    for _number, name, _swf in movie_list():
        folder = BUILD / "movies" / name
        if folder.is_dir() and folder.resolve() not in seen_roots:
            seen_roots.add(folder.resolve())
            roots.append(folder)

    def rel_of(f, root):
        return f.relative_to(src) if src in f.parents else f.relative_to(package_base(root))

    # a data file goes in when the game's code names it: next to the sources lie the authors' own working files too
    # (Anodyne: an 8.8 MB .aiff, .xcf, .zip, .bak)
    code = "\n".join(c.read_text(encoding="utf-8", errors="replace") for c in sorted((TR / "game/gen").glob("*.c")))
    # [Embed(source="x.swf", symbol="Name")]: the symbol is packed as a picture too, next to the raw
    # SWF (the runtime's Embed thunk makes the Sprite from it: flash.c Flash_embed_object)
    symbol_embeds = {}
    for root in roots:
        for c in sorted(root.rglob("*.as")):
            text = c.read_text(encoding="utf-8", errors="replace")
            font_text.append(text)
            for match in re.finditer(r"\[Embed\(([^)]*)\)\]", text):
                args = match.group(1)
                source = re.search(r'source\s*=\s*"([^"]+)"', args)
                symbol = re.search(r'symbol\s*=\s*"([^"]+)"', args)
                if source and symbol:
                    raw_source = source.group(1).replace("\\", "/")
                    if raw_source.startswith("/"):
                        rel_embed = os.path.normpath(raw_source.lstrip("/")).replace("\\", "/")
                    else:
                        rel_embed = os.path.normpath((rel_of(c, root).parent / raw_source).as_posix()).replace("\\", "/")
                    eparts = rel_embed.split("/")
                    ek = 0
                    while ek < len(eparts) and eparts[ek] == "..":
                        eparts[ek] = "_up"
                        ek += 1
                    symbol_embeds.setdefault("/".join(eparts), set()).add(symbol.group(1))
    stubs = embedded_stubs(src)
    for root in roots:
        for f in sorted(root.rglob("*")):
            if not f.is_file() or f.suffix.lower() == ".as" or ".git" in f.parts:
                continue
            rel = rel_of(f, root)
            unused.discard(rel.as_posix())
            f = own_asset(rel, stubs.get(f, f))
            suffix = f.suffix.lower()
            if suffix == ".swf" and rel.as_posix() in symbol_embeds:
                syms = sorted(symbol_embeds[rel.as_posix()])
                for sym in syms:
                    dst = ROMFS / ("%s__%s.argb" % (str(rel), sym))
                    if made.stale(dst, f):
                        extract_swf_symbol(f, sym, dst)
                if len(syms) == 1:
                    dst = ROMFS / (str(rel) + ".argb")
                    if made.stale(dst, f):
                        extract_swf_symbol(f, syms[0], dst)
            if suffix in (".png", ".jpg", ".jpeg", ".gif"):
                dst = ROMFS / (str(rel) + ".argb")
                swz_on = bool(CFG.get("3ds", {}).get("swizzle_textures"))
                if made.stale(dst, f) or not is_current_argb(dst) or (swz_on and is_palette_argb(dst)):
                    convert_png(f, dst, rle=True, palette=not swz_on, deflate=True)
                if swz_on:
                    swz = ROMFS / (str(rel) + ".swz")
                    if made.stale(swz, f) or not swz.exists():
                        write_swz(f, swz)
                counts["images"] += 1
            elif suffix in (".mp3", ".wav"):
                sound_jobs.append((f, str(rel)))
                counts["sounds"] += 1
            elif f.name in code:
                dst = ROMFS / rel
                if suffix == ".atf":
                    copy_atf_asset(f, dst, made)
                elif made.stale(dst, f):
                    dst.parent.mkdir(parents=True, exist_ok=True)
                    shutil.copy2(f, dst)
                if suffix in (".xml", ".json", ".txt", ".csv", ".ini") and f.stat().st_size < 2_000_000:
                    font_text.append(f.read_text(encoding="utf-8", errors="replace"))
                counts["text"] += 1
    # files above the sources: as2c names them "_up/..." (one "_up" per ".."; emit.py embed_path). The
    # generated code lists every one it embeds.
    ups = set()
    for c in sorted((TR / "game" / "gen").glob("*.c")):
        for raw_up in re.findall(r'"((?:_up/)+[^"]+)"', c.read_text(encoding="utf-8", errors="replace")):
            ups.add(raw_up.split("#", 1)[0])
    for name in sorted(ups):
        parts = name.split("/")
        k = 0
        while k < len(parts) and parts[k] == "_up":
            parts[k] = ".."
            k += 1
        f = Path(os.path.normpath(src / "/".join(parts)))
        if not f.is_file():
            for lib in libraries:
                cand = Path(os.path.normpath(lib / "/".join(parts)))
                if cand.is_file():
                    f = cand
                    break
        unused.discard(name)
        f = own_asset(name, f)
        if not f.is_file():
            print("  embedded file not found: %s (%s)" % (name, f))
            continue
        suffix = f.suffix.lower()
        if suffix == ".swf" and name in symbol_embeds:
            syms = sorted(symbol_embeds[name])
            for sym in syms:
                dst = ROMFS / ("%s__%s.argb" % (name, sym))
                if made.stale(dst, f):
                    extract_swf_symbol(f, sym, dst)
            if len(syms) == 1:
                dst = ROMFS / (name + ".argb")
                if made.stale(dst, f):
                    extract_swf_symbol(f, syms[0], dst)
        if suffix in (".png", ".jpg", ".jpeg", ".gif"):
            dst = ROMFS / (name + ".argb")
            swz_on = bool(CFG.get("3ds", {}).get("swizzle_textures"))
            if made.stale(dst, f) or not is_current_argb(dst) or (swz_on and is_palette_argb(dst)):
                convert_png(f, dst, rle=True, palette=not swz_on, deflate=True)
            if swz_on:
                swz = ROMFS / (name + ".swz")
                if made.stale(swz, f) or not swz.exists():
                    write_swz(f, swz)
            counts["images"] += 1
        elif suffix in (".mp3", ".wav"):
            sound_jobs.append((f, name))
            counts["sounds"] += 1
        else:
            dst = ROMFS / name
            if suffix == ".atf":
                copy_atf_asset(f, dst, made)
            elif made.stale(dst, f):
                dst.parent.mkdir(parents=True, exist_ok=True)
                shutil.copy2(f, dst)
            if suffix in (".xml", ".json", ".txt", ".csv", ".ini") and f.stat().st_size < 2_000_000:
                font_text.append(f.read_text(encoding="utf-8", errors="replace"))
            counts["text"] += 1
    if unused:
        fail("port/assets/ has files that are not in the sources, so they replace nothing: %s" % ", ".join(sorted(unused)[:10]))
    counts["text"] += port_files(font_text, sound_jobs)
    # the timeline's sounds (StartSound of a sprite's frame): its MP3s join the sounds below as _swf/sound<id>.mp3
    timeline_count = None
    tl_swf = timeline_swf()
    if tl_swf:
        import export_timeline
        import symbols
        tl_sounds = ROOT / "build" / "timeline_sounds"
        embedded = [(f, base) for f, base, _folder in embedded_movies(src)]
        # the names the sources got from tools/as3export: an instance is bound to its member by them
        sources = {0: Path(src), **{base: Path(folder) for _f, base, folder in embedded_movies(src)}}
        # a picture that a language has its own copy of (port/lang/pictures/<code>/_swf/<id>.png) is not cut into tiles
        whole = {int(f.stem) for f in (LANG / "pictures").glob("*/_swf/*.*") if f.stem.isdecimal()}
        timeline_count = export_timeline.export_once(BUILD / "timeline.json", tl_swf, ROMFS / "_swf", sounds_dir=tl_sounds,
                                                     compact=CFG.get("avm1", {}).get("compact", False), whole=whole, more=embedded,
                                                     screen=(400, 480 if PCFG.get("screens") == "tall" else 240),
                                                     renamed={base: symbols.new_names(folder) for base, folder in sources.items()})
        timeline_noted(BUILD / "timeline_tools.txt")
        for snd in sorted(list(tl_sounds.glob("*.mp3")) + list(tl_sounds.glob("*.wav"))) if tl_sounds.is_dir() else []:
            sound_jobs.append((snd, "_swf/sound" + snd.name))
            counts["sounds"] += 1
    # the SWFs the game loads (port.json "translated": {"movies"}): each one's timeline, pictures and sounds in a
    # folder of its own, as its character ids are its own (SwfTimeline.addMovie)
    movies = movie_list()
    if movies:
        sys.path.insert(0, str(ENG / "tools/swftimeline"))
        import export_timeline
        tl_tools = ([ROOT / "port.json", ENG / "tools/avm1/swf.py"] + list((ENG / "tools/swftimeline").glob("*.py"))
                    + list((ENG / "tools/swfdraw").glob("*.py")))
        kept = set()
        for _number, name, swf in movies:
            folder = ROMFS / movie_folder(name)
            kept.add(folder.name)
            sounds = ROOT / "build" / "movie_sounds" / name
            bin_ = folder / "timeline.bin"
            if not bin_.is_file() or any(p.is_file() and p.stat().st_mtime > bin_.stat().st_mtime for p in [swf] + tl_tools):
                shutil.rmtree(folder, ignore_errors=True)
                shutil.rmtree(sounds, ignore_errors=True)
                export_timeline.export(swf, folder, sounds_dir=sounds,
                                       compact=CFG.get("avm1", {}).get("compact", False))
            for snd in sorted(list(sounds.glob("*.mp3")) + list(sounds.glob("*.wav"))) if sounds.is_dir() else []:
                sound_jobs.append((snd, movie_folder(name) + "sound" + snd.name))
                counts["sounds"] += 1
        # a movie that port.json no longer names
        for old in sorted((ROMFS / "_swf" / "movies").iterdir()) if (ROMFS / "_swf" / "movies").is_dir() else []:
            if old.is_dir() and old.name not in kept:
                shutil.rmtree(old)
    elif (ROMFS / "_swf" / "movies").is_dir():
        shutil.rmtree(ROMFS / "_swf" / "movies")
    # sounds: DSP-ADPCM .dsp files (convert_audio_dsp); the old PCM file of the same sound goes
    todo, seen_todo = [], set()
    for f, name in sound_jobs:
        dst = ROMFS / (name + ".dsp")
        if dst in seen_todo:
            continue
        seen_todo.add(dst)
        if made.stale(dst, f, encoder):
            todo.append((f, dst))
    if todo:
        # without the converter the sounds are not made: a failure, not "N sounds encoded" with the old
        # PCM files deleted (audit EKT-04, 2026-11-25)
        if shutil.which("ffmpeg") is None or shutil.which("ffprobe") is None:
            fail("ffmpeg / ffprobe not found: %d sounds cannot be converted (install ffmpeg; the old sound "
                 "files are left as they are)" % len(todo))
        dspenc_tool()  # built once, before the parallel jobs
        from concurrent.futures import ThreadPoolExecutor
        with ThreadPoolExecutor(max_workers=int(os.environ.get("PORT_JOBS") or os.cpu_count() or 4)) as pool:
            list(pool.map(lambda job: convert_audio_dsp(*job), todo))
        bad = [str(d.relative_to(ROMFS)) for _s, d in todo if not d.exists()]
        if bad:
            fail("sounds not converted: %s" % ", ".join(bad[:10]))
        print("  %d sounds encoded (DSP-ADPCM)" % len(todo))
    # the old PCM file of a sound goes only once its .dsp is there
    for f, name in sound_jobs:
        if (ROMFS / (name + ".dsp")).exists():
            (ROMFS / (name + ".pcm")).unlink(missing_ok=True)
    songs = module_songs(src, made, encoder)
    if timeline_count is not None:
        print("timeline: %(sprites)d sprites, %(buttons)d buttons, %(texts)d text fields, %(pictures)d pictures, "
              "%(skipped)d left out, %(sounds)d sounds" % timeline_count)
    for f in sorted((ROOT / "port/depth").glob("*.png")):
        dst = ROMFS / "_depth" / (f.stem.partition("@")[0] + ".depth")
        if made.stale(dst, f):
            depth_file(f, dst)
    # a source file that is gone leaves no file in assets/: what the last run made from a source and this run did not is
    # removed (audit EKT-05, 2026-11-25), at the end: a run that fails leaves the old manifest.
    ROMFS.mkdir(parents=True, exist_ok=True)
    sizes = sorted(set(DEFAULT_FONT_SIZES + list(CFG.get("font_sizes", []))))
    families = set()
    # the code points the fonts must hold: the game's own text, not a fixed range (Flash3DS's whitelist)
    lang_assets(font_text, made)  # port/lang: the texts' tables and data files (their letters too)
    # an input TextField (TextFieldType.INPUT or "input", set in the game's own code: not its library's, where
    # Flixel 2.5's debugger has one) takes letters no text of the game has: a player's name with ş in it was drawn
    # without the ş (the web's text input, 2026-12-16). port.json "typed_letters": false leaves them out (about 100
    # letters more in every font size)
    library_classes = {f.stem for lib in libraries for f in lib.rglob("*.as")}
    typed = CFG.get("typed_letters", True) is not False and re.search(
        r"\bTextFieldType_INPUT\b|->type, \"input\"\)", "\n".join(
            c.read_text(encoding="utf-8", errors="replace") for c in sorted((TR / "game/gen").glob("*.c"))
            if c.stem not in library_classes and c.name not in ("TextFieldType.c", "TextField.c", "classes.c", "reflect.c")
        )) is not None
    if typed:
        print("fonts: with the accented letters a player may type (an input TextField; port.json typed_letters)")
    font_chars = font_codepoints(font_text, typed)
    font_salt = ("font %d %d %s" % (FONT_VERSION, FONT_SYNTH, " ".join(map(str, font_chars)))).encode()
    # Flixel's font: the copy in tools/flixel_src
    named = fonts_by_name(sorted(src.rglob("*.ttf")))
    timelines = [ROOT / CFG["timeline"], *(f for f, _base, _folder in embedded_movies(src))] if CFG.get("timeline") else []
    if timelines:  # (the SWFs an AS2 game loads have texts and fonts of their own)
        timelines += [ROOT / path for _url, path in sorted((TCFG.get("movies") or {}).items())]
    swf_names, coded = set().union(*(swf_font_names(swf) for swf in timelines if swf.is_file())), set()
    for ttf in [ENG / "tools/flixel_src/2.55/org/flixel/data/nokiafc22.ttf"] + sorted(src.rglob("*.ttf")):
        stem = "system" if ttf.name == "nokiafc22.ttf" else ttf.stem
        names = [stem]
        # flash/text.c looks a font up by the fontName the game uses. A decompiled SWF's fonts are files
        # named "134_Fonts_normalFont_Snailplanes.ttf": the name inside the font ("Snailplanes") is the one
        # the game asks for. Without it Snailiad drew no text at all (menu, story; 2026-11-21).
        names += [family for family, best in named.items() if best == ttf and family not in names and family != "system"]
        family = ttf_family(ttf)
        if from_the_swf(ttf, family, swf_names):
            coded.add(family)
            continue
        for name in names:
            families.add(name)
            for size in sizes:
                if made.stale(ROMFS / "fonts" / f"{name}_{size}.font", ttf, salt=font_salt):
                    try:
                        convert_font(ttf, name, size, ROMFS / "fonts", font_chars)
                    except Exception as e:  # a font file PIL cannot read
                        print("  font %s: %s" % (ttf.name, e))
                        break
    _swf_timeline_fonts(timelines, families, font_chars, font_salt, made, sizes, coded)
    make_songs(songs)
    made.save()
    for lic in ("LICENSE", "LICENSE.txt", "original/license.txt"):
        if (ROOT / lic).exists():
            shutil.copy2(ROOT / lic, ROMFS / "LICENSE.txt")
            break
    sounds_index()
    print("assets: %(images)d images, %(sounds)d sounds, %(text)d other files -> assets/" % counts)


MODULE_MARK = re.compile(rb"M\.K\.|M!K!|FLT[48]|[2468]CHN|[1-3][0-9]C[HN]|CD81|OKTA")  # at byte 1080 of a ProTracker module


def module_songs(src, made, encoder):
    """The songs of a game that computes them from sound modules (tools/as2c/players.py: gen/players.txt names its
    player): romfs/_made/music/<CRC-32 of the module>.dsp, which SoundBackend_prepared plays.
    -> [(class, method, module file, .dsp)]: those not made yet"""
    import zlib
    players = TR / "game/gen/players.txt"
    if not players.exists():
        return []
    todo = []
    for line in players.read_text(encoding="utf-8").splitlines():
        cls, method, source = line.split(" ", 2)
        for f in sorted(src.rglob("*")):
            if not f.is_file() or f.suffix.lower() in (".as", ".png", ".jpg", ".jpeg", ".gif", ".mp3", ".wav") or f.stat().st_size < 1084:
                continue
            with open(f, "rb") as fh:
                head = fh.read(1084)
            if MODULE_MARK.fullmatch(head[1080:]) is None:
                continue
            dst = ROMFS / "_made/music" / ("%08x.dsp" % zlib.crc32(f.read_bytes()))
            if made.stale(dst, f, src / source, encoder):
                todo.append((cls, method, f, dst))
    return todo


def ttf_family(ttf: Path):
    """the name inside the font file; None: a file PIL cannot read"""
    from PIL import ImageFont
    try:
        return ImageFont.truetype(str(ttf), 10).getname()[0]
    except Exception:  # (PIL's errors have no class in common)
        return None


def fonts_by_name(files):
    """{the name inside the font: its file}. A SWF has several fonts of one name (bold, italic, another text's letters),
    each with the letters that its texts use: the name goes to the one with the most of them (the largest file). It was the
    first in the folder: Icarus Needs' loader showed its per cents in one without digits, as boxes (2026-12-22)"""
    best = {}
    for ttf in files:
        family = ttf_family(ttf)
        if family and (family not in best or ttf.stat().st_size > best[family].stat().st_size):
            best[family] = ttf
    return best


def sounds_index():
    """romfs/_made/sounds.idx: the header and the coefficients (32 + 2 x 32 bytes) and the name of every .dsp, so that a
    game that makes all its sounds at the start opens none of them (platform/3ds/media.c index_find)"""
    dst = ROMFS / "_made/sounds.idx"
    got = b""
    files = sorted(ROMFS.rglob("*.dsp"))
    for f in files:
        with open(f, "rb") as fh:
            head = fh.read(96)
        got += head.ljust(96, b"\0") + str(f.relative_to(ROMFS)).replace("\\", "/")[:-4].encode("utf-8") + b"\0"
    if not files:
        dst.unlink(missing_ok=True)
        return
    got = b"DSPX" + len(files).to_bytes(4, "little") + got
    if not dst.exists() or dst.read_bytes() != got:
        dst.parent.mkdir(parents=True, exist_ok=True)
        dst.write_bytes(got)


def make_songs(todo):
    """module_songs' missing ones, computed by the game's own player in the PC program (host_main.c --songs). Without
    a PC compiler the game computes them itself, as slowly as the console does"""
    if not todo:
        return
    if host_compiler() is None or shutil.which("ffmpeg") is None:
        print("  %d songs are not made ready (no PC compiler or no ffmpeg): the game computes them on the console" % len(todo))
        return
    print("  %d songs to compute with the game's own player, in the PC program" % len(todo))
    cmd_host(None, False)
    work = BUILD / "songs"
    work.mkdir(parents=True, exist_ok=True)
    jobs = [(cls, method, f, dst, work / (dst.stem + ".wav")) for cls, method, f, dst in todo]
    for j in jobs:
        j[4].unlink(missing_ok=True)
    names = work / "songs.txt"
    names.write_text("".join("%s\t%s\t%s\t%s\n" % (cls, method, f, wav) for cls, method, f, _d, wav in jobs), encoding="utf-8")
    r = subprocess.run([str(host_exe()), "--assets", str(ROMFS), "--out", str(work), "--songs", str(names)], capture_output=True, text=True,
                       errors="replace")
    for _c, _m, f, dst, wav in jobs:
        if wav.exists():
            convert_audio_dsp(wav, dst)
            wav.unlink()
        else:
            print("  no song from %s: the game computes it on the console. %s" % (f.name, (r.stderr or "").strip()[-300:]))


# ---------------------------------------------------------------------------- host build

def vcvars():
    vswhere = Path(r"C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe")
    if not vswhere.exists():
        return None
    out = subprocess.run([str(vswhere), "-all", "-products", "*", "-property", "installationPath"],
                         capture_output=True, text=True).stdout.split("\n")
    for line in out:
        p = Path(line.strip()) / "VC/Auxiliary/Build/vcvars64.bat"
        if line.strip() and p.is_file():
            return p
    return None


def host_compiler():
    if os.name == "nt" and vcvars() is not None:
        return "msvc"
    for cc in ("gcc", "clang", "cc"):
        if shutil.which(cc):
            return cc
    return None


def default_script(a):
    """--script, else tests/play_translated.txt or tests/play.txt when it exists"""
    if a.script:
        return a.script
    names = ["tests/play_translated.txt", "tests/play.txt"]
    return next((n for n in names if (ROOT / n).exists()), None)


def obj_name(f):
    """the object file's name for source f: its path in the game folder, or in the engine (--game)"""
    f = Path(f)
    try:
        return "_".join(f.relative_to(ROOT).with_suffix("").parts)
    except ValueError:
        return "_".join(f.relative_to(ENG).with_suffix("").parts)


def include_roots():
    """include folders after vendor/: generated/ first (platform/flash includes "game/game.h")"""
    return [TR, ENG] + ([ENG / "as3"] if avm1_player() else [])


def has_overrides():
    return not BASE_ONLY and any((ROOT / "port").glob("*/*.c"))


def host_exe(overrides=False):
    """the PC program: of the plain generated C (check), or with the game's port/ overrides (host, run, debug)"""
    tag = "_host_port" if overrides and has_overrides() else "_host"
    return BUILD / (NAME + tag + (".exe" if os.name == "nt" else ""))


def build_hints(text):
    """a failed build: where to look first, by the kind of its error lines (tools/build_log.py)"""
    from build_log import show
    show(text)


def show_msvc(text):
    """cl prints every file name: only warnings and errors"""
    shown = [l for l in text.splitlines() if (" error " in l or " warning " in l or "LNK" in l or "fatal" in l or ": error" in l)]
    print("\n".join(shown[:80]))


_msvc_env = None


def msvc_env():
    """the environment vcvars64.bat makes (asked once)"""
    global _msvc_env
    if _msvc_env is None:
        out = subprocess.run('cmd /d /c call "%s" >nul && set' % vcvars(), capture_output=True, text=True, errors="replace").stdout
        _msvc_env = dict(l.split("=", 1) for l in out.splitlines() if "=" in l[1:])
        _msvc_env = {k.upper() if k.upper() == "PATH" else k: v for k, v in _msvc_env.items()}
        if "PATH" not in _msvc_env:
            fail("no environment from %s" % vcvars())
    return _msvc_env


INCLUDE_RE = re.compile(rb'^[ \t]*#[ \t]*include[ \t]+(?:"([^"\n]+)"|<([^>\n]+)>|(\S+))', re.M)


def reads_game_first(data):
    """is game.h the first thing a source reads (only comments above it)? Then the precompiled one can stand for it"""
    data = data.lstrip()
    while data.startswith((b"//", b"/*")):
        end = data.find(b"\n") if data.startswith(b"//") else data.find(b"*/") + 2
        data = data[end:].lstrip() if end > 1 else b""
    return data.startswith((b'#include "../game.h"', b'#include "game/game.h"'))


class Headers:
    """which of our headers a file reads, through all its includes (a condition around an include is not looked at: rather one
    too many), and what they hold. A header of the compiler or of libctru is not ours and not looked at"""

    def __init__(self, roots):
        self.roots, self.read, self.found = roots, {}, {}

    def look(self, f, data=None):
        """-> (the hash of f, [the headers it names])"""
        if f not in self.read:
            data = f.read_bytes() if data is None else data
            names = []
            for own, angle, other in INCLUDE_RE.findall(data):
                if other:
                    fail("%s: #include of a macro: compile_changed cannot follow it" % f)
                h = self.find(f.parent, (own or angle).decode(), bool(own))
                if h is not None:
                    names.append(h)
            self.read[f] = (hashlib.sha1(data).digest(), names)
        return self.read[f]

    def find(self, folder, name, own):
        key = (folder if own else None, name)
        if key not in self.found:
            places = ([folder] if own else []) + self.roots
            h = next((d / name for d in places if (d / name).is_file()), None)
            self.found[key] = Path(os.path.normpath(h)) if h is not None else None
        return self.found[key]

    def key(self, f, data=None):
        """a hash of f and of every header behind it"""
        seen, todo = {f}, [f]
        while todo:
            for h in self.look(todo.pop(), data)[1]:
                if h not in seen:
                    seen.add(h)
                    todo.append(h)
            data = None
        h = hashlib.sha1()
        for x in sorted(seen):
            h.update(str(x).encode() + b"\0" + self.read[x][0])
        return h.hexdigest()


def compile_changed(pairs, command, how, book, env=None, pch=None):
    """compiles the [(source, object)] whose source, headers or way of compiling (`how`: compiler and flags) are not the ones the
    object was made from, as many at a time as there are processors. -> (what the compiler said, [sources that failed])
    By their CONTENT, kept in the file `book`: file times let an old object pass for a new one when an older file was copied
    over the engine's (2026-12-04). Headers: those the file reads (Headers), not any: a change in one of flash.c's own parts
    compiled the 1396 files of Relic of War again (2026-12-23).
    pch: (the command that makes the precompiled game.h, its files, the command of a source that uses it). A generated file is
    7 KB and reads game.h, 0.15 of the 0.17 s it takes (cl; GCC 0.26 of 0.31)"""
    from concurrent.futures import ThreadPoolExecutor
    headers = Headers([ENG / "vendor"] + include_roots())
    # the headers of the game's own port/ folder, for the files merged with its overrides: those are in another folder now, so a header
    # named beside the override is not found from there (Grow Cube, 2026-12-17)
    ours = hashlib.sha1(b"".join(str(f).encode() + b"=" + f.read_bytes() for ext in ("*.h", "*.inc") for f in sorted((ROOT / "port").rglob(ext)))).hexdigest()
    keys, uses = {}, set()
    for f, o in pairs:
        data = f.read_bytes()
        if pch is not None and reads_game_first(data):
            uses.add(o)
        keys[o.name] = hashlib.sha1((how + "\0" + headers.key(f, data) + (ours if BUILD / "port" in f.parents else "")).encode()).hexdigest()
    try:
        made = json.loads(book.read_text())
    except (OSError, ValueError):
        made = {}
    said, bad = [], []
    if uses:
        key = hashlib.sha1((how + "\0" + headers.key(TR / "game" / "game.h")).encode()).hexdigest()
        if made.get("game.h") != key or not all(f.exists() for f in pch[1]):
            r = subprocess.run(pch[0], cwd=ROOT, env=env, capture_output=True, text=True, errors="replace")
            if r.returncode != 0:
                return (r.stdout or "") + (r.stderr or ""), [TR / "game" / "game.h"]
            made["game.h"] = key
            for o in uses:  # (cl: an object belongs to the one header it was made with)
                made.pop(o.name, None)
    todo = [(f, o) for f, o in pairs if not o.exists() or made.get(o.name) != keys[o.name]]
    for _f, o in todo: # stopped in the middle: these are not made
        made.pop(o.name, None)
    book.write_text(json.dumps(made))

    # the slowest first, by the seconds each took the last time (a new one by its size, near 1 s for 100 KB): one file of 20 s begun
    # last kept 11 processors waiting
    took = made.setdefault("seconds", {})
    todo.sort(key=lambda job: -took.get(job[1].name, job[0].stat().st_size / 1e5))

    def one(job):
        t0 = time.time()
        r = subprocess.run((pch[2] if job[1] in uses else command)(*job), cwd=ROOT, env=env, capture_output=True, text=True, errors="replace")
        took[job[1].name] = round(time.time() - t0, 2)
        return r

    with ThreadPoolExecutor(max_workers=int(os.environ.get("PORT_JOBS") or os.cpu_count() or 4)) as pool:
        for (f, o), r in zip(todo, pool.map(one, todo)):
            said.append((r.stdout or "") + (r.stderr or ""))
            if r.returncode == 0:
                made[o.name] = keys[o.name]
            else:
                bad.append(f)
    book.write_text(json.dumps(made))
    print("compiled %d of %d files" % (len(todo), len(pairs)))
    return "\n".join(s for s in said if s.strip()), bad


def cmd_host(_a, overrides=True):
    cc = host_compiler()
    if cc is None:
        fail("no PC compiler found (Visual Studio Build Tools or gcc)")
    files = sources("host", overrides)
    obj_dir = BUILD / "host"
    obj_dir.mkdir(parents=True, exist_ok=True)
    out = host_exe(overrides)
    vendor = ENG / "vendor"
    if cc == "msvc":
        flags = ["/nologo", "/std:c11", "/O2", "/Z7", "/W1", "/we4013", "/wd4244", "/wd4267", "/wd4996", "/wd4305", "/D_CRT_SECURE_NO_WARNINGS",
                 f'/I"{vendor}"'] + ['/I"%s"' % d for d in include_roots()] + os.environ.get("PORT_CFLAGS", "").split()  # e.g. -DAS3_ALLOC_STATS (not /D...: Git Bash turns that into a path)
        env = msvc_env()
        cl, link = (shutil.which(n, path=env["PATH"]) for n in ("cl", "link"))
        if cl is None or link is None:
            fail("cl / link not found in the environment of %s" % vcvars())
        pairs = [(f, obj_dir / (obj_name(f) + ".obj")) for f in files]
        objs = [o for _f, o in pairs]
        # game.h read once (compile_changed); its object holds the debug information of its types: linked too
        top, head, head_obj = obj_dir / "game_h.c", obj_dir / "game_h.pch", obj_dir / "game_h.obj"
        if not top.exists():
            top.write_text('#include "game/game.h"\n')
        use = '"%s" %s /Fp"%s" ' % (cl, " ".join(flags), head)
        text, bad = compile_changed(pairs, lambda f, o: '"%s" %s /c "%s" /Fo"%s"' % (cl, " ".join(flags), f, o), " ".join([cl] + flags),
                                    obj_dir / "objects.json", env, (use + '/Ycgame/game.h /c "%s" /Fo"%s"' % (top, head_obj), [head, head_obj],
                                                                    lambda f, o: use + '/Yugame/game.h /FIgame/game.h /c "%s" /Fo"%s"' % (f, o)))
        if head_obj.exists():
            objs.append(head_obj)
        show_msvc(text)
        if bad:
            build_hints(text)
            fail("PC build failed (see the errors above): %s" % bad[0])
        rsp = obj_dir / ("link_port.rsp" if out != host_exe() else "link.rsp")
        rsp.write_text("\n".join('"%s"' % o for o in objs) + "\n")
        # a fresh program database each link: link /DEBUG reuses the old one, which grew with every rebuild
        # until LNK1140 (Snailiad's reached 336 MB; a fresh one is 36 MB, 2026-11-27)
        pdb = out.with_suffix(".pdb")
        pdb.unlink(missing_ok=True)
        r = subprocess.run('"%s" /nologo /DEBUG /INCREMENTAL:NO @"%s" /OUT:"%s"' % (link, rsp, out), cwd=ROOT, env=env, capture_output=True, text=True,
                           errors="replace")  # symbols: --profile (platform/host/sampler.c)
        show_msvc((r.stdout or "") + (r.stderr or ""))
        if r.returncode != 0:
            build_hints((r.stdout or "") + (r.stderr or ""))
            fail("PC build failed (see the errors above)")
    else:
        flags = ["-std=gnu11", "-fwrapv", "-ffp-contract=off", "-D_DEFAULT_SOURCE", "-O2", "-g", "-Wall", "-Wno-unused-parameter", "-Werror=misleading-indentation",
                 "-Wno-override-init", f"-I{vendor}"] + ["-I%s" % d for d in include_roots()]
        run([cc, *flags, "-o", out, *files, "-lm", *SOCKETS])
    print("BUILT", out)


def cmd_debug(a):
    """the game crashes on the PC? build it with AddressSanitizer and run it: the report names the
    file and line of the bad memory access (read the FIRST stack lines that are in generated/game/gen)"""
    files = sources("host", True)
    obj_dir = BUILD / "host_debug"
    obj_dir.mkdir(parents=True, exist_ok=True)
    out = BUILD / (NAME + "_debug" + (".exe" if os.name == "nt" else ""))
    vendor = ENG / "vendor"
    args = ["--assets", str(ROMFS), "--out", str(OUT), "--frames", str(a.frames), "--png-every", "0"]
    script = default_script(a)
    if script:
        args += ["--script", str(ROOT / script)]
    if host_compiler() == "msvc":
        flags = ["/nologo", "/std:c11", "/O2" if getattr(a, "opt", False) else "/Od", "/Z7", "/fsanitize=address", "/W0", "/we4013", "/D_CRT_SECURE_NO_WARNINGS",
                 f'/I"{vendor}"'] + ['/I"%s"' % d for d in include_roots()]
        head = ["@echo off", f'call "{vcvars()}" >nul 2>nul']
        objs = [obj_dir / (obj_name(f) + ".obj") for f in files]
        # (900 files, one after the other before); the largest first, dealt out in turn
        from concurrent.futures import ThreadPoolExecutor
        jobs = int(os.environ.get("PORT_JOBS") or os.cpu_count() or 4)
        order = sorted(zip(files, objs), key=lambda fo: -Path(fo[0]).stat().st_size)
        bats = []
        for k in range(jobs):
            bats.append(obj_dir / f"compile_{k}.bat")
            bats[k].write_text("\n".join(head + [f'cl {" ".join(flags)} /c "{f}" /Fo"{o}" || exit /b 1' for f, o in order[k::jobs]]) + "\n")
        with ThreadPoolExecutor(max_workers=jobs) as pool:
            for r in pool.map(lambda b: subprocess.run([str(b)], cwd=ROOT, capture_output=True, text=True, errors="replace"), bats):
                if r.returncode != 0:
                    print("\n".join((r.stdout + r.stderr).splitlines()[-20:]))
                    sys.exit(1)
        lines = head
        rsp = obj_dir / "link.rsp"
        rsp.write_text("\n".join('"%s"' % o for o in objs) + "\n")
        lines.append(f'link /nologo /DEBUG @"{rsp}" /OUT:"{out}" >nul || exit /b 1')
        lines.append('"%s" %s' % (out, " ".join('"%s"' % x for x in args)))
        bat = obj_dir / "debug.bat"
        bat.write_text("\n".join(lines) + "\n")
        r = subprocess.run([str(bat)], cwd=ROOT, capture_output=True, text=True, errors="replace")
    else:
        cc = host_compiler()
        run([cc, "-std=gnu11", "-fwrapv", "-ffp-contract=off", "-D_DEFAULT_SOURCE", "-O2" if getattr(a, "opt", False) else "-O0", "-g", "-fsanitize=address", f"-I{vendor}", *["-I%s" % d for d in include_roots()], "-o", out,
             *files, "-lm", *SOCKETS])
        r = subprocess.run([str(out), *args], cwd=ROOT, capture_output=True, text=True, errors="replace")
    text = (r.stdout or "") + (r.stderr or "")
    keep = [l for l in text.splitlines() if l.strip()]
    print("\n".join(keep[:60]))
    print("debug run exit code", r.returncode)
    sys.exit(0 if r.returncode == 0 else 1)


def cmd_run(a, overrides=True):
    if overrides and has_overrides():
        cmd_host(a, True)  # the overrides may have changed since the last build
    elif not host_exe().exists():
        cmd_host(a, False)
    out = ROOT / a.out if a.out else OUT
    out.mkdir(parents=True, exist_ok=True)
    a.run_started = time.time() - 2  # pictures older than this are not this run's (file times are coarse)
    a.saves = {f.name: f.read_bytes() for f in out.iterdir() if f.is_file() and f.suffix not in (".png", ".csv", ".log", ".txt")}
    cmd = [host_exe(overrides), "--assets", ROMFS, "--out", out, "--frames", a.frames, "--png-every", a.png_every]
    script = default_script(a)
    if script:
        cmd += ["--script", ROOT / script]
    # stderr is kept (and shown) so that check can look at it
    r = run(cmd, stderr=subprocess.PIPE, text=True, errors="replace")
    if r.stderr:
        sys.stderr.write(r.stderr)
    return r.stderr or ""


# ---------------------------------------------------------------------------- rules check

def cmd_rules(_a):
    """everything in generated/game is written by the tools: nothing by hand, no compat code"""
    made = {"game.h", "flash_game.c"}
    bad = [f.name for f in (TR / "game").glob("*.[ch]") if f.name not in made]
    if bad:
        fail("files that the tools did not write in generated/game: %s" % ", ".join(bad))
    print("rules: ok (generated/game holds only generated files)")


def gc_stress_check(a):
    """translated mode: the same run again with the memory collector running every 500 allocations.
    The last picture must be the same: a translated program that reads memory it does not own (or
    that the collector freed) draws differently depending on where things lie in memory, i.e. it works
    on the PC and not on the 3DS (tilemapdemo's ALT map, 2026-11-20)."""
    from PIL import Image, ImageChops
    out = BUILD / "gc_stress"
    shutil.rmtree(out, ignore_errors=True)
    out.mkdir(parents=True)
    # the saves the normal run began with: a language chosen there weeks ago made Level Up!'s two pictures differ (2026-12-25)
    for name, data in a.saves.items():
        (out / name).write_bytes(data)
    cmd = [host_exe(), "--assets", ROMFS, "--out", out, "--frames", a.frames, "--png-every", "0", "--gc-stress", "500"]
    script = default_script(a)
    if script:
        cmd += ["--script", ROOT / script]
    # the same inputs as the normal run (cmd_run), and its picture from its own --out folder: an old
    # picture in out/ passed the check (audit DER-02, 2026-11-25)
    run(cmd)
    normal = ROOT / a.out if a.out else OUT
    last = "frame_%05d_top.png" % (int(a.frames) - 1)
    if not (normal / last).exists() or not (out / last).exists():
        fail("gc stress check: %s missing" % last)
    if (normal / last).stat().st_mtime < a.run_started:
        fail("gc stress check: %s is older than this run (the normal run did not write it)" % (normal / last))
    diff = ImageChops.difference(Image.open(normal / last).convert("RGB"), Image.open(out / last).convert("RGB")).getbbox()
    if diff is not None:
        fail("gc stress check: the last picture differs under collector stress (%s vs %s, region %s): memory read "
             "that depends on where things lie; build with `port.py debug` (ASan) and run it with --gc-stress 200" % (normal / last, out / last, diff))
    print("gc stress check: the same picture with the collector running every 500 allocations")


def cmd_check(a):
    os.environ.setdefault("FLASH_CLOCK", str(int(time.time())))  # the same time of day in both runs (host_main.c)
    os.environ.setdefault("FLASH_MEMORY", str(32 << 20))  # and the same System.totalMemory, which some games show
    cmd_gen(a)
    cmd_rules(a)
    cmd_assets(a)
    # the plain generated C: the port/ overrides are checked here but not built (a target build applies them)
    if has_overrides():
        from port_override import OverrideError, merge
        for plat in ("3ds", "pc"):
            try:
                _m, report = merge(TR / "game/gen", ROOT / "port", plat, engine_layers=layer_wrappers())
            except OverrideError as e:
                fail("port/ overrides (%s):\n  %s" % (plat, str(e).replace("\n", "\n  ")))
            for line in report:
                print("OVERRIDE (%s, not in check) %s" % (plat, line))
    cmd_host(a, False)
    asked = BUILD / "files.log"
    os.environ["FLASH_FILES_LOG"] = str(asked)
    try:
        err = cmd_run(a, False)
    finally:
        del os.environ["FLASH_FILES_LOG"]
    # platform/host/media.c has the 3DS's 24 voices: running out means sounds that ended were not given
    # back (every game's effects stopped after a while on the 3DS, 2026-11-21)
    if "voices kept after their sound ended" in err:
        fail("all 24 sound voices are busy in the PC run: a sound that ended keeps its voice "
             "(flash.media SoundChannel.poll / the backend's stop); on the 3DS sounds stop playing")
    # an error no listener caught: Flash Player goes on, but the rest of that frame's listener is skipped,
    # every frame (Fear Less!'s results screen: Core.MCscore null in Core.closeScores, no button worked;
    # the cause was a method value bound to the wrong class, 2026-11-23)
    if "uncaught error in an event listener" in err:
        lines = sorted({l for l in err.splitlines() if "uncaught error" in l})
        fail("an error was not caught in an event listener (the rest of that listener did not run):\n  " +
             "\n  ".join(lines[:5]) + "\n  find where: AS3_TRACE_THROWS=2 with port.py debug (--opt for the optimized code)")
    gc_stress_check(a)
    scenario_check(a)
    import plays
    plays.use(sys.modules[__name__])
    plays.check_tests()
    import foresee
    # (a film's timeline tells its pictures itself)
    logs = [] if CFG.get("3ds", {}).get("film") else [asked, *sorted((BUILD / "plays").glob("*/files.log"))]
    print("foresee: %d scenes of pictures and fonts that the game will be ready for (assets/foresee.txt)" % foresee.write(logs, ROMFS / "foresee.txt"))
    print("CHECK OK. Now LOOK at the pictures in out/ : a run that does not crash can still draw nothing.")


# share of a picture's pixels that may differ from the native port's approved picture: the button
# highlight and the text of a translated FlxText differ a little; a scaled or shifted map differs
# everywhere (TileMapDemo's ALT corner tiles at 0.8 scale, 2026-11-22, the second time after the
# native port's 1 px shift)
SCENARIO_MAX_DIFF = 0.06


def known_goldens(gdir):
    """tests/golden/known.json: {"<scenario>": {"max": <percent>, "why": "<what a person found>"}}: a difference from the
    approved picture that was looked at and explained (Kingdom's night: the golden is of the old letterboxed screen). A
    new golden needs the user's yes; until then this keeps check from warning about the same thing every time."""
    path = gdir / "known.json"
    if not path.exists():
        return {}
    try:
        data = json.loads(path.read_text(encoding="utf-8"))
    except ValueError as e:
        fail("tests/golden/known.json: %s" % e)
    for name, v in data.items():
        if not isinstance(v, dict) or not isinstance(v.get("max"), (int, float)) or not str(v.get("why", "")).strip():
            fail('tests/golden/known.json: "%s" needs {"max": <percent>, "why": "<the reason>"}' % name)
    return data


def scenario_check(a):
    """translated mode: each tests/scenarios/<name>.txt that has an approved native picture
    tests/golden/<name>_top.png runs to its `# freeze N` frame; the top picture must match the
    native port's (the same game drawn by the hand-checked port). Writes out/scenario_<name>_top.png."""
    from PIL import Image, ImageChops
    sdir, gdir = ROOT / "tests/scenarios", ROOT / "tests/golden"
    if not sdir.is_dir() or not gdir.is_dir():
        return
    exe = host_exe()
    checked, bad = 0, []
    known_golden = known_goldens(gdir)
    for script in sorted(sdir.glob("*.txt")):
        golden = gdir / (script.stem + "_top.png")
        m = re.search(r"#\s*freeze\s+(\d+)", script.read_text(errors="replace"))
        if not golden.exists() or m is None:
            # said, not skipped in silence (audit DER-03, 2026-11-25)
            print("scenario %s: not checked (%s)" % (script.stem, "no tests/golden/%s" % golden.name if not golden.exists()
                                                       else "no `# freeze N` line"))
            continue
        frame = int(m.group(1))
        out = BUILD / "scenarios" / script.stem
        if out.exists():
            shutil.rmtree(out)
        out.mkdir(parents=True)
        r = run([exe, "--assets", ROMFS, "--out", out, "--frames", str(frame + 1), "--png-every", str(frame),
                 "--script", script], stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, text=True, errors="replace")
        # a failure in every game, as in check's own run (not only like_native). An error the original game
        # throws in Flash too is named in the scenario: `# expect-uncaught <text>` (Pathfinding: Move To
        # Goal with no path, followPath(null) is TypeError #1009 in Flixel 2.55 itself)
        expected = re.findall(r"#\s*expect-uncaught\s+(.+)", script.read_text(errors="replace"))
        bad_errors = [l for l in (r.stderr or "").splitlines() if "uncaught error in an event listener" in l
                      and not any(x.strip() in l for x in expected)]
        if bad_errors:
            fail("scenario %s: an error was not caught in an event listener: %s" % (script.stem, bad_errors[0]))
        got = out / ("frame_%05d_top.png" % frame)
        if not got.exists():
            bad.append("%s: no picture of frame %d" % (script.stem, frame))
            continue
        shutil.copy(got, OUT / ("scenario_%s_top.png" % script.stem))
        g, w = Image.open(golden).convert("RGB"), Image.open(got).convert("RGB")
        checked += 1
        if g.size != w.size:
            bad.append("%s: picture %dx%d, the native port's %dx%d" % (script.stem, w.size[0], w.size[1], g.size[0], g.size[1]))
            continue
        # the largest of the three channels, not the grey value: blue +128 is grey +14 and passed (DER-03)
        r_, g_, b_ = ImageChops.difference(g, w).split()
        diff = ImageChops.lighter(ImageChops.lighter(r_, g_), b_).point(lambda v: 255 if v > 24 else 0)
        share = sum(diff.histogram()[255:]) / float(g.size[0] * g.size[1])
        print("scenario %s: %.1f%% of the top picture differs from the native port's (tests/golden)" % (script.stem, share * 100))
        known = known_golden.get(script.stem)
        if share > SCENARIO_MAX_DIFF and known is not None and share * 100 <= known["max"]:
            # a difference a person looked at and explained (tests/golden/known.json): said, not a warning; a
            # larger one than the share written there is a warning again (something else changed too)
            print("scenario %s: known difference (tests/golden/known.json): %s" % (script.stem, known["why"]))
        elif share > SCENARIO_MAX_DIFF:
            if known is not None:
                bad.append("%s: %.1f%% differs, more than the known %.1f%% of tests/golden/known.json" % (
                    script.stem, share * 100, known["max"]))
                continue
            bad.append("%s: %.1f%% differs (region %s)" % (script.stem, share * 100, diff.getbbox()))
    if bad:
        text = ("the translated port does not look like the native port (tests/golden, approved):\n  " + "\n  ".join(bad) +
                "\n  look at out/scenario_*_top.png next to tests/golden/")
        # a failure only for a game whose port.json says both ports show the same picture
        # ("translated": {"like_native": true}); a native port may frame its screen differently on
        # purpose (KingdomGen) or be the one that is wrong (Pathfinding's StartingIndex, 2026-11-22)
        if TCFG.get("like_native"):
            fail(text)
        print("WARNING: " + text)
        return
    if checked:
        print("scenario check: %d pictures like the native port's" % checked)


# ---------------------------------------------------------------------------- 3DS build

def make_icon():
    """icon.png (48x48) and banner.png from the game's home/3ds/art.json (tools/home/home_art.py); without one, icon.png
    from the most colourful picture that "check" wrote into out/.
    Returns False when there is no picture yet (run "python tools/port.py check" first)."""
    from home import home_art
    if home_art.make(ROOT):
        print("icon.png and banner.png made from home/3ds/art.json")
        return True
    from PIL import Image, ImageStat
    shots = sorted(OUT.glob("frame_*_top.png"))
    best, best_score, best_box = None, -1.0, None
    for shot in shots:
        im = Image.open(shot).convert("RGB")
        side = min(im.size)
        # slide a square window over the picture and keep the one with the most going on
        for x in range(0, im.width - side + 1, 8):
            for y in range(0, im.height - side + 1, 8):
                box = (x, y, x + side, y + side)
                score = sum(ImageStat.Stat(im.crop(box)).stddev)
                if score > best_score:
                    best, best_score, best_box = im, score, box
    if best is None:
        return False
    icon = best.crop(best_box).resize((46, 46), Image.BOX)
    framed = Image.new("RGB", (48, 48), (255, 255, 255))
    framed.paste(icon, (1, 1))
    (ROOT / "home/3ds").mkdir(parents=True, exist_ok=True)
    framed.save(ROOT / "home/3ds/icon.png")
    print("icon.png made from a picture of the game (a better one: home/3ds/art.json, see tools/home/home_art.py)")
    return True


def cmd_icon(_a):
    if not make_icon():
        fail("no pictures in out/: run  python tools/port.py check  first")


# the console's processor; no access that is not aligned (as3/words.h says why). The tests build with the same (run_tests.py)
CONSOLE_ARCH = ["-march=armv6k", "-mtune=mpcore", "-mfloat-abi=hard", "-mtp=soft", "-mno-unaligned-access"]
# where the assembler finds an .incbin (platform/3ds/opendsp.c): devkitARM's gcc 16.1 does not hand it the -I of the compiler
CONSOLE_ASSEMBLER = "-Wa,-I%s" % ENG


def cmd_build(_a):
    s = sdk()
    cc = exe(s / "devkitARM/bin/arm-none-eabi-gcc")
    if not cc.exists():
        fail("devkitARM not found at %s (set DEVKITPRO or devkitpro in port.json)" % s)
    if not ROMFS.exists():
        fail("romfs/ is missing: run  python tools/port.py assets")
    work = BUILD / "3ds"
    work.mkdir(parents=True, exist_ok=True)
    arch = CONSOLE_ARCH
    data_root = DATA_ROOT
    flags = arch + ["-O2", "-g", "-Wall", "-Wno-unused-parameter", "-Werror=misleading-indentation", "-Wno-override-init",
                    "-ffunction-sections", "-fdata-sections", "-D__3DS__", "-std=gnu11", "-fwrapv",
                    f'-DPORT_DATA_ROOT="{data_root}"',
                    f"-I{ENG / 'vendor'}", *["-I%s" % d for d in include_roots()], CONSOLE_ASSEMBLER,
                    f"-I{s / 'libctru/include'}", f"-I{s / 'portlibs/3ds/include'}"]
    if CFG.get("3ds", {}).get("float32_vectors"):
        flags.append("-DAS3_FLOAT32_VECTORS")
    flags += os.environ.get("PORT_CFLAGS", "").split()  # e.g. -DAS3_GC_CHECK (memory checks, see as3/as3gc.c)
    pairs = [(src, work / (obj_name(src) + ".o")) for src in sources("3ds", True)]
    objects = [o for _f, o in pairs]
    head = work / "pch/game/game.h.gch"  # game.h read once (compile_changed)
    head.parent.mkdir(parents=True, exist_ok=True)
    # an include after the first one ("game/game.h" in port_hooks.h) finds this folder too and cannot take the .gch: it reads this
    head.with_suffix("").write_text('#include "%s"\n' % (TR / "game/game.h").as_posix())
    text, bad = compile_changed(pairs, lambda f, o: [str(cc), *flags, "-c", str(f), "-o", str(o)], " ".join([str(cc)] + flags), work / "objects.json",
                                pch=([str(cc), *flags, "-x", "c-header", str(TR / "game/game.h"), "-o", str(head)], [head],
                                     lambda f, o: [str(cc), "-I%s" % (work / "pch"), *flags, "-include", "game/game.h", "-c", str(f), "-o", str(o)]))
    if text:
        print(text)
    if bad:
        build_hints(text)
        fail("3DS compile failed: %s" % bad[0])
    elf = work / f"{NAME}.elf"
    # a 500-object command line exceeds the Windows limit (WinError 206); use a response file
    rsp = work / "objects.rsp"
    rsp.write_text("\n".join('"%s"' % o for o in objects) + "\n")
    # every block of the linear memory watched (platform/3ds/linearcheck.c)
    watch = ["-Wl,--wrap=%s" % f for f in ("linearAlloc", "linearMemAlign", "linearFree")] if any(f.startswith("-DPORT_LINEAR_CHECK") for f in flags) else []
    if "-DPORT_GPU_COST" in flags:  # what each frame would cost the console's GPU (platform/common/gpu_cost.h)
        watch += ["-Wl,--wrap=%s" % f for f in ("C3D_DrawElements", "C3D_TexBind", "C3D_FrameBegin", "C3D_FrameEnd")]
    run([cc, *arch, "-specs=3dsx.specs", *watch, "-Wl,--gc-sections", "-Wl,--wrap=__system_allocateHeaps", "-Wl,--wrap=C3D_UpdateUniforms", "-Wl,--wrap=malloc", "-Wl,--wrap=_calloc_r", f"@{rsp}", f"-L{s / 'portlibs/3ds/lib'}", f"-L{s / 'libctru/lib'}",
         "-lcitro2d", "-lcitro3d", "-lctru", "-lm", "-o", elf])
    from scanned_globals import scanned
    nm = subprocess.run([str(cc).replace("gcc", "nm"), "-S", str(elf)], capture_output=True, text=True, errors="replace").stdout
    total, odd = scanned(nm)
    print("global variables read at each collection: %d KB" % (total // 1024))
    for name, size in odd:
        print("WARNING: %s, %d KB, is read at each collection: AS3_PLAIN (as3/plain.h), or name it in tools/scanned_globals.py" % (name, size // 1024))
    from PIL import Image
    # the icon in the Homebrew Launcher: the game's own icon.png (made from a picture of the game by
    # "port.py icon"; you may also draw your own 48x48 icon.png). tools/home/icon.png is only a fallback.
    own = ROOT / "home/3ds/icon.png"
    if not own.exists():
        make_icon()
    icon_src = own if own.exists() else ENG / "tools/home/icon.png"
    icon = work / "icon.png"
    Image.open(icon_src).convert("RGB").resize((48, 48), Image.NEAREST).save(icon)
    Image.open(icon).resize((24, 24), Image.BOX).save(work / "icon24.png")
    smdh = work / f"{NAME}.smdh"
    run([exe(s / "tools/bin/smdhtool"), "--create", TITLE, CFG.get("description", "Flash game for Nintendo 3DS"),
         CFG.get("author", "as2c"), icon, smdh, work / "icon24.png"])
    out = ROOT / "release" / f"{NAME}.3dsx"
    out.parent.mkdir(exist_ok=True)
    run([exe(s / "tools/bin/3dsxtool"), elf, out, f"--smdh={smdh}", f"--romfs={ROMFS}"])
    print("BUILT %s (%.1f KB)" % (out, out.stat().st_size / 1024))
    old = timeline_warning()
    if old:
        print(old)


# ---------------------------------------------------------------------------- web

def emcc_tool():
    """Emscripten's compiler (emsdk: https://emscripten.org/docs/getting_started/downloads.html), on PATH or in $EMSDK"""
    found = shutil.which("emcc")
    if found is None and os.environ.get("EMSDK"):
        for name in ("emcc.bat", "emcc") if os.name == "nt" else ("emcc",):
            p = Path(os.environ["EMSDK"]) / "upstream/emscripten" / name
            if p.exists():
                return str(p)
    return found


def cmd_web(_a):
    """the game for a browser: WebAssembly built with Emscripten (platform/web/web_main.c) -> build/translated/web/index.html
    with index.js, index.wasm and index.data (the assets). A browser opens it from a web server, not as a file:
    `python -m http.server -d build/translated/web`, then http://localhost:8000/. The game's port/ overrides are those of
    the PC build (port/common + port/pc)."""
    emcc = emcc_tool()
    if emcc is None:
        fail("emcc not found: install Emscripten (emsdk) and run its emsdk_env script, or set EMSDK")
    if not ROMFS.exists():
        fail("assets/ is missing: run  python tools/port.py assets")
    work = BUILD / "web"
    obj_dir = work / "obj"
    obj_dir.mkdir(parents=True, exist_ok=True)
    # -ffp-contract=off: a * b - c is rounded after the product too, as in Flash. clang made one step of it, and
    # int(3000000000 * n - m) came out 1024 off (test T_Fuzz16 --web, 2026-12-17)
    flags = ["-std=gnu11", "-fwrapv", "-ffp-contract=off", "-D_DEFAULT_SOURCE", "-O2", "-Wall", "-Wno-unused-parameter", "-Werror=misleading-indentation",
             "-Wno-override-init", "-Wno-unknown-warning-option", f"-I{ENG / 'vendor'}", *["-I%s" % d for d in include_roots()]]
    flags += os.environ.get("PORT_CFLAGS", "").split()
    pairs = [(src, obj_dir / (obj_name(src) + ".o")) for src in sources("web", True)]
    text, bad = compile_changed(pairs, lambda f, o: [emcc, *flags, "-c", str(f), "-o", str(o)], " ".join([emcc] + flags), obj_dir / "objects.json")
    if text:
        print(text)
    if bad:
        fail("web compile failed: %s" % bad[0])
    import html
    shell = work / "shell.html"
    page = (ENG / "platform/web/shell.html").read_text(encoding="utf-8")
    shell.write_text(page.replace("<title>FlashPorter</title>", "<title>%s</title>" % html.escape(TITLE)), encoding="utf-8")
    rsp = work / "objects.rsp"
    rsp.write_text("\n".join('"%s"' % Path(o).as_posix() for _f, o in pairs) + "\n")
    out = work / "index.html"
    run([emcc, f"@{rsp}", "-O2", "-o", out, "--shell-file", shell, "-lm",
         "--preload-file", "%s@/assets" % ROMFS.as_posix(),
         # the collector reads the C stack for what a function holds: WebAssembly's locals are spilled there before
         # every call (Binaryen's pass for collectors like ours), else a collection inside a frame frees what they hold
         "-sBINARYEN_EXTRA_PASSES=--spill-pointers",
         "--profiling-funcs",  # the pass finds the stack pointer by its name: keep the names (also in stack traces)
         "-sALLOW_MEMORY_GROWTH=1", "-sINITIAL_MEMORY=64MB", "-sMAXIMUM_MEMORY=2GB",
         "-sSTACK_SIZE=8MB",  # the translated code recurses as deep as on the PC (its default stack is 8 MB on Linux)
         "-sENVIRONMENT=web", "-sEXIT_RUNTIME=0",
         "-lidbfs.js"])  # the saves in the browser's storage (platform/web/web_saves.c)
    for f in ("index.js", "index.wasm", "index.data"):
        if not (work / f).exists():
            fail("%s was not made" % (work / f))
    size = sum((work / f).stat().st_size for f in ("index.html", "index.js", "index.wasm", "index.data"))
    # what a browser loads: a web server that compresses (gzip) sends the program in about a third of its size
    import gzip
    parts = []
    for f, what in (("index.wasm", "the program"), ("index.js", "its script"), ("index.data", "the assets")):
        data = (work / f).read_bytes()
        parts.append("%s %.2f MB (%.2f MB gzipped, %s)" % (f, len(data) / 1048576, len(gzip.compress(data, 6)) / 1048576, what))
    print("  " + ", ".join(parts))
    print("BUILT %s (%.1f MB with its assets). Serve the folder: python -m http.server -d \"%s\"; add ?stats to the address to"
          " see what the frames cost" % (out, size / 1048576, work))


# ---------------------------------------------------------------------------- CIA

def safe_embed_name(rel):
    """the ASCII path as3rt.c as3_embed_path tries for a file whose path has bytes outside printable ASCII (or %): %XX"""
    out = []
    for c in rel.encode("utf-8"):
        if 32 <= c < 127 and c != 37:
            out.append(chr(c))
        else:
            out.append("%%%02X" % c)
    return "".join(out)


def safe_romfs():
    """ROMFS for makerom: on Linux makerom writes a UTF-8 name's byte count where the UTF-16 length belongs
    (oschar.c os_strlen), so a file name with a byte >= 128 (Naya's Quest's 6 sounds and 2 pictures with §) gets a
    RomFS entry the console never finds (libctru compares name lengths; 2026-12-19). Returns ROMFS unchanged when
    every name is plain ASCII; otherwise every file is hard-linked under its safe name in build/.../romfs_safe
    (only those names: makerom then sees ASCII alone), which as3rt.c as3_embed_path tries before the name as written."""
    files = [(f, f.relative_to(ROMFS).as_posix()) for f in sorted(ROMFS.rglob("*")) if f.is_file()]
    changed = [(f, rel) for f, rel in files if safe_embed_name(rel) != rel]
    if not changed:
        return ROMFS
    out = BUILD / "romfs_safe"
    if out.exists():
        shutil.rmtree(out)
    out.mkdir(parents=True)
    seen = {}
    for f, rel in files:
        safe = safe_embed_name(rel)
        if safe in seen and seen[safe] != rel:
            fail("ROMFS names %s and %s get the same safe name %s" % (seen[safe], rel, safe))
        seen[safe] = rel
        dst = out / safe
        dst.parent.mkdir(parents=True, exist_ok=True)
        try:
            os.link(f, dst)
        except OSError:
            shutil.copy2(f, dst)
    print("  romfs: %d name(s) with non-ASCII bytes staged under ASCII names in %s" % (len(changed), out.relative_to(ROOT).as_posix()))
    return out


def cmd_cia(a):
    """release/<name>.cia from the last build: the same program and data as the .3dsx, installed on the HOME menu"""
    from home import cia
    work = BUILD / "3ds"
    elf, smdh = work / f"{NAME}.elf", work / f"{NAME}.smdh"
    if not elf.exists() or not smdh.exists() or not ROMFS.exists():
        fail("build first: python tools/port.py --game %s build" % ROOT)
    out = work / (NAME + ".cxi") if a.cxi else ROOT / "release" / (NAME + ".cia")
    out.parent.mkdir(exist_ok=True)
    romfs = safe_romfs()
    try:
        info = cia.make(out, elf, smdh, romfs, ROOT / "home/3ds/banner.png", work, NAME, TITLE, CFG.get("author", "as2c"), PCFG.get("cia", {}))
    except cia.CiaError as e:
        fail(str(e))
    print("BUILT %s (%.1f KB), title ID 00040000%08X, %s" % (out, out.stat().st_size / 1024, info["id"] << 8, info["code"]))


# ---------------------------------------------------------------------------- the game's own repository

def cmd_sync(_a):
    """engine/, the workflows and flashporter.lock of the game, from this FlashPorter (after gen and assets)"""
    import game_sync
    if ROOT in ENG.parents:
        fail("sync is done in FlashPorter, not in a game's own engine/")
    if not (ROOT / "home/3ds/icon.png").exists():
        make_icon()
    try:
        print("sync: " + game_sync.sync(ROOT, ENG, NAME, TITLE, CFG))
    except ValueError as e:
        fail(str(e))


def cmd_publish(a):
    """commit (and push) what sync wrote in the game's own repository; the game's own files are left alone"""
    import game_sync
    if ROOT in ENG.parents:
        fail("publish is done in FlashPorter, not in a game's own engine/")
    try:
        print("publish: " + game_sync.publish(ROOT, ENG, push=not a.no_push))
    except ValueError as e:
        fail(str(e))


def cmd_verify(_a):
    import game_sync
    bad = game_sync.verify(ROOT)
    if bad:
        fail("\n  ".join(bad))
    print("verify: engine/, generated/ and assets/ are what FlashPorter wrote")


# ---------------------------------------------------------------------------- deploy

def azahar_sdmc():
    p = CFG.get("azahar_sdmc", "%APPDATA%/Azahar/sdmc")
    return Path(os.path.expandvars(p))


def cmd_deploy(a):
    src = ROOT / "release" / f"{NAME}.3dsx"
    if not src.exists():
        fail("%s is missing: run  python tools/port.py build" % src)
    sd = Path(a.sd_root) if a.sd_root else azahar_sdmc()
    dest = sd / "3ds"
    dest.mkdir(parents=True, exist_ok=True)
    shutil.copy2(src, dest / src.name)
    print("deployed", dest / src.name)


def cmd_azahar(a):
    """run the deployed .3dsx in the Azahar emulator for a few seconds and save a picture of its window"""
    if os.name != "nt":
        fail("the Azahar screenshot helper is Windows-only")
    out = ROOT / a.out if a.out else OUT / "azahar.png"
    out.parent.mkdir(parents=True, exist_ok=True)
    cmd = ["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", ENG / "tools/azahar/azahar_shot.ps1",
           "-Product", NAME, "-DataDir", DATA_ROOT.split("/")[-1],
           "-Wait", a.wait, "-Out", out, "-SdRoot", azahar_sdmc()]  # where deploy put it (audit DER-10)
    if a.cxi:
        cmd += ["-Program", BUILD / "3ds" / (NAME + ".cxi")]
    if CFG.get("azahar_exe"):
        cmd += ["-Azahar", os.path.expandvars(CFG["azahar_exe"])]
    script = default_script(a)
    if script:
        cmd += ["-ScriptFile", ROOT / script]
    else:
        cmd += ["-Script", "seed 0.5"]
    freeze = int(getattr(a, "freeze", 0) or 0)
    if freeze > 0:
        cmd += ["-Freeze", str(freeze), "-DoneText", "FROZEN at frame"]  # stop as soon as the screens are written
    if a.stall:
        cmd += ["-StallSeconds", a.stall]
    if a.stereo:
        cmd += ["-Stereo"]
    sd = azahar_sdmc() / "3ds" / DATA_ROOT.split("/")[-1]
    for old in ("screen_top.bmp", "screen_top_right.bmp", "screen_bottom.bmp"):
        (sd / old).unlink(missing_ok=True)
    keep_logs(sd)  # (a log that is there would answer --freeze of this run)
    # last run's pictures too: a run that writes none must not leave an old one to compare (audit DER-06)
    for old in ("azahar_screen_top.png", "azahar_screen_top_right.png", "azahar_screen_bottom.png"):
        (OUT / old).unlink(missing_ok=True)
    # The saves on the SD card are put aside for the run and back afterwards, as they were: the game starts
    # clean, as the PC runner does, and a player's save is never written over by a test. Before, Anodyne's
    # Azahar picture was 210 frames ahead of the PC's (a save there skips its first-start screen) and the
    # run rewrote that save (2026-11-23). --keep-saves runs with them.
    kept = ROOT / "build" / "azahar_saves_kept"
    moved = []
    if not getattr(a, "keep_saves", False) and sd.exists():
        if kept.exists() and any(kept.iterdir()):
            fail("%s holds saves from an earlier run that did not finish: put them back into %s first" % (kept, sd))
        kept.mkdir(parents=True, exist_ok=True)
    before = {f.name for f in sd.glob("*.sol*")} if sd.exists() else set()
    ran = False
    try:
        # inside the try: when the second move fails, the first save goes back too (audit DER-09)
        if not getattr(a, "keep_saves", False) and sd.exists():
            for f in sorted(sd.glob("*.sol*")):
                shutil.move(str(f), str(kept / f.name))
                moved.append(f.name)
        ran = True
        print("+", " ".join(str(c) for c in cmd))
        r = subprocess.run([str(c) for c in cmd], cwd=ROOT)
        if r.returncode not in (0, 3):
            fail("azahar_shot.ps1 returned %d" % r.returncode)
    finally:
        if not getattr(a, "keep_saves", False) and sd.exists():
            for f in sd.glob("*.sol*"):
                # written by this run; a save that was never moved (the moves stopped) stays as it is
                if ran or f.name not in before or f.name in moved:
                    f.unlink()
            for name in moved:
                shutil.move(str(kept / name), str(sd / name))
            if moved:
                print("saves put back: %s" % ", ".join(moved))
    # what the console's screens showed at the frozen frame, next to the PC pictures (out/ or build/translated/out/)
    from PIL import Image
    for name in ("screen_top", "screen_top_right", "screen_bottom"):  # top_right: the right eye (3D on)
        if (sd / (name + ".bmp")).exists():
            Image.open(sd / (name + ".bmp")).save(OUT / ("azahar_%s.png" % name))
            print("saved", OUT / ("azahar_%s.png" % name))
    # Keep the log pair with this capture. A previous run in OUT can have
    # different frame timings even when its screenshots look identical.
    OUT.mkdir(parents=True, exist_ok=True)
    for filename in ("runtime.log", "stderr.txt"):
        source = sd / filename
        target = OUT / filename
        if source.is_file():
            shutil.copy2(source, target)
        else:
            target.unlink(missing_ok=True)
    log = sd / "runtime.log"
    if log.exists():
        speed = [l for l in log.read_text(errors="replace").splitlines() if l.startswith(("frames ", "FROZEN", "CRASH", "could not"))]
        print("\n".join(speed[-4:]))
    err = sd / "stderr.txt"
    if err.exists() and err.stat().st_size:
        print("stderr:", err.read_text(errors="replace")[-600:])


LOGS = ("runtime.log", "stderr.txt", "crash.txt")


def keep_logs(sd):
    """The last run's log files are put away, never deleted: a person's play to its folder plays/N when that has none yet,
    another run to logs/NNNN_<name>. The same as platform/3ds/plays.c Plays_keepLogs does when a game starts"""
    there = [n for n in LOGS if (sd / n).is_file() and (sd / n).stat().st_size]

    def number(p):
        m = re.match(r"\d+", p.name)
        return int(m.group()) if m else 0

    plays = sorted((p for p in (sd / "plays").glob("*") if p.is_dir() and number(p)), key=number)
    if "runtime.log" in there and plays and not (plays[-1] / "runtime.log").exists():
        with open(sd / "runtime.log", "rb") as f:
            person = b"autotest=0" in f.read(400)
        if person:
            for n in there:
                if not (plays[-1] / n).exists():
                    shutil.move(str(sd / n), str(plays[-1] / n))
            if "crash.txt" in there and not (plays[-1] / "problem.txt").exists():
                (plays[-1] / "problem.txt").write_text("frame 0: crash: see crash.txt\n")
            there = [n for n in there if (sd / n).exists()]
    if there:
        (sd / "logs").mkdir(exist_ok=True)
        k = max([number(p) for p in (sd / "logs").iterdir()], default=0) + 1
        for n in there:
            shutil.move(str(sd / n), str(sd / "logs" / ("%04d_%s" % (k, n))))
    for n in LOGS:  # an empty one says nothing
        (sd / n).unlink(missing_ok=True)


def cmd_override_accept(_a):
    """after the overrides were looked at again: the current as2c-base hash above each replaced function
    (tools/port_override.py)"""
    from port_override import OverrideError, accept
    try:
        changed = accept(TR / "game/gen", ROOT / "port")
    except OverrideError as e:
        fail("port/ overrides:\n  %s" % str(e).replace("\n", "\n  "))
    for c in changed:
        print("ACCEPTED", c)
    print("%d override(s) accepted" % len(changed))


def cmd_controls(a):
    """the keys the game's ActionScript uses and the 3DS mapping they suggest (tools/controls_report.py)"""
    from controls_report import analyze, apply_recommendation, summary
    report = analyze(ROOT)
    out = Path(a.out) if a.out else ROOT / "build" / "controls.json"
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text(json.dumps(report, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    print(summary(report))
    print("report: %s" % out)
    if a.apply:
        changed = apply_recommendation(ROOT, report, dry_run=a.dry_run)
        print("port.json %s" % ("would change" if a.dry_run and changed else "changed" if changed else "unchanged"))
    else:
        print("(nothing written to port.json: --apply does that)")


def cmd_inspect_swf(a):
    """Read-only check for AVM1 projects. The AS3 build needs a document class."""
    config = _avm1_cfg()
    source = a.swf or (config.get("source") if isinstance(config.get("source"), str) else None) or CFG.get("timeline")
    if not isinstance(source, str) or not source:
        fail('pass --swf FILE or set port.json "timeline" / "avm1": {"source": "original/movie.swf"}')
    path = Path(source).resolve() if a.swf else (ROOT / source).resolve()
    if not path.is_file():
        fail("missing SWF %s (an explicit --swf FILE overrides the project path)" % path)
    tools = ENG / "tools/avm1"
    if not (tools / "swf_survey.py").exists():
        fail("inspect-swf needs the full FlashPorter tools folder")
    run([sys.executable, tools / "swf_survey.py", "--vm", "--strict-as2", path])
    run([sys.executable, tools / "avm1c.py", path, "--symbols", "--verify"])
    print("AVM1 data checked. No game was built or run.")


def cmd_all(a):
    cmd_check(a)
    cmd_build(a)
    cmd_deploy(a)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--game", help="the game folder (../<name>); in a game's own engine/ it is that game")
    ap.add_argument("--mode", choices=("translated",), default="translated", help="the only mode (kept for the commands' habit)")
    ap.add_argument("--base", action="store_true",
                    help="build the plain generated C without the game's port/ overrides (to compare the two)")
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("inspect-swf", help="inspect an AVM1 source and verify its action tables in memory")
    p.add_argument("--swf", help="SWF path relative to the current directory, overriding avm1.source")
    for name in ("doctor", "assets", "host", "rules", "build", "icon", "gen", "sync", "verify", "override-accept", "lang-scan", "web"):
        sub.add_parser(name)
    for name in ("run", "check", "all", "debug"):
        p = sub.add_parser(name)
        p.add_argument("--frames", default="600")
        p.add_argument("--png-every", default="120")
        p.add_argument("--script")
        p.add_argument("--out")
        if name == "all":
            p.add_argument("--sd-root")
        if name == "debug":
            p.add_argument("--opt", action="store_true",
                           help="optimize like the normal build (/O2, -O2): a bug that only the optimized code shows")
    p = sub.add_parser("faults", help="what will be slow, missing or unlike Flash on the 3DS, from the code (gen tells it too)")
    p.add_argument("--all", action="store_true", help="every place")
    p.add_argument("--level", type=int, default=2, help="3: will be wrong or slow; 2: look at it; 1: good to know")
    p.add_argument("--faults-json", help="write them here too")
    p = sub.add_parser("controls")
    p.add_argument("--apply", action="store_true", help="write the suggested keys into port.json")
    p.add_argument("--dry-run", action="store_true", help="with --apply: only show the change")
    p.add_argument("--out", help="report file (default build/controls.json)")
    p = sub.add_parser("cia")
    p.add_argument("--cxi", action="store_true", help="only the program (.cxi), which Azahar starts without installing it")
    p = sub.add_parser("publish")
    p.add_argument("--no-push", action="store_true", help="commit only")
    p = sub.add_parser("deploy")
    p.add_argument("--sd-root", help="SD card root (default: the Azahar emulator's sdmc folder)")
    p = sub.add_parser("azahar")
    p.add_argument("--wait", default="20", help="seconds to let the game run before the picture is taken")
    p.add_argument("--script", help="autotest script (default tests/play.txt)")
    p.add_argument("--freeze", help="stop the game at this frame (the picture shows exactly that frame)")
    p.add_argument("--stereo", action="store_true", help="side-by-side 3D picture")
    p.add_argument("--cxi", action="store_true", help="the program as the .cia has it (port.py cia --cxi), not the .3dsx")
    p.add_argument("--stall", help="stop when runtime.log has not grown for this many seconds (a hang or a crash)")
    p.add_argument("--out", help="picture file (default out/azahar.png)")
    p.add_argument("--keep-saves", action="store_true",
                   help="run with the saves on the SD card (default: put aside for the run and back afterwards)")
    a = ap.parse_args()
    global BASE_ONLY
    BASE_ONLY = a.base
    inside = (ENG.parent / "flashporter.lock").exists()
    if a.game is None:
        if not inside:
            ap.error("the following arguments are required: --game")
        a.game = ENG.parent
    set_game(a.game)
    set_translated()
    if not (ENG / "tools/as2c").is_dir() and a.cmd in ("gen", "faults", "assets", "check", "all", "sync", "publish", "override-accept"):
        fail("%s: only FlashPorter translates a game (https://github.com/flashporter/flashporter); here: build, cia, icon, deploy, host, run, verify, web" % a.cmd)
    if a.cmd in ("gen", "assets", "host", "run", "check", "all", "build", "cia", "icon", "debug", "web", "lang-scan"):
        # what writes generated/, assets/ and build/: two sessions at one game waited for nobody (2026-12-24)
        sys.path.insert(0, str(ENG / "tools"))
        from one_run import only_run
        global RUNNING
        RUNNING = only_run(ROOT / "build" / "one_run.lock", "the build of " + NAME)
    {"inspect-swf": cmd_inspect_swf, "gen": cmd_gen, "doctor": cmd_doctor, "assets": cmd_assets, "host": cmd_host, "run": cmd_run, "rules": cmd_rules, "check": cmd_check,
     "build": cmd_build, "cia": cmd_cia, "debug": cmd_debug, "deploy": cmd_deploy, "all": cmd_all, "azahar": cmd_azahar,
     "icon": cmd_icon, "sync": cmd_sync, "publish": cmd_publish, "verify": cmd_verify, "override-accept": cmd_override_accept,
     "controls": cmd_controls, "faults": cmd_faults, "lang-scan": cmd_lang_scan, "web": cmd_web}[a.cmd](a)


if __name__ == "__main__":
    main()
