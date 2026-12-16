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
import math
import re

IDENT = re.compile(r"^[A-Za-z_$][A-Za-z0-9_$]*$")
DOTTED = re.compile(r"[A-Za-z_$][\w$]*(?:\.[A-Za-z_$][\w$]*)+")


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
        if "$" in uri or ":" in uri:
            return ""
        return uri

    def _ns_uri(self, ns_index):
        ns = self._ns(ns_index)
        return self.abc.string(ns.name) if ns is not None else ""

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
                for ns in pool.ns_sets[mn.ns_set]:
                    p = self._ns_package(ns, name)
                    if p:
                        return p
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
