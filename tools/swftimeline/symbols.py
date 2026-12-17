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


def display_classes(swf_path):
    """[(character id, [package parts..., class])] of the SymbolClass entries that are a timeline's or a button's"""
    swf = export_timeline.Swf(swf_path)
    out = []
    for cid, name in sorted(swf.classes.items()):
        if cid == 0 or cid in swf.m.sprites or cid in swf.m.buttons:
            out.append((cid, name.replace("::", ".").split(".")))
    return out


def source(swf_path, src):
    """the ActionScript of flash.display.SwfSymbols, or None when the SWF links no class to a symbol"""
    classes = display_classes(swf_path)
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


def write(swf_path, src, folder):
    """writes folder/flash/display/SwfSymbols.as; -> folder, or None when there is nothing to write"""
    text = source(swf_path, src)
    if text is None:
        return None
    path = Path(folder) / "flash" / "display" / "SwfSymbols.as"
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text, encoding="utf-8", newline="\n")
    return Path(folder)
