#!/usr/bin/env python3
"""The frames of a SWF as the real Flash Player draws them, to compare ours with (a film needs no player at its buttons):

    python tools/pictures/flash_frames.py THE.swf OUT --frames N [--every 25] [--fps 200] [--site http://its.site]
                                                      [--click FRAME:X,Y ...] [--keep-sound] [--again]

It writes OUT/NNNNN.png, frame NNNNN counted from the movie's start. A small SWF made here loads the movie, draws it into a
BitmapData at every `--every`th frame and shows that over the movie until the next one, with its number as a colour below it;
this program reads the player's window. (Without a network: the stand-alone player sent no request at all, 2026-12-24.)

- the movie runs as fast as --fps, not at its own rate. Its sounds are taken out (--keep-sound: not): Flash drops frames to
  keep up with a sound that streams. What goes by the clock (getTimer, a Timer) is therefore at another place than in real time.
- --site: the site the movie wants to be on. Its name in the movie's scripts is changed to the start of its address here.
- --click: a mouse click in the movie soon after that frame, for a "play" button. No picture is taken before the last of them. Flash
  looks where the real mouse is and forgets some clicks: each is sent again until the picture changes. OUT/clicks.txt has the frame
  each was meant for and the one it worked at; compare_pictures.py film reads it.

ONCE for a film: a folder OUT that has its pictures is left as it is, no player is opened (--again: recorded anew).

Needs Adobe's stand-alone Flash Player ($FLASH_PLAYER, else Flashpoint's) and Pillow. Windows only.
The player's window is clear and lets the mouse through: nothing is to be seen of it.
"""
import argparse
import ctypes
import inspect
import os
import re
import struct
import subprocess
import sys
import tempfile
import time
from pathlib import Path

TOOLS = Path(__file__).resolve().parent.parent
for folder in ("avm1", "as3export", "swfdraw", "swftimeline", "abcdump"):
    sys.path.insert(0, str(TOOLS / folder))

import test_draw as parts  # noqa: E402  (its writers of tags)
import test_export_as3 as abc  # noqa: E402  (its writer of bytecode)

PLAYER = os.environ.get("FLASH_PLAYER", "C:/Flashpoint/FPSoftware/Flash/flashplayer_32_sa.exe")
SOUND_TAGS = {15, 17, 18, 19, 45, 89}
u30 = abc.u30

# the writer's bodies start at scope depth 0 with room for one scope: a class of its own needs more
_source = inspect.getsource(abc.AbcBuilder)
assert _source.count("u30(0) + u30(1) + u30(len(code))") == 1
_space = dict(vars(abc))
exec(_source.replace("u30(0) + u30(1) + u30(len(code))", "u30(0) + u30(12) + u30(len(code))"), _space)


class Builder(_space["AbcBuilder"]):
    def _traits(self, traits):
        if traits and traits[0][0] == "class":
            return u30(1) + u30(traits[0][1]) + bytes([4]) + u30(0) + u30(0)
        return super()._traits(traits)


class Names:
    """the pools of one ABC block, each name once"""

    def __init__(self):
        self.b, self.strings, self.spaces, self.names = Builder(), {}, {}, {}

    def s(self, text):
        if text not in self.strings:
            self.strings[text] = self.b.string(text)
        return self.strings[text]

    def q(self, full):
        if full not in self.names:
            package, _, name = full.rpartition(".")
            if package not in self.spaces:
                self.spaces[package] = self.b.namespace(0x16, self.s(package))
            self.names[full] = self.b.qname(self.spaces[package], self.s(name))
        return self.names[full]


THIS = ("this",)


class Code:
    """one method. An expression: number | str | bool | ("this",) | (".", obj, name) | ("new", class, args...) |
    ("call", obj, name, args...) | ("+", a, b) | ("%", a, b) | (">", a, b)"""

    def __init__(self, names):
        self.n, self.code = names, bytearray([0xD0, 0x30])

    def out(self, op, *operands):
        self.code += bytes([op]) + b"".join(u30(x) for x in operands)

    def expr(self, e):
        if e is True or e is False:
            self.out(0x26 if e else 0x27)
        elif isinstance(e, (int, float)):
            self.out(0x5D, self.n.q("Number"))
            self.out(0x2C, self.n.s(repr(e)))
            self.out(0x46, self.n.q("Number"), 1)
        elif isinstance(e, str):
            self.out(0x2C, self.n.s(e))
        elif e[0] == "this":
            self.out(0xD0)
        elif e[0] == ".":
            self.expr(e[1])
            self.out(0x66, self.n.q(e[2]))
        elif e[0] == "new":
            self.out(0x5D, self.n.q(e[1]))
            for a in e[2:]:
                self.expr(a)
            self.out(0x4A, self.n.q(e[1]), len(e) - 2)
        elif e[0] == "call":
            self.expr(e[1])
            for a in e[3:]:
                self.expr(a)
            self.out(0x46, self.n.q(e[2]), len(e) - 3)
        else:
            self.expr(e[1])
            self.expr(e[2])
            self.out({"+": 0xA0, "%": 0xA4, ">": 0xAF}[e[0]])

    def set(self, obj, name, e):
        self.expr(obj)
        self.expr(e)
        self.out(0x61, self.n.q(name))

    def do(self, e):
        self.expr(e)
        self.out(0x29)

    def leave_if(self, e):
        self.expr(e)
        self.out(0x12)                                   # iffalse over the return
        self.code += (1).to_bytes(3, "little") + b"\x47"

    def done(self):
        return bytes(self.code) + b"\x47"


STRIP = 8  # pixels: the number of the picture as a colour below it, and below that the number of the frame the movie is in


def stage_of(window, width, height):
    """the stage in a picture of the player's window: in its middle when the window is larger (720x576: 16 rows more)"""
    left, top = max(0, (window.width - width) // 2), max(0, (window.height - height) // 2)
    return window.crop((left, top, left + width, top + height))


def recorder(film, width, height, colour, fps, every, after):
    """the SWF that plays the movie and shows its frames; none before the frame `after`"""
    n = Names()
    mine = lambda name: (".", THIS, name)  # noqa: E731
    start = Code(n)
    start.code += bytes([0xD0, 0x49, 0])                 # super()
    start.set(THIS, "at", 0)
    start.set(THIS, "movie", ("new", "flash.display.Loader"))
    start.do(("call", THIS, "addChild", mine("movie")))
    start.set(THIS, "b", ("new", "flash.display.BitmapData", width, height + STRIP, False, 0))
    start.set(THIS, "count", ("new", "flash.display.BitmapData", width, STRIP, False, 0))
    start.set(THIS, "view", ("new", "flash.display.Bitmap", mine("b")))
    start.set(THIS, "strip", ("new", "flash.display.Bitmap", mine("count")))
    start.set(mine("strip"), "y", height + STRIP)
    start.set(mine("view"), "visible", False)
    start.do(("call", THIS, "addChild", mine("view")))
    start.do(("call", THIS, "addChild", mine("strip")))
    start.set((".", THIS, "stage"), "scaleMode", "noScale")
    start.set((".", THIS, "stage"), "align", "TL")
    start.do(("call", (".", mine("movie"), "contentLoaderInfo"), "addEventListener", "init", mine("ready")))
    start.do(("call", mine("movie"), "load", ("new", "flash.net.URLRequest", film)))
    ready = Code(n)
    ready.set((".", THIS, "stage"), "frameRate", fps)
    ready.do(("call", THIS, "addEventListener", "enterFrame", mine("tick")))
    tick = Code(n)
    tick.set(THIS, "at", ("+", mine("at"), 1))
    tick.do(("call", mine("count"), "fillRect", (".", mine("count"), "rect"), mine("at")))
    tick.leave_if(("%", mine("at"), every))
    tick.set((".", THIS, "stage"), "quality", "HIGH")   # (a film may ask for less in its heavy scenes)
    whole = ("new", "flash.geom.Rectangle", 0, 0, width, height)
    tick.do(("call", mine("b"), "fillRect", whole, colour))
    tick.do(("call", mine("b"), "draw", mine("movie"), ("new", "flash.geom.Matrix"), ("new", "flash.geom.ColorTransform"), "normal", whole))
    tick.do(("call", mine("b"), "fillRect", ("new", "flash.geom.Rectangle", 0, height, width, STRIP), mine("at")))
    tick.set(mine("view"), "visible", (">", mine("at"), after))
    b, main, clip = n.b, n.q("Main"), n.q("flash.display.MovieClip")
    made = [b.method() for _ in range(3)]
    event = [b.method(params=[0]) for _ in range(2)]
    b.body(made[0], start.done(), 40, 60)
    b.body(event[0], ready.done(), 40, 60)
    b.body(event[1], tick.done(), 40, 60)
    b.body(made[1], [0xD0, 0x30, 0x47])
    b.body(made[2], bytes([0xD0, 0x30, 0x65, 0, 0x60]) + u30(clip) + bytes([0x30, 0x60]) + u30(clip) + bytes([0x58, 0, 0x1D, 0x68]) + u30(main) + b"\x47", 8)
    b.instance(main, super_name=clip, flags=0, init=made[0], traits=[("method", n.q("ready"), 0, event[0]), ("method", n.q("tick"), 0, event[1])])
    b.klass(init=made[1])
    b.script(made[2], traits=[("class", main)])
    tag = parts.tag
    body = rect(width * 20, (height + 2 * STRIP) * 20)
    body += struct.pack("<HH", int(min(fps, 120) * 256), 1)
    body += tag(69, struct.pack("<I", 8)) + tag(9, colour.to_bytes(3, "big")) + tag(82, struct.pack("<I", 1) + b"\0" + b.build())
    body += tag(76, struct.pack("<HH", 1, 0) + b"Main\0") + tag(1, b"") + tag(0, b"")
    return b"FWS" + bytes([18]) + struct.pack("<I", len(body) + 8) + body


def rect(right, bottom):
    bits = max(right, bottom).bit_length() + 1
    text = format(bits, "05b") + "".join(format(v, "0%db" % bits) for v in (0, right, 0, bottom))
    text += "0" * (-len(text) % 8)
    return int(text, 2).to_bytes(len(text) // 8, "big")


def quiet(tags):
    """a tag stream without its sounds, sprites' too"""
    out, at = bytearray(), 0
    while at + 2 <= len(tags):
        head = struct.unpack_from("<H", tags, at)[0]
        code, size, start = head >> 6, head & 63, at + 2
        if size == 63:
            size, start = struct.unpack_from("<I", tags, at + 2)[0], at + 6
        body = tags[start:start + size]
        if code == 39:
            body = body[:4] + quiet(body[4:])
            out += struct.pack("<HI", 39 << 6 | 63, len(body)) + body
        elif code not in SOUND_TAGS:
            out += tags[at:start + size]
        at = start + size
        if code == 0:
            break
    return bytes(out)


def film_for(data, site, folder, sound):
    """(the movie to play, width, height, background)"""
    import lzma
    import zlib
    body = data[8:] if data[:3] == b"FWS" else zlib.decompress(data[8:]) if data[:3] == b"CWS" else \
        lzma.LZMADecompressor(format=lzma.FORMAT_RAW, filters=[lzma._decode_filter_properties(lzma.FILTER_LZMA1, data[12:17])]).decompress(data[17:])
    bits = body[0] >> 3
    size = (5 + 4 * bits + 7) // 8
    value = int.from_bytes(body[:size], "big") >> (size * 8 - 5 - 4 * bits)
    x0, x1, y0, y1 = ((value >> bits * k) & ((1 << bits) - 1) for k in (3, 2, 1, 0))
    tags = body[size + 4:]
    if not sound:
        tags = quiet(tags)
    if site:
        local = ("file:///" + folder.replace("\\", "/").replace(":", "|", 1) + "/")[:len(site)]
        assert len(local) == len(site), "the movie's folder has a shorter address than the site"
        assert site.encode() in tags, "the movie does not name %s in plain text" % site
        tags = tags.replace(site.encode(), local.encode())
    colour, at = 0xFFFFFF, 0
    while at + 2 <= len(tags):
        head = struct.unpack_from("<H", tags, at)[0]
        code, length, start = head >> 6, head & 63, at + 2
        if length == 63:
            length, start = struct.unpack_from("<I", tags, at + 2)[0], at + 6
        if code == 69:  # may not ask for the network: a local movie that does cannot be drawn by the recorder
            tags = tags[:start] + bytes([tags[start] & 0xFE]) + tags[start + 1:]
        if code == 9:
            colour = int.from_bytes(tags[start:start + 3], "big")
            break
        at = start + length
    whole = body[:size + 4] + tags
    return b"FWS" + data[3:4] + struct.pack("<I", len(whole) + 8) + whole, (x1 - x0) // 20, (y1 - y0) // 20, colour


def window_of(pid):
    from ctypes import wintypes
    user, found = ctypes.windll.user32, []

    @ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
    def each(h, _l):
        p = wintypes.DWORD()
        user.GetWindowThreadProcessId(h, ctypes.byref(p))
        if p.value == pid and user.IsWindowVisible(h):
            found.append(h)
        return True
    user.EnumWindows(each, 0)
    return found[0] if found else None


def click(h, x, y):
    for message, w in ((0x06, 1), (0x07, 0), (0x200, 0), (0x201, 1), (0x202, 0)):  # (waiting together in its queue: between two of them it looks where the mouse is)
        ctypes.windll.user32.PostMessageW(h, message, w, y << 16 | x if message > 0x100 else 0)


def changed(a, b, share=0.02):
    """is it another picture? (a button that lights up is not)"""
    from PIL import ImageChops
    d = ImageChops.difference(a, b).convert("L").resize((80, 60)).point(lambda v: 255 if v > 24 else 0)
    return d.histogram()[255] > share * 80 * 60


def start_player(movie):
    how = subprocess.STARTUPINFO()
    how.dwFlags = subprocess.STARTF_USESHOWWINDOW | 4      # STARTF_USEPOSITION
    how.wShowWindow = 4                                    # SW_SHOWNOACTIVATE
    player = subprocess.Popen([PLAYER, str(movie)], startupinfo=how)
    until = time.time() + 10
    while time.time() < until and player.poll() is None:
        h = window_of(player.pid)
        if h:
            hide(h)
            break
        time.sleep(0.002)
    return player


def hide(h):
    """clear as glass, not touched by the mouse, no button on the task bar, below all others: a film at full speed flickers, and the
    user is at work. (Beside the screen Flash took no click)"""
    user = ctypes.windll.user32
    look = user.GetWindowLongW(h, -20)
    want = look & ~0x40000 | 0x80000 | 0x20 | 0x80 | 0x8000000  # WS_EX_LAYERED, TRANSPARENT, TOOLWINDOW, NOACTIVATE, no APPWINDOW
    if look != want:
        user.SetWindowLongW(h, -20, want)
        user.SetLayeredWindowAttributes(h, 0, 0, 2)
        user.SetWindowPos(h, 1, 0, 0, 0, 0, 0x4013)


def window_picture(h):
    from ctypes import wintypes
    from PIL import Image
    user, gdi, box = ctypes.windll.user32, ctypes.windll.gdi32, wintypes.RECT()
    handle = wintypes.HANDLE
    user.GetDC.restype = gdi.CreateCompatibleDC.restype = gdi.CreateCompatibleBitmap.restype = gdi.SelectObject.restype = handle
    user.GetDC.argtypes, user.ReleaseDC.argtypes, user.PrintWindow.argtypes = [handle], [handle, handle], [handle, handle, wintypes.UINT]
    gdi.CreateCompatibleDC.argtypes, gdi.DeleteDC.argtypes, gdi.DeleteObject.argtypes = [handle], [handle], [handle]
    gdi.CreateCompatibleBitmap.argtypes, gdi.SelectObject.argtypes = [handle, ctypes.c_int, ctypes.c_int], [handle, handle]
    gdi.GetDIBits.argtypes = [handle, handle, wintypes.UINT, wintypes.UINT, ctypes.c_void_p, ctypes.c_void_p, wintypes.UINT]
    user.GetClientRect(h, ctypes.byref(box))
    w, high = box.right, box.bottom
    screen = user.GetDC(h)
    memory = gdi.CreateCompatibleDC(screen)
    bitmap = gdi.CreateCompatibleBitmap(screen, w, high)
    was = gdi.SelectObject(memory, bitmap)
    user.PrintWindow(h, memory, 3)
    gdi.SelectObject(memory, was)
    pixels = ctypes.create_string_buffer(max(w * high * 4, 4))
    head = ctypes.create_string_buffer(struct.pack("<IiiHHIIiiII", 40, w, -high, 1, 32, 0, 0, 0, 0, 0, 0), 1064)
    gdi.GetDIBits(memory, bitmap, 0, high, pixels, head, 0)
    gdi.DeleteObject(bitmap)
    gdi.DeleteDC(memory)
    user.ReleaseDC(h, screen)
    return Image.frombytes("RGB", (w, high), pixels.raw, "raw", "BGRX") if w * high else None


def record(film, out, frames, every=25, fps=200, site=None, clicks=(), sound=False, patience=30):
    """the pictures written; how many. Nothing new for `patience` seconds: the end"""
    ctypes.windll.user32.SetProcessDPIAware()
    out, left, seen = Path(out), sorted(clicks), set()
    out.mkdir(parents=True, exist_ok=True)
    number = lambda pixel: pixel[0] << 16 | pixel[1] << 8 | pixel[2]  # noqa: E731
    with tempfile.TemporaryDirectory(prefix="flash_frames_", ignore_cleanup_errors=True) as folder:
        folder = str(Path(folder).resolve())
        movie, width, height, colour = film_for(Path(film).read_bytes(), site, folder, sound)
        Path(folder, "film.swf").write_bytes(movie)
        Path(folder, "recorder.swf").write_bytes(recorder("film.swf", width, height, colour, fps, every, left[-1][0] + 1 if left else 0))
        player = start_player(Path(folder, "recorder.swf"))
        last, when, now = -1, time.time(), None
        before, sent, worked = None, 0, []  # the picture a click was sent at, the frame, the clicks that worked
        try:
            while player.poll() is None and time.time() - when < patience:
                h = window_of(player.pid)
                if h:
                    hide(h)
                now = window_picture(h) if h else None
                if now is None or now.width < width or now.height < height + 2 * STRIP:
                    time.sleep(0.1)
                    continue
                at, shown = number(now.getpixel((width // 2, height + STRIP + STRIP // 2))), number(now.getpixel((width // 2, height + STRIP // 2)))
                if at != last:
                    last, when = at, time.time()
                if left and at >= left[0][0] and at < 0x100000:
                    picture = stage_of(now, width, height)
                    if before is not None and changed(before, picture):
                        worked.append((left.pop(0)[0], sent))
                        before = None
                        (out / "clicks.txt").write_text("".join("%d %d\n" % w for w in worked), encoding="utf-8")
                    elif before is None or at - sent >= 30:
                        before, sent = picture, at
                        click(h, *left[0][1:])
                elif not left and shown > sent and shown % every == 0 and 0 < shown <= frames and shown not in seen and abs(at - shown) <= 2 * every:
                    seen.add(shown)
                    stage_of(now, width, height).save(out / ("%05d.png" % shown))
                if at >= frames + every:
                    break
                time.sleep(0.005)
        finally:
            if now is not None and not seen:
                now.save(out / "window.png")  # (nothing came: what the player says)
            player.terminate()
            player.wait()
    return len(seen)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("film")
    ap.add_argument("out")
    ap.add_argument("--frames", type=int, required=True)
    ap.add_argument("--every", type=int, default=25)
    ap.add_argument("--fps", type=int, default=200)
    ap.add_argument("--site")
    ap.add_argument("--click", action="append", default=[], metavar="FRAME:X,Y")
    ap.add_argument("--keep-sound", action="store_true")
    ap.add_argument("--again", action="store_true")
    a = ap.parse_args()
    kept = len(list(Path(a.out).glob("[0-9]*.png")))
    if kept and not a.again:
        print("%d pictures in %s already (--again: record it anew)" % (kept, a.out))
        return 0
    clicks = [tuple(int(v) for v in re.split("[:,]", c)) for c in a.click]
    n = record(a.film, a.out, a.frames, a.every, a.fps, a.site, clicks, a.keep_sound)
    print("%d pictures in %s" % (n, a.out))
    return 0 if n else 1


if __name__ == "__main__":
    sys.exit(main())
