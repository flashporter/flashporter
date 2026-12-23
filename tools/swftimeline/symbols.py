"""The class flash.display.SwfSymbols of a game with a timeline: which character each class is linked to (the SWF's
SymbolClass table; id 0 is the document class) and how an object of that class is made. tools/port.py writes it into
the build folder and gives it to as2c as one more library, so the translator links every symbol class.
"""
import functools
import json
import re
from pathlib import Path

import export_timeline

NAME = r"(§[^§\n]*§|[\w$]+)"


def _kept(name):
    """a class name of the sources as the translator keeps it"""
    return export_timeline.section_name(name[1:-1]) if name.startswith("§") else name


def superclasses(src):
    """{class: the class it extends} of the sources, by simple name"""
    out = {}
    for f in Path(src).rglob("*.as"):
        text = f.read_text(encoding="utf-8", errors="replace")
        for m in re.finditer(r"\bclass\s+" + NAME + r"\s+extends\s+(?:(?:§[^§\n]*§|[\w$]+)\.)*" + NAME, text):
            out[_kept(m.group(1))] = _kept(m.group(2))
    return out


# the document class written for a SWF that links none to its root (root_source)
ROOT_CLASS = "SwfRoot"


def new_names(folder):
    """{a name in the SWF: the name tools/as3export gave it in the sources in this folder}"""
    f = Path(folder) / "names.json"
    return json.loads(f.read_text(encoding="utf-8")) if f.is_file() else {}


def swf_names(path):
    """the SWF's names and frames, read once"""
    path = Path(path).resolve()
    return _swf_names(path, path.stat().st_mtime_ns)


@functools.lru_cache(maxsize=16)
def _swf_names(path, _time):
    return export_timeline.Swf(path, pictures=False)


def display_classes(swf_path, root=False):
    """[(character id, [package parts..., class])] of the SymbolClass entries that are a timeline's or a button's;
    root: a SWF with no class for character 0 gets ROOT_CLASS there (root_source)"""
    swf = swf_names(swf_path)
    out = []
    for cid, name in sorted(swf.classes.items()):
        if cid == 0 or cid in swf.m.sprites or cid in swf.m.buttons:
            out.append((cid, name.replace("::", ".").split(".")))
    if root and 0 not in swf.classes:
        out.insert(0, (0, [ROOT_CLASS]))
    return out


def root_source(swf_path, entries=()):
    """the ActionScript of ROOT_CLASS: a document class for an AS3 SWF that links none to character 0, such as a
    timeline with frame art only or with a DoABC of script code alone. Flash Player then plays the root timeline as
    a plain MovieClip; this class is that MovieClip, and its [SWF] is the header's stage size and frame rate and the
    first SetBackgroundColor (white without one). entries: the classes whose static run() holds the top-level code of
    a DoABC's entry script (tools/as3export summary.json "entries"), which Flash Player runs when the tag is reached;
    the constructor calls them, in order."""
    m = swf_names(swf_path).m
    color = 0xFFFFFF
    found = False
    for frame in m.root:
        for t in frame:
            if t.code == 9 and len(t.body) >= 3:  # SetBackgroundColor: RGB
                color = (t.body[0] << 16) | (t.body[1] << 8) | t.body[2]
                found = True
                break
        if found:
            break
    rate = m.frame_rate if m.frame_rate > 0 else 24.0
    imports = ["\timport %s;" % e for e in entries if "." in e]
    calls = ["\t\t\t%s.run();" % e.rsplit(".", 1)[-1] for e in entries]
    return "\n".join([
        "// written by tools/port.py: the SWF links no document class, so the root timeline is a plain MovieClip",
        "// (tools/swftimeline/symbols.py root_source)",
        "package",
        "{",
        "\timport flash.display.MovieClip;",
        *imports,
        "",
        '\t[SWF(width="%d", height="%d", backgroundColor="#%06X", frameRate="%s")]' % (
            max(m.width, 1), max(m.height, 1), color, ("%g" % rate)),
        "\tpublic class %s extends MovieClip" % ROOT_CLASS,
        "\t{",
        "\t\tpublic function %s()" % ROOT_CLASS,
        "\t\t{",
        "\t\t\tsuper();",
        *calls,
        "\t\t}",
        "\t}",
        "}",
        "",
    ])


def _hash32(data: bytes) -> int:
    # Exact in AS3 IEEE-754 double (max product 0xFFFFFFFF * 31 + 255 < 2^37 << 2^53).
    h = 2166136261
    for b in data:
        h = (h * 31 + b) & 0xFFFFFFFF
    return h


def embedded_timeline_source(swf_path):
    """ActionScript of flash.display.SwfSymbols for a timeline SWF loaded via Loader.loadBytes()
    (no SymbolClass entries): registers Loader.swfTimeline to return SwfTimeline.create(0) when the
    ByteArray length and FNV-1a hash match swf_path."""
    raw = Path(swf_path).read_bytes()
    h = _hash32(raw)
    return "\n".join([
        "// written by tools/port.py for an embedded timeline SWF loaded via Loader.loadBytes()",
        "// (tools/swftimeline/symbols.py embedded_timeline_source)",
        "package flash.display",
        "{",
        "\timport flash.utils.ByteArray;",
        "",
        "\tpublic class SwfSymbols",
        "\t{",
        "\t\tSwfTimeline.symbolId = idOf;",
        "\t\tSwfTimeline.symbolCreate = create;",
        "\t\tSwfTimeline.symbolClass = classOf;",
        "\t\tSprite.swfAttach = SwfTimeline.attach;",
        "\t\tLoader.swfTimeline = loadTimeline;",
        "",
        "\t\tprivate static const SWF_LEN:uint = %d;" % len(raw),
        "\t\tprivate static const SWF_HASH:uint = 0x%08X;" % h,
        "",
        "\t\tprivate static function idOf(o:Object):int { return -1; }",
        "\t\tprivate static function create(id:int):DisplayObject { return null; }",
        "\t\tprivate static function classOf(id:int):Class { return null; }",
        "",
        "\t\tprivate static function loadTimeline(bytes:ByteArray):MovieClip",
        "\t\t{",
        "\t\t\tif (bytes == null || bytes.length != SWF_LEN) {",
        "\t\t\t\treturn null;",
        "\t\t\t}",
        "\t\t\tvar h:uint = 2166136261;",
        "\t\t\tfor (var i:uint = 0; i < SWF_LEN; i++) {",
        "\t\t\t\th = uint(h * 31 + bytes[i]);",
        "\t\t\t}",
        "\t\t\tif (h != SWF_HASH) {",
        "\t\t\t\treturn null;",
        "\t\t\t}",
        "\t\t\treturn SwfTimeline.create(0) as MovieClip;",
        "\t\t}",
        "\t}",
        "}",
        "",
    ])


def source(swf_path, src, root=False, more=()):
    """the ActionScript of flash.display.SwfSymbols, or None when the SWF links no class to a symbol.
    more: [(path, base, folder of its sources)] the SWFs embedded in the game's code (export_timeline.bases)"""
    classes = display_classes(swf_path, root)
    if not classes and not more:
        return None
    parents = superclasses(src)
    # a class of the same name in a second SWF: the one that is there already is used, as in one ApplicationDomain
    documents = set()
    tables = [new_names(src)] + [new_names(folder) for _path, _base, folder in more]
    classes = [(cid, [tables[0].get(p, p) for p in parts]) for cid, parts in classes]
    taken = {tuple(parts) for _cid, parts in classes}
    for (path, base, folder), table in zip(more, tables[1:]):
        parents = {**superclasses(folder), **parents}
        for cid, parts in display_classes(path):
            parts = [table.get(p, p) for p in parts]
            if tuple(parts) not in taken:
                taken.add(tuple(parts))
                classes.append((cid + base, parts))
                if cid == 0:
                    documents.add(base)
    # every other class of the SymbolClass table (sounds, bitmaps): the Flash compiler had it in the SWF and the code
    # may name it only by a string (getDefinitionByName("thud1")), so it is linked too
    others = []
    for path, table in zip([swf_path, *(m[0] for m in more)], tables):
        for _cid, name in sorted(swf_names(path).classes.items()):
            parts = [table.get(p, p) for p in name.replace("::", ".").split(".")]
            if tuple(parts) not in taken and export_timeline.section_name(parts[-1]) in parents:
                taken.add(tuple(parts))
                others.append(parts)
    linked = {export_timeline.section_name(parts[-1]) for _cid, parts in classes}

    def depth(parts):
        """how many linked classes are above this one: the more, the earlier it is asked"""
        name, n, seen = export_timeline.section_name(parts[-1]), 0, set()
        while name in parents and name not in seen:
            seen.add(name)
            name = parents[name]
            n += name in linked
        return n

    def written(parts):
        """the class as the sources write it: every part between section signs, which is always allowed"""
        return ".".join("§%s§" % p for p in parts)

    imports = ["\timport flash.utils.Dictionary;"] + ["\timport %s;" % written(parts) for parts in [p for _cid, p in classes] + others if len(parts) > 1]
    kept = ["", "\t\tprivate static function linked():Array", "\t\t{",
            "\t\t\treturn [%s];" % ", ".join(written(parts) for parts in others), "\t\t}"] if others else []
    # the document class last: a linked class may extend it
    order = sorted(classes, key=lambda c: (c[0] == 0, c[0] in documents, -depth(c[1])))
    ids = ["\t\t\tif (o is %s) return %d;" % (written(parts), cid) for cid, parts in order]
    makes = ["\t\t\t\tcase %d: return new %s();" % (cid, written(parts)) for cid, parts in classes if cid != 0]
    # the class object of each symbol: SwfTimeline.create gives the object its parent before its constructor runs
    # (DisplayObject.adoptingParent: the class tells the constructor's object from anything it makes first)
    classofs = ["\t\t\t\tcase %d: return %s;" % (cid, written(parts)) for cid, parts in classes if cid != 0]
    # the questions of find() in functions of 60: a C compiler's time grows with the square of them (900 in one: 20 s)
    finds, asks = [], []
    for k in range(0, len(ids), 60):
        name = "find%d" % (k // 60)
        asks += ["\t\t\tif (id < 0)", "\t\t\t\tid = %s(o);" % name]
        finds += ["", "\t\tprivate static function %s(o:Object):int" % name, "\t\t{", *ids[k:k + 60], "\t\t\treturn -1;", "\t\t}"]
    return "\n".join([
        "// written by tools/port.py from the SWF's SymbolClass table (tools/swftimeline/symbols.py)",
        "package flash.display",
        "{",
        *imports,
        "",
        "\tpublic class SwfSymbols",
        "\t{",
        "\t\tSwfTimeline.symbolId = idOf;",
        "\t\tSwfTimeline.symbolCreate = create;",
        "\t\tSwfTimeline.symbolClass = classOf;",
        "\t\tSprite.swfAttach = SwfTimeline.attach;",
        *(["\t\tLoader.swfCreate = SwfTimeline.create;"] if more else []),
        "",
        "\t\t// asked for every object that is made: the table is walked once for a class (GROW CUBE: 200 classes, 4% of its",
        "\t\t// time in Azahar)",
        "\t\tprivate static var _ids:Dictionary = new Dictionary();",
        "\t\tprivate static function idOf(o:Object):int",
        "\t\t{",
        "\t\t\tvar made:Object = o.constructor;",
        "\t\t\tvar id:* = _ids[made];",
        "\t\t\tif (id === undefined) {",
        "\t\t\t\tid = find(o);",
        "\t\t\t\tif (made != null)",
        "\t\t\t\t\t_ids[made] = id;",
        "\t\t\t}",
        "\t\t\treturn int(id);",
        "\t\t}",
        "",
        "\t\tprivate static function find(o:Object):int",
        "\t\t{",
        "\t\t\tvar id:int = -1;",
        *asks,
        "\t\t\treturn id;",
        "\t\t}",
        *finds,
        "",
        "\t\tprivate static function create(id:int):DisplayObject",
        "\t\t{",
        "\t\t\tswitch (id) {",
        *makes,
        "\t\t\t}",
        "\t\t\treturn null;",
        "\t\t}",
        "",
        "\t\t// the class a symbol is linked to: SwfTimeline.create asks for it to give the object its parent before",
        "\t\t// its constructor body runs (DisplayObject.adoptingParent; T_SwfTimeline's SwfParentCase)",
        "\t\tprivate static function classOf(id:int):Class",
        "\t\t{",
        "\t\t\tswitch (id) {",
        *classofs,
        "\t\t\t}",
        "\t\t\treturn null;",
        "\t\t}",
        *kept,
        "\t}",
        "}",
        "",
    ])


def write(swf_path, src, folder, root=False, entries=(), allow_load_bytes=False, more=()):
    """writes folder/flash/display/SwfSymbols.as; -> folder, or None when there is nothing to write.
    root: the sources have no document class, so a SWF that links none to character 0 gets folder/ROOT_CLASS.as
    (root_source, which calls the entries) and SwfSymbols links it there.
    allow_load_bytes: when the SWF has no SymbolClass entries and the game provides its own document class,
    register Loader.swfTimeline to instantiate character 0 when matching bytes are passed to Loader.loadBytes().
    more: the SWFs embedded in the game's code (source)"""
    root_file = Path(folder) / (ROOT_CLASS + ".as")
    if root_file.exists():
        root_file.unlink()  # from an earlier build whose sources had no document class yet
    text = source(swf_path, src, root, more)
    if text is None and allow_load_bytes:
        text = embedded_timeline_source(swf_path)
    if text is None:
        return None
    path = Path(folder) / "flash" / "display" / "SwfSymbols.as"
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text, encoding="utf-8", newline="\n")
    if root and 0 not in export_timeline.Swf(swf_path).classes:
        root_file.write_text(root_source(swf_path, entries), encoding="utf-8", newline="\n")
    return Path(folder)


def movie_hooks(swf_path, src, document, movie, folder):
    """for a SWF the game loads (port.json "translated": {"movies"}): what the class tools/port.py writes for it
    (LoadedMovie_<url>; document: the simple name of the SWF's document class) holds so that the SWF's symbols get
    its own timeline. Its character ids are movie * 65536 + the id in the SWF (SwfTimeline.MOVIE), its files are in folder.
    -> (import lines, class body lines)"""
    base = movie * 65536
    classes = display_classes(swf_path)
    if not any(cid == 0 for cid, _parts in classes):
        classes.insert(0, (0, [document]))  # Flash plays the root timeline for the document object
    parents = superclasses(src)
    linked = {export_timeline.section_name(parts[-1]) for _cid, parts in classes}

    def depth(parts):
        name, n, seen = export_timeline.section_name(parts[-1]), 0, set()
        while name in parents and name not in seen:
            seen.add(name)
            name = parents[name]
            n += name in linked
        return n

    def written(parts):
        return ".".join("§%s§" % p for p in parts)

    imports = ["\timport flash.display.DisplayObject;", "\timport flash.display.SwfTimeline;",
               "\timport flash.utils.Dictionary;"]
    imports += ["\timport %s;" % written(parts) for _cid, parts in classes if len(parts) > 1]
    order = sorted(classes, key=lambda c: (c[0] == 0, -depth(c[1])))
    ids = ["\t\t\tif (o is %s) return %d;" % (written(parts), base + cid) for cid, parts in order]
    makes = ["\t\t\t\tcase %d: return new %s();" % (base + cid, written(parts)) for cid, parts in classes if cid != 0]
    body = [
        "\t\t// its symbols are this SWF's, from its own timeline (tools/swftimeline/symbols.py movie_hooks)",
        '\t\tSwfTimeline.addMovie(%d, "%s", swfIdOf, swfCreate);' % (movie, folder),
        "",
        "\t\tprivate static var _swfIds:Dictionary = new Dictionary();",
        "\t\tprivate static function swfIdOf(o:Object):int",
        "\t\t{",
        "\t\t\tvar made:Object = o.constructor;",
        "\t\t\tvar id:* = _swfIds[made];",
        "\t\t\tif (id === undefined) {",
        "\t\t\t\tid = swfFind(o);",
        "\t\t\t\tif (made != null)",
        "\t\t\t\t\t_swfIds[made] = id;",
        "\t\t\t}",
        "\t\t\treturn int(id);",
        "\t\t}",
        "",
        "\t\tprivate static function swfFind(o:Object):int",
        "\t\t{",
        *ids,
        "\t\t\treturn -1;",
        "\t\t}",
        "",
        "\t\tprivate static function swfCreate(id:int):DisplayObject",
        "\t\t{",
        "\t\t\tswitch (id) {",
        *makes,
        "\t\t\t}",
        "\t\t\treturn null;",
        "\t\t}",
    ]
    return imports, body
