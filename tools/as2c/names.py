"""Classes by their full name.

AS3 tells classes apart by package (flash.ui.Mouse and Flixel 2.55's org.flixel.system.input.Mouse;
a decompiled SWF with two Library classes). The rest of as2c keys classes by their simple name, so
before the classes are registered this pass gives every class whose simple name is taken more than
once a key of its own (`flash_ui_Mouse`; the first one keeps the simple name) and rewrites, file by
file, every place that names such a class to the key the AS3 rules pick there:

  1. a written full name (`flash.ui.Mouse.hide()`, `var m:flash.ui.Mouse`),
  2. an explicit import (`import flash.ui.Mouse;`),
  3. a class of the file's own package,
  4. a wildcard import (`import flash.ui.*;`),
  5. a top-level class (package ""), else the first one.

Written full names of classes that are not ambiguous become the simple name (`flash.utils.ByteArray`
-> `ByteArray`), and full names of package functions (`flash.net.navigateToURL(...)`) the function
name. Names in the code are Name nodes, types are strings (Var.type, Param.type, Function.rtype,
VarDecl, catch, Class.extends / implements, "Vector.<T>").
"""
from parse import Node


# class names that would clash with the C program's own names (main()) or the C library's
C_RESERVED_CLASS_NAMES = {"main", "exit", "abort", "free", "malloc", "calloc", "realloc", "printf", "time", "clock",
                          "floor", "ceil", "round", "sqrt", "pow", "abs", "rand", "remove", "rename", "signal", "stdin",
                          "stdout", "stderr", "errno", "assert", "index", "select", "random", "sin", "cos", "tan", "log",
                          "exp", "atan2", "min", "max",
                          # POSIX functions the 3DS headers declare (<unistd.h>): Microputt's class `link`
                          "access", "alarm", "chdir", "close", "dup", "execl", "execv", "fork", "link", "lseek",
                          "nice", "open", "pause", "pipe", "read", "rmdir", "sleep", "stat", "sync", "truncate",
                          "unlink", "usleep", "write",
                          # C's own words: an obfuscated SWF names its classes `if` and `for` (T_KeywordClass)
                          "auto", "break", "case", "char", "const", "continue", "default", "do", "double", "else", "enum",
                          "extern", "float", "for", "goto", "if", "inline", "int", "long", "register", "restrict", "return",
                          "short", "signed", "sizeof", "static", "struct", "switch", "typedef", "union", "unsigned", "void",
                          "volatile", "while", "bool",
                          # the compilers' own words (Demons vs Fairyland's class `__try`)
                          "__try", "__except", "__finally", "__leave", "_try", "_except", "_finally", "_leave", "__asm", "__inline", "__based", "__if_exists",
                          "__int8", "__int16", "__int32", "__int64", "__declspec", "__cdecl", "__stdcall", "__fastcall",
                          "__attribute__", "__typeof__", "__extension__", "__builtin", "__volatile", "__const", "__restrict",
                          # engine / platform C names that a game class's generated functions would redefine
                          # (Doodle God's common.Dict made a second Dict_new; Infectonator's MapView a second
                          # MapView from platform/common/mapview.h; Away3D's LightEvent clashes with libctru's LightEvent;
                          # MinimalComps' List clashes with as3rt.h's List_new)
                          "Dict", "MapView", "LightEvent", "List"}


def _key(qualified):
    return qualified.replace(".", "_").replace("$", "_")


def package_functions(files):
    """package-level functions (`package flash.net { public function navigateToURL(...) }`) -> a class
    `pkgfn_<name>` with the function as its static method `call`; calls and uses of the name in every
    file go to it (unless that file declares something of the same name)."""
    fns = {}
    vars_ = {}
    packages = {}  # function name -> its package
    for f in files:
        # package-level variables / constants: a class pkgvar_<name> with the static field `value`
        for v in list(getattr(f, "vars", None) or []):
            key = "pkgvar_" + v.name
            name = v.name
            v.mods = set(v.mods or ()) | {"public", "static"}
            v.name = "value"
            c = Node("Class", v.line, name=key, extends=None, implements=[], interface=False, members=[v],
                     mods={"public"}, meta=[])
            c.fn_name = name
            f.classes.append(c)
            vars_[name] = key
        f.vars = []
        for fn in list(f.functions):
            if not fn.name:
                continue
            key = "pkgfn_" + fn.name
            fn.mods = set(fn.mods or ()) | {"public", "static"}
            fn.name = "call"
            c = Node("Class", fn.line, name=key, extends=None, implements=[], interface=False, members=[fn],
                     mods={"public"}, meta=[])
            c.fn_name = key[len("pkgfn_"):]
            f.classes.append(c)
            fns[c.fn_name] = key
            packages[c.fn_name] = f.package
        f.functions = []
        script = getattr(f, "script", None)
        if script and f.classes:
            # code at file level: with the file's last variable (its value is set before), else with what there is
            own = [c for c in f.classes if c.name.startswith("pkgvar_")] or f.classes
            own[-1 if own is not f.classes else 0].members.append(
                Node("Function", script[0].line, name="$static", params=[], rtype="void", mods={"static"}, meta=[], accessor=None,
                     body=Node("Block", script[0].line, body=script, end_line=script[-1].line)))
            f.script = []
    member_of = {n: (k, "call") for n, k in fns.items()}
    member_of.update({n: (k, "value") for n, k in vars_.items()})
    if not member_of:
        return
    for f in files:
        declared = set()

        def decl(x):
            if isinstance(x, Node):
                if x.kind in ("Var", "Param") or (x.kind == "Function" and x.name != "call"):
                    declared.add(x.name)
                elif x.kind == "VarDecl":
                    declared.update(n for n, _, _ in x.decls)
                elif x.kind == "Class":
                    for m in x.members:
                        declared.add(m.name)
                for v in x.__dict__.values():
                    decl(v)
            elif isinstance(x, (list, tuple)):
                for v in x:
                    decl(v)
        for c in f.classes:
            if not getattr(c, "fn_name", None):
                decl(c)
        targets = {n: k for n, k in member_of.items() if n not in declared}
        if not targets:
            continue

        def dotted(n):
            if n.kind == "Name":
                return n.name
            if n.kind == "Member" and isinstance(n.object, Node):
                head = dotted(n.object)
                return head + "." + n.name if head else None
            return None

        def swap(v):
            """the node that stands for a use of a package function / variable, or None. Its full name
            (pkg.f(), audit T_AuditLang) too: it was left as a member of an unknown name"""
            if not isinstance(v, Node):
                return None
            name = v.name if v.kind in ("Name", "Member") else None
            if name not in targets:
                return None
            if v.kind == "Member" and (name not in packages or not packages[name] or dotted(v) != packages[name] + "." + name):
                return None
            return Node("Member", v.line, object=Node("Name", v.line, name=targets[name][0]), name=targets[name][1])

        def walk(x):
            if isinstance(x, list):
                for i, v in enumerate(x):
                    r = swap(v)
                    if r is not None:
                        x[i] = r
                    else:
                        walk(v)
            elif isinstance(x, tuple):
                for v in x:
                    walk(v)
            elif isinstance(x, Node):
                if x.kind == "VarDecl":
                    x.decls = [(dn, dt, Node("Member", di.line, object=Node("Name", di.line, name=targets[di.name][0]), name=targets[di.name][1])
                                if isinstance(di, Node) and di.kind == "Name" and di.name in targets else di)
                               for (dn, dt, di) in x.decls]
                for attr, v in list(x.__dict__.items()):
                    if attr in ("kind", "line"):
                        continue
                    r = swap(v)
                    if r is not None:
                        setattr(x, attr, r)
                    elif isinstance(v, (Node, list, tuple)):
                        walk(v)
        for c in f.classes:
            walk(c)


def disambiguate(files):
    """files: parsed File nodes (all trees). Changes them in place."""
    package_functions(files)
    by_simple = {}
    for f in files:
        for c in f.classes:
            q = (f.package + "." + c.name) if f.package else c.name
            lst = by_simple.setdefault(c.name, [])
            if q not in [x[0] for x in lst]:
                lst.append((q, f.package))
    key_of = {}  # full name -> key
    ambiguous = set()
    for simple, lst in by_simple.items():
        # the class of the empty package has the plain name: another's key is its package and name (_key), and for
        # a class without a package that IS the plain name (Big Pixel Racing's MuteButton and the package's MuteButton
        # got one key, and the class extended itself)
        lst.sort(key=lambda x: bool(x[1]))
        for i, (q, pkg) in enumerate(lst):
            key_of[q] = simple if i == 0 else _key(q)
        if len(lst) > 1:
            ambiguous.add(simple)
        if simple in C_RESERVED_CLASS_NAMES:
            # a class called like a C function every program has (Snailiad's class `main`): its own key
            for q, _ in lst:
                key_of[q] = _key(q) + "_"
            ambiguous.add(simple)
    packages ={f.package for f in files if f.package} | {"flash"}
    class_nodes = {}
    for f in files:
        for c in f.classes:
            class_nodes.setdefault(c.name, []).append(c)
    for f in files:
        _rewrite_file(f, by_simple, key_of, ambiguous, packages, class_nodes)
    return key_of


def _member_names(c, class_nodes, depth=0):
    """the names of a class's members and of its superclasses' (as written: a superclass by its simple name)"""
    names = {m.name for m in c.members if getattr(m, "name", None)} - {c.name}  # (its constructor is no member)
    if c.extends and depth < 32:
        for s in class_nodes.get(c.extends.rsplit(".", 1)[-1], ()):
            if s is not c:
                names |= _member_names(s, class_nodes, depth + 1)
    return names


def _declared_in(fn):
    """the names a function declares: its parameters, its `var`s (function-wide in AS3), its catch
    variables and its local functions (not what its own local functions declare)"""
    names = {p.name for p in (fn.params or []) if getattr(p, "name", None)}

    def scan(x):
        if isinstance(x, (list, tuple)):
            for v in x:
                scan(v)
            return
        if not isinstance(x, Node):
            return
        if x.kind == "Function":
            if x.name:
                names.add(x.name)
            return
        if x.kind == "VarDecl":
            names.update(d[0] for d in x.decls)
        elif x.kind == "Try":
            names.update(c[0] for c in x.catches if c[0])
        for attr, v in x.__dict__.items():
            if attr not in ("kind", "line"):
                scan(v)

    scan(fn.body)
    return names


def _resolve(simple, f, by_simple, key_of, ambiguous):
    if simple not in ambiguous:
        return simple
    cands = [q for q, _ in by_simple[simple]]
    for imp in f.imports:
        if imp in cands:
            return key_of[imp]
    own = (f.package + "." + simple) if f.package else simple
    if own in cands:
        return key_of[own]
    for imp in f.imports:
        if imp.endswith(".*") and imp[:-2] + "." + simple in cands:
            return key_of[imp[:-2] + "." + simple]
    if simple in cands:
        return key_of[simple]
    return key_of[cands[0]]


def _type(t, f, by_simple, key_of, ambiguous):
    if not isinstance(t, str) or t in ("*", "void"):
        return t
    if t.startswith("Vector.<") and t.endswith(">"):
        return "Vector.<%s>" % _type(t[8:-1], f, by_simple, key_of, ambiguous)
    if "." in t:
        if t in key_of:
            return key_of[t]
        t = t.rsplit(".", 1)[1]
    return _resolve(t, f, by_simple, key_of, ambiguous)


def _dotted(n):
    """`a.b.c` written as Member(Member(Name a, b), c) -> "a.b.c", else None"""
    parts = []
    while isinstance(n, Node) and n.kind == "Member" and isinstance(n.name, str):
        parts.append(n.name)
        n = n.object
    if isinstance(n, Node) and n.kind == "Name":
        parts.append(n.name)
        return ".".join(reversed(parts))
    return None


def _rewrite_file(f, by_simple, key_of, ambiguous, packages, class_nodes=None):
    T = lambda t: _type(t, f, by_simple, key_of, ambiguous)  # noqa: E731
    # the names in scope (AS3: a local, a parameter or a member comes before a package or class name:
    # Anodyne's `var data:Array; data.push(x)` beside its package `data` is the local's push)
    scope = []

    def collapse(n):
        """a written full name in the code -> Name(key), or None"""
        d = _dotted(n)
        if d is None or "." not in d:
            return None
        if any(d.split(".", 1)[0] in s for s in scope):
            return None
        if d in key_of:
            # full: not the local or the member of that short name (T_FullNameBesideLocal)
            return Node("Name", n.line, name=key_of[d], full=True)
        head, last = d.rsplit(".", 1)
        if head in key_of:
            return None  # a member of a written full class name: the class part is collapsed below
        if head not in packages and head.rsplit(".", 1)[-1][:1].isupper():
            return None  # the same of one of Flash's own classes: flash.geom.Point.distance (T_FullNameBesideLocal)
        if head in packages or head.startswith("flash.") or head.startswith("mx."):
            return Node("Name", n.line, name=last, full=True)  # a package function / an unknown class of a package
        return None

    def walk(x):
        if isinstance(x, list):
            for i, v in enumerate(x):
                if isinstance(v, Node):
                    c = collapse(v) if v.kind == "Member" else None
                    if c is not None:
                        x[i] = c
                        continue
                elif isinstance(v, tuple):  # (an object's key and value)
                    v = x[i] = tuple((collapse(e) or e) if isinstance(e, Node) and e.kind == "Member" else e for e in v)
                walk(v)
            return
        if isinstance(x, tuple):
            for v in x:
                walk(v)
            return
        if not isinstance(x, Node):
            return
        k = x.kind
        if k == "Class":
            scope.append(_member_names(x, class_nodes or {}))
            try:
                walk_node(x, k)
            finally:
                scope.pop()
            return
        if k == "Function" and getattr(x, "body", None) is not None:
            scope.append(_declared_in(x))
            try:
                walk_node(x, k)
            finally:
                scope.pop()
            return
        walk_node(x, k)

    def walk_node(x, k):
        if k == "Name":
            if x.name.startswith("Vector.<"):
                x.name = T(x.name)
            elif x.name in ambiguous and not any(x.name in s for s in scope):  # (T_LocalNamedClass)
                x.name = T(x.name)
        elif k in ("Var", "Param"):
            x.type = T(x.type)
        elif k == "Function":
            x.rtype = T(x.rtype)
        elif k == "VectorLit":
            x.type = T(x.type)
        elif k == "VarDecl":
            x.decls = [(n, T(t), (collapse(i) or i) if isinstance(i, Node) and i.kind == "Member" else i) for (n, t, i) in x.decls]
        elif k == "Try":
            x.catches = [(n, T(t), b) for (n, t, b) in x.catches]
        elif k == "Class":
            x.extends = T(x.extends) if x.extends else x.extends
            x.implements = [T(i) for i in x.implements]
            own = (f.package + "." + x.name) if f.package else x.name
            if key_of.get(own, x.name) != x.name:
                x.simple = x.name  # the name the code writes (as2c.py keep_used_library looks for it)
            if f.package:
                x.qualified = f.package + "::" + x.name  # As3Class.qualified: getQualifiedClassName, and a full name finds it
            x.name = key_of.get(own, x.name)
        for attr, v in list(x.__dict__.items()):
            if attr in ("kind", "line"):
                continue
            if isinstance(v, Node) and v.kind == "Member":
                c = collapse(v)
                if c is not None:
                    setattr(x, attr, c)
                    continue
            if isinstance(v, (Node, list, tuple)):
                walk(v)

    # package_functions has already moved every package-level function into a pkgfn_ class (f.functions
    # is empty here): the classes are all there is
    for c in f.classes:
        walk(c)
