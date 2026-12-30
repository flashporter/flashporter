"""as2c: what exists. The AS3 classes (game + Flixel) and the C names of the engine.

World            everything the emitter may ask
  .classes       name -> ClassInfo (game classes, Flixel classes, built-in classes)
  .cprotos       C function name -> CProto(ret, params[(ctype, name)])   from the engine headers
  .cfields       C struct name -> {field: ctype}                          from the engine headers
"""
import os
import pathlib
import re

from emit_config import drop_unset
from parse import parse_file, ParseError

# FFDec's local names (_loc3_, param1) and its operand stack (§§push): a source it wrote
_FFDEC_NAME = re.compile(r"(?<![\w$])(?:_loc\d+_|param\d+)(?![\w$])|§§")
_COMMENT_OR_TEXT = re.compile(r"""("(?:\\.|[^"\\\n])*"|'(?:\\.|[^'\\\n])*')|//[^\n]*|/\*.*?\*/""", re.S)


class Member:
    """a field, a method or an accessor of a class"""

    def __init__(self, owner, name, kind, type, static=False, node=None, const=False, embed=None):
        self.owner = owner      # ClassInfo
        self.name = name
        self.kind = kind        # 'field' | 'method' | 'get' | 'set'
        self.type = type        # field type / method return type
        self.static = static
        self.node = node        # Var or Function node (None for built-ins)
        self.const = const
        self.embed = embed      # path of an [Embed], relative to the source root
        self.params = None      # methods: [(name, type, default, rest)]
        self.apart = False      # another member than the library's of the same name (World.set_apart)

    @property
    def access(self):
        """how AS3 code reaches it by name (as3rt.h As3FieldInfo.access): "0" public, "'p'" private,
        "'o'" protected or internal (no modifier: internal). Built-ins and interface members: public."""
        mods = getattr(self.node, "mods", None)
        if mods is None or "public" in mods or getattr(self.owner, "interface", False):
            return "0"
        return "'p'" if "private" in mods else "'o'"


class ClassInfo:
    def __init__(self, name, extends=None, engine=False, builtin=False, node=None, file=None):
        self.name = name
        self.extends = extends
        self.engine = engine    # declared in tools/as2c/lib_native, written in C (flash/, as3/)
        self.builtin = builtin  # no AS3 source: flash.* and the language
        self.node = node
        self.file = file
        self.members = {}       # name -> Member (get and set are stored as name, name+"=")
        self.subclasses = []
        self.interface = False
        self.implements = []    # interface names (`class A implements B, C`)


class CProto:
    def __init__(self, ret, params, c_ret=None):
        self.ret = ret
        self.params = params  # [(ctype, name)]
        # the return type as the header writes it: ret is `const char *` for a C `char *` (a new string is a String
        # like any other for the translated code), which a function-pointer check must not use (gcc 14: an error)
        self.c_ret = c_ret or ret


def norm_ctype(t):
    t = re.sub(r"\bstruct\s+", "", t.strip())
    t = re.sub(r"\s*\*\s*", " *", t)
    t = re.sub(r"\s+", " ", t)
    return t.strip()


PROTO_RE = re.compile(r"^(?:extern\s+|static\s+inline\s+)?([A-Za-z_][\w ]*?[\w\*]\s*\**)\s*\b([A-Za-z_]\w*)\(([^;{}()]*(?:\([^()]*\)[^;{}()]*)*)\)\s*(?:;|\{)", re.M)
# a struct field: the type, then the names checked one by one (field_names). One repetition over the
# line, so no nested quantifier can backtrack (CodeQL, 2026-12-07)
FIELD_RE = re.compile(r"^\s*((?:const\s+)?(?:struct\s+)?[A-Za-z_]\w*(?:\s*\*+\s*|\s+))([^;]*);")
NAME_RE = re.compile(r"^\*+\s*[A-Za-z_]\w*$|^[A-Za-z_]\w*$")


def field_names(text):
    """'a, **b, c[4]' -> ['a', '**b', 'c']; None when it is not a list of names (a prototype's
    parameters, an initializer...)"""
    text = re.sub(r"\s*\[[^\]]*\]$", "", text.strip())
    names = [nm.strip() for nm in text.split(",")]
    return names if all(NAME_RE.match(nm) for nm in names) else None



def split_params(text):
    out, depth, cur = [], 0, ""
    for ch in text:
        if ch == "(":
            depth += 1
        elif ch == ")":
            depth -= 1
        if ch == "," and depth == 0:
            out.append(cur)
            cur = ""
        else:
            cur += ch
    if cur.strip():
        out.append(cur)
    return out


def parse_param(p):
    p = p.strip()
    if p in ("void", ""):
        return None
    if "(*" in p:  # function pointer
        m = re.search(r"\(\*\s*(\w+)\)", p)
        return ("fnptr", m.group(1) if m else "fn")
    m = re.match(r"^(.*?)\s*(\w+)\s*\[[^\]]*\]\s*$", p)  # an array parameter: T name[N] is T *name
    if m:
        return (norm_ctype(m.group(1) + " *"), m.group(2))
    m = re.match(r"^(.*?)(\w+)$", p)
    if not m:
        return (norm_ctype(p), "")
    return (norm_ctype(m.group(1)), m.group(2))


def member_key(ci, name, static):
    """the key of a member in ClassInfo.members: its name, or name + "$static" for a static member
    whose name an instance member of the same class has too (or the other way round)"""
    other = ci.members.get(name)
    if other is None or other.static == static or name == "$ctor":
        return name
    if static:
        return name + "$static"
    # the static one came first: it moves to its own key, the instance member takes the name
    moved = ci.members.pop(name)
    moved.static_twin = True
    ci.members[name + "$static"] = moved
    return name


def add_member(ci, key, mem):
    """ci.members[key] = mem; a static member kept under name + "$static" gets C names of its own
    (Class_name_static): the instance member has Class_name (Fear Less's LoaderMax.getLoader is both)"""
    if key.endswith("$static"):
        mem.static_twin = True
    ci.members[key] = mem


class World:
    def __init__(self):
        self.pending = []  # (parsed file, translated?) until register_sources
        self.classes = {}
        self.value_bases = {}  # class -> the Flash value struct it extends (emit_types.value_base)
        self.extended_values = None  # the value structs that a class extends (emit_types.any_struct_fn)
        self.seen_from = None  # the class whose code is translated now (Emitter.cls): what find sees
        self.cprotos = {}
        self.cfields = {}
        self.ctypedefs = set()
        self.cnames = set()      # #define names, enum members and extern variables of the engine headers
        self.errors = []
        self.source_errors = []  # parsed, but not a valid program (an [Embed] without a file): --strict fails
        self.config = {}  # CONFIG::name values (as2c --config); undefined is false, as mxmlc
        self.files = []  # the File nodes of the output: the game's, --library's and tools/as2c/lib's

    # ---- AS3 side
    def add_source_tree(self, root, engine=False, skip=(), rel_root=None):
        """engine: declarations of C (tools/as2c/lib_native), not translated"""
        root = pathlib.Path(root)
        parsed, included = [], set()
        for path in sorted(root.rglob("*.as")):
            rel = path.relative_to(rel_root or root).as_posix()
            if any(re.search(s, rel) for s in skip):
                continue
            try:
                f = parse_file(path)
                drop_unset(f, self.config)
                included.update(os.path.normcase(os.path.abspath(p)) for p in f.included)
            except (ParseError, RecursionError) as e:
                f = str(e)
            parsed.append((path, rel, f))
        for path, rel, f in parsed:
            if os.path.normcase(os.path.abspath(path)) in included:
                continue  # the text of an `include "file"`: part of another source (parse.py with_includes)
            if isinstance(f, str):
                self.errors.append(f)
                continue
            f.rel = rel
            f.path = path
            # FFDec's output (its local names, its operand stack): emit.py reads some of its shapes as the
            # bytecode means them, never a hand-written source's (audit LSCAN-01, 2026-11-25)
            # in the code only: a comment or a text naming `param1` made a hand-written file "decompiled" (audit
            # CODE_REVIEW_TOOLS_B 2026-12-08, model.py:176)
            code = _COMMENT_OR_TEXT.sub(" ", path.read_text(encoding="utf-8", errors="replace"))
            f.decompiled = _FFDEC_NAME.search(code) is not None
            as_game = not engine
            if as_game:
                self.files.append(f)
            self.pending.append((f, as_game))

    def register_sources(self):
        """after every add_source_tree: classes by full name (names.py), then registered"""
        from names import disambiguate
        disambiguate([f for f, _ in self.pending])
        for f, as_game in self.pending:
            for c in f.classes:
                self.add_class(c, f, not as_game)
        self.pending = []

    def add_class(self, node, file, engine):
        ci = ClassInfo(node.name, node.extends, engine=engine, node=node, file=file)
        ci.interface = node.interface
        ci.implements = list(getattr(node, "implements", None) or [])
        for m in node.members:
            static = "static" in m.mods
            if m.kind == "Var":
                embed = None
                for meta in m.meta:
                    if meta.name == "Embed":
                        embed = meta.args.get("source") or meta.args.get("")
                        mime = meta.args.get("mimeType")
                        symbol = meta.args.get("symbol")
                        if embed is None:
                            # Flex refuses an [Embed] without a file. The emitter crashed on it, and without
                            # --strict as2c still exited 0 with a classes.c that lacked the class (code scan
                            # KS-25): an error of the source, the field left a plain variable (null)
                            self.source_errors.append("%s:%d: [Embed] without a source file (field %s)" % (getattr(file, "path", file), m.line, m.name))
                            continue
                        embed = (embed, mime, symbol)
                add_member(ci, member_key(ci, m.name, static), Member(ci, m.name, "field", m.type, static, m, m.const, embed))
            else:
                if m.name in (node.name, getattr(node, "simple", None)):  # a renamed class (main -> main_) keeps its constructor
                    name, kind = "$ctor", "method"
                elif m.accessor == "get":
                    name, kind = m.name, "get"
                elif m.accessor == "set":
                    name, kind = m.name + "=", "set"
                else:
                    name, kind = m.name, "method"
                mem = Member(ci, name, kind, m.rtype, static, m)
                if kind == "set":
                    mem.type = m.params[0].type if m.params else "*"
                mem.params = [(p.name, p.type, p.default, p.rest) for p in m.params]
                add_member(ci, member_key(ci, name, static), mem)
        self.classes[node.name] = ci

    def add_builtin(self, name, extends=None, fields="", methods=""):
        """fields: 'x:Number y:Number'; methods: 'name(type,type=default):ret' separated by spaces.
        A leading '+' marks a static member."""
        ci = self.classes.get(name) or ClassInfo(name, extends, engine=True, builtin=True)
        for f in fields.split():
            static = f.startswith("+")
            n, t = f.lstrip("+").split(":")
            ci.members[n] = Member(ci, n, "field", t, static)
        for m in methods.split():
            static = m.startswith("+")
            m = m.lstrip("+")
            mm = re.match(r"^([\w$]+)\((.*)\):(.+)$", m)
            n, ps, ret = mm.group(1), mm.group(2), mm.group(3)
            mem = Member(ci, n, "method", ret, static)
            mem.params = []
            for i, p in enumerate([x for x in ps.split(",") if x]):
                rest = p.startswith("...")
                p = p.lstrip(".")
                t, _, d = p.partition("=")
                mem.params.append(("a%d" % i, t, d if d else None, rest))
            ci.members[n] = mem
        self.classes[name] = ci
        return ci

    def link(self):
        for ci in self.classes.values():
            ci.subclasses = []
        for ci in self.classes.values():
            if ci.extends and ci.extends in self.classes:
                self.classes[ci.extends].subclasses.append(ci)

    def chain(self, name):
        """the class and its ancestors, nearest first"""
        out = []
        while name in self.classes and len(out) < 50:
            ci = self.classes[name]
            out.append(ci)
            name = ci.extends
        if out and out[0].interface:  # interface A extends B, C: every one of them, and theirs
            for ci in out:  # (out grows)
                for i in ([ci.extends] if ci.extends else []) + ci.implements:
                    if i in self.classes and self.classes[i] not in out and len(out) < 200:
                        out.append(self.classes[i])
        return out

    def find_static(self, cls, name):
        """the static member `name` (Class.name, or a name inside a static function): AS3 allows a static
        and an instance member of the same name (Flex's ResourceBundle.locale), kept as name + "$static" """
        for ci in self.chain(cls):
            if name + "$static" in ci.members:
                return ci.members[name + "$static"]
            if name in ci.members and ci.members[name].static:
                return ci.members[name]
        return self.find(cls, name)

    def find_instance(self, cls, name):
        """the instance member `name`: a static of the same name in a subclass does not hide it
        (Flex: ToolTip.maxWidth is static, UIComponent.maxWidth an instance property)"""
        for ci in self.chain(cls):
            m = ci.members.get(name)
            if m is not None and not m.static:
                return m
        return None

    def find(self, cls, name):
        """Member `name` of class `cls` or of an ancestor, else None. A private one of another class than the code's
        (seen_from) is passed over when an ancestor has one that the code can see (T_PrivateNotOverride: c.f()); one of the
        library's classes is not there at all: Flash's class has no such member (T_PrivateByName)"""
        hidden = None
        for ci in self.chain(cls):
            if name in ci.members:
                m = ci.members[name]
                if m.access != "'p'" or self.seen_from in (None, ci.name):
                    return m
                if not getattr(ci, "lib", False):
                    hidden = hidden or m
        return hidden

    def is_subclass(self, a, b):
        """a is a b: b is a or an ancestor, or an interface that a (or an ancestor) implements"""
        if any(ci.name == b for ci in self.chain(a)):
            return True
        bi = self.classes.get(b)
        return bi is not None and bi.interface and self.implements(a, b)

    def implements(self, cls, iface, depth=0):
        """class cls (or an ancestor) implements interface iface (directly, or an interface extending it)"""
        for ci in self.chain(cls):
            for i in ci.implements:
                if i == iface or (depth < 20 and i in self.classes and (any(c.name == iface for c in self.chain(i)) or self.implements(i, iface, depth + 1))):
                    return True
        return False

    def implementers(self, iface):
        """the classes that name iface (or an interface extending it) in `implements` themselves:
        their subclasses are found by as3_is"""
        return sorted(ci.name for ci in self.classes.values()
                      if not ci.interface and not ci.engine and any(i == iface or any(c.name == iface for c in self.chain(i)) for i in ci.implements))

    def all_subclasses(self, name):
        out, todo = [], list(self.classes[name].subclasses) if name in self.classes else []
        while todo:
            c = todo.pop()
            out.append(c)
            todo.extend(c.subclasses)
        return out

    def set_apart(self):
        """marks the members of the game's classes that have the name of a member only OUR library's class has (DisplayObject.holder,
        contentBox..). AS3 refuses to declare a visible member of a parent again without `override`, so where a program does it
        Flash's class has no such member: two members, and neither is the other's override (Happy Wheels, T_EngineNames).
        toString and valueOf are Object's: a class may give its own without the word"""
        for ci in self.classes.values():
            if ci.engine or ci.builtin or ci.interface or getattr(ci, "lib", False):
                continue
            above = [c for c in self.chain(ci.name) if getattr(c, "lib", False)]
            if not above:
                continue
            for m in ci.members.values():
                name = m.name.rstrip("=")
                if m.static or m.node is None or name in ("toString", "valueOf") or "override" in (getattr(m.node, "mods", None) or ()):
                    continue
                m.apart = any(k in c.members and not c.members[k].static for c in above for k in (name, name + "="))

    def cut_off(self, cls, root, name):
        """is `name` in class cls another member than root's: cls or a class between them declared it apart"""
        apart = False
        for c in self.chain(cls):
            if c.name == root:
                return apart
            m = c.members.get(name)
            apart = apart or m is not None and m.apart
        return False  # (root is an interface: any member of the name is its)

    def overridden_below(self, cls, name):
        """is method `name` redefined in a subclass of cls? A private one is not: a subclass member of that
        name is another member (T_PrivateMethod)"""
        own = self.classes[cls].members.get(name) if cls in self.classes else None
        if own is not None and (own.access == "'p'" or own.static):
            return False  # a static is not inherited: a subclass member of its name is another member (KS-23)
        # nor is a subclass's private member of that name (T_PrivateNotOverride)
        return any(name in c.members and not c.members[name].static and c.members[name].access != "'p'"
                   and not self.cut_off(c.name, cls, name) for c in self.all_subclasses(cls))

    def root_owner(self, cls, name):
        """the top-most class in the chain of cls that declares method `name`. A PRIVATE member of an
        ancestor is not seen from cls: the library's private DisplayObject.measure was taken for the root of
        Flex's UIComponent.measure, and the child's method was called with the parent's arguments
        (Snailiad, 2026-11-23; T_PrivateMethod). A static is not inherited either: an instance method of
        the name of an ancestor's static is not its override (it took the static's slot and was called
        with self: code scan KS-23, T_ScanLang2). And a private member of cls itself is no override of an
        ancestor's (T_PrivateNotOverride)"""
        own = self.classes[cls].members.get(name) if cls in self.classes else None
        if own is not None and own.access == "'p'":
            return self.classes[cls]
        owner, static = None, None
        for i, ci in enumerate(self.chain(cls)):
            m = ci.members.get(name)
            if m is not None and (i == 0 or m.access != "'p'"):
                if static is None:
                    static = m.static
                if m.static == static:
                    owner = ci
                if m.apart:
                    break
        return owner

    # ---- C side
    def add_c_headers(self, paths):
        for path in paths:
            text = pathlib.Path(path).read_text(encoding="utf-8", errors="replace")
            text = re.sub(r"/\*.*?\*/", "", text, flags=re.S)
            text = re.sub(r"//[^\n]*", "", text)
            for m in re.finditer(r"typedef\s+(?:struct|enum|union)\s+\w*\s*(?:\{.*?\})?\s*(\w+)\s*;", text, re.S):
                self.ctypedefs.add(m.group(1))
            for m in re.finditer(r"^[ \t]*#[ \t]*define[ \t]+(\w+)", text, re.M):
                self.cnames.add(m.group(1))
            for m in re.finditer(r"\benum\b[^{;]*\{(.*?)\}", text, re.S):
                for item in m.group(1).split(","):
                    nm = item.split("=")[0].strip()
                    if re.fullmatch(r"\w+", nm):
                        self.cnames.add(nm)
            for m in re.finditer(r"^extern\s+[\w \*]+?\b(\w+)\s*(?:\[[^\]]*\])?;", text, re.M):
                self.cnames.add(m.group(1))
            for m in PROTO_RE.finditer(text):
                ret, name, params = m.group(1), m.group(2), m.group(3)
                if name in ("if", "while", "for", "switch", "return", "sizeof", "defined"):
                    continue
                ps = [q for q in (parse_param(p) for p in split_params(params)) if q]
                c_ret = ret = norm_ctype(ret)
                if ret == "char *":
                    ret = "const char *"  # a new string: for the translated code a String like any other
                self.cprotos[name] = CProto(ret, ps, c_ret)
            # struct fields: FIELDS macros and plain typedef structs
            self._c_struct_fields(text)

    def _c_struct_fields(self, text):
        macros = {}
        for m in re.finditer(r"#define\s+(\w+_FIELDS)[ \t]*((?:.*\\\n)*.*)\n", text):
            macros[m.group(1)] = m.group(2).replace("\\\n", "\n")
        self._macros = getattr(self, "_macros", {})
        self._macros.update(macros)
        # a struct's body ends at ITS closing brace: Any has a union inside, and the first `}` taken
        # named the union `u` as the struct (its own fields then lost, 2026-12-07)
        for name, body in self._typedef_structs(text):
            fields = {}
            self._fields_of(body, fields)
            self.cfields[name] = fields

    @staticmethod
    def _typedef_structs(text):
        """(name, body) of every typedef struct { ... } name; - braces balanced"""
        for m in re.finditer(r"typedef\s+struct(?:\s+\w+)?\s*\{", text):
            i = m.end() - 1
            depth = 0
            for j in range(i, len(text)):
                if text[j] == "{":
                    depth += 1
                elif text[j] == "}":
                    depth -= 1
                    if depth == 0:
                        break
            rest = re.match(r"\s*(\w+)\s*;", text[j + 1:])
            if rest:
                yield rest.group(1), text[i + 1:j]

    def _fields_of(self, body, fields):
        depth = 0
        for line in body.split("\n"):
            line = line.strip()
            if not line:
                continue
            opens, closes = line.count("{"), line.count("}")
            if depth > 0 or opens:
                depth += opens - closes
                continue  # inside a nested struct/union: its members are not fields of this one
            mm = re.match(r"^(\w+_FIELDS)\b", line)
            if mm and mm.group(1) in self._macros:
                self._fields_of(self._macros[mm.group(1)], fields)
                continue
            for decl in line.split(";"):
                fm = FIELD_RE.match(decl.strip() + ";")
                names = field_names(fm.group(2)) if fm else None
                if names is not None:
                    base = norm_ctype(fm.group(1))
                    for nm in names:
                        nm = nm.strip()
                        stars = len(nm) - len(nm.lstrip("*"))
                        fields[nm.lstrip("* ")] = norm_ctype(base + " " + "*" * stars) if stars else base

    C_ARRAYS = ("const int32_t *", "int32_t *", "const uint32_t *", "uint32_t *", "const Number *", "Number *", "const Point *", "Point *")

    def derive_builtin_methods(self, names=("BitmapData", "Matrix", "ColorTransform", "Bitmap", "Point", "Rectangle")):
        """flash.* classes have no AS3 source here: their methods are the C functions Class_name(self, ...)"""
        back = {"int32_t": "int", "uint32_t": "uint", "Number": "Number", "bool": "Boolean", "const char *": "String", "void": "void"}

        def as_type(ct):
            if ct in back:
                return back[ct]
            base = ct.replace("const ", "").replace(" *", "").strip()
            return base if base in self.classes else "*"
        # the engine's C names of flash classes whose AS3 name the library uses (flash/filters.h, flash.h)
        cprefix = {"Bitmap": "NativeBitmap"}
        for cname in names:
            ci = self.classes.get(cname)
            if ci is None:
                continue
            prefix = cprefix.get(cname, cname)
            for fname, proto in self.cprotos.items():
                if not fname.startswith(prefix + "_") or not proto.params:
                    continue
                mname = fname[len(prefix) + 1:]
                first = proto.params[0][0].replace("const ", "")
                if first != prefix + " *" or mname in ci.members or mname.startswith(("get_", "set_")):
                    continue
                mem = Member(ci, mname, "method", as_type(proto.ret))
                cps = proto.params[1:]
                # a C array is followed by its count (perlinNoise offsets + offsetCount, beginGradientFill
                # colors, alphas, ratios + count): AS3 passes only the Array, emit.call_args adds the count
                keep = [k for k in range(len(cps)) if not (k > 0 and cps[k][0] in ("uint32_t", "int32_t") and cps[k - 1][0] in self.C_ARRAYS)]
                mem.params = [(cps[k][1] or "a%d" % k, "Array" if cps[k][0] in self.C_ARRAYS else as_type(cps[k][0]), None, False) for k in keep]
                mem.c_arity = True  # arguments the AS3 call leaves out are filled with neutral values
                ci.members[mname] = mem

    def count_field(self, cstruct, name):
        """`T **name` with its count beside it (`_tileObjects` + `_tileObjectCount`): the count's name"""
        ct = self.cfield(cstruct, name)
        if ct is None or (ct.replace(" ", "")[-2:] != "**" and ct.replace("const ", "") not in ("int32_t *", "uint32_t *")):
            return None
        for c in (name + "Count", name[:-1] + "Count" if name.endswith("s") else None, name + "Length", name + "_length"):
            if c and self.cfield(cstruct, c) in ("uint32_t", "int32_t"):
                return c
        return None

    def cfield(self, cstruct, name):
        f = self.cfields.get(cstruct)
        return f.get(name) if f else None


# the C members a builtin's struct already has (as3rt.h's DICTIONARY_FIELDS...): a translated
# class extending the builtin and declaring one of these gets a renamed C field (as2c.py),
# as it does for a field of a parent class
BUILTIN_C_FIELDS = {
    "Dictionary": {"keys", "values", "length", "capacity", "buckets", "bucketCount",
                   "keyObjects", "weakKeys", "weakSweep"},
}


def add_language_builtins(w):
    """flash.* and the AS3 language: only what games use. Extend when the emitter reports a gap."""
    b = w.add_builtin
    b("Object")
    b("Math", fields="+PI:Number +E:Number +LN2:Number +LN10:Number +LOG2E:Number +LOG10E:Number +SQRT1_2:Number +SQRT2:Number",
      methods="+abs(Number):Number +floor(Number):Number +ceil(Number):Number +round(Number):Number +sqrt(Number):Number "
              "+sin(Number):Number +cos(Number):Number +tan(Number):Number +atan2(Number,Number):Number +atan(Number):Number "
              "+asin(Number):Number +acos(Number):Number +pow(Number,Number):Number +random():Number +exp(Number):Number +log(Number):Number "
              "+max(Number,Number):Number +min(Number,Number):Number")
    b("Point", fields="x:Number y:Number length:Number", methods="$ctor(Number=0,Number=0):void clone():Point equals(Point):Boolean add(Point):Point subtract(Point):Point +distance(Point,Point):Number normalize(Number):void +interpolate(Point,Point,Number):Point +polar(Number,Number):Point")
    b("Rectangle", fields="x:Number y:Number width:Number height:Number left:Number right:Number top:Number bottom:Number topLeft:Point bottomRight:Point size:Point",
      methods="$ctor(Number=0,Number=0,Number=0,Number=0):void")
    b("String", fields="length:int",
      methods="charAt(Number=0):String charCodeAt(Number=0):Number indexOf(String,Number=0):int lastIndexOf(String,Number=0x7fffffff):int "
              "substr(Number=0,Number=0x7fffffff):String substring(Number=0,Number=0x7fffffff):String slice(Number=0,Number=0x7fffffff):String "
              "split(String,Number=0x7fffffff):Array toLowerCase():String toUpperCase():String replace(*,*):String toString():String "
              "concat(...*):String search(*):int match(*):Array +fromCharCode(...Number):String")
    b("Array", fields="length:uint +CASEINSENSITIVE:uint +DESCENDING:uint +UNIQUESORT:uint +RETURNINDEXEDARRAY:uint +NUMERIC:uint",
      methods="push(...*):uint pop():* shift():* unshift(...*):uint indexOf(*,int=0):int join(String=','):String concat(...*):Array "
              "slice(int=0,int=16777215):Array splice(...*):Array reverse():Array sort(...*):Array sortOn(*,*=null):Array "
              "toString():String lastIndexOf(*,int=0x7fffffff):int")
    b("XML", methods="name():String attribute(String):String child(String):XMLList children():XMLList elements(String='*'):XMLList descendants(String='*'):XMLList "
                     "appendChild(*):XML toXMLString():String toString():String parent():XML length():int attributes():XMLList "
                     "copy():XML localName():String text():XMLList hasOwnProperty(String):Boolean childIndex():int setName(String):void "
                     "nodeKind():String hasSimpleContent():Boolean hasComplexContent():Boolean "
                     "insertChildAfter(*,*):XML insertChildBefore(*,*):XML prependChild(*):XML setChildren(*):XML replace(*,*):XML "
                     "normalize():XML contains(*):Boolean setLocalName(String):void")
    b("XMLList", methods="length():int toString():String toXMLString():String attribute(String):String children():XMLList "
                         "contains(*):Boolean copy():XMLList normalize():XMLList hasSimpleContent():Boolean hasComplexContent():Boolean")
    # flash.utils.ByteArray: as3/bytes.c (length = and bytesAvailable / b[i]: emit.py)
    b("ByteArray", fields="length:uint position:uint endian:String objectEncoding:uint",
      methods="readBoolean():Boolean readByte():int readUnsignedByte():uint readShort():int readUnsignedShort():uint readInt():int "
              "readUnsignedInt():uint readFloat():Number readDouble():Number readUTF():String readUTFBytes(uint):String "
              "readMultiByte(uint,String):String readBytes(ByteArray,uint=0,uint=0):void readObject():* writeBoolean(Boolean):void "
              "writeByte(int):void writeShort(int):void writeInt(int):void writeUnsignedInt(uint):void writeFloat(Number):void "
              "writeDouble(Number):void writeUTF(String):void writeUTFBytes(String):void writeMultiByte(String,String):void "
              "writeBytes(ByteArray,uint=0,uint=0):void writeObject(*):void clear():void compress(String=null):void "
              "uncompress(String=null):void deflate():void inflate():void toString():String")
    b("Function", methods="call(...*):* apply(*,Array=null):*")
    b("Class")
    b("Number", fields="+MAX_VALUE:Number +MIN_VALUE:Number +NaN:Number +POSITIVE_INFINITY:Number +NEGATIVE_INFINITY:Number", methods="toFixed(uint=0):String toString(int=10):String toExponential(int=0):String toPrecision(int=0):String")
    b("int", fields="+MAX_VALUE:int +MIN_VALUE:int", methods="toString(int=10):String")
    b("uint", fields="+MAX_VALUE:uint +MIN_VALUE:uint", methods="toString(int=10):String")
    b("Boolean")
    b("Dictionary")
    b("BitmapData", fields="width:int height:int rect:Rectangle transparent:Boolean",
      methods="$ctor(int,int,Boolean=true,uint=4294967295):void applyFilter(BitmapData,Rectangle,Point,*):void "
              "getPixels(Rectangle):ByteArray setPixels(Rectangle,ByteArray):void copyPixelsToByteArray(Rectangle,ByteArray):void "
              "getVector(Rectangle):Vector.<uint> setVector(Rectangle,Vector.<uint>):void "
              "getColorBoundsRect(uint,uint,Boolean=true):Rectangle compare(BitmapData):* histogram(Rectangle=null):Vector.<Vector.<Number>> "
              "floodFill(int,int,uint):void")  # emit.py: filter.applyTo
    b("Bitmap", fields="bitmapData:BitmapData")
    b("Matrix", fields="a:Number b:Number c:Number d:Number tx:Number ty:Number")
    b("ColorTransform", fields="redMultiplier:Number greenMultiplier:Number blueMultiplier:Number alphaMultiplier:Number redOffset:Number greenOffset:Number blueOffset:Number alphaOffset:Number color:uint")
    b("Sound")
    # Date: tools/as2c/lib/Date.as
    # Shape, Graphics and the filters are AS3 (tools/as2c/lib/flash)
    b("DisplacementMapFilterMode", fields="+COLOR:String")  # C: DisplacementMapFilterMode_COLOR (flash/filters.h)

