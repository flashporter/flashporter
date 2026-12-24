"""What gives trouble on the 3DS, as rules over the facts of fault_facts.py. Each came from a fault a player found in a game: when another one
is found, its cause becomes a rule here with a test in tools/tests/test_faults.py, and no other game brings it to a player again.

A rule is a function (Ctx) that calls ctx.say(area, level, cause, text, fn=, line=). level: 3 = it will be wrong or slow, 2 = look at
it, 1 = good to know.
"""
import re
from collections import namedtuple

from fault_facts import MOST_LOOPS, Klass

Finding = namedtuple("Finding", "area level score cause text file line function way")
AREAS = ("speed", "long frames", "memory", "waiting", "not like Flash", "input", "text")


class Ctx:
    def __init__(self, game, hot, library, root, cfg, stage):
        self.game, self.hot, self.root, self.cfg, self.stage = game, hot, root, cfg, stage  # stage: (w, h, fps)
        self.library = library  # the linked files of tools/as2c/lib
        self.missing, self.trouble, self.noted = [], [], []  # from the Emitter (faults.py)
        self.found = []
        self.movies, self._widest = (), None

    def widest(self):
        if self._widest is None:
            from fault_drawing import widest
            self._widest = widest(self.movies) if self.movies else 0
        return self._widest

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
        if x.name == "filters" and x.value != "settled":  # (the same values again: the filtered picture is kept, DisplayObject._filterKey)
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


# the C the translator wrote for an expression -> (what, its cost beside a plain expression's 1)
SLOW_C = (
    (re.compile(r"\(*(any_\w+\()?dyn_(get|set|callv|index|bool)\w*\("), "looked up by name", 12),
    (re.compile(r"\(*(any_callv|as3_fn_call|any_call)\w*\("), "looked up by name", 12),
    (re.compile(r"\(*as3_(str_add|str_cat|num_str|int_str|str_sub|str_slice)\w*\("), "texts made", 25),
    (re.compile(r"\(*(\w+_new\w*|Dict_of|Dict_new|List_of|List_new|LIST_\w+|any_obj\((Dict|List)_\w+)\("), "objects made", 25),
    (re.compile(r"\(*DisplayObject_(hitTest\w*|getBounds|getRect|get_width|get_height|globalToLocal|localToGlobal)\("), "sizes of objects", 150),
)
STRINGS = {"substr", "substring", "slice", "split", "toString", "toLowerCase", "toUpperCase", "charAt", "join", "replace", "concat", "toFixed"}
ROUNDS = 8            # of a loop, when the code does not tell
IF = 0.6              # how often a condition holds, guessed
SCRIPT_MUCH = 100000  # plain expressions a frame. Beside 15 games measured in Azahar (2026-12-23): of the six above it five took 14-39 ms
#                       a frame, the sixth was measured in its menus only; the order of all agrees by 0.54 (Spearman)


def script(ctx):
    """the game's own code in every frame: how much, by the C written for it. Not a time: the loops' real length is not in the code"""
    made, seen = {}, set()
    for n, c, fn in ctx.noted:
        h = ctx.hot.get(id(fn))
        around = getattr(n, "around", None)
        if h is None or h.start or around is None or id(n) in seen:
            continue
        seen.add(id(n))
        what, cost = "", 1
        for pattern, name, more in SLOW_C:
            if pattern.match(c):
                what, cost = name, more
                break
        if n.kind == "Call" and getattr(n.callee, "name", "") in STRINGS:
            what, cost = "texts made", 25
        times = float(ROUNDS) ** min(MOST_LOOPS, h.loops + around[0]) * IF ** min(8, h.ifs + around[1])
        of = made.setdefault(id(fn), {})
        of[what] = of.get(what, 0) + cost * times
    total = sum(sum(of.values()) for of in made.values())
    if not total:
        return
    level = 3 if total >= SCRIPT_MUCH else 2 if total >= SCRIPT_MUCH / 2 else 1
    ctx.say("speed", level, "script", "about %.0f thousand steps of the game's own code a frame" % (total / 1000), score=total / 1e4)
    for i, of in sorted(made.items(), key=lambda m: -sum(m[1].values()))[:8]:
        f, much = ctx.game.functions[i], sum(of.values())
        parts = sorted(((v, k) for k, v in of.items() if k), reverse=True)
        if much >= SCRIPT_MUCH / 20:
            ctx.say("speed", min(level, 2), "script of", "%.0f%% of them%s" % (
                100 * much / total, "".join("; %s %.0f%%" % (k, 100 * v / much) for v, k in parts[:3] if v * 10 > much)), f, f.node.line, much / 1e4)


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


AT_ONCE_MB = 24  # made by one click, one loaded file, one frame


def made_at_once(ctx):
    """the pictures that ONE event makes, all together: a level that turns its drawings into bitmaps when the player presses start.
    No line of it looks heavy and none runs every frame. Happy Wheels made 137 MB in that one frame and stood for 11 seconds
    (Azahar, 2026-12-23). Through every function the event reaches, each counted once a call. A picture as large as
    an object: a level's scenery taken apart in ROUNDS of them, as large as the game's SWF has it. A size that nothing tells: a quarter of
    the stage"""
    w, h = (ctx.stage or (550, 400))[:2]  # (Flash's own size when nobody says one)
    own = {}
    for i, _, x in ctx.facts("new"):
        if ctx.is_a(x.type, "BitmapData"):
            known = x.type == "BitmapData" and len(x.value) >= 2 and all(isinstance(v, (int, float)) for v in x.value[:2])
            of_object = x.type == "BitmapData" and x.value[:2] == ["width", "height"]
            mb = (x.value[0] * x.value[1] if known else max(w * h / 4.0, ctx.widest() / ROUNDS if of_object else 0)) * 4 / 1048576.0
            own[i] = own.get(i, 0) + mb * (min(x.times, 1000) if x.times is not None else float(ROUNDS) ** min(MOST_LOOPS, x.loops)) * IF ** min(8, x.ifs)
    if not own:
        return
    calls = {i: [(id(m), min(times, 1000) if times is not None else float(ROUNDS) ** min(MOST_LOOPS, loops), ifs) for m, loops, ifs, times in f.calls]
             for i, f in ctx.game.functions.items()}
    whole = {}

    def of(i, way):
        if i in whole:
            return whole[i]
        if i in way or len(way) > 60:
            return 0.0
        among = {}  # one call reaches one of the methods of that name, not all
        for m, times, ifs in calls.get(i, ()):
            f = ctx.game.functions.get(m)
            if f is not None:
                key = (f.node.name, times, ifs)
                among[key] = max(among.get(key, 0.0), of(m, way | {i}) * times * IF ** min(8, ifs))
        whole[i] = min(1e5, own.get(i, 0.0) + sum(among.values()))
        return whole[i]

    seen = set()
    for f in list(ctx.game.functions.values()):
        for event, m in f.answers:
            i = id(m)
            if i in seen or i not in ctx.game.functions:
                continue
            seen.add(i)
            mb = of(i, frozenset())
            if mb >= AT_ONCE_MB:
                g = ctx.game.functions[i]
                ctx.say("long frames", 3 if mb >= 4 * AT_ONCE_MB else 2, "made at once", "%s can make %s MB of pictures in one frame" % (
                    event, "hundreds of" if mb >= 4 * AT_ONCE_MB else "tens of"), g, g.node.line, min(mb, 1000) / 10)  # (the loops' real length is not known)


def grows(ctx):
    """a list that gets longer while the game plays and that nothing ever shortens or makes anew: what is in it can never be freed. Not
    seen in the first minute; Immortall ran out of memory after two and a half (Azahar, 2026-12-23)"""
    less = {x.name for _, _, x in ctx.facts("list") if x.value != "more"}
    told = set()
    for i, f, x in ctx.facts("list"):
        h = ctx.hot.get(i)
        if x.value != "more" or x.name in less or h is None or h.start or (f.klass.name, x.name) in told:
            continue
        told.add((f.klass.name, x.name))
        ifs = h.ifs + x.ifs
        ctx.say("memory", 2 if ifs <= 4 else 1, "only grows", "%s gets longer while the game plays, and nothing in the game takes anything out of it" % x.name, f, x.line,
                (1 + h.loops + x.loops) / (1.0 + 0.3 * ifs))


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
HARMLESS = {"System", "Security", "Accessibility", "ContextMenu", "SharedObject", "KongregateOfflinePart", "MorphShape", "DisplayObject", "Mouse",
            "LocalConnection", "Microphone", "AccessibilityImplementation", "PrintJob", "BitmapFilter", "BevelFilter", "BlurFilter", "TextBlock", "TextLine"}
HARMLESS_NAMES = {"updateAfterEvent"}  # every frame is shown anyway


def empty_in_library(files):
    """{(class, member)}: what our Flash library answers with nothing (read from its files, so it is never out of date)"""
    found = set()
    for c in [Klass(c, f.rel) for f in files for c in f.classes]:
        for name, m in c.methods.items():
            if m.body is None or c.name in HARMLESS or m.name in HARMLESS_NAMES or m.name == c.name:
                continue
            body = m.body.body
            if not body or (len(body) == 1 and body[0].kind == "Return" and getattr(body[0].value, "kind", "Num") in ("Num", "Str", "Name", "Null", "False")
                            and getattr(body[0].value, "name", "null") in ("null", "false")):
                found.add((c.name, name.split(" ")[-1]))
    return found


def empty_calls(ctx):
    empty = empty_in_library(ctx.library)
    classes = {c for c, _ in empty}
    for _, f, x in ctx.facts("call", "get", "set"):
        t = x.type.replace("class ", "")
        for c in classes:
            if (c, x.name) in empty and (t == c or ctx.is_a(t, c)) and t not in ("*", "Object"):
                ctx.say("not like Flash", 2, "does nothing here", "%s.%s" % (c, x.name), f, x.line, 2)


NETWORK = "fails unless port.json 3ds has \"network\": true"
OTHER = {  # class -> what a game that uses it meets
    "Camera": "none unless port.json 3ds has \"capture\": true", "Microphone": "none unless port.json 3ds has \"capture\": true",
    "Shader": "Pixel Bender is not run", "ShaderFilter": "Pixel Bender is not run",
    "NetStream": "video or a network stream", "Socket": NETWORK, "XMLSocket": NETWORK, "SecureSocket": NETWORK,
    "ConvolutionFilter": "check how it looks",
    "Worker": "no second thread", "StageWebView": "no web page", "PrintJob": "no printer",
}


def other_classes(ctx):
    for _, f, x in ctx.facts("new"):
        if x.type in OTHER and x.type not in ctx.game.classes:
            ctx.say("not like Flash", 2, "class", "%s: %s" % (x.type, OTHER[x.type]), f, x.line, 2)


def missing(ctx):
    """names that neither the game nor our Flash has. The translator tells: where it writes C it knows the type, and has to look the
    name up while the game runs (Emitter.x_Member)"""
    for m in ctx.missing:
        ctx.found.append(Finding("not like Flash", (3 if m.called else 2) - (0 if m.flash else 1), 4, "no such %s" % ("function" if m.called else "property"),
                                 "%s.%s" % (m.cls, m.name), m.file, m.line, m.function, []))


def translation(ctx):
    """what the translator could not do"""
    for cause, text, level in ctx.trouble:
        ctx.say("not like Flash", level, cause, text[:220], score=5)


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


RULES = (speed, script, long_loops, waits_in_a_loop, large_pictures, made_at_once, grows, pictures_of_the_game, loads, site_lock, empty_calls, other_classes, missing, translation, keys, pointer,
         typed, small_text, device_fonts)
