"""AS3 names out of an ABC's constant pools: types, references, packages.

    from as3names import Names
    n = Names(abc)
    n.type(method.return_type)     # "void", "flash.events.Event", "Vector.<int>"
    n.short(multiname_index)      # "addChild"
    n.ref(multiname_index)        # "starling.display.Sprite"
    n.references                 # every dotted name seen, for the imports

A multiname is printed with its package only when the namespace is a real
package URI ("starling.display"). The builtin namespace
(http://adobe.com/AS3/2006/builtin), private and protected namespaces are not
packages, so those names stay short. Index 0 (the "*" type) stays "*".
"""
import json
import math
import re
from pathlib import Path

IDENT = re.compile(r"^[A-Za-z_$][A-Za-z0-9_$]*$")
DOTTED = re.compile(r"[A-Za-z_$][\w$]*(?:\.[A-Za-z_$][\w$]*)+")
# tools/as2c/parse.py's keywords: a name tokenized as one of these is no identifier
KEYWORDS = {
    "as", "break", "case", "catch", "class", "const", "continue", "default", "delete", "do", "else",
    "extends", "false", "finally", "for", "function", "if", "implements", "import", "in", "instanceof",
    "interface", "internal", "is", "new", "null", "package", "private", "protected", "public", "return",
    "super", "switch", "this", "throw", "true", "try", "typeof", "use", "var", "void", "while", "with",
}


_flash = None
# the player's functions that are not in a class
FLASH_FUNCTIONS = {
    "flash.utils": "clearInterval clearTimeout describeType escapeMultiByte flash_proxy getDefinitionByName getQualifiedClassName "
                   "getQualifiedSuperclassName getTimer setInterval setTimeout unescapeMultiByte",
    "flash.net": "getClassByAlias navigateToURL registerClassAlias sendToURL",
    "flash.system": "fscommand",
    "flash.profiler": "profile showRedrawRegions",
    "flash.debugger": "enterDebugger",
}


# of the language itself: in no package
LANGUAGE = frozenset("Array Boolean Class Date Error Function JSON Math Namespace Number Object QName RegExp String Vector XML XMLList int uint "
                     "ArgumentError DefinitionError EvalError RangeError ReferenceError SecurityError SyntaxError TypeError URIError VerifyError".split())


def flash_definitions():
    """"package.name" of what Flash Player defines, as far as the API registry and the library know it"""
    global _flash
    if _flash is None:
        tools = Path(__file__).resolve().parents[1]
        _flash = {"%s.%s" % (p, n) for p, names in FLASH_FUNCTIONS.items() for n in names.split()}
        try:
            classes = json.loads((tools / "api_registry" / "flash_api.json").read_text(encoding="utf-8"))["classes"]
        except (OSError, ValueError, KeyError):
            classes = {}
        _flash.update(c for c in classes if c.startswith(("flash.", "adobe.")))
        lib = tools / "as2c" / "lib"
        for path in lib.glob("flash/**/*.as"):
            _flash.add(".".join(path.relative_to(lib).with_suffix("").parts))
    return _flash


def is_name(name):
    """can `name` be an AS3 identifier in source (the name parser's tokenizer accepts)?"""
    return bool(name) and IDENT.match(name) is not None and name not in KEYWORDS


def _plain(name):
    """a member's or package's name as an identifier, always the same one: `1+` is `_1$2b` in every SWF of the game"""
    new = re.sub(r"[^A-Za-z0-9_$]", lambda m: "$%02x" % ord(m.group()), name)
    return new if is_name(new) else "_" + new


def _definitions(abc):
    """the traits of an ABC that are not the scripts' own"""
    for owner in (*abc.instances, *abc.classes, *abc.bodies):
        yield from owner.traits


PACKAGES = (0x08, 0x16, 0x17)  # a namespace, a package's and its internal one (a scrambler writes packages as the first: Decision's `_-X7`)


def rename_classes(abcs):
    """a definition can have any name in a SWF: Flash makes a class name of an [Embed]'s file name (Samorost 1's
    `0A-china_png$3f54...-1499850188`, which as source is a number and a subtraction), a scrambler uses any characters
    (Demons vs Fairyland's member `1+` and package `1M`). Every class, member and package whose name no source can write
    gets one that can, in all the blocks. A name that no definition has (a key of an object) stays.
    -> {old name: new name}; a package's parts one by one"""
    def text(abc, index):
        mn = abc.pool.multinames[index] if 0 <= index < len(abc.pool.multinames) else None
        return abc.string(mn.name) if mn is not None and mn.kind in (0x07, 0x0D) else ""

    names, bad = set(), []
    for abc in abcs:
        for script in abc.scripts:
            for trait in script.traits:
                name = text(abc, trait.name)
                if name:
                    names.add(name)
                    if not is_name(name) and name not in bad:
                        bad.append(name)
    table = {}
    for name in bad:
        new = re.sub(r"[^A-Za-z0-9_$]", "_", name)
        if not is_name(new):
            new = "_" + new
        while new in names:
            new += "_"
        names.add(new)
        table[name] = new
    for abc in abcs:
        for trait in _definitions(abc):
            name = text(abc, trait.name)
            if name and not is_name(name):
                table.setdefault(name, _plain(name))
    packages = {}
    for abc in abcs:
        for ns in abc.pool.namespaces:
            uri = abc.string(ns.name) if ns is not None and ns.kind in PACKAGES else ""
            if not uri or re.search(r"[:/$]", uri):
                continue
            parts = uri.split(".")
            if all(parts) and not all(is_name(p) for p in parts):
                for p in parts:
                    if not is_name(p):
                        table.setdefault(p, _plain(p))
                packages[uri] = ".".join(table.get(p, p) for p in parts)
    for abc in abcs if table else ():
        abc.renamed_packages = set(packages.values())  # (a `$` in them is not a class's own namespace)
        place = {}

        def put(old, new, place=place, abc=abc):
            if old not in place:
                place[old] = len(abc.pool.strings)
                abc.pool.strings.append(new)
            return place[old]

        for mn in abc.pool.multinames:
            if mn is not None and mn.kind in (0x07, 0x0D, 0x09, 0x0E) and abc.string(mn.name) in table:
                old = abc.string(mn.name)
                mn.name = put(old, table[old])
        for ns in abc.pool.namespaces:
            if ns is not None and ns.kind in PACKAGES and abc.string(ns.name) in packages:
                old = abc.string(ns.name)
                ns.name = put("package " + old, packages[old])
    return table


def quote(s):
    """a string as an AS3 string literal"""
    out = ['"']
    for ch in s:
        if ch == "\\":
            out.append("\\\\")
        elif ch == '"':
            out.append('\\"')
        elif ch == "\n":
            out.append("\\n")
        elif ch == "\r":
            out.append("\\r")
        elif ch == "\t":
            out.append("\\t")
        elif ord(ch) < 32:
            out.append("\\x%02x" % ord(ch))
        elif ch in "\u2028\u2029":  # line terminators in ECMAScript: a raw one ends the literal
            out.append("\\u%04x" % ord(ch))
        else:
            out.append(ch)
    out.append('"')
    return "".join(out)


def number_text(v):
    """a double from the pool as AS3 source: NaN, Infinity, 1.5, 7"""
    if v != v:
        return "NaN"
    if v == float("inf"):
        return "Infinity"
    if v == float("-inf"):
        return "-Infinity"
    if isinstance(v, float) and v == 0 and math.copysign(1.0, v) < 0:
        return "-0.0"  # str(int(-0.0)) would lose the sign: 1 / -0 is -Infinity
    if isinstance(v, float) and v.is_integer() and abs(v) < 1e16:
        return str(int(v))
    return repr(v)


class Names:
    """the names of one ABC block, and the dotted names they used"""

    def __init__(self, abc):
        self.abc = abc
        self.references = set()   # dotted AS3 names seen, for the imports
        self.unresolved = set()   # namespace URIs that are not packages
        self._members = None      # member_names
        self._toplevel = None     # (package, name) of the script traits: classes, functions, variables

    def _mn(self, index):
        pool = self.abc.pool
        if 0 <= index < len(pool.multinames):
            return pool.multinames[index]
        return None

    def _ns(self, index):
        pool = self.abc.pool
        if 0 <= index < len(pool.namespaces):
            return pool.namespaces[index]
        return None

    def toplevel(self):
        if self._toplevel is None:
            self._toplevel = set()
            for script in self.abc.scripts:
                for trait in script.traits:
                    mn = self._mn(trait.name)
                    if mn is not None and mn.kind in (0x07, 0x0D):
                        ns = self._ns(mn.ns)
                        uri = self.abc.string(ns.name) if ns is not None else ""
                        self._toplevel.add((uri, self.abc.string(mn.name)))
        return self._toplevel

    def member_names(self):
        """the names of the fields and methods of this block's classes"""
        if self._members is None:
            traits = [t for c in self.abc.instances + self.abc.classes for t in c.traits]
            found = [self._mn(t.name) for t in traits]
            self._members = {self.abc.string(mn.name) for mn in found if mn is not None and mn.kind in (0x07, 0x0D)}
        return self._members

    def _ns_package(self, ns_index, name=None):
        ns = self._ns(ns_index)
        if ns is None:
            return ""
        if ns.kind == 0x17 and name is not None and (self.abc.string(ns.name), name) not in self.toplevel():
            # package-internal: an `internal` member of a class, not a definition of the package
            # (FlxGame's `internal var _console` was written org.flixel._console)
            return ""
        uri = self.abc.string(ns.name)
        if not uri or uri.startswith(("http://", "https://")):
            return ""
        if ns.kind in (0x05, 0x18, 0x1A):     # private, protected, static-protected
            return ""
        if ("$" in uri or ":" in uri) and uri not in getattr(self.abc, "renamed_packages", ()):
            return ""
        return uri

    def _ns_uri(self, ns_index):
        ns = self._ns(ns_index)
        return self.abc.string(ns.name) if ns is not None else ""

    def _defined(self, package, name):
        """does `package` have `name`: a definition of this block, or of Flash Player's"""
        return (package, name) in self.toplevel() or "%s.%s" % (package, name) in flash_definitions()

    def package(self, index):
        """the package URI of a multiname, or "" """
        mn = self._mn(index)
        if mn is None:
            return ""
        name = self.abc.string(mn.name) if mn.kind in (0x07, 0x0D, 0x09, 0x0E) else None
        if mn.kind in (0x07, 0x0D):
            return self._ns_package(mn.ns, name)
        if mn.kind in (0x09, 0x0E, 0x1B, 0x1C):
            pool = self.abc.pool
            if 0 <= mn.ns_set < len(pool.ns_sets):
                open_ones = [p for p in (self._ns_package(ns, name) for ns in pool.ns_sets[mn.ns_set]) if p]
                for p in open_ones:
                    if name is None or self._defined(p, name):
                        return p
                if name in LANGUAGE or name in self.member_names():
                    return ""  # (away3d.materials.Vector.<LightBase>(...) in thirteen Away3D programs did not parse)
                # Flash's own compiler looks in every package of the player, adobe.utils first: a name none of them has
                # is a member (`adobe.utils.addFrameScript`, `adobe.utils.Event`: Demons vs Fairyland)
                return next((p for p in open_ones if not p.startswith(("flash.", "adobe.", "air."))), "")
        return ""

    def short(self, index):
        """the bare name of a multiname ("addChild", "Sprite") or "*" """
        mn = self._mn(index)
        if mn is None:
            return "?#%d" % index
        if mn.kind == 0x1D:
            return self.type(index)
        name = self.abc.string(mn.name)
        return name or "*"

    def ref(self, index, record=True):
        """a multiname as a dotted AS3 reference, package included when known"""
        if index == 0:
            return "*"
        mn = self._mn(index)
        if mn is None:
            return "?#%d" % index
        if mn.kind == 0x1D:   # TypeName: Vector.<T> or Base.<P1, P2>
            base = self.ref(mn.name, record)
            params = ", ".join(self.ref(p, record) for p in mn.params)
            return "%s.<%s>" % (base, params)
        name = self.abc.string(mn.name)
        if not name:
            return "*" if mn.kind in (0x09, 0x0E, 0x1B, 0x1C) else self.abc.multiname_text(index)
        pkg = self.package(index)
        if not pkg and mn.kind in (0x07, 0x0D):
            uri = self._ns_uri(mn.ns)
            if uri and not uri.startswith(("http://", "https://")):
                self.unresolved.add("%s::%s" % (uri, name))
        text = "%s.%s" % (pkg, name) if pkg else name
        if record:
            self.references.add(text)
            for part in DOTTED.findall(text):
                self.references.add(part)
        return text

    def type(self, index):
        """a type index: 0 is "*", otherwise like ref()"""
        return "*" if index == 0 else self.ref(index)
