"""lang.py: a game's texts by their place in the code, for the console's wording and other languages (port/lang).

Every string literal of a class gets an id from where it is: "<Class>.<member>#<n>", the n-th literal (from 1) of
that member in the order the code has them ("a" + "b" counts as one). A getter or a setter is "get_<name>" /
"set_<name>", the static initialisation "$static". The id does not depend on the text: a text is never looked up by
what it says (the content search of the old port/texts.json, 2026-12-10).

port/lang/<language>.json lists texts by id:

    {"code": {"SnailNpc.talk#12": "Merhaba!",
              "EscapeState.update#7": {"whole": " Saut : A"}},
     "data": {"_assets/events.bin": {"data/scene[2]/event[1]/speak[3]": "Girl:\\"Bonjour\\""}}}

A plain entry replaces the literal. {"whole": ...} replaces the whole text the literal starts: the "+" chain it
is in (" Jump: " + the key's name): a text made at run time, for which the console has one wording. "data"
(texts in a game's data files) is port.py's (tools/port.py lang_data); as2c only reads "code" and "keyboard".

"keyboard" lists texts by id the same way: the language's wording on a machine with the keyboard and the mouse the
game was written for (the web build, platform/flash/flash_port.h Flash_consoleWording false), where "code" names the
console's buttons ("Appuie sur X" where fr's "code" says "Appuie sur A"). It comes first there and is not used on
the console. In en.json it is mostly for the port's own texts (port.<name>), since the game's own English already
names its keys.

as2c turns each literal an id of any language names into NativeText.lang(id, <the code's text>) (as3/as3rt.c): the
text of the language the player chose, else of port/lang/en.json (the console's English: "Press A" where the game
said "Press Z"), else the code's own. port/lang/source.json is the code's text of each id, written by
`port.py lang-scan` (not by hand): an id whose text in the code is no longer that stops the translation (the
source changed; the translations must be looked at again).
"""
import json
import re
from pathlib import Path

from parse import Node


def literal_text(node):
    """the text of a string literal, or of literals joined with + ("a" + "b"); None for anything else"""
    if node.kind == "Str":
        return node.value
    if node.kind == "Binary" and node.op == "+":
        a, b = literal_text(node.a), literal_text(node.b)
        if a is not None and b is not None:
            return a + b
    return None


class LangError(Exception):
    pass


ID = re.compile(r"^[A-Za-z_$][A-Za-z0-9_$]*\.[A-Za-z_$][A-Za-z0-9_$]*(~[0-9]+)?#[1-9][0-9]*$")
# a text of the port's own C (platform/flash/port_hooks.h PORT_TEXT): not in the game's code, as2c leaves it alone
PORT_ID = re.compile(r"^port\.[A-Za-z0-9_.]+$")


def member_key(m):
    """the member part of an id"""
    if m.kind == "Function" and getattr(m, "accessor", None) in ("get", "set"):
        return "%s_%s" % (m.accessor, m.name)
    return m.name


def literals(cls):
    """[(id, node, parent, key in parent, text)] of a class's string literals, in the order of the code"""
    out = []
    seen_members = {}

    def walk(x, parent, key, member, count):
        if isinstance(x, Node):
            if x.kind in ("Str", "Binary"):
                text = literal_text(x)
                if text is not None:
                    count[0] += 1
                    out.append(("%s.%s#%d" % (cls.name, member, count[0]), x, parent, key, text))
                    return
            if x.kind == "Class":  # a class inside a class (none in AS3; a parse of the file's helper classes)
                return
            for k, v in list(x.__dict__.items()):
                if k not in ("kind", "line"):
                    walk(v, x, k, member, count)
        elif isinstance(x, list):
            for i, v in enumerate(x):
                walk(v, x, i, member, count)
        elif isinstance(x, tuple):
            for i, v in enumerate(x):
                walk(v, x, i, member, count)
        elif isinstance(x, dict):
            for k, v in x.items():
                walk(v, x, k, member, count)

    for m in cls.members:
        if m.kind not in ("Function", "Var"):
            continue
        name = member_key(m)
        n = seen_members.get(name, 0) + 1
        seen_members[name] = n
        if n > 1:
            name = "%s~%d" % (name, n)  # the same name twice (a getter and a variable): the second is name~2
        walk(m, None, None, name, [0])
    return out


def scan(files):
    """{id: {"text", "where"}} of every string literal of the files' classes (port.py lang-scan)"""
    out = {}
    for f in files:
        for c in f.classes:
            for lid, node, _p, _k, text in literals(c):
                out[lid] = {"text": text, "where": "%s:%d" % (f.rel, node.line)}
    return out


def load(folder):
    """port/lang -> ({id: whole?} of the ids a language names, {id: text} of source.json); ({}, {}) without it"""
    folder = Path(folder)
    if not folder.is_dir():
        return {}, {}
    source = {}
    if (folder / "source.json").exists():
        try:
            source = json.loads((folder / "source.json").read_text(encoding="utf-8")).get("code", {})
        except ValueError as e:
            raise LangError("%s: %s" % (folder / "source.json", e))
    ids = {}
    for path in sorted(folder.glob("*.json")):
        if path.name in ("source.json", "lang.json"):
            continue
        try:
            data = json.loads(path.read_text(encoding="utf-8"))
        except ValueError as e:
            raise LangError("%s: %s" % (path, e))
        if not isinstance(data, dict) or set(data) - {"code", "keyboard", "data", "why", "name", "letters"}:
            raise LangError('%s: an object with "code", "keyboard" and/or "data" (and "why", "name", "letters")' % path)
        for lid, v in list(data.get("code", {}).items()) + list(data.get("keyboard", {}).items()):
            if PORT_ID.match(lid):
                if not isinstance(v, str):
                    raise LangError("%s: %s: a text" % (path, lid))
                continue  # the port's own text (PORT_TEXT): the runtime's table only
            if not ID.match(lid):
                raise LangError("%s: %r is not an id (<Class>.<member>#<n>, or port.<name>)" % (path, lid))
            whole = isinstance(v, dict)
            if whole and (set(v) != {"whole"} or not isinstance(v["whole"], str)):
                raise LangError('%s: %s: a text, or {"whole": a text}' % (path, lid))
            if not whole and not isinstance(v, str):
                raise LangError("%s: %s: a text" % (path, lid))
            if lid in ids and ids[lid] != whole:
                raise LangError("%s: %s is \"whole\" in one language and not in another" % (path, lid))
            ids[lid] = whole
    return ids, source


def apply(ids, source, files):
    """turns the named literals into NativeText.lang(id, text). -> (wrapped ids, problems)"""
    if not ids:
        return [], []
    found, problems = [], []
    for f in files:
        for c in f.classes:
            lits = literals(c)
            for lid, node, parent, key, text in lits:
                if lid not in ids:
                    continue
                if lid in source and source[lid] != text:
                    problems.append("%s (%s:%d): the code's text is now %r, port/lang/source.json has %r: look at the "
                                    "translations again, then port.py lang-scan" % (lid, f.rel, node.line, text, source[lid]))
                    continue
                parents = parent_map(c)
                target = node
                if ids[lid]:  # whole: the "+" chain the literal starts, up to its top
                    while True:
                        up = parents.get(id(target))
                        parent_node = up[0] if up is not None else None
                        if not isinstance(parent_node, Node) or parent_node.kind != "Binary" or parent_node.op != "+" \
                                or parent_node.a is not target:
                            break
                        target = parent_node
                    if target is node:
                        problems.append("%s (%s:%d): \"whole\", but the literal starts no \"+\" chain" % (lid, f.rel, node.line))
                        continue
                up = parents.get(id(target))
                if up is None or up[1][0] is None:
                    problems.append("%s (%s:%d): no place to change (a literal outside an expression)" % (lid, f.rel, node.line))
                    continue
                tparent, tkey = up[1]
                inner = target  # the same node (a literal inside it named too is changed in it later)
                parts = chain_parts(target) if ids[lid] else []
                if any(p.kind != "Str" for p in parts):
                    # parts that are not literals (a name, a key): each worked out once, the table's {n} put in place
                    mask = "".join("L" if p.kind == "Str" else "V" for p in parts)
                    call = Node("Call", target.line, callee=Node("Member", target.line,
                                                                 object=Node("Name", target.line, name="NativeText"), name="langParts"),
                                args=[Node("Str", target.line, value=lid, raw=None), Node("Array", target.line, items=parts),
                                      Node("Str", target.line, value=mask, raw=None)])
                else:
                    call = Node("Call", target.line, callee=Node("Member", target.line,
                                                                 object=Node("Name", target.line, name="NativeText"), name="lang"),
                                args=[Node("Str", target.line, value=lid, raw=None), inner])

                def place(container, slot, value):
                    if isinstance(container, Node):
                        setattr(container, slot, value)
                        return True
                    if isinstance(container, (list, dict)):
                        container[slot] = value
                        return True
                    if isinstance(container, tuple):
                        tu, (outer, okey) = parents.get(id(container), (None, (None, None)))
                        if outer is None:
                            return False
                        new_tuple = container[:slot] + (value,) + container[slot + 1:]
                        return place(outer, okey, new_tuple)
                    return False

                if not place(tparent, tkey, call):
                    problems.append("%s (%s:%d): the literal is in a place lang.py cannot change (%s)" % (lid, f.rel, node.line, type(tparent).__name__))
                    continue
                found.append(lid)
    missing = sorted(set(ids) - set(found) - {p.split(" ")[0] for p in problems})
    problems += ["%s: no such literal in the code (a typing error, or the code changed: port.py lang-scan lists the ids)" % m
                 for m in missing]
    return found, problems


def chain_parts(top):
    """the operands of a left "+" chain, in order: ((a + b) + c) -> [a, b, c] (a part in brackets stays one part)"""
    parts = []
    n = top
    while n.kind == "Binary" and n.op == "+":
        parts.insert(0, n.b)
        n = n.a
    parts.insert(0, n)
    return parts


def parent_map(cls):
    """{id(node): (parent node, (container, key))} of every node of the class"""
    out = {}

    def walk(x, owner, container, key):
        if isinstance(x, Node):
            if owner is not None:
                out[id(x)] = (owner, (container, key))
            for k, v in list(x.__dict__.items()):
                if k not in ("kind", "line"):
                    walk(v, x, x, k)
        elif isinstance(x, (list, tuple)):
            if owner is not None:
                out[id(x)] = (owner, (container, key))
            for i, v in enumerate(x):
                if isinstance(v, Node):
                    out[id(v)] = (owner, (x, i))
                    for k, w in list(v.__dict__.items()):
                        if k not in ("kind", "line"):
                            walk(w, v, v, k)
                else:
                    walk(v, owner, x, i)
        elif isinstance(x, dict):
            for k, v in x.items():
                walk(v, owner, x, k)

    walk(cls, None, None, None)
    return out


def locate(parents, node):
    """(container, key) that holds node"""
    up = parents.get(id(node))
    return up[1] if up else (None, None)


def report(found, ids):
    if not ids:
        return []
    return ["", "texts by id (port/lang): %d of %d named ids are in the code" % (len(found), len(ids))]


# ---------------------------------------------------------------- data files (port.py)

XML_TOKEN = re.compile(r"<!--.*?-->|<!\[CDATA\[.*?\]\]>|<\?.*?\?>|<![^>]*>|</\s*([\w:.-]+)\s*>"
                       r"|<([\w:.-]+)((?:[^>\"']|\"[^\"]*\"|'[^']*')*?)(/?)>", re.S)


def xml_unescape(s):
    return (s.replace("&lt;", "<").replace("&gt;", ">").replace("&quot;", '"').replace("&apos;", "'")
            .replace("&amp;", "&"))


def xml_escape(s):
    return s.replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;")


def xml_texts(raw):
    """[(id, start, end, text)] of an XML file's element texts (not white space only): id is the element's path,
    "data/scenes/scene[2]/event[1]/speak[3]" (the n-th child of that name, from 1); start, end: the text's place in
    raw; text: its entities unescaped, the white space around it left out"""
    out, stack, counts = [], [], [{}]
    pos = 0
    for m in XML_TOKEN.finditer(raw):
        if stack and m.start() > pos:
            text = raw[pos:m.start()]
            if text.strip():
                lead = len(text) - len(text.lstrip())
                trail = len(text.rstrip())
                out.append(("/".join(stack), pos + lead, pos + trail, xml_unescape(text.strip())))
        pos = m.end()
        close, opened, empty = m.group(1), m.group(2), m.group(4)
        if opened:
            n = counts[-1].get(opened, 0) + 1
            counts[-1][opened] = n
            if not empty:
                stack.append("%s[%d]" % (opened, n) if stack else opened)
                counts.append({})
        elif close and stack:
            stack.pop()
            counts.pop()
    return out


def xml_translate(raw, table):
    """raw with the texts the table names by id replaced -> (text, the ids no text of raw has)"""
    found = {}
    for lid, start, end, _text in xml_texts(raw):
        if lid in table:
            found[lid] = (start, end)
    out, last = [], 0
    for lid, (start, end) in sorted(found.items(), key=lambda kv: kv[1][0]):
        out.append(raw[last:start])
        out.append(xml_escape(table[lid]))
        last = end
    out.append(raw[last:])
    return "".join(out), sorted(set(table) - set(found))
