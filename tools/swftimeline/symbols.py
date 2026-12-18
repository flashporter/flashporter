"""The class flash.display.SwfSymbols of a game with a timeline: which character each class is linked to (the SWF's
SymbolClass table; id 0 is the document class) and how an object of that class is made. tools/port.py writes it into
the build folder and gives it to as2c as one more library, so the translator links every symbol class.
"""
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


def display_classes(swf_path, root=False):
    """[(character id, [package parts..., class])] of the SymbolClass entries that are a timeline's or a button's;
    root: a SWF with no class for character 0 gets ROOT_CLASS there (root_source)"""
    swf = export_timeline.Swf(swf_path)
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
    m = export_timeline.movie.read_movie(swf_path)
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


def source(swf_path, src, root=False):
    """the ActionScript of flash.display.SwfSymbols, or None when the SWF links no class to a symbol"""
    classes = display_classes(swf_path, root)
    if not classes:
        return None
    parents = superclasses(src)
    # every other class of the SymbolClass table (sounds, bitmaps): the Flash compiler had it in the SWF and the code
    # may name it only by a string (getDefinitionByName("thud1")), so it is linked too
    shown = {cid for cid, _parts in classes}
    others = [name.replace("::", ".").split(".")
              for cid, name in sorted(export_timeline.Swf(swf_path).classes.items()) if cid not in shown]
    others = [parts for parts in others if export_timeline.section_name(parts[-1]) in parents]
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
    order = sorted(classes, key=lambda c: (c[0] == 0, -depth(c[1])))
    ids = ["\t\t\tif (o is %s) return %d;" % (written(parts), cid) for cid, parts in order]
    makes = ["\t\t\t\tcase %d: return new %s();" % (cid, written(parts)) for cid, parts in classes if cid != 0]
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
        "\t\tSprite.swfAttach = SwfTimeline.attach;",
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
        *ids,
        "\t\t\treturn -1;",
        "\t\t}",
        "",
        "\t\tprivate static function create(id:int):DisplayObject",
        "\t\t{",
        "\t\t\tswitch (id) {",
        *makes,
        "\t\t\t}",
        "\t\t\treturn null;",
        "\t\t}",
        *kept,
        "\t}",
        "}",
        "",
    ])


def write(swf_path, src, folder, root=False, entries=()):
    """writes folder/flash/display/SwfSymbols.as; -> folder, or None when there is nothing to write.
    root: the sources have no document class, so a SWF that links none to character 0 gets folder/ROOT_CLASS.as
    (root_source, which calls the entries) and SwfSymbols links it there"""
    root_file = Path(folder) / (ROOT_CLASS + ".as")
    if root_file.exists():
        root_file.unlink()  # from an earlier build whose sources had no document class yet
    text = source(swf_path, src, root)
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
