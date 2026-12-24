"""The game's code as facts: what each function calls, makes, sets, reads and listens to, with the loops and conditions around it, and
which functions Flash runs in every frame. Read from the translator's own parsed files and its World; nothing is run.

    game = Game(files, world)      the parsed files (as2c.py: the linked ones of the game and its libraries)
    hot = every_frame(game)        {id: Hot}
    game.functions[id].facts       [Fact]

Types come from what the code declares (fields, `var`, parameters, results, casts). A name of an undeclared type is `*`.
"""
import heapq
import re
from collections import namedtuple

from parse import Node

EVERY_FRAME = {"ENTER_FRAME", "enterFrame", "EXIT_FRAME", "exitFrame", "FRAME_CONSTRUCTED", "frameConstructed", "RENDER", "render", "TIMER", "timer"}
SKIP = ("mochi/", "com/google/", "com/newgrounds/", "mx/", "fl/", "net/hires/debug/", "org/flixel/system/debug/")  # not the game's own work, or not in play
LIST_CALLS = {"push": "more", "unshift": "more", "pop": "less", "shift": "less", "splice": "less"}
MOST_LOOPS = 3  # nested loops counted at most
# runs once at the start of something (a level, a menu): slow there is one long frame, not a slow game
START = re.compile(r"^(init|create|setup|set_?up|load|launch|start|build|new|reset|restart|generate|destroy|dispose|make|on.*(load|complete))", re.I)
DEBUG = re.compile(r"debug", re.I)
FLASH_TYPES = {"DisplayObject", "Sprite", "MovieClip", "Bitmap", "TextField", "Shape", "SimpleButton", "BitmapData"}

# kind: call new set get listen; type: of the object (get and call of a class's own: "class Foo"); times: how often the loops around it
# run, when the code says so in numbers (else None)
Fact = namedtuple("Fact", "kind type name args value line loops ifs times")
Hot = namedtuple("Hot", "start ifs loops way event")


def simple(t):
    return (t or "*").split(".")[-1] if not (t or "").startswith("Vector") else t


class Klass:
    def __init__(self, node, rel):
        self.name, self.base, self.rel, self.node = node.name, simple(node.extends) if node.extends else None, rel, node
        self.fields, self.methods, self.below, self.values = {}, {}, [], {}
        self.interface = bool(getattr(node, "interface", False))
        for m in node.members:
            if m.kind == "Var":
                self.fields[m.name] = simple(m.type)
                if m.init is not None and (m.const or "static" in m.mods):
                    self.values[m.name] = m.init
            elif m.accessor == "get":
                self.fields.setdefault(m.name, simple(m.rtype))
                self.methods.setdefault("get " + m.name, m)
            elif m.accessor == "set":
                self.methods.setdefault("set " + m.name, m)
            else:
                self.methods.setdefault(m.name, m)


class Function:
    def __init__(self, klass, node):
        self.klass, self.node = klass, node
        self.calls, self.facts, self.listens = [], [], []
        self.answers = []  # [(event, method)]: what it listens to that does not come every frame (a click, a loaded file)
        self.once = False  # takes itself off at its first call

    @property
    def title(self):
        return "%s.%s" % (self.klass.name, self.node.name or "function")


class Game:
    def __init__(self, files, world=None, skip=SKIP):
        self.classes, self.world = {}, world
        for f in files:
            if not f.rel.startswith(tuple(skip)):
                for c in f.classes:
                    self.classes.setdefault(c.name, []).append(Klass(c, f.rel))
        self.all = [k for ks in self.classes.values() for k in ks]
        for k in self.all:
            for name in [k.base] + [simple(i) for i in getattr(k.node, "implements", None) or ()]:  # (an interface: who has it)
                for base in self.classes.get(name, []):
                    base.below.append(k)
        self.by_method, self.functions = {}, {}
        for k in self.all:
            for name, m in k.methods.items():
                if m.body is not None:
                    self.functions[id(m)] = Function(k, m)
                    self.by_method.setdefault(name, []).append(m)
        for f in list(self.functions.values()):
            Reader(self, f).read()

    def up(self, k):
        seen = set()
        while k is not None and id(k) not in seen:
            seen.add(id(k))
            yield k
            k = next(iter(self.classes.get(k.base, [])), None)

    def find(self, k, name):
        """the methods a call of `name` on a k can reach: its own or inherited one, and the overrides below"""
        found = [c.methods[name] for c in self.up(k) if name in c.methods][:1]
        todo, seen = list(k.below), set()
        while todo:
            c = todo.pop()
            if id(c) not in seen:
                seen.add(id(c))
                todo += c.below
                if name in c.methods:
                    found.append(c.methods[name])
        return found

    def type_of(self, t, name):
        """the type of a member of a Flash class (or of the one a class of the game is built on), as the translator's World has it"""
        t = self.above(t)
        m = self.world.find(t, name) if self.world is not None and t else None
        return simple(m.type).split("::")[-1] if m is not None and isinstance(getattr(m, "type", None), str) else "*"

    def above(self, t):
        """the Flash class that a class of the game is built on (or t itself), None: one that was not read"""
        for _ in range(50):
            if t not in self.classes:
                return t or "Object"
            t = self.classes[t][0].base
        return None

    def is_a(self, t, names):
        if t in names:
            return True
        return any(c.name in names or c.base in names for k in self.classes.get(t, []) for c in self.up(k))


class Reader:
    """walks one function"""

    def __init__(self, game, fn):
        self.g, self.fn, self.k = game, fn, fn.klass
        self.vars = {p.name: simple(p.type) for p in fn.node.params}
        self.loops = self.ifs = 0
        self.times = 1

    def read(self):
        self.declare(self.fn.node.body)
        self.walk(self.fn.node.body)

    def declare(self, x):  # `var` holds in the whole function, also above its line
        if isinstance(x, Node):
            if x.kind == "VarDecl":
                for name, t, _ in x.decls:
                    self.vars.setdefault(name, simple(t))
            for v in vars(x).values():
                self.declare(v)
        elif isinstance(x, (list, tuple)):
            for v in x:
                self.declare(v)

    # ---- types and numbers
    def field(self, t, name):
        for k in self.g.classes.get(t, []):
            for c in self.g.up(k):
                if name in c.fields:
                    return c.fields[name]
        known = {"bitmapData": "BitmapData", "graphics": "Graphics", "loaderInfo": "LoaderInfo", "contentLoaderInfo": "LoaderInfo",
                 "stage": "Stage"}.get(name, "*")
        return self.g.type_of(t, name) if known == "*" and t not in ("*", "Object") else known

    def type(self, e):
        k = getattr(e, "kind", None)
        if k == "Paren":
            return self.type(e.value)
        if k == "This":
            return self.k.name
        if k == "Super":
            return self.k.base or "*"
        if k == "Name":
            if e.name in self.vars:
                return self.vars[e.name]
            own = self.field(self.k.name, e.name)
            return own if own != "*" else ("class " + e.name if e.name in self.g.classes or e.name[:1].isupper() else "*")
        if k == "Member":
            t = self.type(e.object)
            return self.field(t[6:] if t.startswith("class ") else t, e.name)
        if k == "New":
            return simple(getattr(e.type, "name", "*"))
        if k == "TypeOp" and e.op == "as":
            return simple(getattr(e.type, "name", "*"))
        if k == "Index":
            t = self.type(e.object)
            return simple(t[8:-1]) if t.startswith("Vector.<") else "*"
        if k == "Call":
            c = e.callee
            if c.kind == "Name" and len(e.args) == 1 and (c.name in self.g.classes or c.name in FLASH_TYPES):
                return c.name  # Foo(x)
            for m in self.reached(c)[:1]:
                return simple(m.rtype)
            if c.kind == "Member":
                t = self.type(c.object).replace("class ", "")
                return self.g.type_of(t, c.name) if t not in ("*", "Object") else "*"
        return {"Str": "String", "Num": "Number"}.get(k, "*")

    def settled(self, e):
        """made of written numbers and texts alone: the same value each time"""
        k = getattr(e, "kind", None)
        if k in ("New", "Array"):
            return all(self.settled(a) for a in (getattr(e, "args", None) or getattr(e, "items", None) or ()))
        return k in ("Null", "True", "False") or self.value(e) is not None

    def value(self, e, deep=0):
        """a number or a string that the code writes down, else None"""
        k = getattr(e, "kind", None)
        if k == "Num":
            try:
                return int(e.text, 0) if e.text[:2].lower() == "0x" else float(e.text)
            except ValueError:
                return None
        if k == "Str":
            return e.value
        if k == "Paren":
            return self.value(e.value, deep)
        if k == "Unary" and e.op == "-":
            v = self.value(e.value, deep)
            return -v if isinstance(v, (int, float)) else None
        if k == "Binary" and e.op in ("+", "-", "*", "/"):
            a, b = self.value(e.a, deep), self.value(e.b, deep)
            if isinstance(a, str) and isinstance(b, str) and e.op == "+":
                return a + b
            if not all(isinstance(v, (int, float)) for v in (a, b)) or (e.op == "/" and b == 0):
                return a if isinstance(a, str) and e.op == "+" else None  # ("http://..." + something: its beginning says enough)
            return {"+": a + b, "-": a - b, "*": a * b, "/": a / b if b else 0}[e.op]
        if deep < 4 and k in ("Name", "Member"):
            owner = self.k.name if k == "Name" else self.type(e.object).replace("class ", "")
            if k == "Name" and e.name in self.vars:
                return None
            for c in self.g.classes.get(owner, []):
                for u in self.g.up(c):
                    if e.name in u.values:
                        return self.value(u.values[e.name], deep + 1)
        return None

    def rounds(self, x):
        """how often a `for` runs, when it is written in numbers"""
        c, s = x.cond, x.step
        if getattr(c, "kind", None) != "Binary" or c.op not in ("<", "<=", ">", ">="):
            return None
        first = None
        if getattr(x.init, "kind", None) == "VarDecl" and x.init.decls:
            first = x.init.decls[0][2]
        elif getattr(x.init, "kind", None) == "Assign":
            first = x.init.value
        a, b = self.value(first), self.value(c.b)
        a = 0.0 if a is None and first is None else a
        by = 1.0 if getattr(s, "kind", None) in ("Postfix", "Unary") else self.value(getattr(s, "value", None))
        if not all(isinstance(v, (int, float)) for v in (a, b, by)) or by == 0:
            return None
        return max(0, abs(b - a) / abs(by))

    # ---- calls
    def reached(self, c):
        """the game's methods a callee can be"""
        if c.kind == "Name":
            if c.name in self.vars:
                return []
            return self.g.find(self.k, c.name)
        if c.kind == "Super":  # its base's constructor
            return [m for b in self.g.classes.get(self.k.base, []) for m in self.g.find(b, b.name)[:1]]
        if c.kind != "Member":
            return []
        t = self.type(c.object)
        if c.object.kind == "Super":
            return [x.methods[c.name] for b in self.g.classes.get(t, []) for x in self.g.up(b) if c.name in x.methods][:1]
        t = t[6:] if t.startswith("class ") else t
        if t in self.g.classes:
            return [m for k in self.g.classes[t] for m in self.g.find(k, c.name)]
        if t in ("*", "Object"):  # not declared: any method of that name, when there are few
            found = self.g.by_method.get(c.name, [])
            return found if len(found) <= 6 else []
        # a Flash type (MovieClip): the game's classes built on it
        return [m for m in self.g.by_method.get(c.name, []) if self.g.is_a(self.g.functions[id(m)].klass.name, {t})][:12]

    def fact(self, kind, t, name, line, args=(), value=None):
        self.fn.facts.append(Fact(kind, t, name, list(args), value, line, self.loops, self.ifs, self.times))

    def goes_to(self, m):
        self.fn.calls.append((m, self.loops, self.ifs, self.times))

    def listener(self, a):
        """a function given as a value -> the methods it can be"""
        if a.kind == "FunctionExpr":
            f = Function(self.k, a.function)
            self.g.functions[id(a.function)] = f
            r = Reader(self.g, f)
            r.vars = dict(self.vars, **r.vars)
            r.read()
            return [a.function]
        return self.reached(a) if a.kind in ("Name", "Member") else []

    def call(self, e):
        c, args = e.callee, e.args
        if c.kind == "Super":
            for m in self.reached(c):
                self.goes_to(m)
            return
        name = c.name if c.kind in ("Name", "Member") else None
        if name is None:
            return
        t = self.type(c.object) if c.kind == "Member" else self.k.name
        if name == "addEventListener" and len(args) >= 2:
            what = getattr(args[0], "name", None) or getattr(args[0], "value", None)
            self.fact("listen", t, what, e.line)
            to = self.listener(args[1])
            if what in EVERY_FRAME:
                self.fn.listens += [(what, m) for m in to]
            else:
                self.fn.answers += [(what, m) for m in to]
            return
        if name == "setInterval" and args:
            self.fn.listens += [("setInterval", m) for m in self.listener(args[0])]
        if name == "removeEventListener" and len(args) >= 2 and self.ifs == 0 and getattr(args[1], "name", "") == self.fn.node.name:
            self.fn.once = True
        if c.kind == "Member" and name in LIST_CALLS and getattr(c.object, "name", None) is not None and c.object.name not in self.vars:
            self.fact("list", self.type(c.object), c.object.name, e.line, value=LIST_CALLS[name])
        self.fact("call", t, name, e.line, [self.type(a) for a in args], [self.value(a) for a in args])
        for m in self.reached(c):
            self.goes_to(m)

    # ---- the tree
    def many(self, rounds, *parts):
        before = self.times
        self.loops += 1
        self.times = before * rounds if rounds is not None and before is not None else None
        self.walk(parts)
        self.loops -= 1
        self.times = before

    def maybe(self, *parts):
        self.ifs += 1
        self.walk(parts)
        self.ifs -= 1

    def walk(self, x):
        if isinstance(x, (list, tuple)):
            for v in x:
                self.walk(v)
            return
        if not isinstance(x, Node):
            return
        k = x.kind
        x.around = (self.loops, self.ifs)  # (fault_rules.py script)
        if k == "For":
            self.walk(x.init)
            n = self.rounds(x)
            if n is not None:
                self.fact("loop", "*", "for", x.line, value=None if self.times is None else self.times * n)
            self.many(n, x.cond, x.step, x.body)
        elif k == "ForIn":
            self.walk(x.object)
            self.many(None, x.body)
        elif k in ("While", "DoWhile"):
            self.fact("while", "*", "while", x.line, value=x)
            self.many(None, x.cond, x.body)
        elif k == "If":
            self.walk(x.cond)
            self.maybe(x.then, x.other)
        elif k == "Switch":
            self.walk(x.value)
            many = 2 if len(x.cases) > 4 else 0  # one of many runs
            self.ifs += many
            self.maybe(x.cases)
            self.ifs -= many
        elif k == "Cond":
            self.walk(x.cond)
            self.maybe(x.a, x.b)
        elif k == "FunctionExpr":
            pass  # called later, by whoever gets it
        elif k == "Call":
            x.callee.around = x.around
            self.call(x)
            if x.callee.kind == "Member":
                self.walk(x.callee.object)
            self.walk([a for a in x.args if a.kind != "FunctionExpr"])
        elif k == "New":
            t = simple(getattr(x.type, "name", "*"))
            values = [self.value(a) for a in x.args]
            if t == "BitmapData":  # as large as an object is: "width", "height" say so
                values = [getattr(a, "name", None) if v is None and a.kind == "Member" and a.name in ("width", "height") else v for a, v in zip(x.args, values)]
            self.fact("new", t, t, x.line, [self.type(a) for a in x.args], values)
            for c in self.g.classes.get(t, []):
                if t in c.methods:
                    self.goes_to(c.methods[t])
            self.walk(x.args)
        elif k == "Assign" and x.target.kind in ("Member", "Name"):
            m = x.target
            m.around = x.around
            t = self.type(m.object) if m.kind == "Member" else self.k.name
            if m.kind == "Member" and m.name == "length" and hasattr(m.object, "name"):
                self.fact("list", "*", m.object.name, x.line, value="less")
            elif m.kind == "Member" or m.name not in self.vars:
                self.fact("list", "*", m.name, x.line, value="new")
            self.fact("set", t, m.name, x.line, [self.type(x.value)], self.value(x.value) if self.value(x.value) is not None
                      else "settled" if m.name == "filters" and self.settled(x.value) else getattr(x.value, "name", None))
            for c in self.g.classes.get(t.replace("class ", ""), []):
                for s in self.g.find(c, "set " + m.name):
                    self.goes_to(s)
            if m.kind == "Member":
                self.walk(m.object)
            self.walk(x.value)
        elif k == "Member":
            t = self.type(x.object)
            self.fact("get", t, x.name, x.line, [getattr(x.object, "name", None)])
            for c in self.g.classes.get(t.replace("class ", ""), []):
                for s in self.g.find(c, "get " + x.name):
                    self.goes_to(s)
            self.walk(x.object)
        else:
            if k in ("Descend", "Filter", "Attr"):
                self.fact("xml", "XML", k, x.line)
            for name, v in vars(x).items():
                if name not in ("kind", "line"):
                    self.walk(v)


def every_frame(game):
    """-> {id of a function: Hot}: reached by the way with the fewest ifs, of these the one with the most loops. A way never goes
    through a function twice: a cycle would count its loops again and again"""
    found, todo, n = {}, [], 0
    for f in list(game.functions.values()):
        for event, m in f.listens:
            target = game.functions.get(id(m))
            if target is not None and not target.once:
                heapq.heappush(todo, ((False, 0, 0), n, id(m), (), event))
                n += 1
    while todo:
        (start, ifs, less), _, i, way, event = heapq.heappop(todo)
        if i in found:
            continue
        found[i] = Hot(start, ifs, -less, way, event)
        f = game.functions[i]
        for m, around, under, _ in f.calls:
            g = game.functions.get(id(m))
            if g is None or id(m) in found or id(m) in way or m is f.node:
                continue
            if DEBUG.search(m.name or ""):
                continue  # drawn only when its author asks
            begins = start or bool(START.match(m.name or "")) or m.name == g.klass.name
            heapq.heappush(todo, ((begins, ifs + under, -min(MOST_LOOPS, around - less)), n, id(m), way + (i,), event))
            n += 1
    return found
