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
