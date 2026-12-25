"""The scan of an ActionScript 1 or 2 game: the text that tools/as2export writes of its bytecode, a file an action block. The text has its
loops as labels and goto, so this looks for words, not for a program: what the game calls that the player (as3/avm1.c) does not
have, what it waits for, which keys, what runs in every frame.

    findings = scan(folder of .as files, port.json's settings)
"""
import re
import sys
from collections import Counter
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools/as2c"))
from fault_rules import AREAS, Finding  # noqa: E402
PLAYER = ("as3/avm1.c", "as3/avm1_host.inc", "as3/avm1_load.inc", "as3/avm1_flash.inc", "as3/avm1_xml.inc", "tools/as2c/lib/flash/display/Avm1Flash.as", "as3/avm1.h", "as3/as3rt.c")
PLAYER_CLASSES = ("tools/as2c/lib/flash/net/SharedObject.as", "tools/as2c/lib/flash/text/TextField.as")
# as3/as3rt.c answers Date by the names behind get and set
DATE = set("Date Day FullYear Hours Milliseconds Minutes Month Seconds Time TimezoneOffset UTCDate UTCDay UTCFullYear UTCHours UTCMilliseconds UTCMinutes UTCMonth UTCSeconds".split())
# written so in the text, but instructions of the bytecode of their own
INSTRUCTIONS = set("""getProperty setProperty getTimer getURL random int ord chr length substring mbord mbchr mblength mbsubstring trace targetPath startDrag stopDrag
duplicateMovieClip removeMovieClip stopAllSounds nextFrame prevFrame play stop gotoAndPlay gotoAndStop eval loadMovie loadMovieNum loadVariables
loadVariablesNum unloadMovie unloadMovieNum fscommand String Number call""".split())

# what Flash Player gives an AVM1 movie (ActionScript 2 Language Reference). A name the game calls that is not here is the game's
# own, or a component's that is made in a way the text does not show
METHODS = set("""attachAudio attachBitmap attachMovie attachVideo beginBitmapFill beginFill beginGradientFill clear createEmptyMovieClip createTextField curveTo
duplicateMovieClip endFill getBounds getBytesLoaded getBytesTotal getDepth getInstanceAtDepth getNextHighestDepth getRect getSWFVersion getTextSnapshot
globalToLocal gotoAndPlay gotoAndStop hitTest lineGradientStyle lineStyle lineTo loadMovie loadVariables localToGlobal moveTo nextFrame play prevFrame
removeMovieClip setMask startDrag stop stopDrag swapDepths unloadMovie getFontList getDepth getNewTextFormat getTextFormat removeTextField replaceSel
replaceText setNewTextFormat setTextFormat getTextExtent addListener removeListener broadcastMessage isDown isToggled getAscii getCode isAccessible
hide show loadSound setPan setTransform setVolume getPan getTransform getVolume start appendChild cloneNode createElement createTextNode
getNamespaceForPrefix getPrefixForNamespace hasChildNodes insertBefore parseXML removeNode addRequestHeader send sendAndLoad load decode
registerClass addProperty watch unwatch hasOwnProperty isPrototypeOf isPropertyEnumerable propertyIsEnumerable concat join pop push reverse shift slice sort sortOn splice
unshift charAt charCodeAt fromCharCode indexOf lastIndexOf split substr substring toLowerCase toUpperCase apply call getDate getDay getFullYear
getHours getMilliseconds getMinutes getMonth getSeconds getTime getTimezoneOffset getUTCDate getUTCDay getUTCFullYear getUTCHours getUTCMilliseconds getUTCMinutes
getUTCMonth getUTCSeconds getYear setDate setFullYear setHours setMilliseconds setMinutes setMonth setSeconds setTime setUTCDate setYear
abs acos asin atan atan2 ceil cos exp floor log max min pow random round sin sqrt tan getLocal getRemote flush getSize setProgress getRGB setRGB
connect close domain allowDomain allowInsecureDomain showSettings setClipboard loadClip unloadClip getProgress applyFilter clone colorTransform compare copyChannel
copyPixels dispose draw fillRect floodFill generateFilterRect getColorBoundsRect getPixel getPixel32 merge noise paletteMap perlinNoise pixelDissolve
scroll setPixel setPixel32 threshold loadBitmap identity invert rotate scale translate createBox createGradientBox deltaTransformPoint transformPoint
containsPoint containsRectangle contains equals inflate inflatePoint intersection intersects isEmpty offset offsetPoint setEmpty union
add distance interpolate normalize polar subtract findText getCount getSelected getSelectedText getText hitTestTextNearPos setSelectColor setSelected
getBeginIndex getCaretIndex getEndIndex getFocus setFocus setSelection toString valueOf get names""".split())
FUNCTIONS = set("""asfunction call chr clearInterval clearTimeout duplicateMovieClip escape eval fscommand getProperty getTimer getURL getVersion gotoAndPlay gotoAndStop
hitTest int isFinite isNaN length loadMovie loadMovieNum loadVariables loadVariablesNum mbchr mblength mbord mbsubstring nextFrame nextScene Number ord parseFloat
parseInt play prevFrame prevScene print printAsBitmap random removeMovieClip setInterval setProperty setTimeout showRedrawRegions startDrag stop stopAllSounds
stopDrag String substring targetPath trace unescape unloadMovie unloadMovieNum updateAfterEvent Array Boolean Object ASSetPropFlags ASSetNative ASnative""".split())
OUTSIDE = {"LocalConnection": "another movie", "NetConnection": "a server", "NetStream": "a video from the network", "XMLSocket": "a server",
           "Camera": "a camera", "Microphone": "a microphone", "PrintJob": "a printer", "TextSnapshot": "the text of a timeline"}
SPEED = (
    (r"new (?:flash\.display\.)?BitmapData\(", "new picture", 3, "a new picture each time"),
    (r"\.draw\(", "drawn again", 2, "an object with all its children drawn into a picture"),
    (r"\.filters = (?!\[\])", "filter", 2, "a filter set again: free with the same values, else its picture is made again"),
    (r"\.(?:getPixel|getPixel32)\(", "read back", 1, "reads pixels"),
    (r"\.(?:setPixel|setPixel32)\(", "pixels", 2, "pixels one by one"),
    (r"\.(?:perlinNoise|noise|threshold|copyChannel|merge|scroll|paletteMap|applyFilter)\(", "CPU picture", 3, "drawn by the CPU"),
    (r"\.(?:beginFill|beginGradientFill|curveTo)\(", "drawn again", 1, "a shape drawn anew"),
    (r"\.attachMovie\(|\.duplicateMovieClip\(|\bduplicateMovieClip\(", "made again", 1, "clips made"),
)


def player_names():
    """every word in the player's texts: the names it answers to"""
    text = "\n".join((ROOT / f).read_text(encoding="utf-8", errors="replace") for f in PLAYER)
    methods = {w for f in PLAYER_CLASSES for w in re.findall(r"public (?:static )?(?:native )?function (?:get |set )?(\w+)", (ROOT / f).read_text(encoding="utf-8"))}
    return methods | {w for s in re.findall(r'"((?:\\.|[^"\\])*)"', text) for w in re.findall(r"[A-Za-z_$][\w$]*", s)}


def block_from(text, at):
    """the text from the brace after `at` to the one that closes it"""
    i = text.find("{", at)
    if i < 0:
        return ""
    deep = 0
    for m in re.finditer(r'"(?:\\.|[^"\\])*"|[{}]', text[i:]):
        deep += {"{": 1, "}": -1}.get(m.group(), 0)
        if deep == 0:
            return text[i:i + m.end()]
    return text[i:]


def every_frame(files):
    """[(file, line, text)] that runs in every frame: a clip's enterFrame, a function given to onEnterFrame, what those call by name"""
    out, functions = [], {}
    for name, text in files.items():
        if re.search(r"_clip0x[0-9a-f]*[2367abef](?:_\d+)?$", name):  # (bit 1: enterFrame)
            out.append((name, 1, text))
        for m in re.finditer(r"onEnterFrame = function", text):
            out.append((name, text.count("\n", 0, m.start()) + 1, block_from(text, m.end())))
        for m in re.finditer(r"function ([\w$]+)\(|\.([\w$]+) = function", text):
            functions.setdefault(m[1] or m[2], []).append((name, text.count("\n", 0, m.start()) + 1, block_from(text, m.end())))
    seen, todo = set(), list(out)
    while todo:
        _, _, text = todo.pop()
        for f in set(re.findall(r"([\w$]+)\(", text)) - seen:
            seen.add(f)
            if 0 < len(functions.get(f, ())) <= 3:  # (a name that many things have says nothing)
                out += functions[f]
                todo += functions[f]
    return out


def scan(folder, cfg):
    files = {p.stem: p.read_text(encoding="utf-8", errors="replace") for p in sorted(Path(folder).glob("*.as"))}
    found = []

    def say(area, level, cause, text, file="", line=0, score=0.0):
        found.append(Finding(area, level, score, cause, text, file, line, "", []))

    def first(pattern):
        for name, text in files.items():
            m = re.search(pattern, text)
            if m:
                return name, text.count("\n", 0, m.start()) + 1
        return "", 0
    text = "\n".join(re.sub(r"(?m)^\s*//.*$", "", t) for t in files.values())
    bare = re.sub(r'"(?:\\.|[^"\\\n])*"', '""', text)  # (without what stands in texts)
    known = player_names()
    own = set(re.findall(r"function ([\w$]+)\(", bare)) | set(re.findall(r"([\w$]+) = function", bare))
    # calls
    for pattern, api, form in ((r"\.([A-Za-z_$][\w$]*)\(", METHODS, ".%s()"), (r"(?<![\w$.])([A-Za-z_$][\w$]*)\(", FUNCTIONS, "%s()")):
        for name, n in Counter(re.findall(pattern, bare)).most_common():
            if name in api and name not in own and name not in known and name[3:] not in DATE and not (api is FUNCTIONS and name in INSTRUCTIONS):
                say("not like Flash", 3, "no such function", "%s, %d times: the player has no %s" % (form % name, n, name), *first(form.split("%")[0].replace(".", r"\.") + re.escape(name) + r"\("), n)
    for name, why in OUTSIDE.items():
        if re.search(r"new %s\(|\b%s\.(?:get|connect)" % (name, name), bare):
            say("not like Flash", 2, "class", "%s: %s" % (name, why), *first(r"\b%s\b" % name))
    # what it waits for
    address = r'"((?:https?:)?//[^"]+|[^"\s]+\.(?:swf|xml|txt|php|mp3|jpg|png)[^"]*)"'
    movies = " ".join((cfg.get("translated") or {}).get("movies") or {})
    loads = Counter()
    for m in re.finditer(r"(loadMovie|loadMovieNum|loadVariables|loadVariablesNum|loadClip|loadSound|load|sendAndLoad)\(([^\n]*)", text):
        for u in re.findall(address, m[2]):
            if u.split("?")[0] not in movies:
                loads[(m[1], u[:80])] += 1
    for (how, u), n in loads.most_common(8):
        say("waiting", 2, "loads a file", "%s of %s" % (how, u), *first(re.escape(u)), n)
    if re.search(r"\b_url\b|\.url\b", bare) and not (cfg.get("translated") or {}).get("url"):
        hosts = sorted({h for h in re.findall(r'"(?:https?://)?((?:[\w-]+\.)+(?:com|net|org|co\.uk|de|info|biz|cc|tv|me))\b', text)})
        say("waiting", 2, "looks at its own address", "_url%s" % (": " + ", ".join(hosts[:6]) if hosts else ""), *first(r"\b_url\b"))
    # keys, the mouse
    keys = Counter(int(k) for k in re.findall(r"Key\.isDown\((\d+)\)|(?:getCode|getAscii)\(\) *==+ *(\d+)|(\d+) *==+ *Key\.get(?:Code|Ascii)\(\)", bare) for k in k if k)
    names = dict(LEFT=37, UP=38, RIGHT=39, DOWN=40, SPACE=32, ENTER=13, SHIFT=16, CONTROL=17, ESCAPE=27, TAB=9, BACKSPACE=8)
    keys.update(names[k] for k in re.findall(r"Key\.(%s)\b" % "|".join(names), bare))
    rows = (cfg.get("3ds") or {}).get("keys")
    given = {37, 38, 39, 40, 88, 67, 90, 32, 16, 17, 27, 13} if rows is None else {r[1] for r in rows} | (set() if any(r[0] == "START" for r in rows) else {13, 32})
    missing = [k for k in sorted(keys) if k not in given]
    if missing:
        say("input", 2, "keys", "no button gives %s" % ", ".join(chr(k) if 48 <= k <= 90 else str(k) for k in missing[:16]), score=3)
    if re.search(r"onMouseWheel", bare):
        say("input", 2, "mouse", "the wheel: it needs a button", *first("onMouseWheel"))
    # every frame
    counted = {}
    for name, line, part in every_frame(files):
        for pattern, cause, weight, what in SPEED:
            for m in re.finditer(pattern, part):
                counted.setdefault((cause, what), []).append((weight, name, line + part.count("\n", 0, m.start())))
    for (cause, what), places in counted.items():
        w, name, line = places[0]
        say("speed", 2 if w >= 2 else 1, cause, "%s (%d places)" % (what, len(places)), name, line, w * len(places) ** 0.5)
    found.sort(key=lambda d: (-d.level, AREAS.index(d.area), -d.score, d.file, d.line))
    return found, files, text.count("// ERROR")


def main():
    import argparse
    import json
    from fault_movies import KEEP, old_code
    from fault_drawing import scan_all
    from faults import worst_first, write
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("swf")
    ap.add_argument("--game", help="its folder (port.json)")
    ap.add_argument("--json", required=True)
    a = ap.parse_args()
    folder = old_code(Path(a.swf).read_bytes(), KEEP)
    if folder is None:
        sys.exit("%s: its actions could not be written out (tools/as2export)" % a.swf)
    cfg = Path(a.game or ".") / "port.json"
    found = scan(folder, json.loads(cfg.read_text(encoding="utf-8")) if a.game and cfg.exists() else {})[0]
    write(a.json, worst_first(found + scan_all([a.swf])))


if __name__ == "__main__":
    main()
