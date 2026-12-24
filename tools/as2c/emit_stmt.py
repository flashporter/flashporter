"""The statements of the Emitter (s_* and their helpers): a responsibility group of emit.py,
mixed into Emitter. The translation of an expression stays in emit.py; this file is the C text
of the AS3 statements around it."""
import math
import re

from emit_base import E, CtlTry, PRIM_CT, lid
from parse import Node


class EmitStatements:
    def stmt(self, n, ind):
        out = self.comments_before(n.line, ind)
        self.pre = []
        kind = {"While": "loop", "DoWhile": "loop", "For": "loop", "ForIn": "loop", "Switch": "switch"}.get(n.kind)
        if kind:
            self.ctl.append(kind)
        try:
            lines = getattr(self, "s_" + n.kind)(n, ind)
        finally:
            if kind:
                self.ctl.pop()
        return out + lines

    def try_leaves(self, until):
        """as3_try_leave() calls for a jump out of the try bodies we are in: `return` leaves all of them,
        `break` those inside the nearest loop or switch, `continue` those inside the nearest loop"""
        idxs = []
        for i in range(len(self.ctl) - 1, -1, -1):
            c = self.ctl[i]
            if c in until:
                break
            if c == "try":
                idxs.append(i)
        return self.leave_tries(idxs)

    def try_leaves_to(self, depth):
        """as3_try_leave() calls for a labelled jump: leave only the try bodies ABOVE the
        target loop (self.ctl[depth:]), not a try that contains the target loop."""
        return self.leave_tries([i for i in range(len(self.ctl) - 1, depth - 1, -1) if self.ctl[i] == "try"])

    def leave_tries(self, idxs):
        """leaves the try bodies self.ctl[i] (innermost first). A try with a `finally` runs it on the way
        out (AS3: return / break / continue out of a try or catch run the finally block first): its
        statements are emitted here again, in the context outside that try (a jump in the finally block
        itself leaves only the trys around it)."""
        out = []
        for i in idxs:
            out.append("as3_try_leave();")
            fin = getattr(self.ctl[i], "final", None)
            if fin is None:
                continue
            saved = self.ctl
            self.ctl = saved[:i]
            try:
                out += ["/* finally (on the way out of the try) */ {"] + self.block_lines(fin, "\t") + ["}"]
            finally:
                self.ctl = saved
        return out

    def begin_label(self, n):
        """A labelled AS3 loop needs a C label for `break label` / `continue label`.
        The continue label goes at the end of the body (so the for/while step still runs)."""
        label = getattr(n, "label", None)
        if not label:
            return None
        self.tmp += 1
        info = {"label": label, "end": "_lbl%d_end" % self.tmp,
                "cont": "_lbl%d_cont" % self.tmp, "ctl": len(self.ctl) - 1}
        self.loop_labels.append(info)
        return info

    def end_label(self, out, ind, info):
        """close a for/for-in/while body, adding the continue and end labels"""
        if info is None:
            return out + [ind + "}"]
        out.append(ind + "\t" + info["cont"] + ": ;")
        out.append(ind + "}")
        out.append(ind + info["end"] + ": ;")
        self.loop_labels.pop()
        return out

    def with_pre(self, ind, line):
        pre = [ind + p for p in self.pre]
        self.pre = []
        return pre + [line]

    def cond(self, n):
        saved, self.in_condition = self.in_condition, True
        c = self.as_bool(self.expr(n))
        self.in_condition = saved
        if c.startswith("(") and c.endswith(")") and self.balanced(c[1:-1]):
            c = c[1:-1]
        return c

    @staticmethod
    def balanced(s):
        d = 0
        for ch in s:
            if ch == "(":
                d += 1
            elif ch == ")":
                d -= 1
                if d < 0:
                    return False
        return d == 0

    @staticmethod
    def split_args(s):
        """the top-level comma-separated parts of a C argument list (brackets and strings kept whole)"""
        parts, d, cur, q = [], 0, "", None
        i = 0
        while i < len(s):
            ch = s[i]
            if q:
                cur += ch
                if ch == "\\" and i + 1 < len(s):
                    cur += s[i + 1]
                    i += 1
                elif ch == q:
                    q = None
            elif ch in "\"'":
                q = ch
                cur += ch
            elif ch in "([{":
                d += 1
                cur += ch
            elif ch in ")]}":
                d -= 1
                cur += ch
            elif ch == "," and d == 0:
                parts.append(cur.strip())
                cur = ""
            else:
                cur += ch
            i += 1
        if cur.strip():
            parts.append(cur.strip())
        return parts

    def s_Block(self, n, ind):
        self.scopes.append({})
        out = [ind + "{"] + self.block_lines(n, ind + "\t") + [ind + "}"]
        self.scopes.pop()
        return out

    def s_Empty(self, n, ind):
        return []

    def s_Expr(self, n, ind):
        self.stmt_expr = n.expr  # an assignment here is a statement: its value is not used (x_Assign)
        e = self.expr(n.expr)
        c = e.c
        if c.startswith("(") and c.endswith(")") and self.balanced(c[1:-1]):
            c = c[1:-1]
        if c.startswith("AS2C_TODO(") or n.expr.kind in ("Name", "Member"):
            c = "(void)" + c  # a value alone as a statement (`Reed;` in Kingdom): no "statement with no effect"
        return self.with_pre(ind, ind + c + ";")

    def s_VarDecl(self, n, ind):
        out = []
        for name, typ, init in n.decls:
            if init is not None:
                e = self.expr(init)
                if name in getattr(n, "by_value", ()) and e.kind is None and (e.t in ("ByteArray", "Array") or (e.t or "").startswith("Vector.<")):
                    typ = e.t
                cname = self.declare(name, typ)
                # a variable a closure uses is a field of the function's scope (_env->x): its first value goes
                # through the barrier too. The scope may be old by then: as3gc.c's nursery lost the young object
                # (T_NurseryStores, 2026-11-27); an incremental marking would not see it either
                out.extend(self.with_pre(ind, "%s%s;" % (ind, self.wb_assign(cname, self.ctype(typ), self.conv(e, typ), cname in self.env_cnames))))
            else:
                cname = self.declare(name, typ)
        return out

    def s_If(self, n, ind):
        out = self.with_pre(ind, "%sif (%s) {" % (ind, self.cond(n.cond)))
        self.scopes.append({})
        out += self.block_lines(n.then, ind + "\t")
        self.scopes.pop()
        other = n.other
        while other is not None:
            if other.kind == "If":
                out += self.comments_before(other.line, ind)
                self.pre = []
                c = self.cond(other.cond)
                if self.pre:
                    # the condition needs statements (an E4X filter's list...): they go inside the else,
                    # before an if of their own. stmt() would drop them (it clears pre), and the condition
                    # read again from the memo does not make them again: an unassigned temporary
                    out.append(ind + "} else {")
                    pre = self.pre
                    self.pre = []
                    out += [ind + "\t" + p for p in pre]
                    out += self.s_If(other, ind + "\t")
                    break
                out.append("%s} else if (%s) {" % (ind, c))
                self.scopes.append({})
                out += self.block_lines(other.then, ind + "\t")
                self.scopes.pop()
                other = other.other
            else:
                out.append(ind + "} else {")
                self.scopes.append({})
                out += self.block_lines(other, ind + "\t")
                self.scopes.pop()
                break
        out.append(ind + "}")
        return out

    def cond_with_pre(self, node):
        """(C condition, the statements it needs before it): a condition such as an E4X filter
        (xml.i.(@id == "a").length() > 0) needs statements (self.pre) that must run before EVERY test of a
        loop's condition. They ran once before a while loop and never in a do / for loop: an uninitialised
        list was read (audit, T_AuditLang)."""
        saved, self.pre = self.pre, []
        c = self.cond(node)
        pre, self.pre = self.pre, saved
        return c, pre

    def expr_with_pre(self, node):
        saved, self.pre = self.pre, []
        c = self.strip_paren(self.expr(node).c)
        pre, self.pre = self.pre, saved
        return c, pre

    def s_While(self, n, ind):
        info = self.begin_label(n)
        c, cpre = self.cond_with_pre(n.cond)
        if cpre:
            # for (;;) { pre; if (!cond) break; body }: `continue` tests the condition again
            out = self.with_pre(ind, ind + "for (;;) {") + [ind + "\t" + p for p in cpre] + \
                [ind + "\tif (!(%s))" % c, ind + "\t\tbreak;"]
        else:
            out = self.with_pre(ind, "%swhile (%s) {" % (ind, c))
        self.scopes.append({})
        body = self.block_lines(n.body, ind + "\t")
        self.scopes.pop()
        if not cpre:
            body = self.name_search(c, body, ind + "\t") + self.push_numbers(c, body, ind + "\t") + body
        return self.end_label(out + body, ind, info)

    def s_With(self, n, ind):
        """with (o) body: a name in the body that is an instance member of o's class is o's member (the with
        object comes first in the scope chain, before the function's own variables, as in Flash; an inner
        with's object before an outer one's). o is kept in a variable of its own, evaluated once. Only an
        object of a known class without `dynamic`: on an untyped, Object or dynamic object a name is found at
        run time, which this translation cannot know"""
        obj = self.expr(n.object)
        t = obj.t
        if obj.kind == "class" and n.object.kind in ("Name", "Member"):
            # with (Math), with (SomeClass): the class object, whose names are its static members. Nothing to keep
            # in a variable: a name is the class's member, also in a function inside (it was `Math *with_1`)
            body = self.with_names(n.body, [(n.object, t)] + getattr(n, "with_outer", []))
            self.scopes.append({})
            out = [ind + "{"] + self.block_lines(body, ind + "\t") + [ind + "}"]
            self.scopes.pop()
            return out
        ci = self.w.classes.get(t) if t else None
        dynamic = ci is not None and ci.node is not None and "dynamic" in (getattr(ci.node, "mods", None) or ())
        if t in ("Object", "*") or (dynamic and not ci.interface):
            body = self.with_dynamic(n, obj, t, ind)
            if body is not None:
                return body
        if ci is None or ci.interface or dynamic or t in ("Object", "*", "Class", "Function"):
            pre = self.pre
            self.pre = []
            todo = self.todo(n, "with on an object of no known class (%s): its names are found at run time" % (t or "*"))
            return [ind + p for p in pre] + [ind + "(void)%s;" % todo]
        self.with_count = getattr(self, "with_count", 0) + 1
        tmp = "with_%d" % self.with_count
        cname = self.declare(tmp, t)
        ct = self.ctype(t)
        out = self.with_pre(ind, "%s%s;" % (ind, self.wb_assign(cname, ct, self.conv(obj, t), cname in self.env_cnames)))
        if ct.endswith("*"):
            out.append("%s(void)AS3_NN(const void *, %s); /* with (null): TypeError #1009 */" % (ind, cname))
        body = self.with_names(n.body, [(tmp, t)] + getattr(n, "with_outer", []))
        if body is None:
            # a function in the body that names a member of o: its own scope chain holds o, which the
            # closure's environment here does not keep
            return out + [ind + "(void)%s;" % self.todo(n, "with: a function inside names a member of the with object")]
        self.scopes.append({})
        out += [ind + "{"] + self.block_lines(body, ind + "\t") + [ind + "}"]
        self.scopes.pop()
        return out

    def with_dynamic(self, n, obj, t, ind):
        """with (o) on an untyped, Object or dynamic object: a name of the body that is nothing here (no
        variable, member, class or global: before, an untranslated place) is o's property, read at run time.
        A name that is something here keeps its meaning, even when o has a property of that name at run time
        (Flash finds o's first). None when a function inside the body names such a property (the closure
        would have to keep o)"""
        unknown = set()

        def is_unknown(x):
            if x.name in unknown:
                return True
            todos, undefined, pre = len(self.todos), len(getattr(self, "undefined", ())), self.pre
            self.pre = []
            try:
                c = self.name(Node("Name", x.line, name=x.name)).c
            finally:
                del self.todos[todos:]
                if hasattr(self, "undefined"):
                    del self.undefined[undefined:]
                self.pre = pre
            if c.startswith(("AS2C_TODO(", "AS2C_MISSING_API(", "as3_undefined_name(")):
                unknown.add(x.name)
                return True
            return False

        self.with_count = getattr(self, "with_count", 0) + 1
        tmp = "with_%d" % self.with_count
        nested = []

        def copy(x, callee=False):
            if isinstance(x, Node):
                if x.kind == "Name":
                    if callee or not is_unknown(x):
                        return x
                    return Node("Member", x.line, object=Node("Name", x.line, name=tmp), name=x.name)
                if x.kind in ("FunctionExpr", "Function"):
                    if any_unknown(x):
                        nested.append(x)
                    return x
                if x.kind == "With":
                    return x  # its own object and body: translated as they are, after this with's names
                y = Node(x.kind, x.line)
                for k, v in x.__dict__.items():
                    if k not in ("kind", "line"):
                        # a called name (`f()`) is left as it is: a global function or a method is not found by name()
                        setattr(y, k, copy(v, callee=(x.kind == "Call" and k == "callee")))
                return y
            if isinstance(x, list):
                return [copy(v) for v in x]
            if isinstance(x, tuple):
                return tuple(copy(v) for v in x)
            return x

        def any_unknown(x):
            if isinstance(x, Node):
                if x.kind == "Name" and x.name not in self.fn_locals and is_unknown(x):
                    return True
                return any(any_unknown(v) for k, v in x.__dict__.items() if k not in ("kind", "line", "callee"))
            if isinstance(x, (list, tuple)):
                return any(any_unknown(v) for v in x)
            return False

        body = copy(n.body)
        if nested:
            self.with_count -= 1
            return None
        cname = self.declare(tmp, "*")
        out = self.with_pre(ind, "%s%s;" % (ind, self.wb_assign(cname, "Any", self.conv(obj, "*", "Any"), cname in self.env_cnames)))
        out.append("%sif (any_is_null(%s)) { as3_null_error(); } /* with (null): TypeError #1009 */" % (ind, cname))
        self.scopes.append({})
        out += [ind + "{"] + self.block_lines(body, ind + "\t") + [ind + "}"]
        self.scopes.pop()
        return out

    def with_names(self, node, objects):
        """a copy of node where a Name that is an instance member of a with object's class is that object's
        member: objects = [(variable, class)], the innermost first. An inner with statement gets the list
        for its own body (its object comes first there). None when a nested function names such a member
        (the closure would have to keep the with object)"""
        w = self.w
        nested = []

        def holder(name):
            # the variable that holds the with object, or the class's own name node for a with on a class
            for tmp, t in objects:
                m = w.find(t, name) or w.find(t, name + "=")
                if m is not None and m.static == isinstance(tmp, Node) and visible(m):
                    return tmp
            return None

        def holder_node(tmp, line):
            return tmp if isinstance(tmp, Node) else Node("Name", line, name=tmp)

        def names_instance_member(x, hidden):
            # a name in a nested function that is a member of a with object kept in a variable (the closure
            # would have to keep that object). A with on a class keeps nothing: its names are rewritten inside too
            if isinstance(x, Node):
                if x.kind == "Name" and x.name not in hidden and not isinstance(holder(x.name), (Node, type(None))):
                    return True
                return any(names_instance_member(v, hidden) for k, v in x.__dict__.items() if k not in ("kind", "line"))
            if isinstance(x, (list, tuple)):
                return any(names_instance_member(v, hidden) for v in x)
            return False

        def own_names(fn):
            # a nested function's parameters and variables: they come before the with object in its scope chain
            if fn.kind == "FunctionExpr":
                fn = fn.function
            names = {getattr(p, "name", None) for p in (getattr(fn, "params", None) or ())}
            if getattr(fn, "name", None):
                names.add(fn.name)

            def walk(x):
                if isinstance(x, Node):
                    if x.kind in ("FunctionExpr", "Function"):
                        return
                    if x.kind == "VarDecl":
                        names.update(d[0] for d in x.decls)
                    for k, v in x.__dict__.items():
                        if k not in ("kind", "line"):
                            walk(v)
                elif isinstance(x, (list, tuple)):
                    for v in x:
                        walk(v)
            walk(getattr(fn, "body", None))
            return names

        def visible(m):
            # a name is looked up on the with object with the namespaces open where the code is: a private
            # member of the code's own class only, a protected one of that class or an ancestor of it
            if m.access == "'p'":
                return m.owner is self.cls
            if "protected" in (getattr(m.node, "mods", None) or ()):
                return self.cls is not None and w.is_subclass(self.cls.name, m.owner.name)
            return True

        def names_member(x):
            if isinstance(x, Node):
                if x.kind == "Name" and holder(x.name) is not None:
                    return True
                return any(names_member(v) for k, v in x.__dict__.items() if k not in ("kind", "line"))
            if isinstance(x, (list, tuple)):
                return any(names_member(v) for v in x)
            return False

        hidden = set()

        def copy(x):
            nonlocal hidden
            if isinstance(x, Node):
                if x.kind == "Name":
                    tmp = None if x.name in hidden else holder(x.name)
                    return x if tmp is None else Node("Member", x.line, object=holder_node(tmp, x.line), name=x.name)
                if x.kind in ("FunctionExpr", "Function"):
                    inner = hidden | own_names(x)
                    if names_instance_member(x, inner):
                        nested.append(x)
                        return x
                    if not names_member(x):
                        return x
                    saved, hidden = hidden, inner
                    try:
                        fn = x.function if x.kind == "FunctionExpr" else x
                        g = Node(fn.kind, fn.line)
                        g.__dict__.update({k: (copy(v) if k == "body" else v) for k, v in fn.__dict__.items() if k not in ("kind", "line")})
                    finally:
                        hidden = saved
                    if x.kind == "FunctionExpr":
                        y = Node(x.kind, x.line)
                        y.__dict__.update({k: v for k, v in x.__dict__.items() if k not in ("kind", "line")})
                        y.function = g
                        return y
                    return g
                y = Node(x.kind, x.line)
                if x.kind == "With":
                    # its object here, its body when it is translated (after its own object's members)
                    y.__dict__.update({k: v for k, v in x.__dict__.items() if k not in ("kind", "line")})
                    y.object = copy(x.object)
                    y.with_outer = objects
                    return y
                y.__dict__.update({k: copy(v) for k, v in x.__dict__.items() if k not in ("kind", "line")})
                return y
            if isinstance(x, list):
                out = []
                for v in x:
                    out += var_parts(v) if isinstance(v, Node) and v.kind == "VarDecl" else [copy(v)]
                return out
            if isinstance(x, tuple):
                return tuple(copy(v) for v in x)
            return x

        def var_parts(x):
            # var x = v where x is a member of the object: the variable is the function's, but the value is written
            # to the name as it is found here, the object's member (T_WithVar)
            if all(d[2] is None or d[0] in hidden or holder(d[0]) is None for d in x.decls):
                return [copy(x)]
            parts = []
            for name, typ, init in x.decls:
                tmp = None if init is None or name in hidden else holder(name)
                d = Node("VarDecl", x.line)
                d.__dict__.update({k: v for k, v in x.__dict__.items() if k not in ("kind", "line")})
                d.decls = [(name, typ, None if tmp is not None else copy(init))]
                parts.append(d)
                if tmp is not None:
                    target = Node("Member", x.line, object=holder_node(tmp, x.line), name=name)
                    parts.append(Node("Expr", x.line, expr=Node("Assign", x.line, op="=", target=target, value=copy(init))))
            return parts

        body = copy(node)
        return None if nested else body

    def s_DoWhile(self, n, ind):
        info = self.begin_label(n)
        self.scopes.append({})
        body = self.block_lines(n.body, ind + "\t")
        self.scopes.pop()
        c, cpre = self.cond_with_pre(n.cond)
        if cpre:
            # for (first = true;; ) { if (!first) { pre; if (!cond) break; } first = false; body }: the
            # condition with its statements after each pass, `continue` included
            first = self.new_tmp("bool")
            out = [ind + "for (%s = true;; ) {" % first, ind + "\tif (!%s) {" % first] + [ind + "\t\t" + p for p in cpre] + \
                [ind + "\t\tif (!(%s))" % c, ind + "\t\t\tbreak;", ind + "\t}", ind + "\t%s = false;" % first] + body
            return self.end_label(out, ind, info)
        out = [ind + "do {"] + body
        if info is not None:
            out.append(ind + "\t" + info["cont"] + ": ;")
            out.append("%s} while (%s);" % (ind, c))
            out.append(ind + info["end"] + ": ;")
            self.loop_labels.pop()
        else:
            out.append("%s} while (%s);" % (ind, c))
        return out

    @staticmethod
    def plain_statement(line):
        """one C expression statement (`x = f();`): it can be a clause of a for's head"""
        t = line.strip()
        return t.endswith(";") and not re.match(r"(for|if|else|while|do|switch|return|break|continue|goto)\b|[{}]", t) \
            and not re.match(r"\w+\s*:\s*;$", t)  # a label (`_lbl3_cont: ;`)

    def s_For(self, n, ind):
        info = self.begin_label(n)
        out = []
        init = ""
        if n.init is not None:
            if n.init.kind == "VarDecl":
                lines = self.s_VarDecl(n.init, "")
                if all(self.plain_statement(l) for l in lines):
                    init = ", ".join(l.strip().rstrip(";") for l in lines)
                else:
                    # statements made before the value (an E4X filter's loop: x_Filter) cannot go into the
                    # for's first clause, joined by commas they did not compile (T_ForVarFilter). The variable
                    # is the function's in AS3 (hoisted), so its first value can as well be set before the loop.
                    out += [ind + l for l in lines]
            else:
                init = self.strip_paren(self.expr(n.init).c)
        out += [ind + p for p in self.pre]
        self.pre = []
        cond, cpre = self.cond_with_pre(n.cond) if n.cond is not None else ("", [])
        step, spre = self.expr_with_pre(n.step) if n.step is not None else ("", [])
        if cpre or spre:
            # statements before the condition or the step (cond_with_pre): for (init, first = true;; ) {
            # if (!first) { step } first = false; if (!cond) break; body }; `continue` runs the step and the test
            first = self.new_tmp("bool")
            out.append("%sfor (%s%s = true;; ) {" % (ind, init + ", " if init else "", first))
            if step:
                out += [ind + "\tif (!%s) {" % first] + [ind + "\t\t" + p for p in spre] + [ind + "\t\t%s;" % step, ind + "\t}"]
            out.append(ind + "\t%s = false;" % first)
            if cond:
                out += [ind + "\t" + p for p in cpre] + [ind + "\tif (!(%s))" % cond, ind + "\t\tbreak;"]
        else:
            out.append("%sfor (%s; %s; %s) {" % (ind, init, cond, step))
        self.scopes.append({})
        out += self.block_lines(n.body, ind + "\t")
        self.scopes.pop()
        return self.end_label(out, ind, info)

    def searched_for(self, n, target, var):
        """for each (o in list) { if (o == v ..) { .. } } and nothing else in it: v, as an Any (as3rt.c List_skipTo). What is not == v has
        no effect, so it need not be looked at one by one. None: another loop, or a v that is not a plain local"""
        body = n.body
        while body.kind == "Block" and len(body.body) == 1:
            body = body.body[0]
        if not n.each or body.kind != "If" or body.other is not None or target.kind != "Name":
            return None
        cond = body.cond
        while cond.kind == "Paren" or cond.kind == "Binary" and cond.op == "&&":  # (the first of them is asked first)
            cond = cond.value if cond.kind == "Paren" else cond.a
        if cond.kind != "Binary" or cond.op not in ("==", "==="):
            return None
        sides = [cond.a, cond.b]
        if any(s.kind != "Name" or self.lookup_local(s.name) is None for s in sides) or not re.match(r"^\w+$", var.c):
            return None
        other = [s for s in sides if s.name != target.name]
        if len(other) != 1:
            return None
        v = self.expr(other[0])
        if not re.match(r"^\w+$", v.c) or (v.ct or self.ctype(v.t)) in ("Number", "int32_t", "uint32_t", "bool", "const char *"):
            return None
        return self.conv(v, "*", "Any")

    def s_ForIn(self, n, ind):
        info = self.begin_label(n)
        obj = self.expr(n.object)
        if obj.kind == "attr" and obj.val is not None:
            # for each (a in x.@*): the attribute nodes, not the letters of their text (T_XmlAttrList)
            obj = E(self.attr_list(obj), "XMLList", "As3List *")
        oct_ = obj.ct or self.ctype(obj.t)
        self.tmp += 1
        i, lst = "_i%d" % self.tmp, "_l%d" % self.tmp
        self.hoisted.append("uint32_t %s;" % i)
        self.hoisted.append("As3List *%s;" % lst)
        if n.decl is not None:
            name, typ, _ = n.decl.decls[0]
            var = E(self.declare(name, typ), typ, self.ctype(typ))
            target = Node("Name", n.line, name=name)
        else:
            var = self.expr(n.target)
            target = n.target

        def store(item):
            """the loop variable = item. Anything but a C local is an ordinary assignment (a field with a setter or
            a write barrier, a variable a closure uses, `for (list[list.length] in o)`)"""
            if target.kind == "Name" and self.lookup_local(target.name) is not None and re.match(r"^\w+$", var.c):
                return ["%s\t%s = %s;" % (ind, var.c, self.conv(item, var.t, var.ct))]
            value = Node("CText", n.line, c=item.c, t=item.t, ct=item.ct)
            return self.stmt(Node("Expr", n.line, expr=Node("Assign", n.line, op="=", target=target, value=value)), ind + "\t")
        if n.each and oct_ in ("As3Array", "As3Array *"):
            arr = ("&%s" % obj.c) if oct_ == "As3Array" else obj.c
            out = self.with_pre(ind, "%sfor (%s = 0; %s < (%s)->length; %s++) {" % (ind, i, i, arr, i))
            item = E("As3Array_get(%s, %s)" % (arr, i), "*ptr", "void *")
            out += store(item)
            self.scopes.append({})
            out += self.block_lines(n.body, ind + "\t")
            self.scopes.pop()
            return self.end_label(out, ind, info)
        start = ""
        if n.each:
            src = ("list_values(%s)" % obj.c if obj.t == "Array" else obj.c) if oct_ == "As3List *" else \
                "any_values(%s)" % self.conv(obj, "*", "Any")
        else:
            over, deletes = "_o%d" % self.tmp, "_d%d" % self.tmp
            self.hoisted.append("Any %s;" % over)
            self.hoisted.append("uint32_t %s;" % deletes)
            start = "%s = %s, %s = as3_dictDeletes, " % (over, self.conv(obj, "*", "Any"), deletes)
            src = "any_keys(%s)" % over
        out = self.with_pre(ind, "%sfor (%s%s = %s, %s = 0; %s != NULL && %s < %s->length; %s++) {" % (ind, start, lst, src, i, lst, i, lst, i))
        if not n.each:
            # what was removed since the loop began is not visited
            out.append("%s\tif (any_key_gone(%s, %s, %s, %s)) {" % (ind, over, lst, i, deletes))
            out.append("%s\t\tcontinue;" % ind)
            out.append("%s\t}" % ind)
        item = E("List_get(%s, %s)" % (lst, i), "*", "Any")
        wanted = self.searched_for(n, target, var)
        if wanted is not None:
            out.append("%s\t%s = List_skipTo(%s, %s, %s);" % (ind, i, lst, i, wanted))
        if n.each:
            # an Array's holes (`members.length = 10` leaves 0..9 unset: Flixel 2.55 FlxGroup) are not
            # enumerated by for each (as3rt.c any_keys: nor by for in); an item SET to undefined is
            # ([undefined, 42]: audit LSCAN-11, as3rt.h ANYBOX_T_UNDEF_SET)
            out.append("%s\tif (!list_has_item(%s, %s))" % (ind, lst, i))
            out.append("%s\t\tcontinue;" % ind)
        out += store(item)
        self.scopes.append({})
        out += self.block_lines(n.body, ind + "\t")
        self.scopes.pop()
        return self.end_label(out, ind, info)

    def s_Switch(self, n, ind):
        v = self.expr(n.value)
        vct = v.ct or self.ctype(v.t)
        # a C switch only for whole numbers the value's type can hold, each once: case 5.5 does not compile,
        # case 4294967295 on an int matched -1, and a repeated case is a C error (AS3: the first one wins).
        # Anything else takes the general form below (code scan KS-19).
        def case_num(c):
            t = c.text.lower()
            try:
                return int(t, 16) if t.startswith("0x") else float(t)
            except ValueError:
                return None
        lo, hi = (-2 ** 31, 2 ** 31 - 1) if vct == "int32_t" else (0, 2 ** 32 - 1)
        nums = [case_num(c) for c, _ in n.cases if c is not None and c.kind == "Num"]
        # math.isfinite first: 1e999 is inf and int(inf) stopped the tool (audit CODE_REVIEW_TOOLS_C 2026-12-08)
        simple = vct in ("int32_t", "uint32_t") and all(c is None or c.kind == "Num" for c, _ in n.cases) and \
            all(x is not None and math.isfinite(x) and x == int(x) and lo <= x <= hi for x in nums) and len(set(nums)) == len(nums)
        out = []
        if simple:
            out += self.with_pre(ind, "%sswitch (%s) {" % (ind, v.c))
            for c, body in n.cases:
                if c is None:
                    label = "default"
                else:
                    x = int(case_num(c))
                    label = "%du" % x if x > 0x7fffffff else str(x)
                out.append("%scase %s:" % (ind, label) if c is not None else ind + "default:")
                self.scopes.append({})
                for s in body:
                    out += self.stmt(s, ind + "\t")
                self.scopes.pop()
            return out + [ind + "\t;", ind + "}"]  # `;`: a label must be followed by a statement
        # general form: find the case first, then a C switch over its number (keeps fall-through)
        self.tmp += 1
        sel = "_s%d" % self.tmp
        self.hoisted.append("int %s;" % sel)
        tv = self.new_tmp(vct)
        out += self.with_pre(ind, "%s%s = %s;" % (ind, tv, v.c))
        tests = []
        default = -1
        for k, (c, body) in enumerate(n.cases):
            if c is None:
                default = k
                continue
            ce = self.expr(c)
            eq = self.x_Binary_eq(E(tv, v.t, vct), ce)
            if eq == "false":
                # the case can never match, but its expression still runs when the cases before it did not
                # match (a call: audit EKT-09, 2026-11-25)
                eq = "((void)(%s), false)" % ce.c
            tests.append("%s ? %d" % (eq, k))
        # the case expressions' setup lines (pre) run before the selector is read
        out += self.with_pre(ind, "%s%s = %s : %d;" % (ind, sel, " : ".join(tests) if tests else "0 ? 0", default))
        out.append("%sswitch (%s) {" % (ind, sel))
        for k, (c, body) in enumerate(n.cases):
            out.append("%scase %d:" % (ind, k))
            self.scopes.append({})
            for s in body:
                out += self.stmt(s, ind + "\t")
            self.scopes.pop()
        return out + [ind + "\t;", ind + "}"]

    def s_Return(self, n, ind):
        leave = [ind + x for x in self.try_leaves(())]
        if n.value is None:
            if self.fn_rct != "void":
                # `return;` in a function with a return type: AS3 gives undefined (as the type's value)
                return leave + [ind + "return %s;" % self.default_value(self.fn_rtype)]
            return leave + [ind + "return;"]
        e = self.expr(n.value)
        rt = self.fn_rtype
        if rt == "void":
            return self.with_pre(ind, "%s%s;" % (ind, e.c)) + leave + [ind + "return;"]
        if leave:
            # the value first (it may throw: still inside the try), then leave the try bodies
            ct = self.fn_rct
            return self.with_pre(ind, "%s{ %s%s_ret = %s;" % (ind, ct, "" if ct.endswith("*") else " ", self.conv(e, rt, ct))) + \
                leave + [ind + "return _ret; }"]
        return self.with_pre(ind, "%sreturn %s;" % (ind, self.conv(e, rt, self.fn_rct)))

    def s_Labelled(self, n, ind):
        """`label: statement` where the statement is no loop: `break label` goes to its end"""
        info = self.begin_label(Node("Label", n.line, label=n.label))
        out = self.stmt(n.body, ind)
        self.loop_labels.pop()
        if any("goto %s;" % info["end"] in x for x in out):
            out.append(ind + info["end"] + ": ;")
        return out

    def s_Break(self, n, ind):
        label = getattr(n, "label", None)
        if label:
            for info in reversed(self.loop_labels):
                if info["label"] == label:
                    return [ind + x for x in self.try_leaves_to(info["ctl"] + 1)] + [ind + "goto %s;" % info["end"]]
            return [ind + self.todo(n, "break label %s" % label) + ";"]
        return [ind + x for x in self.try_leaves(("loop", "switch"))] + [ind + "break;"]

    def s_Continue(self, n, ind):
        label = getattr(n, "label", None)
        if label:
            for info in reversed(self.loop_labels):
                if info["label"] == label:
                    return [ind + x for x in self.try_leaves_to(info["ctl"] + 1)] + [ind + "goto %s;" % info["cont"]]
            return [ind + self.todo(n, "continue label %s" % label) + ";"]
        return [ind + x for x in self.try_leaves(("loop",))] + [ind + "continue;"]

    def s_Throw(self, n, ind):
        e = self.conv(self.expr(n.value), "*", "Any")
        return self.with_pre(ind, "%sas3_throw(%s);" % (ind, e))

    def s_Try(self, n, ind):
        """try / catch / finally with setjmp/longjmp (as3/as3rt.h As3Try): as3_throw jumps to the innermost
        try. A catch runs when the error's type matches (`e:Error` or no type: every error); else the error
        goes on to the next try out, after the finally block. Locals of such a function are volatile
        (emit_function: their values must survive the jump)."""
        self.tmp += 1
        t = "_try%d" % self.tmp
        out = [ind + "{", ind + "\tAs3Try %s;" % t, ind + "\tbool %s_pass = false;" % t, ind + "\tas3_try_enter(&%s);" % t,
               ind + "\tif (setjmp(%s.jb) == 0) {" % t]
        self.ctl.append(CtlTry(n.final))
        try:
            out += self.block_lines(n.body, ind + "\t\t")
        finally:
            self.ctl.pop()
        out.append(ind + "\t\tas3_try_leave();")
        out.append(ind + "\t}")
        for (name, typ, block) in n.catches:
            # any value can be thrown (throw "text", throw 5, throw new RangeError()): a catch matches by
            # the value's type, as AS3 does. The variable has the catch's type (e.message is a field).
            err = "%s.error" % t
            if typ in ("*", "Object", None):
                test, vt = "true", "*"
            elif typ in PRIM_CT:
                tests = {
                    "String": "any_is_str(%s)",
                    "Boolean": "any_is_bool(%s)",
                    "int": "any_is_int(%s)",
                    "uint": "any_is_uint(%s)",
                    "Number": "any_is_num(%s)",
                    "Array": "as3_is(any_to_inst(%s), &As3List_class)",
                    "XMLList": "as3_is(any_to_inst(%s), &As3List_class)",
                    "XML": "as3_is(any_to_inst(%s), &As3Xml_class)",
                    "Dictionary": "as3_is(any_to_inst(%s), &As3Dict_class)",
                    "ByteArray": "as3_is(any_to_inst(%s), &As3Bytes_class)",
                    "Function": "as3_is(any_to_inst(%s), &As3Closure_class)",
                    "Class": "(%s.tag == ANY_T_CLASS)",
                }
                test = tests.get(typ, "any_is_num(%s)") % err
                vt = typ
            elif typ in self.w.classes and not self.w.classes[typ].builtin:
                ci = self.w.classes[typ]
                test = ("as3_is_%s(any_to_inst(%s))" % (typ, err)) if ci.interface else ("as3_is(any_to_inst(%s), &%s_class)" % (err, typ))
                vt = typ
            else:
                test, vt = "((void)%s, false)" % self.todo(n, "catch of type %s" % typ), "*"  # never matches
            vct = self.ctype(vt)
            out.append(ind + "\telse if (%s) {" % test)
            cap = self.captured_map.get(name)
            if cap is not None and self.scopes[0].get(name) == cap:
                # used by a closure: the variable is the environment's (setup_env, catch_vars)
                self.scopes.append({name: cap})
                # (with the barrier: the environment may be old by now, and the error is young: T_ScanLang, 2026-12-24)
                out.append(ind + "\t\t%s;" % self.wb_assign(cap[1], self.ctype(cap[0]), self.conv(E(err, "*", "Any"), cap[0], self.ctype(cap[0])), True))
            else:
                self.scopes.append({name: (vt, lid(name))})
                out.append(ind + "\t\t%s%s%s = %s;" % (vct, "" if vct.endswith("*") else " ", lid(name), self.conv(E(err, "*", "Any"), vt, vct)))
                out.append(ind + "\t\t(void)%s;" % lid(name))
            if n.final is None:
                out += self.block_lines(block, ind + "\t\t")
            else:
                # an error thrown in the catch body still runs the finally block, then goes on out:
                # the catch body has a try of its own; a jump out of it runs the finally (leave_tries)
                c2 = "%s_c" % t
                out += [ind + "\t\tAs3Try %s;" % c2, ind + "\t\tas3_try_enter(&%s);" % c2,
                        ind + "\t\tif (setjmp(%s.jb) == 0) {" % c2]
                self.ctl.append(CtlTry(n.final))
                try:
                    out += self.block_lines(block, ind + "\t\t\t")
                finally:
                    self.ctl.pop()
                out += [ind + "\t\t\tas3_try_leave();", ind + "\t\t} else {",
                        ind + "\t\t\t%s.error = %s.error;" % (t, c2), ind + "\t\t\t%s_pass = true;" % t, ind + "\t\t}"]
            self.scopes.pop()
            out.append(ind + "\t}")
        out.append(ind + "\telse")
        out.append(ind + "\t\t%s_pass = true; /* no catch for this error: on to the next try, after finally */" % t)
        if n.final is not None:
            out += [ind + "\t/* finally */ {"] + self.block_lines(n.final, ind + "\t\t") + [ind + "\t}"]
        out.append(ind + "\tif (%s_pass)" % t)
        out.append(ind + "\t\tas3_throw(%s.error);" % t)
        out.append(ind + "}")
        return out

    def s_LocalFunction(self, n, ind):
        return []  # made at the start of the function (setup_env): AS3 hoists function declarations

    # ------------------------------------------------------------ closures
    # AS3 functions are closures: a function expression or a local function sees the variables of the
    # functions around it (alive after they return) and the method's object. ax3 and as3-js leave
    # that to Haxe / JS. In C (closure conversion): every function that contains such functions gets
    # an environment struct on the heap (`_env`) holding the variables they use (and `self`, and `up`:
    # the environment around it); the variables live only there, for the function and its closures
    # alike. A nested function is a C function whose first argument is that environment (`_penv`),
    # plus a thunk for any_callv; its value is any_fn3(_env, fn, thunk). A typed nested function
    # (function (a:FlxObject, b:FlxObject):Boolean) has the C shape of an engine callback as well.
