"""as2c: a list of scratch objects that is filled at once and read one by one is filled as it is read.

Papervision3D gives every material 101 RenderRecStorage objects (a Matrix and three vertices each) for a way of drawing
that few games turn on:
    renderRecStorage = new Array(); for (var a:int = 0; a <= 100; a++) renderRecStorage[a] = new RenderRecStorage();
Big Pixel Racing has 168 materials: 70,000 objects nobody ever read, 9 of the 27 MB it held on a console with 64 MB, and
every whole collection went over them (Azahar, 2026-12-22). Here the loop goes and each read makes its object if it is
not there yet. Nobody can tell: only taken when
  - the loop counts from 0 to a number written in it (16 or more) and does nothing but make the objects;
  - making one only sets its own fields (makes_only: no other code runs, nothing outside is written);
  - every other place in the program that names the list reads one item of it, in the same file, or sets it to null
    (a string with its name counts as a place: it could be read as this["name"]).
"""
from parse import Node, Parser

LEAST = 16
# made by the engine, and nothing else happens
PLAIN = {"Matrix", "Point", "Rectangle", "Array", "Object", "Dictionary", "ColorTransform", "Vector3D", "Matrix3D"}


def _children(n):
    if isinstance(n, Node):
        return n.__dict__.values()
    return n if isinstance(n, (list, tuple, set)) else ()


def _walk(n):
    stack = [n]
    while stack:
        x = stack.pop()
        if isinstance(x, Node):
            yield x
        stack.extend(v for v in _children(x) if isinstance(v, (Node, list, tuple)))


def _bare(e):
    while isinstance(e, Node) and e.kind == "Paren":
        e = e.value
    return e


def _field(e):
    """the name of `this.name` or `name`, else None"""
    e = _bare(e)
    if isinstance(e, Node):
        if e.kind == "Name":
            return e.name
        if e.kind == "Member" and isinstance(e.object, Node) and e.object.kind == "This" and isinstance(e.name, str):
            return e.name
    return None


def _number(e):
    e = _bare(e)
    if isinstance(e, Node) and e.kind == "Num" and e.text.isdigit():
        return int(e.text)
    return None


def _assign(s):
    """(target, value) of the statement `target = value;`, else (None, None)"""
    if isinstance(s, Node) and s.kind == "Expr" and s.expr.kind == "Assign" and s.expr.op == "=":
        return s.expr.target, s.expr.value
    return None, None


def _plain_value(e, params, classes, seen):
    e = _bare(e)
    if e is None or e.kind in ("Num", "Str", "Null", "True", "False", "Undefined"):
        return True
    if e.kind == "Unary" and e.op in ("-", "+"):
        return _plain_value(e.value, params, classes, seen)
    if e.kind == "Name":
        return e.name in params or e.name in ("NaN", "Infinity", "undefined")
    if e.kind == "New" and e.type.kind == "Name":
        return all(_plain_value(a, params, classes, seen) for a in e.args) and makes_only(e.type.name, classes, seen)
    return False


def makes_only(name, classes, seen=()):
    """making an object of the class sets its own fields and does nothing else"""
    if name in PLAIN and name not in classes:
        return True
    found = classes.get(name, [])
    if len(found) != 1 or name in seen:
        return False
    c, seen = found[0], tuple(seen) + (name,)
    if c.interface or (c.extends is not None and str(c.extends).rsplit(".", 1)[-1] != "Object"):
        return False
    fields = {m.name for m in c.members if m.kind == "Var" and "static" not in m.mods}
    for m in c.members:
        if m.kind == "Var" and "static" not in m.mods and not _plain_value(m.init, (), classes, seen):
            return False
        if m.kind == "Function" and m.name == c.name:
            params = {p.name for p in m.params}
            if any(p.default is not None and not _plain_value(p.default, (), classes, seen) for p in m.params) or m.body is None:
                return False
            for s in m.body.body:
                target, value = _assign(s)
                if target is not None:
                    if _field(target) not in fields or not _plain_value(value, params, classes, seen):
                        return False
                elif not (s.kind == "Empty" or (s.kind == "Expr" and s.expr.kind == "Call" and s.expr.callee.kind == "Super" and not s.expr.args)):
                    return False
    return True


def _counter(s):
    """the name and the class of `var i = 0` / `i = 0`: (name, declares) or (None, False)"""
    if isinstance(s, Node) and s.kind == "VarDecl" and len(s.decls) == 1 and _number(s.decls[0][2]) == 0:
        return s.decls[0][0], True
    target, value = _assign(s)
    if target is not None and _number(value) == 0 and _bare(target).kind == "Name":
        return _bare(target).name, False
    return None, False


def _steps(e, name):
    e = _bare(e)
    return isinstance(e, Node) and ((e.kind == "Postfix" and e.op == "++") or (e.kind == "Unary" and e.op == "++")) \
        and _bare(e.value).kind == "Name" and _bare(e.value).name == name


def _fill(before, loop):
    """`loop` fills a list with new objects, the statement `before` sets its counter: (list, class, how many, counter) or None"""
    if loop.kind == "While":
        name, _ = _counter(before)
        body = loop.body.body if loop.body.kind == "Block" else [loop.body]
        if name is None or len(body) != 2 or body[1].kind != "Expr" or not _steps(body[1].expr, name):
            return None
        body = body[:1]
    elif loop.kind == "For" and loop.init is not None and loop.step is not None:
        init = loop.init if loop.init.kind in ("VarDecl", "Expr") else Node("Expr", loop.line, expr=loop.init)
        name, _ = _counter(init)
        body = loop.body.body if loop.body.kind == "Block" else [loop.body]
        body = [s for s in body if s.kind != "Empty"]
        if name is None or not _steps(loop.step, name) or len(body) != 1:
            return None
    else:
        return None
    cond = _bare(loop.cond)
    if not isinstance(cond, Node) or cond.kind != "Binary" or cond.op not in ("<", "<=") or _field(cond.a) != name:
        return None
    many = _number(cond.b)
    if many is None:
        return None
    many += cond.op == "<="
    target, value = _assign(body[0])
    target, value = _bare(target), _bare(value)
    if target is None or target.kind != "Index" or _field(target.index) != name or value.kind != "New" or value.args \
            or value.type.kind != "Name":
        return None
    into = _field(target.object)
    return (into, value.type.name, many, name) if into is not None and many >= LEAST else None


def _makes_list(s, name):
    target, value = _assign(s)
    value = _bare(value)
    return target is not None and _field(target) == name and \
        ((value.kind == "New" and value.type.kind == "Name" and value.type.name == "Array" and not value.args)
         or (value.kind == "Array" and not value.items))


def _other_uses(tree, name, own):
    """the reads list[i] in the tree, or None when the list is used in another way. own: nodes that are the fill itself"""
    reads = []
    stack = [(tree, False)]  # (node, it is written to)
    while stack:
        n, written = stack.pop()
        if isinstance(n, (list, tuple)):
            stack.extend((v, False) for v in n if isinstance(v, (Node, list, tuple)))
            if any(isinstance(v, str) and v == name for v in n):
                return None  # a declaration of a local, a key of an object
            continue
        if id(n) in own:
            continue
        if n.kind == "Assign" and n.op == "=" and _field(n.target) == name and _bare(n.value).kind == "Null":
            continue
        if n.kind == "Index" and _field(n.object) == name:
            if written:
                return None
            reads.append(n)
            stack.append((n.index, False))
            continue
        if (n.kind in ("Name", "Member", "Descend", "Attr", "Param", "Function", "Var") and n.name == name) or \
                (n.kind == "Str" and n.value == name):
            return None
        for key, v in n.__dict__.items():
            if isinstance(v, (Node, list, tuple)):
                writes = (n.kind == "Assign" and key == "target") or n.kind == "Postfix" or \
                    (n.kind == "Unary" and n.op in ("++", "--", "delete")) or (n.kind == "Paren" and written) or \
                    (n.kind == "ForIn" and key == "target")
                stack.append((v, writes))
    return reads


def _helper(name, cls, many, line):
    text = ("package { class P { public static function %s(a:Array, i:*):* { var v:* = a[i]; "
            "if (v === undefined && i is int && i >= 0 && i < %d) { v = new %s(); a[i] = v; } return v; } } }") % (name, many, cls)
    f = Parser(text, "lazy_fill.py").parse_file()
    fn = next(m for m in f.classes[0].members if m.name == name)
    for n in _walk(fn):
        n.line = line
        if hasattr(n, "end_line"):
            n.end_line = line
    return fn


def apply(files):
    """-> [(class, list, class of the objects, how many)] of the lists now made as they are read"""
    classes, done = {}, []
    for f in files:
        for c in f.classes:
            classes.setdefault(c.name, []).append(c)
    for f in files:
        for c in f.classes:
            fields = {m.name: m for m in c.members if m.kind == "Var" and "static" not in m.mods and m.type == "Array" and m.init is None}
            for fn in [m for m in c.members if m.kind == "Function" and m.body is not None]:
                body = fn.body.body
                for i, s in enumerate(body):
                    first = i - 2 if s.kind == "While" else i - 1  # where the list is made: before the counter
                    found = _fill(body[i - 1], s) if first >= 0 and s.kind in ("While", "For") else None
                    if found is None:
                        continue
                    name, cls, many, counter = found
                    if name not in fields or not _makes_list(body[first], name) or not makes_only(cls, classes):
                        continue
                    own = {id(fields[name]), id(s), id(body[first])}
                    reads = []
                    for g in files:
                        got = _other_uses([g.classes, g.functions, g.vars, g.script], name, own)
                        if got is None or (got and g is not f):
                            reads = None
                            break
                        reads += got
                    if reads is None:
                        continue
                    helper = name + "_made"
                    c.members.append(_helper(helper, cls, many, s.line))
                    for r in reads:
                        args = [r.object, r.index]
                        r.__dict__.clear()
                        r.__dict__.update(kind="Call", line=s.line, callee=Node("Member", s.line, object=Node("Name", s.line, name=c.name), name=helper),
                                          args=args)
                    end = Node("Num", s.line, text=str(many))
                    if s.kind == "For" and s.init.kind == "VarDecl":
                        n, t, _ = s.init.decls[0][:3]
                        body[i] = Node("VarDecl", s.line, decls=[(n, t, end)], const=False)
                    else:
                        body[i] = Node("Expr", s.line, expr=Node("Assign", s.line, op="=", target=Node("Name", s.line, name=counter), value=end))
                    done.append((c.name, name, cls, many))
    return done
