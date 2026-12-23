"""What gives trouble on the 3DS, as rules over the facts of reader.py. Each came from a fault a player found in a game: when another one
is found, its cause becomes a rule here with a test in test_gamescan.py, and no other game brings it to a player again.

A rule is a function (Ctx) that calls ctx.say(area, level, cause, text, fn=, line=). level: 3 = it will be wrong or slow, 2 = look at
it, 1 = good to know.
"""
import re
from collections import namedtuple
from pathlib import Path

from reader import MOST_LOOPS, Game

Finding = namedtuple("Finding", "area level score cause text file line function way")
LIB = Path(__file__).resolve().parents[1] / "as2c" / "lib"
AREAS = ("speed", "long frames", "memory", "waiting", "not like Flash", "input", "text")


class Ctx:
    def __init__(self, game, hot, root, cfg, stage):
        self.game, self.hot, self.root, self.cfg, self.stage = game, hot, root, cfg, stage  # stage: (w, h, fps)
        self.found = []

    def say(self, area, level, cause, text, fn=None, line=0, score=0.0):
        way = []
        if fn is not None:
            h = self.hot.get(id(fn.node))
            if h is not None:
                way = [h.event] + [self.game.functions[w].title for w in h.way]
        self.found.append(Finding(area, level, score, cause, text, fn.klass.rel if fn else "", line, fn.title if fn else "", way))

    def facts(self, *kinds):
        for i, f in list(self.game.functions.items()):
            for x in f.facts:
                if x.kind in kinds:
                    yield i, f, x

    def is_a(self, t, *names):
        return self.game.is_a(t.replace("class ", ""), set(names))


# ---------------------------------------------------------------- speed

# BitmapData calls -> (cause, loops it needs around it, weight, what happens). The engine's side of this table is the check
# @gfx_canvas_ops (tools/as2c/tests/c/checks_gpu.c): what the GPU cannot record there is `now` there and stands here
BITMAP = {
    "setPixel": ("pixels", 1, 3, "pixels one by one: more than 2048 a frame are drawn by the CPU"),
    "setPixel32": ("pixels", 1, 3, "pixels one by one: more than 2048 a frame are drawn by the CPU"),
    "getPixel": ("read back", 1, 2, "reads pixels in a loop: a picture that is on the GPU is copied back first"),
    "getPixel32": ("read back", 1, 2, "reads pixels in a loop: a picture that is on the GPU is copied back first"),
    "setPixels": ("CPU picture", 0, 4, "a whole picture written by the CPU and uploaded"),
    "setVector": ("CPU picture", 0, 4, "a whole picture written by the CPU and uploaded"),
    "getPixels": ("read back", 0, 3, "a whole picture read back"),
    "getVector": ("read back", 0, 3, "a whole picture read back"),
    "floodFill": ("CPU picture", 0, 4, "drawn by the CPU"),
    "threshold": ("CPU picture", 0, 4, "drawn by the CPU"),
    "paletteMap": ("CPU picture", 0, 4, "drawn by the CPU"),
    "pixelDissolve": ("CPU picture", 0, 4, "drawn by the CPU"),
    "noise": ("CPU picture", 0, 4, "drawn by the CPU"),
    "perlinNoise": ("CPU picture", 0, 5, "drawn by the CPU, the slowest of all"),
    "merge": ("CPU picture", 0, 3, "drawn by the CPU"),
    "copyChannel": ("CPU picture", 0, 3, "drawn by the CPU"),
    "applyFilter": ("filter", 0, 4, "a filter made again"),
    "scroll": ("CPU picture", 0, 2, "drawn by the CPU"),
    "clone": ("new picture", 0, 3, "a new picture each time: memory, an upload"),
    "histogram": ("read back", 0, 3, "a whole picture read back"),
    "getColorBoundsRect": ("read back", 0, 2, "a whole picture read back"),
}
COMMON = {"clone", "merge", "noise", "scroll", "draw"}  # names others have too: only with a declared BitmapData
SHOWN = ("DisplayObject", "Sprite", "MovieClip", "TextField", "Shape", "SimpleButton")
MANY = 20000     # rounds of a loop, written in numbers, that a frame should not have
MANY_START = 200000


def work_of(ctx, x):
    """a fact -> (cause, loops needed, weight, text) or None"""
    if x.kind == "call":
        bitmap = ctx.is_a(x.type, "BitmapData")
        if x.name in BITMAP and (bitmap or (x.type == "*" and x.name not in COMMON)):
            return BITMAP[x.name]
        if x.name == "draw" and bitmap and x.args and ctx.is_a(x.args[0], *SHOWN):
            return "drawn again", 0, 2, "an object with all its children drawn into a picture (%s)" % x.args[0]
        if x.name in ("hitTestObject", "hitTestPoint"):
            return "hit tests", 2, 2, "each against each"
        if x.name == "getDefinitionByName":
            return "looked up by name", 1, 1, "a class looked up by its name, in a loop"
    elif x.kind == "new":
        if ctx.is_a(x.type, "BitmapData"):
            size = " of %dx%d" % tuple(x.value[:2]) if x.type == "BitmapData" and all(isinstance(v, (int, float)) for v in (x.value + [None])[:2]) else ""
            return "new picture", 0, 3, "a new picture%s each time: memory, an upload" % size
        if x.type == "RegExp":
            return "looked up by name", 1, 1, "a RegExp built in a loop"
    elif x.kind == "set":
        if x.name == "filters":
            return "filter", 0, 4, "a filter made again"
        if x.name in ("text", "htmlText") and ctx.is_a(x.type, "TextField"):
            return "text layout", 1, 1, "texts laid out in a loop"
    elif x.kind == "xml":
        return "XML search", 0, 2, "an XML searched: every node is walked"
    return None


def speed(ctx):
    for i, f, x in ctx.facts("call", "new", "set", "xml"):
        h = ctx.hot.get(i)
        work = work_of(ctx, x) if h is not None else None
        if work is None:
            continue
        cause, need, weight, text = work
        around, ifs = min(MOST_LOOPS, h.loops + x.loops), h.ifs + x.ifs
        if around < need:
            continue
        score = weight * (1 + around) / (1.0 + 0.3 * ifs)
        level = 1 if h.start else (3 if score >= 4 or ifs == 0 else 2)
        ctx.say("long frames" if h.start else "speed", level, cause, "%s, loops %d, ifs %d: %s" % (x.name, around, ifs, text), f, x.line, score)


def long_loops(ctx):
    for i, f, x in ctx.facts("loop"):
        h = ctx.hot.get(i)
        if h is None or x.value is None:
            continue
        if x.value >= (MANY_START if h.start else MANY):
            ctx.say("long frames" if h.start else "speed", 2, "long loop", "a loop of %d rounds" % x.value, f, x.line, x.value / 5000.0)


def waits_in_a_loop(ctx):
    """while (getTimer() < t) {}: the console stands still for as long"""
    for _, f, x in ctx.facts("while"):
        text = repr(x.value.cond)
        body = x.value.body
        empty = getattr(body, "kind", "") in ("Empty",) or (getattr(body, "kind", "") == "Block" and not body.body)
        if "getTimer" in text and empty:
            ctx.say("long frames", 3, "busy wait", "stands still until a time has passed", f, x.line, 5)


# ---------------------------------------------------------------- memory

def large_pictures(ctx):
    for _, f, x in ctx.facts("new"):
        if x.type == "BitmapData" and len(x.value) >= 2 and all(isinstance(v, (int, float)) for v in x.value[:2]):
            w, h = x.value[:2]
            mb = w * h * 4 / 1048576.0
            if mb >= 2:
                ctx.say("memory", 3 if mb >= 6 else 2, "large picture", "new BitmapData(%d, %d): %.1f MB of the console's 44" % (w, h, mb), f, x.line, mb)


def pictures_of_the_game(ctx):
    """all pictures of assets/ (tools/texture_budget.py): more than the console has is loaded again and again"""
    if not (ctx.root / "assets").is_dir():
        return
    from texture_budget import report
    r = report(ctx.root / "assets")
    total = r["texture_kb"] / 1024.0
    if total > 100:
        ctx.say("memory", 2 if total < 300 else 3, "many pictures", "its pictures take %.0f MB as textures; 12 MB fit at once" % total, score=total / 50)


# ---------------------------------------------------------------- waiting for what never comes

LOADERS = ("Loader", "URLLoader", "URLStream", "Sound", "LoaderInfo")
DONE = {"COMPLETE", "complete", "INIT", "init", "httpStatus", "HTTP_STATUS", "PROGRESS", "progress"}
FAILED = {"IO_ERROR", "ioError", "SECURITY_ERROR", "securityError", "ERROR", "error"}


def loads(ctx):
    """a class that waits for COMPLETE of something from the network and does not listen to its failure stays there for ever: offline,
    the engine gives IO_ERROR (Relic of War waited for Armor Games' AGI.swf, 2026-12)"""
    movies = " ".join(((ctx.cfg.get("translated") or {}).get("movies") or {}))
    by_class = {}
    for _, f, x in ctx.facts("call", "listen", "new"):
        c = by_class.setdefault(id(f.klass), {"loads": [], "done": False, "failed": False, "urls": []})
        if x.kind == "listen":
            c["done"] |= x.name in DONE
            c["failed"] |= x.name in FAILED
        elif x.kind == "call" and x.name == "load" and (ctx.is_a(x.type, *LOADERS)):
            c["loads"].append((f, x))
        elif x.kind == "new" and x.type == "URLRequest" and x.value and isinstance(x.value[0], str):
            c["urls"].append(x.value[0])
    for c in by_class.values():
        net = [u for u in c["urls"] if re.match(r"(https?:)?//", u)]
        for f, x in c["loads"]:
            if c["done"] and not c["failed"]:
                known = net and all(u.split("?")[0] in movies for u in net)
                ctx.say("waiting", 1 if known else (3 if net else 2), "load without a way out", "%s.load%s: listens to its end, not to its "
                        "failure%s" % (x.type, " of " + net[0][:70] if net else "", " (port.json has this movie)" if known else ""), f, x.line, 5 if net else 2)


def site_lock(ctx):
    url = (ctx.cfg.get("translated") or {}).get("url")
    for _, f, x in ctx.facts("get"):
        own = x.name == "loaderURL" or (x.name == "url" and (ctx.is_a(x.type, "LoaderInfo") or (x.args and x.args[0] in ("loaderInfo", "contentLoaderInfo"))))
        if own or (x.name == "domain" and ctx.is_a(x.type, "LocalConnection")):
            ctx.say("waiting", 1 if url else 2, "looks at its own address", "%s: a site lock? port.json \"url\" %s" % (x.name, "is set" if url else "is NOT set"),
                    f, x.line, 1)


# ---------------------------------------------------------------- not like Flash

# empty on purpose: a game loses nothing by it
HARMLESS = {"System", "Security", "Accessibility", "ContextMenu", "SharedObject", "KongregateOfflinePart", "MorphShape", "DisplayObject", "Mouse"}


def empty_in_library():
    """{(class, member)}: what our Flash library answers with nothing (read from tools/as2c/lib, so it is never out of date)"""
    found = set()
    if not empty_in_library.kept:
        for c in Game([LIB / "flash"], skip=()).all:
            for name, m in c.methods.items():
                if m.body is None or c.name in HARMLESS or m.name == c.name:
                    continue
                body = m.body.body
                nothing = not body or (len(body) == 1 and body[0].kind == "Return" and getattr(body[0].value, "kind", "Num") in ("Num", "Str", "Name")
                                       and getattr(body[0].value, "name", "null") in ("null", "false"))
                if nothing:
                    found.add((c.name, name.split(" ")[-1]))
        empty_in_library.kept = found
    return empty_in_library.kept


empty_in_library.kept = set()


def empty_calls(ctx):
    empty = empty_in_library()
    classes = {c for c, _ in empty}
    for _, f, x in ctx.facts("call", "get", "set"):
        t = x.type.replace("class ", "")
        for c in classes:
            if (c, x.name) in empty and (t == c or ctx.is_a(t, c)) and t not in ("*", "Object"):
                ctx.say("not like Flash", 2, "does nothing here", "%s.%s" % (c, x.name), f, x.line, 2)


OTHER = {  # class -> what a game that uses it meets
    "Camera": "no camera", "Microphone": "no microphone", "Shader": "Pixel Bender is not run", "ShaderFilter": "Pixel Bender is not run",
    "NetStream": "video or a network stream", "Socket": "the network", "XMLSocket": "the network", "ConvolutionFilter": "check how it looks",
    "Worker": "no second thread", "StageWebView": "no web page", "PrintJob": "no printer",
}


def other_classes(ctx):
    for _, f, x in ctx.facts("new"):
        if x.type in OTHER and x.type not in ctx.game.classes:
            ctx.say("not like Flash", 2, "class", "%s: %s" % (x.type, OTHER[x.type]), f, x.line, 2)


def translation(ctx):
    """what the translator itself could not do (gen_report.txt, through tools/api_report.py)"""
    p = ctx.root / "generated/game/gen/gen_report.txt"
    if not p.exists():
        return
    from api_report import parse_report
    r = parse_report(p.read_text(encoding="utf-8", errors="replace"))
    for key, text in (("todos", "places not translated"), ("undefined", "names nobody defines (an error when reached)")):
        if r.get(key):
            ctx.say("not like Flash", 3, "translation", "%d %s: %s" % (len(r[key]), text, "; ".join(str(t)[:60] for t in list(r[key])[:4])), score=4)
    for key, text in (("parse_errors", "files not read"), ("missing_c", "engine functions missing")):
        if r.get(key):
            ctx.say("not like Flash", 3, "translation", "%d %s" % (r[key], text), score=5)


# ---------------------------------------------------------------- input

HOVER = {"MOUSE_OVER", "mouseOver", "ROLL_OVER", "rollOver"}
MOUSE = {"RIGHT_CLICK": "the right button", "rightClick": "the right button", "RIGHT_MOUSE_DOWN": "the right button", "MOUSE_WHEEL": "the wheel",
         "mouseWheel": "the wheel", "DOUBLE_CLICK": "a double click", "doubleClick": "a double click", "MIDDLE_CLICK": "the middle button"}


def keys(ctx):
    """keys the code asks for that no button of port.json gives"""
    from controls_report import analyze, key_code
    try:
        r = analyze(ctx.root)["observed"]
    except SystemExit:
        return
    rows = (ctx.cfg.get("3ds") or {}).get("keys")
    if rows is None:
        if r["script_keys"]:
            ctx.say("input", 2, "keys", "no \"keys\" in port.json; the code asks for %s" % " ".join(r["script_keys"][:16]), score=3)
        return
    given = {row[1] for row in rows}
    if not any(row[0] == "START" for row in rows):
        given |= {32, 13}
    missing = [k for k in r["script_keys"] if key_code(k) and key_code(k) not in given]
    if missing:
        ctx.say("input", 2, "keys", "no button gives %s" % ", ".join("%s (%s)" % (k, r["keys"][k][0]) for k in missing[:10]), score=3)


def pointer(ctx):
    seen = {}
    for _, f, x in ctx.facts("listen"):
        if x.name in HOVER:
            seen.setdefault("hover", []).append((f, x))
        elif x.name in MOUSE:
            seen.setdefault(MOUSE[x.name], []).append((f, x))
    for what, places in seen.items():
        f, x = places[0]
        if what == "hover":
            ctx.say("input", 1, "hover", "%d listeners for the pointer over something: does a touch show the same?" % len(places), f, x.line, 1)
        else:
            ctx.say("input", 2, "mouse", "%d listeners for %s: it needs a button" % (len(places), what), f, x.line, 2)


def typed(ctx):
    """a field the player types into (Don't Shit Your Pants was unplayable without a list of its words, 2026-12)"""
    for _, f, x in ctx.facts("set", "listen"):
        if (x.kind == "set" and x.name == "type" and x.value in ("input", "INPUT")) or (x.kind == "listen" and x.name in ("TEXT_INPUT", "textInput")):
            ctx.say("input", 2, "typing", "the player types a text: the console has only its keyboard screen", f, x.line, 3)


# ---------------------------------------------------------------- text

READABLE = 6.5  # pixels of the 3DS a letter's size needs


def small_text(ctx):
    if ctx.stage is None:
        return
    scale = min(400.0 / ctx.stage[0], 240.0 / ctx.stage[1])
    small = {}
    for _, f, x in ctx.facts("new", "set"):
        size = None
        if x.kind == "new" and x.type == "TextFormat" and len(x.value) >= 2:
            size = x.value[1]
        elif x.kind == "set" and x.name == "size" and ctx.is_a(x.type, "TextFormat"):
            size = x.value
        if isinstance(size, (int, float)) and 0 < size * scale < READABLE:
            small.setdefault(size, []).append((f, x))
    for size, places in sorted(small.items()):
        f, x = places[0]
        ctx.say("text", 2, "small text", "size %g is %.1f pixels on the upper screen (%d places)" % (size, size * scale, len(places)), f, x.line, 1)


def device_fonts(ctx):
    embedded = any(x.name == "embedFonts" for _, _, x in ctx.facts("set"))
    named = [(f, x) for _, f, x in ctx.facts("new") if x.type == "TextFormat" and x.value and isinstance(x.value[0], str)]
    if named and not embedded:
        f, x = named[0]
        ctx.say("text", 2, "device font", "%s and no embedFonts: the letters come from another font, look whether the texts fit" % x.value[0], f, x.line, 1)


RULES = (speed, long_loops, waits_in_a_loop, large_pictures, pictures_of_the_game, loads, site_lock, empty_calls, other_classes, translation, keys, pointer,
         typed, small_text, device_fonts)
