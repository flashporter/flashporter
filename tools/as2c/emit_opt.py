"""The optimisations of the emitted C lines: a responsibility group of the Emitter (emit.py).

Each takes C text the emitter wrote and writes it another way with the same behaviour, cheaper:
a dynamic site's caches, a Rectangle kept in the item, an XML list made once for one look...
They are mixed into Emitter (class Emitter(EmitOptimize)) and use its helpers (split_args).
"""
import re


class EmitOptimize:
    def site_caches(self, lines, start=0):
        """each dyn_get_in / dyn_set_in / dyn_callv_in of a function body -> dyn_get_site / dyn_set_site /
        dyn_callv_site with a `static As3DynSite` of its own (as3/as3rt.h). start: the sites already named
        before it in this class (the expression's, _dxN). Returns (declarations, lines)."""
        decls = []
        pattern = re.compile(r"(?<![A-Za-z0-9_$])(dyn_get_in|dyn_set_in|dyn_callv_in|List_seek_in)\(")

        def rewrite(line):
            out = []
            i = 0
            quote = None
            while i < len(line):
                ch = line[i]
                if quote:
                    out.append(ch)
                    if ch == "\\" and i + 1 < len(line):
                        out.append(line[i + 1])
                        i += 2
                        continue
                    if ch == quote:
                        quote = None
                    i += 1
                    continue
                if ch in "\"'":
                    quote = ch
                    out.append(ch)
                    i += 1
                    continue
                m = pattern.match(line, i)
                if m is not None:
                    name = "_ds%d" % (start + len(decls) + 1)
                    decls.append("\tstatic As3DynSite %s;" % name)
                    out.append("%s(&%s, " % (m.group(1).replace("_in", "_site"), name))
                    i = m.end()
                    continue
                out.append(ch)
                i += 1
            return "".join(out)
        out = [rewrite(line) for line in lines]
        return decls, [self.bool_sites(line) for line in out]

    @staticmethod
    def closing(text, j):
        """the index behind the `)` that closes the `(` before text[j]; -1: none in the line"""
        depth, quote = 1, None
        while j < len(text):
            ch = text[j]
            if quote:
                if ch == "\\":
                    j += 1
                elif ch == quote:
                    quote = None
            elif ch in "\"'":
                quote = ch
            else:
                depth += (ch == "(") - (ch == ")")
                if depth == 0:
                    return j + 1
            j += 1
        return -1

    def push_rect(self, line):
        """the statement `a.push(new Rectangle(x, y, w, h))`: the rectangle in the item, as for a[i] = (x_Assign). The
        older FlxTilemap makes _rects so (Level Up!: one for each of 46 000 tiles, five maps; 2026-12-04)"""
        m = re.match(r"(\t+)List_push\((.*), any_rect\(Rectangle_alloc\((.*)\)\)\);$", line)
        if m is None or "Rectangle_alloc(" in m.group(2) or self.closing(line, m.end(1) + len("List_push(")) != len(line) - 1:
            return line
        args = self.split_args(m.group(3))
        if len(args) != 4:
            return line
        return "%sList_pushNewRect(%s, %s);" % (m.group(1), m.group(2), ", ".join(args))

    # the maker of an object of a VALUE_STRUCTS class -> the C function that gives the same as a value (flash/flash.h)
    STACK_MAKERS = {"Point_alloc": "Point_new", "Rectangle_alloc": "Rectangle_new",
                    **{n: "value_" + n for n in ("Point_add", "Point_subtract", "Point_clone", "Point_interpolate", "Point_polar",
                                                "Rectangle_clone", "Rectangle_intersection", "Rectangle_union", "Matrix_clone",
                                                "Matrix_transformPoint", "Matrix_deltaTransformPoint")}}
    # engine functions that only look at (or change) such an object during the call: none keeps the pointer or gives it back
    STACK_USERS = {"%s_%s" % (c, n) for c, names in (
        ("Point", "add subtract clone interpolate get_length equals offset setTo copyFrom normalize distance toString"),
        ("Rectangle", "clone intersection union isEmpty setEmpty copyFrom setTo offset offsetPoint equals inflate inflatePoint "
                      "containsPoint containsRect intersects contains toString get_right get_bottom get_left get_top "
                      "get_topLeft get_bottomRight get_size set_right set_bottom set_left set_top set_topLeft set_bottomRight set_size"),
        ("Matrix", "clone transformPoint deltaTransformPoint identity translate scale rotate concat copyFrom setTo invert "
                   "createBox createGradientBox toString"),
        ("ColorTransform", "concat get_color toString"),
        ("BitmapData", "draw colorTransform")) for n in names.split()} | {n for n in STACK_MAKERS.values() if n.startswith("value_")}
    STACK_CAST = r"\((?:const )?(?:Point|Rectangle|Matrix|ColorTransform) \*\)"

    def argument_of(self, line, at):
        """the function whose argument begins at line[at] (`f(a, <at>...`), or None"""
        opened, quote, j = [], None, 0
        while j < at:
            ch = line[j]
            if quote:
                if ch == "\\":
                    j += 1
                elif ch == quote:
                    quote = None
            elif ch in "\"'":
                quote = ch
            elif ch in "([{":
                opened.append(j)
            elif ch in ")]}":
                if not opened:
                    return None
                opened.pop()
            j += 1
        if quote or not opened or line[opened[-1]] != "(" or not re.search(r"(?:\(|, )$", line[:at]):
            return None
        m = re.search(r"(\w+)$", line[:opened[-1]])
        return m.group(1) if m is not None else None

    def stack_value(self, call):
        """the C text of the value for `Point_alloc(...)`, `Matrix_clone(...)`, `as3_copy((Matrix[]){...}, sizeof(Matrix))`: (type,
        value), or None. The whole text has to be the one call"""
        m = re.match(r"(\w+)\(", call)
        if m is None or self.closing(call, m.end()) != len(call):
            return None
        if m.group(1) in self.STACK_MAKERS:
            name = self.STACK_MAKERS[m.group(1)]
            typ = "Point" if name.endswith("ransformPoint") else name.replace("value_", "").split("_")[0]
            return typ, name + call[m.end() - 1:]
        m = re.match(r"as3_copy\(\((Matrix|ColorTransform)\[\]\)\{(.*)\}, sizeof\(\1\)\)$", call)
        if m is None:
            return None
        return m.group(1), "(%s)%s" % (m.group(1), m.group(2)) if m.group(2).startswith("{") else m.group(2)

    def stack_arguments(self, line):
        """`Point_distance(p, (const Point *)Point_alloc(1, 1))`: the object nobody can see after the call is made on the C stack;
        `(Matrix_transformPoint(m, p))->x`: only the number is asked for"""
        k = 0
        pattern = re.compile(r"(%s)?((?:%s|as3_copy)\()" % (self.STACK_CAST, "|".join(self.STACK_MAKERS)))
        while True:
            m = pattern.search(line, k)
            if m is None:
                return line
            k = m.start(2) + 1
            if m.start() > 0 and (line[m.start() - 1].isalnum() or line[m.start() - 1] == "_"):
                continue
            end = self.closing(line, m.end())
            if end < 0:
                continue
            field = re.match(r"\)->(\w+)(?!\w|\()", line[end:])
            if field is not None and re.search(r"(?<![&\w])\($", line[:m.start()]) and not re.match(r" *([-+*/%&|^]|<<|>>)?=(?!=)|\+\+|--", line[end + field.end():]):
                made = self.stack_value(line[m.start(2):end])
                if made is not None:
                    value = "(%s)%s" % made if made[1].startswith("{") else made[1]
                    line = line[:m.start()] + value + ")." + field.group(1) + line[end + field.end():]
                    continue
            if line[end:end + 1] not in (",", ")") or self.argument_of(line, m.start()) not in self.STACK_USERS:
                continue
            made = self.stack_value(line[m.start(2):end])
            if made is not None:
                new = "(%s[]){%s}" % made
                line = line[:m.start(2)] + new + line[end:]
                k = m.start(2) + len(made[0]) + 4

    def stack_locals(self, body, names):
        """`var p:Point = new Point(x, y)` of a function that never hands p on (only its fields, and calls that look at it): the
        object is a C variable instead of a block of the collector's memory. names: the C names of the function's locals of
        these types -> the class. Text, not the tree: whatever a line does with the name that is not listed here keeps the
        object where it was. -> (declarations, body) (T_StackStructs)"""
        decls = []
        for name, typ in names:
            word = re.compile(r"(?<![\w.])%s\b" % re.escape(name))
            made, ok = {}, True
            for i, line in enumerate(body):
                rest = 0
                m = re.match(r"(\t+)%s = (.*);$" % re.escape(name), line)
                if m is not None:
                    value = self.stack_value(m.group(2))
                    if value is not None and value[0] == typ:
                        made[i] = "%s%s = %s, %s = &%s;" % (m.group(1), name + "_onStack", value[1], name, name + "_onStack")
                    elif m.group(2) != "NULL":
                        ok = False
                        break
                    rest = m.start(2)
                for u in word.finditer(line, rest):
                    if not self.stack_use(line, u.start(), u.end()):
                        ok = False
                        break
                if not ok:
                    break
            if ok and made:
                decls.append("\t%s %s_onStack;" % (typ, name))
                body = [made.get(i, line) for i, line in enumerate(body)]
        return decls, body

    def stack_use(self, line, a, b):
        """line[a:b], the name of a local, is used so that nothing can keep the pointer"""
        before, after = line[:a], line[b:]
        if re.match(r" [!=]= NULL\b", after) and re.search(r"[(!&|,?:=] ?$", before):
            return True
        if re.match(r"->\w+(?!\w|\()", after):
            return not before.endswith("&")
        m = re.search(r"AS3_NN\(\w+ \*, $", before)
        if m is not None and re.match(r"\)->\w+(?!\w|\()", after):
            return not re.search(r"&\(*$", before[:m.start()])
        if before.endswith("(*") and after.startswith(")"):
            return not re.search(r"[&\w]$", before[:-2])
        if after[:1] not in (",", ")"):
            return False
        m = re.search(self.STACK_CAST + "$", before)
        return self.argument_of(line, m.start() if m is not None else a) in self.STACK_USERS

    def xml_lists(self, line):
        """`x.child(n)[i]`, `x.children().length()`, and an XMLList used as its one element: the list is made for one look
        at it, so the element or the number is asked for at once (as3rt.h Xml_childAt, Xml_childCount; T_XmlLists).
        Anodyne's patch_some_tree asks so for every object of a room, for each one of them (2026-12-04)"""
        k = 0
        while True:
            m = re.compile(r"Xml_(child|children)\(").search(line, k)
            if m is None:
                return line
            k = m.end()
            end = self.closing(line, k)
            if end < 0:
                return line
            args = line[k:end - 1] + (', "*"' if m.group(1) == "children" else "")
            before, after = line[:m.start()], line[end:]
            new = None
            head = "(int32_t)AS3_NN(As3List *, "
            if before.endswith(head) and after.startswith(")->length"):
                new = (before[:-len(head)], "Xml_childCount(%s)" % args, after[len(")->length"):])
            elif before.endswith("Xml_first(") and after.startswith(")"):
                new = (before[:-len("Xml_first(")], "Xml_childAt(%s, 0)" % args, after[1:])
            head = "((As3Xml *)any_to_obj(List_get("
            if new is None and before.endswith(head):
                i = re.match(r", (\w+)\)\)\)", after)
                if i is not None:
                    new = (before[:-len(head)], "Xml_childAt(%s, %s)" % (args, i.group(1)), after[i.end():])
            if new is None:  # the same, its operands in temporaries (ordered)
                a = re.search(r"\((_t\d+) = $", before)
                i = a and re.match(r", (_t\d+) = (\w+), \(\(As3Xml \*\)any_to_obj\(List_get\(%s, (_t\d+)\)\)\)\)" % a.group(1), after)
                if i and i.group(1) == i.group(3) and not re.search(r"\b%s\b\s*(=[^=]|\+\+|--)|(\+\+|--)\s*%s\b" % (i.group(2), i.group(2)), args):
                    new = (before[:a.start()], "Xml_childAt(%s, %s)" % (args, i.group(2)), after[i.end():])
            if new is not None:
                line = "".join(new)
                k = len(new[0]) + len("Xml_child")

    @staticmethod
    def find_outside_quotes(line, needle, start=0):
        """index of needle in line after start, skipping C string/char literals; -1 when none"""
        quote = None
        i = start
        while i < len(line):
            ch = line[i]
            if quote:
                if ch == "\\":
                    i += 2
                    continue
                if ch == quote:
                    quote = None
                i += 1
                continue
            if ch in "\"'":
                quote = ch
                i += 1
                continue
            if line.startswith(needle, i):
                return i
            i += 1
        return -1

    @staticmethod
    def bool_sites(line):
        """any_to_bool(dyn_get_site(...)) -> dyn_bool_site(...) (as3/as3rt.h), when the read is the whole argument"""
        head = "any_to_bool(dyn_get_site("
        k = EmitOptimize.find_outside_quotes(line, head)
        while k >= 0:
            j, depth, quote = k + len(head), 1, None
            while j < len(line) and depth:
                ch = line[j]
                if quote:
                    if ch == "\\":
                        j += 1
                    elif ch == quote:
                        quote = None
                elif ch in "\"'":
                    quote = ch
                else:
                    depth += (ch == "(") - (ch == ")")
                j += 1
            if depth == 0 and line[j:j + 1] == ")":
                line = line[:k] + "dyn_bool_site(" + line[k + len(head):j] + line[j + 1:]
                k = EmitOptimize.find_outside_quotes(line, head, k + 1)
            else:
                k = EmitOptimize.find_outside_quotes(line, head, k + 1)
        return line

    PURE_LOOP_FNS = frozenset({
        "List_getNum", "List_setNum",
        "AS3_INT", "AS3_UINT", "AS3_NN",
        "fabs", "fabsf", "sqrt", "sqrtf", "sin", "cos", "tan",
        "asin", "acos", "atan", "atan2", "floor", "ceil", "round",
        "fmin", "fmax", "pow", "exp", "log", "isnan", "isfinite",
        "as3_round", "as3_mod",
        # C keywords and cast-like tokens that can precede "("
        "if", "else", "while", "for", "switch", "sizeof", "return",
    })
    _CALL_RE = re.compile(r"\b([A-Za-z_]\w*)\s*\(")
    _LIST_CALL_RE = re.compile(r"\b(List_getNum|List_setNum)\(")
    _EXPR_RE = re.compile(r"^(?:self->)?[A-Za-z_]\w*$")
    _TEMP_RE = re.compile(r"^_t\d+$")

    @classmethod
    def _strip_c_strings(cls, line):
        """replace string/char literals and /* */ comments with spaces so regexes never match inside them"""
        out = []
        i, n, quote = 0, len(line), None
        while i < n:
            ch = line[i]
            if quote:
                if ch == "\\" and i + 1 < n:
                    out.append("  ")
                    i += 2
                    continue
                if ch == quote:
                    quote = None
                out.append(" ")
                i += 1
            elif ch == "/" and i + 1 < n and line[i + 1] == "*":
                end = line.find("*/", i + 2)
                if end < 0:
                    out.append(" " * (n - i))
                    break
                out.append(" " * (end + 2 - i))
                i = end + 2
            elif ch in "\"'":
                quote = ch
                out.append(" ")
                i += 1
            else:
                out.append(ch)
                i += 1
        return "".join(out)

    @classmethod
    def _resolve_list_arg(cls, line, call_start, arg0):
        """resolve arg0 of List_getNum/List_setNum to a plain local or self->field,
        following a same-line ordered temporary (`_t7 = vertices, ..., List_getNum(_t7, ...)`)"""
        a = arg0.strip()
        if cls._TEMP_RE.match(a):
            prefix = line[:call_start]
            m = re.search(r"(?<![A-Za-z0-9_])%s\s*=\s*((?:self->)?[A-Za-z_]\w*)\s*," % re.escape(a), prefix)
            if m is None or cls._TEMP_RE.match(m.group(1)):
                return None
            return m.group(1)
        if cls._EXPR_RE.match(a) and not cls._TEMP_RE.match(a):
            return a
        return None

    def _hoist_loop_block(self, block, ind):
        """hoist numeric As3List views (As3NumRo/As3NumRw) out of one pure while/for loop block.
        Returns rewritten lines or None if the loop is not eligible."""
        reads = []
        writes = []
        calls = []  # (line_idx, match_start, fn_name, resolved_expr)
        for li, raw in enumerate(block):
            clean = self._strip_c_strings(raw)
            if re.search(r"\b(goto|setjmp|longjmp)\b", clean):
                return None
            for cm in self._CALL_RE.finditer(clean):
                if cm.group(1) not in self.PURE_LOOP_FNS:
                    return None
            pos = 0
            while True:
                lm = self._LIST_CALL_RE.search(raw, pos)
                if lm is None:
                    break
                fn = lm.group(1)
                arg_start = lm.end()
                end = self.closing(raw, arg_start)
                if end < 0:
                    return None
                args = self.split_args(raw[arg_start:end - 1])
                if len(args) < 2:
                    return None
                expr = self._resolve_list_arg(raw, lm.start(), args[0])
                if expr is None:
                    if fn == "List_setNum":
                        return None  # unknown written list could alias any hoisted list
                else:
                    calls.append((li, lm.start(), fn, expr))
                    if fn == "List_setNum":
                        if expr not in writes:
                            writes.append(expr)
                    else:
                        if expr not in reads:
                            reads.append(expr)
                pos = lm.end()
        if not calls:
            return None
        # Reject any candidate whose variable/pointer itself is reassigned or has its address taken.
        all_exprs = list(dict.fromkeys(writes + reads))
        mutated = set()
        for raw in block:
            clean = self._strip_c_strings(raw)
            for expr in all_exprs:
                if re.search(r"(?<![A-Za-z0-9_>])%s\s*(?:=(?!=)|\+\+|--|\+=|-=|\*=|/=|%%=|&=|\|=|\^=|<<=|>>=)" % re.escape(expr), clean):
                    mutated.add(expr)
                if re.search(r"&\s*%s\b" % re.escape(expr), clean):
                    mutated.add(expr)
        if any(w in mutated for w in writes):
            return None  # a written list is reassigned inside the loop; abort to keep alias guards exact
        ro_list = [r for r in reads if r not in writes and r not in mutated]
        rw_list = [w for w in writes if w not in mutated]
        if not ro_list and not rw_list:
            return None
        rw_map = {expr: "_nw%d" % idx for idx, expr in enumerate(rw_list)}
        ro_map = {expr: "_nr%d" % idx for idx, expr in enumerate(ro_list)}
        # Build view declarations right before the loop inside a scoped block.
        inner = ind + "\t"
        decls = [ind + "{"]
        for idx, expr in enumerate(rw_list):
            vname = rw_map[expr]
            if idx == 0:
                decls.append("%sAs3NumRw %s = List_numRw(%s);" % (inner, vname, expr))
            else:
                cond = " && ".join("%s != %s" % (expr, prev) for prev in rw_list[:idx])
                decls.append("%sAs3NumRw %s = (%s) ? List_numRw(%s) : List_numRwAliased();" % (inner, vname, cond, expr))
        for expr in ro_list:
            vname = ro_map[expr]
            if rw_list:
                cond = " && ".join("%s != %s" % (expr, w) for w in rw_list)
                decls.append("%sconst As3NumRo %s = (%s) ? List_numRo(%s) : (As3NumRo){NULL, 0, 0};" % (inner, vname, cond, expr))
            else:
                decls.append("%sconst As3NumRo %s = List_numRo(%s);" % (inner, vname, expr))
        # Rewrite List_getNum / List_setNum calls in reverse offset order per line.
        by_line = {}
        for li, start, fn, expr in calls:
            if expr in rw_map or expr in ro_map:
                by_line.setdefault(li, []).append((start, fn, expr))
        # Single read-only list in a compact loop (e.g. BoundingVolumeBase.fromGeometry):
        # unswitch float32 vs double outside the loop so GCC -O2 keeps zero compact branches inside.
        if len(ro_list) == 1 and not rw_list and len(block) <= 45:
            def rewrite_typed(rep_fn):
                res = []
                for li, raw in enumerate(block):
                    line = raw
                    for start, fn, expr in sorted(by_line.get(li, ()), key=lambda x: x[0], reverse=True):
                        line = line[:start] + rep_fn + line[start + len(fn) + 1:]
                    res.append("\t\t" + line)
                return res
            out_u = decls + [
                "%sif (_nr0.compact == 5) {" % inner,
                "%s\tconst float *_nf0 = (const float *)_nr0.items;" % inner,
                "%s\tconst uint32_t _nl0 = _nr0.length;" % inner,
            ] + rewrite_typed("List_f32Get(_nf0, _nl0, ") + [
                "%s} else if (_nr0.compact == 2) {" % inner,
                "%s\tconst double *_nd0 = (const double *)_nr0.items;" % inner,
                "%s\tconst uint32_t _nl0 = _nr0.length;" % inner,
            ] + rewrite_typed("List_f64Get(_nd0, _nl0, ") + [
                "%s} else {" % inner,
            ] + ["\t\t" + raw for raw in block] + [
                "%s}" % inner,
                ind + "}",
            ]
            return out_u
        rewritten = []
        for li, raw in enumerate(block):
            line = raw
            for start, fn, expr in sorted(by_line.get(li, ()), key=lambda x: x[0], reverse=True):
                if fn == "List_setNum":
                    rep = "List_rwSet(&%s, " % rw_map[expr]
                elif expr in rw_map:
                    rep = "List_rwGet(%s, " % rw_map[expr]
                else:
                    rep = "List_roGet(%s, " % ro_map[expr]
                line = line[:start] + rep + line[start + len(fn) + 1:]
            rewritten.append("\t" + line)
        return decls + rewritten + [ind + "}"]

    def hoist_num_lists(self, lines):
        """hoist register-resident As3NumRo/As3NumRw views out of pure numeric while/for loops
        (as3/as3rt.h). Scans top-down so nested pure loops hoist once at the outermost eligible loop."""
        out = []
        i, n = 0, len(lines)
        while i < n:
            m = re.match(r"^(\t+)(?:while|for) \(.*\) \{$", lines[i])
            if m is not None:
                ind = m.group(1)
                close = ind + "}"
                end = -1
                for j in range(i + 1, n):
                    if lines[j] == close:
                        end = j
                        break
                if end > i:
                    block = lines[i:end + 1]
                    if any("List_getNum(" in l or "List_setNum(" in l for l in block):
                        hoisted = self._hoist_loop_block(block, ind)
                        if hoisted is not None:
                            out.extend(hoisted)
                            i = end + 1
                            continue
            out.append(lines[i])
            i += 1
        return out
