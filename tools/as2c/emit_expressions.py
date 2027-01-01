"""The expressions of the Emitter (x_*): one AS3 expression node to its E (C text, AS3 type, C type).
A responsibility group of emit.py, mixed into Emitter."""
import math
import re

from emit_base import E, any_binary, NUM_CT, PRIM_CT, VALUE_STRUCTS, cstr, walk_nodes
from parse import Node



# C types of a key that is always a place a[i] can be: List_get (emit_expressions.py list_index_get)
INT_KEY_CT = ("int32_t", "int", "int16_t", "uint16_t", "uint8_t")

JOINED_KEY = re.compile(r'AS3_CAT\(("(?:[^"\\]|\\.)*"), as3_num_str\((.*)\)\)$', re.S)  # o["name" + a number]


def closes_at_end(c):
    """are the brackets of this C expression its own (none closed that it did not open)?"""
    depth = 0
    for ch in re.sub(r'"(?:[^"\\]|\\.)*"', "", c):
        depth += (ch == "(") - (ch == ")")
        if depth < 0:
            return False
    return depth == 0


class EmitExpressions:
    def dyn_site(self):
        """a new As3DynSite for a dynamic access: declared once for the class (emit_class), named _dxN"""
        self.dyn_seq += 1
        name = "_dx%d" % self.dyn_seq
        self.dyn_decls.append("static As3DynSite %s; /* a dynamic access's site */" % name)
        return name

    def x_Num(self, n):
        t = n.text
        if t.lower().startswith("0x"):
            v = int(t, 16)
            if v > 0xffffffff:  # past 32 bits: a Number (C would make it a 64-bit integer)
                return E("%d.0" % v, "Number")
            return E(t + "u" if v > 0x7fffffff else t, "uint" if v > 0x7fffffff else "int")
        # AS3 has no octal: 010 is ten. In C a leading 0 is octal (010 is eight, 08 does not compile),
        # so the zeros in front go
        if re.match(r"^\d", t):
            m = re.match(r"^0+(?=\d)", t)
            if m:
                t = t[m.end():]
        if re.match(r"^\d+$", t):
            v = int(t)
            if v > 0xffffffff:
                return E(t + ".0", "Number")
            return E(t + "u" if v > 0x7fffffff else t, "uint" if v > 0x7fffffff else "int")
        if math.isinf(float(t)):
            # 1e999 is Infinity in AS3; as C text it is past a double, which MSVC refuses (gcc warns)
            return E("INFINITY", "Number")
        return E(t if not t.endswith(".") else t + "0", "Number")

    def x_Str(self, n):
        # A string that is the name of a member of some class may be used as a member name later
        # (EventScripts.send_property_to(light, "base_x_scale", ...) -> o[prop] = v): such names
        # must be in the reflection tables, whatever object they will be used on.
        v = self.replace_texts.get(n.value, n.value) if len(n.value) >= 1000 else n.value
        # (not for tools/as2c/lib: Event.RENDER = "render" is an event name there, not a member name)
        lib = getattr(getattr(getattr(self, "cls", None), "file", None), "lib", False)
        if not lib and re.match(r"^[A-Za-z_]\w*$", v) and v in self.all_member_names():
            self.dyn_names.add(v)
        return E(cstr(v), "String")

    def x_Regex(self, n):
        if self.lib_regexp():
            # /source/flags -> new RegExp("source", "flags")
            text = n.text
            end = text.rfind("/")
            source, flags = text[1:end], text[end + 1:]
            return self.expr(Node("New", n.line, type=Node("Name", n.line, name="RegExp"),
                                  args=[Node("Str", n.line, value=source, raw=None), Node("Str", n.line, value=flags, raw=None)]))
        return E("AS3_REGEX(%s)" % cstr(n.text), "RegExp", "const char *")

    REGEXP_STRING_METHODS = {"match": "stringMatch", "search": "stringSearch", "replace": "stringReplace", "split": "stringSplit"}

    def x_Null(self, n):
        return E("NULL", "null", "void *")

    def x_Undefined(self, n):
        return E("ANY_UNDEF", "*", "Any")

    def x_True(self, n):
        return E("true", "Boolean")

    def x_False(self, n):
        return E("false", "Boolean")

    def x_This(self, n):
        if getattr(self, "nested_this", False):
            return E("_this", "*", "Any")  # a function expression: the thisArg of call / apply (emit_nested)
        if self.fn_static and self.cls is not None:
            # in a static method or a static initializer `this` is the class itself: mx.core.EdgeMetrics has
            # `static const EMPTY:EdgeMetrics = new this(0, 0, 0, 0)`, which gave `self`, undeclared there
            return self.expr(Node("Name", n.line, name=self.cls.name))
        return E("self", self.cls.name, self.cls.name + " *")

    def x_Super(self, n):
        return E("self", self.cls.extends or "Object", (self.cls.extends or "As3Object") + " *", kind="super")

    def x_Name(self, n):
        return self.name(n)

    def x_Paren(self, n):
        return self.paren_value(self.expr(n.value))

    def paren_value(self, e):
        """(x): the same value, with its origin (E.val): a setter's value, read after the call (`r = (o.p = 5)`), a
        dynamic member's site (`(d.f)()`), an XML child list's element and name (`(x.item)[1]`). Without the origin
        the translator crashed (T_ParenValue)"""
        if e.kind in ("method", "super_method"):
            # a method reference is two C values (`obj, (void *)C_m`): in parentheses it became one, and
            # `f = (o.m)` gave any_fn((o, (void *)C_m)), which did not compile
            return e
        return E("(%s)" % e.c, e.t, e.ct, e.kind, e.val)

    def x_Comma(self, n):
        es = [self.expr(i) for i in n.items]
        last = es[-1]
        if len(es) == 1:  # (x): the same value, with its origin
            return self.paren_value(last)
        # (a, o.f): the kind is not passed on. A call or store that takes the origin (a dynamic site, a
        # method) rebuilds the C from it alone and would drop `a` (T_CommaCall: the translator crashed).
        # A method reference (`obj, (void *)C_m`, two C values) becomes its Function value first.
        if last.kind in ("method", "super_method"):
            last = self.closure(last)
        elif last.kind == "setter":
            return E("(%s)" % ", ".join([e.c for e in es[:-1]] + [last.c]), last.t, last.ct, kind="setter", val=last.val)
        return E("(%s)" % ", ".join([e.c for e in es[:-1]] + [last.c]), last.t, last.ct)

    def x_Array(self, n):
        return self.with_seq(self.x_Array_inner, n)

    def x_Array_inner(self, n):
        if not n.items:
            return E("List_new()", "Array")
        table = self.constant_table(n.items)
        if table is not None:
            return E("List_of%s(%s, %d)" % (table[1], table[0], len(n.items)), "Array", "As3List *")
        values = [self.expr(i) for i in n.items]
        # numbers alone: one block of doubles that the collector does not read (a matrix, a rectangle)
        if all(v.t in ("Number", "int", "uint") for v in values):
            items = ", ".join(self.in_order_texts(n.items, [self.conv(v, "Number", "Number") for v in values], "Number"))
            return E("LIST_NUMS(%s)" % items, "Array")
        items = ", ".join(self.in_order_texts(n.items, [self.conv(v, "*", "Any") for v in values], "Any"))
        return E("LIST(%s)" % items, "Array")

    def x_VectorLit(self, n):
        """new <T>[a, b]: the items coerced to T"""
        vt = "Vector.<%s>" % n.type
        if not n.items:
            return E("Vector_make(List_new(), false)", vt, "As3List *")
        return E("Vector_make(LIST(%s), false)" % ", ".join(self.to_elem(self.expr(i), n.type) for i in n.items), vt, "As3List *")

    def x_Object(self, n):
        return self.with_seq(self.x_Object_inner, n)

    def x_Object_inner(self, n):
        if not n.items:
            return E("any_obj(Dict_new())", "Object", "Any")
        # the values, and before each the key when it is made at run time: evaluated in this order
        nodes = [x for k, v in n.items for x in ((v,) if isinstance(k, str) else (k, v))]
        texts = iter(self.in_order_texts(nodes, [self.conv(self.expr(x), "*", "Any") for x in nodes], "Any"))
        parts = ", ".join("%s, %s" % (cstr(k) if isinstance(k, str) else "any_to_str(%s)" % next(texts), next(texts))
                          for k, v in n.items)
        return E("any_obj(Dict_of(%d, %s))" % (len(n.items), parts), "Object", "Any")

    def x_XmlLit(self, n):
        if n.text is None:
            # E4X {expression}s (parse.py xml_literal): the text around them and each value, escaped as
            # XML text or written as a quoted attribute value (Xml_value), made into one literal
            parts = []
            for text, expr, attr in n.pieces:
                if text:
                    parts.append(cstr(text))
                parts.append("Xml_value(%s, %s)" % (self.conv(self.expr(expr), "*", "Any"), "true" if attr else "false"))
            if n.tail:
                parts.append(cstr(n.tail))
            return E("Xml_parseStrict(AS3_CAT(%s))" % ", ".join(parts), "XML")
        return E("Xml_parse(%s)" % cstr(n.text), "XML")

    def x_FunctionExpr(self, n):
        cname, thunk = self.emit_nested(n.function)
        return E("any_fn4(%s, (void *)%s, %s, %d)" % ("_env" if self.env else "NULL", cname, thunk, self.fn_length(n.function)),
                 "Function", "Any")

    def x_SelfFunction(self, n):
        """the function expression the code is in (parse.py: its own name inside it)"""
        return E("any_fn4(_penv, (void *)%s, %s_thunk, %d)" % (self.self_fn[0], self.self_fn[0], self.self_fn[1]), "Function", "Any")

    def array_super(self, n):
        """class L extends Array: super(5) makes 5 empty places (holes), super(a, b) the items a and b, as
        new Array(...) does: one number is a length, RangeError #1005 unless a whole number >= 0. The object
        is already an empty list (ARRAY_FIELDS). The call was dropped, arguments and all, and the length
        stayed 0 (audit CODE_REVIEW_TOOLS_C 2026-12-08, T_ArraySuperArgs). Statements before the call."""
        lst = "((As3List *)self)"

        def length_lines(num):
            # the check of List_newLength without its list: List_newLength itself only to throw
            return ["if (%s >= 0 && %s <= 4294967295.0 && %s == floor(%s)) {" % (num, num, num, num),
                    "\tList_setLength(%s, (uint32_t)%s, ANY_UNDEF);" % (lst, num), "} else {",
                    "\t(void)List_newLength(%s); /* RangeError #1005 */" % num, "}"]

        def items_line(items):
            return "List_spliceDrop(%s, 0, (int32_t)%s->length, %s);" % (lst, lst, items)
        if len(n.args) == 1:
            a = self.expr(n.args[0])
            act = a.ct or self.ctype(a.t)
            if act in NUM_CT:
                num = self.new_tmp("Number")
                self.pre += ["%s = %s;" % (num, self.conv(a, "Number", "Number"))] + length_lines(num)
                return E("(void)0", "void")
            if act == "Any":
                v = self.new_tmp("Any")
                self.pre += ["%s = %s;" % (v, a.c), "if (%s.tag == ANY_T_NUM) {" % v] + \
                    ["\t" + x for x in length_lines("%s.u.n" % v)] + ["} else {", "\t" + items_line("LIST(%s)" % v), "}"]
                return E("(void)0", "void")
        items = self.x_Array(Node("Array", n.line, items=n.args))
        self.pre.append(items_line(items.c))
        return E("(void)0", "void")

    def x_Cond(self, n):
        saved_pre = self.pre
        self.pre = []
        cond = self.expr(n.cond)
        cond_pre = self.pre
        self.pre = []
        a = self.expr(n.a)
        a_pre = self.pre
        self.pre = []
        b = self.expr(n.b)
        b_pre = self.pre
        self.pre = saved_pre
        t, ct = self.common(a, b)
        self.pre = []
        ac = self.conv(a, t, ct)
        a_post = self.pre
        self.pre = []
        bc = self.conv(b, t, ct)
        b_post = self.pre
        self.pre = []
        cond_c = self.as_bool(cond)
        cond_post = self.pre
        self.pre = saved_pre
        cond_all = cond_pre + cond_post
        self.pre += cond_all
        # Guard branch setup (e.g. an E4X filter loop), but leave the branch value
        # in the expression: an enclosing short circuit may skip it altogether.
        if a_pre or a_post or b_pre or b_post:
            tc = self.new_tmp("bool")
            self.pre.append("%s = %s;" % (tc, cond_c))
            if a_pre or a_post:
                self.pre += ["if (%s) {" % tc] + ["\t" + p for p in a_pre + a_post] + ["}"]
            if b_pre or b_post:
                self.pre += ["if (!%s) {" % tc] + ["\t" + p for p in b_pre + b_post] + ["}"]
            cond_c = tc
        return E("(%s ? %s : %s)" % (cond_c, ac, bc), t, ct)

    def x_Unary(self, n):
        op = n.op
        if op in ("++", "--"):
            return self.incdec(n.value, op, prefix=True, node=n)
        if op == "delete":
            v = n.value
            if v.kind == "Index":
                e = self.ordered(v, ("object", "index"), lambda v2: self.x_Unary(self.with_fields(n, value=v2)))
                if e is not None:
                    return e
                o = self.expr(v.object)
                return E("dyn_delete(%s, %s)" % (self.conv(o, "*", "Any"), self.conv(self.expr(v.index), "*", "Any")), "Boolean")
            if v.kind == "Member":
                o = self.expr(v.object)
                return E("dyn_delete(%s, any_str(%s))" % (self.conv(o, "*", "Any"), cstr(v.name)), "Boolean")
            if v.kind == "Attr" and v.object is not None and isinstance(v.name, str):
                # delete xml.@name: the runtime's XML delete takes the attribute as "@name" (T_AuditXml)
                o = self.expr(v.object)
                return E("dyn_delete(%s, any_str(%s))" % (self.conv(o, "*", "Any"), cstr("@" + v.name)), "Boolean")
            if v.kind in ("Array", "Call", "Num", "Str", "Object", "New", "This"):
                # delete of a value, not of a property (`delete this`, `delete list.splice(..)`: Scylla, Auditorium): the value is
                # worked out, nothing goes, the answer is true (ECMA-262 11.4.1)
                return E("((void)(%s), true)" % self.expr(v).c, "Boolean")
            return E(self.todo(n, "delete"), "Boolean")
        e = self.expr(n.value)
        if op == "!":
            return E("!%s" % self.paren(self.as_bool(e)), "Boolean")
        if op == "typeof":
            return E("any_typeof(%s)" % self.conv(e, "*", "Any"), "String")
        if op == "void":
            return E("((void)%s, ANY_UNDEF)" % e.c, "*", "Any")
        ect = e.ct or self.ctype(e.t)
        if op == "~":
            return E("(~%s)" % self.paren(self.conv(e, "int", "int32_t")), "int")
        if ect not in NUM_CT:
            e = E(self.conv(e, "Number", "Number"), "Number")
        if op == "-" and e.t == "uint":
            return E("(-(Number)%s)" % self.paren(e.c), "Number")
        if op == "-" and re.fullmatch(r"0+|0[xX]0+", e.c):
            return E("(-0.0)", "Number")  # the literal -0 is the Number -0 (C's (-0) is the int 0)
        if op == "-" and ect in ("int32_t", "int64_t") and not re.match(r"^\d+$", e.c):
            # -int is a Number in AS3: -int.MIN == 2147483648 (in int32_t: overflow), and -0 is -0
            # (1 / -i is -Infinity for i = 0; int64_t lost the sign: gen_fuzz.py, 2026-11-21)
            return E("(-(Number)%s)" % self.paren(e.c), "Number")
        return E("(%s%s)" % (op, self.paren(e.c)), e.t, e.ct)

    def x_Postfix(self, n):
        return self.incdec(n.value, n.op, prefix=False, node=n)

    def as_struct(self, v, tn):
        """a value as a Point *, Rectangle *, Matrix * or ColorTransform *, NULL when it is something else (T_IsRectangle)"""
        vct = v.ct or self.ctype(v.t)
        if vct in (tn, tn + " *", "const " + tn + " *") or self.value_base(vct) == tn:
            return self.conv(v, tn, tn + " *")
        return "((%s *)any_as_%s(%s))" % (tn, tn, self.conv(v, "*", "Any"))

    def x_TypeOp(self, n):
        v = self.expr(n.value)
        tn = n.type.name if n.type.kind == "Name" else None
        if tn is None and n.type.kind == "Member":
            tn = n.type.name
        if tn is not None and self.vector_elem(tn) is not None:
            # ADAPTATION: the runtime keeps no Vector element type (As3List.vector is only
            # Array / Vector / fixed Vector): any Vector passes, also a Vector.<int> as Vector.<String>.
            if n.op in ("is", "instanceof"):
                return E("as3_is_vector(%s)" % self.conv(v, "*", "Any"), "Boolean")
            return E("as3_as_vector(%s)" % self.conv(v, "*", "Any"), tn, "As3List *")
        if n.op in ("is", "instanceof"):
            if tn in ("int", "uint", "Number"):
                return E("any_is_%s(%s)" % ({"Number": "num"}.get(tn, tn), self.conv(v, "*", "Any")), "Boolean")
            if tn == "String":
                return E("any_is_str(%s)" % self.conv(v, "*", "Any"), "Boolean")
            if tn == "Boolean":
                return E("any_is_bool(%s)" % self.conv(v, "*", "Any"), "Boolean")
            if tn in ("Array", "XMLList"):  # an XMLList is a list of XML here (as3rt.h)
                return E("as3_is(%s, &As3List_class)" % self.inst(v), "Boolean")
            if tn == "Dictionary":
                return E("as3_is(%s, &As3Dict_class)" % self.inst(v), "Boolean")
            if tn == "XML":
                return E("as3_is(%s, &As3Xml_class)" % self.inst(v), "Boolean")
            if tn == "Function":
                return E("as3_is(%s, &As3Closure_class)" % self.inst(v), "Boolean")
            if tn == "Object":  # every value but null and undefined is an Object (strings and numbers too)
                return E("(!any_is_null(%s))" % self.conv(v, "*", "Any"), "Boolean")
            if tn == "Class":  # a class value (LoaderMax.contentDisplayClass is Class)
                return E("(%s.tag == ANY_T_CLASS)" % self.paren(self.conv(v, "*", "Any")), "Boolean")
            if tn in VALUE_STRUCTS:
                return E("(%s != NULL)" % self.as_struct(v, tn), "Boolean")
            if tn in self.w.classes and self.w.classes[tn].interface:
                return E("as3_is_%s(%s)" % (tn, self.inst(v)), "Boolean")
            if tn in self.w.classes:
                return E("as3_is(%s, &%s_class)" % (self.inst(v), tn), "Boolean")
            if n.type.kind == "Name" and tn not in self.w.classes and self.lookup_local(tn) is None and self.w.find(self.cls.name, tn) is None:
                return E(self.todo(n, "is %s" % tn), "Boolean")
            # the right side is a value (a Class in a variable): checked at run time
            return E("as3_is_value(%s, %s)" % (self.conv(v, "*", "Any"), self.conv(self.expr(n.type), "*", "Any")), "Boolean")
        # as
        if tn in self.w.classes and self.w.classes[tn].interface:
            return E("as3_as_%s(%s)" % (tn, self.inst(v)), tn, tn + " *")
        if tn in VALUE_STRUCTS or (tn in self.w.classes and self.w.classes[tn].engine and not self.w.classes[tn].builtin and (tn + "_class") not in self.w.cnames):
            if tn in VALUE_STRUCTS:
                return E(self.as_struct(v, tn), tn, tn + " *")
            return E("((%s *)%s)" % (tn, self.conv(v, "*ptr", "void *")), tn, tn + " *")  # no class object in C: a plain cast
        if tn in self.w.classes and not self.w.classes[tn].builtin:
            return E("AS3_AS(%s, %s)" % (self.inst(v), tn), tn, tn + " *")
        if tn in ("int", "uint", "Number", "String", "Boolean"):
            # AVM2: the value itself when it is of that type (3 as int, "a" as String), else null
            # (3.5 as int, "a" as Number, -1 as uint); typed already: itself
            if v.t == tn:
                return v
            return E("any_as_prim(%s, '%s')" % (self.conv(v, "*", "Any"), {"int": "i", "uint": "u", "Number": "n", "String": "s", "Boolean": "b"}[tn]), "*", "Any")
        if tn == "Object":
            tmp = self.new_tmp("Any")
            any_v = self.conv(v, "*", "Any")
            return E("((%s = %s), any_is_null(%s) ? ANY_NULL : %s)" % (tmp, any_v, tmp, tmp), tn, "Any")
        if tn in ("Array", "XMLList", "XML", "Dictionary", "ByteArray"):
            klass = {"Array": "As3List", "XMLList": "As3List", "XML": "As3Xml", "Dictionary": "As3Dict", "ByteArray": "As3Bytes"}[tn]
            ct = PRIM_CT[tn]
            return E("(%s *)as3_as(%s, &%s_class)" % (klass, self.inst(v), klass), tn, ct)
        if tn == "Function":
            return E("as3_as_value(%s, any_class(&As3Closure_class))" % self.conv(v, "*", "Any"), tn, "Any")
        if tn == "Class":
            tmp = self.new_tmp("Any")
            any_v = self.conv(v, "*", "Any")
            return E("((%s = %s), %s.tag == ANY_T_CLASS ? any_to_classref(%s) : NULL)" % (tmp, any_v, tmp, tmp), tn, "const void *")
        if tn in PRIM_CT or tn in self.w.classes:
            return E(self.conv(v, tn), tn)
        if n.type.kind != "Name" or self.lookup_local(tn) is not None or self.w.find(self.cls.name, tn) is not None:
            # the right side is a value (a Class in a variable): checked at run time, null when not one
            return E("as3_as_value(%s, %s)" % (self.conv(v, "*", "Any"), self.conv(self.expr(n.type), "*", "Any")), "*", "Any")
        return E(self.todo(n, "as %s" % tn), "*", "Any")

    LITERALS = ("Num", "Str", "Undefined", "Null", "True", "False")

    def x_Binary(self, n):
        """AS3 evaluates a before b, C either first (f() + g(), FlxG.random() * 40 + FlxG.random()): when
        b has an effect, a goes into a temporary first (in a comma expression)"""
        # Only for a NUMBER a (2026-11-21, found by the generated tests gen_fuzz.py: Number(v5) / (x >> (v5 = 18))
        # read v5 after the assignment). Strings and untyped values keep the old way: the temporary broke
        # string chains and T_Date/T_DictKeys/T_Globals when it was on for everything (2026-11-20).
        if n.op == "in":
            e = self.ordered(n, ("a", "b"), self.x_Binary)
            if e is not None:
                return e
        if n.op == "+" and n.a.kind == "Binary" and n.a.op == "+":
            # Long left-associative `+` chains (e.g. generated AGAL shaders) can exceed Python's
            # recursion limit when evaluated top-down; warm the left spine bottom-up first.
            spine = []
            cur = n.a
            while cur.kind == "Binary" and cur.op == "+" and id(cur) not in self.no_flatten:
                spine.append(cur)
                cur = cur.a
            if len(spine) > 32:
                self.expr(cur)
                for node in reversed(spine):
                    key = (id(node), self.in_condition)
                    if key not in self.memo:
                        self.memo[key] = (node, self.x_Binary(node))
        if n.op in ("&&", "||", "??") or n.a.kind in self.LITERALS or not (self.has_effects(n.b) or self.writes_read(n.a, n.b)):
            return self.x_Binary_inner(n)
        a = self.expr(n.a)
        act = a.ct or self.ctype(a.t)
        if a.kind not in (None, "assign") or act not in NUM_CT or a.c == "NULL":
            return self.x_Binary_inner(n)
        tmp = self.new_tmp(act)
        key = (id(n.a), self.in_condition)
        old = self.memo.get(key)
        self.memo[key] = (n.a, E(tmp, a.t, a.ct))
        self.no_flatten.add(id(n.a))  # cat_parts must take the temporary, not a's parts again
        e = self.x_Binary_inner(n)
        # the same node may be used again elsewhere: `v += e` is `v = v + e` with ONE node v, and the
        # target must stay v, not the temporary (gen_fuzz.py, 2026-11-21)
        if old is not None:
            self.memo[key] = old
        else:
            self.memo.pop(key, None)
        if e.kind is not None:
            self.pre.append("%s = %s;" % (tmp, a.c))
            return e
        return E("(%s = %s, %s)" % (tmp, a.c, e.c), e.t, e.ct)

    @staticmethod
    def writes_read(a, b):
        """a sets a variable (v = .., v++, --v) that b reads. C does not order a binary operator's operands, so
        `(x / (v1 = -0.75)) << (~v1 ^ v3)` read v1 before or after the assignment, by compiler and flags (GCC with
        -fsanitize=shift read it before: T_Fuzz9). AS3 reads it after: a then goes into a temporary first"""
        written = set()
        for x in walk_nodes(a, skip=("FunctionExpr",)):
            t = x.target if x.kind == "Assign" else x.value if x.kind == "Postfix" or (x.kind == "Unary" and x.op in ("++", "--")) else None
            if t is not None and t.kind == "Name":
                written.add(t.name)
        return bool(written) and any(x.kind == "Name" and x.name in written for x in walk_nodes(b, skip=("FunctionExpr",)))

    def logical_guarded(self, op, a, b, b_pre):
        """a && b / a || b where b needs statements first (self.pre: an E4X filter's loop). They were written
        before the statement and ran whatever a was, so a call in the filter ran for a side Flash skips (audit
        CODE_REVIEW_TOOLS_C 2026-12-08, T_LogicalFilterGuard). a goes into a temporary before the statement and
        b's statements run under it, as x_Cond does for its branches"""
        act, bct = a.ct or self.ctype(a.t), b.ct or self.ctype(b.t)
        t, ct = self.common(a, b)
        as_bool = (act == "bool" and bct == "bool") or ct == "bool" or self.in_condition
        if as_bool:
            ta = self.new_tmp("bool")
            self.pre.append("%s = %s;" % (ta, self.as_bool(a)))
            test = ta
        else:
            ta = self.new_tmp(ct)
            self.pre.append("%s = %s;" % (ta, self.conv(a, t, ct)))
            test = self.conv(E(ta, t, ct), "Boolean", "bool")
        saved_pre = self.pre
        self.pre = []
        bc = self.as_bool(b) if as_bool else self.conv(b, t, ct)
        b_post = self.pre
        self.pre = saved_pre
        guard = test if op == "&&" else "!%s" % self.paren(test)
        self.pre += ["if (%s) {" % guard] + ["\t" + p for p in b_pre + b_post] + ["}"]
        if as_bool:
            return E("(%s %s %s)" % (ta, op, bc), "Boolean")
        if op == "||":
            return E("(%s ? %s : %s)" % (test, ta, bc), t, ct)
        return E("(%s ? %s : %s)" % (test, bc, ta), t, ct)

    def x_Binary_inner(self, n):
        op = n.op
        if op in ("&&", "||"):
            a = self.expr(n.a)
            saved_pre = self.pre
            self.pre = []
            b = self.expr(n.b)
            b_pre = self.pre
            self.pre = saved_pre
            if b_pre:
                return self.logical_guarded(op, a, b, b_pre)
        else:
            a, b = self.expr(n.a), self.expr(n.b)
        act, bct = a.ct or self.ctype(a.t), b.ct or self.ctype(b.t)
        if op in ("&&", "||"):
            if act == "bool" and bct == "bool":
                return E("(%s %s %s)" % (a.c, op, b.c), "Boolean")
            t, ct = self.common(a, b)
            if ct == "bool" or self.in_condition:
                return E("(%s %s %s)" % (self.as_bool(a), op, self.as_bool(b)), "Boolean")
            # value-returning && / ||
            tmp = self.new_tmp(ct)
            ca = self.conv(a, t, ct)
            test = self.conv(E(tmp, t, ct), "Boolean", "bool")
            if op == "||":
                return E("((%s = %s), %s ? %s : %s)" % (tmp, ca, test, tmp, self.conv(b, t, ct)), t, ct)
            return E("((%s = %s), %s ? %s : %s)" % (tmp, ca, test, self.conv(b, t, ct), tmp), t, ct)
        if op in ("==", "!=", "===", "!=="):
            neg = "!" if op.startswith("!") else ""
            strict = len(op) == 3
            num_like = NUM_CT + ("bool",)
            if (a.c == "NULL" and bct in num_like) or (b.c == "NULL" and act in num_like):
                # a number or a Boolean is never null (nor == null: null is only == undefined). `n == NULL`
                # did not compile for a Number (code scan KS-17)
                other = b if a.c == "NULL" else a
                return E("((void)%s, %s)" % (self.paren(other.c), "true" if neg else "false"), "Boolean")
            if (a.kind == "attr" and bct in num_like) or (b.kind == "attr" and act in num_like):
                # E4X: an attribute (an XMLList in AS3) against a Boolean or a number compares as text, ToString of
                # both (ECMA-357 11.5.1): xml.@alive == true is "true" == "true". As a String it was a number
                # comparison, NaN == 1 (Anodyne's KeyBlock, 2026-12-02, T_XmlEqualsBool). An XMLList is never === one
                s, other = (a, b) if a.kind == "attr" else (b, a)
                if strict:
                    return E("((void)%s, (void)%s, %s)" % (self.paren(a.c), self.paren(b.c), "true" if neg else "false"), "Boolean")
                return E("%sas3_streq(%s, %s)" % (neg, s.c, self.text(other)), "Boolean")
            if (act == "As3List *" and bct in num_like) or (bct == "As3List *" and act in num_like):
                # a typed Array against a number or Boolean: its text read as a number ([5] == 5, [] == 0: any_eq, as
                # when it is untyped); the pointer was compared. Never ===
                if strict:
                    return E("((void)%s, (void)%s, %s)" % (self.paren(a.c), self.paren(b.c), "true" if neg else "false"), "Boolean")
                return E("%sany_eq(%s, %s)" % (neg, self.conv(a, "*", "Any"), self.conv(b, "*", "Any")), "Boolean")
            if (act == "const char *" and bct in num_like) or (bct == "const char *" and act in num_like) or \
                    (act == "bool" and bct in NUM_CT) or (bct == "bool" and act in NUM_CT):
                if strict:
                    # different AS3 types are never === (a String may be null, a number never is)
                    return E("((void)%s, (void)%s, %s)" % (self.paren(a.c), self.paren(b.c), "true" if neg else "false"), "Boolean")
                # ==: both sides as numbers ("1.0" == 1, "" == 0, true == 1), not as strings. A null String
                # equals no number (null == 0 is false: null is only == undefined)
                if act == "const char *" or bct == "const char *":
                    s, other = (a, b) if act == "const char *" else (b, a)
                    return E("%sas3_str_eq_num(%s, %s)" % (neg, s.c, self.conv(other, "Number", "Number")), "Boolean")
                return E("(%s %s %s)" % (self.conv(a, "Number", "Number"), op[:2], self.conv(b, "Number", "Number")), "Boolean")
            if not strict and a.c != "NULL" and b.c != "NULL" and \
                    ((a.t == "XMLList" and a.kind != "attr" and bct == "const char *") or
                     (b.t == "XMLList" and b.kind != "attr" and act == "const char *")):
                # E4X 11.5.1: an XMLList equals a String only through its one item; <a>one<b/>two</a>.text() has two
                # text nodes and is not == "onetwo" (XML_AUDIT X-03). As text it was "onetwo" == "onetwo"
                return E("%sany_eq(%s, %s)" % (neg, self.conv(a, "*", "Any"), self.conv(b, "*", "Any")), "Boolean")
            if act == "const char *" or bct == "const char *":
                if a.c == "NULL" or b.c == "NULL":
                    return E("(%s %s %s)" % (a.c, op[:2], b.c), "Boolean")
                return E("%sas3_streq(%s, %s)" % (neg, self.text(a), self.text(b)), "Boolean")
            if act == "Any" or bct == "Any":
                if (a.c == "NULL" or b.c == "NULL") and not strict:
                    other = b if a.c == "NULL" else a
                    if other.kind == "method":  # a method (`init != null`): never null
                        return E("true" if neg else "false", "Boolean")
                    return E("%sany_is_null(%s)" % (neg, self.conv(other, "*", "Any")), "Boolean")
                expr = any_binary("===" if strict else "==", self.conv(a, "*", "Any"), self.conv(b, "*", "Any"))
                return E(neg + expr.c, "Boolean")
            if (a.t in ("XML", "XMLList") or b.t in ("XML", "XMLList")) and a.c != "NULL" and b.c != "NULL" and (a.t != b.t or not strict):
                # E4X: XML against a String, a number... compares its text (npc_list.(ID == 3)); XML against XML and
                # XMLList against XMLList by content (any_eq, ECMA-357 11.5.1), not as the same object: x.p == y.p
                # was false for two <p>5</p> (2026-12-02, T_XmlEqualsE4X). === stays identity
                expr = any_binary("===" if strict else "==", self.conv(a, "*", "Any"), self.conv(b, "*", "Any"))
                return E(neg + expr.c, "Boolean")
            if (act.startswith("As3") and "Callback" in act) or (bct.startswith("As3") and "Callback" in bct):
                cb = a if "Callback" in act else b
                return E("(%s.fn %s NULL)" % (self.paren(cb.c), op[:2]), "Boolean")
            if act.startswith("As3Array") or bct.startswith("As3Array"):
                return E("true" if neg else "false", "Boolean")  # an engine array is never null
            if act in VALUE_STRUCTS or bct in VALUE_STRUCTS:
                pa = self.conv(a, "*ptr", "void *") if act not in VALUE_STRUCTS else "(void *)&" + a.c
                pb = self.conv(b, "*ptr", "void *") if bct not in VALUE_STRUCTS else "(void *)&" + b.c
                return E("(%s %s %s)" % (pa, op[:2], pb), "Boolean")
            if self.is_ptr(act) and self.is_ptr(bct) and act != bct and a.c != "NULL" and b.c != "NULL":
                return E("((void *)%s %s (void *)%s)" % (a.c, op[:2], b.c), "Boolean")
            if self.mixed_sign(act, bct):  # uint == int compares the values: 4294967295 != -1
                return E("((int64_t)%s %s (int64_t)%s)" % (self.paren(a.c), op[:2], self.paren(b.c)), "Boolean")
            return E("(%s %s %s)" % (a.c, op[:2], b.c), "Boolean")
        if op == "+" and a.t in ("XML", "XMLList") and b.t in ("XML", "XMLList"):
            # E4X: XML or XMLList + XML or XMLList is an XMLList of both (as3xml.c as3_xml_add). It was a number
            # addition, its result cast to a pointer
            return E("as3_xml_add(%s, %s)" % (self.conv(a, "*", "Any"), self.conv(b, "*", "Any")), "*", "Any")
        if op == "+" and (act == "const char *" or bct == "const char *" or act == "Any" or bct == "Any"):
            if act == "Any" or bct == "Any":
                if act != "const char *" and bct != "const char *":
                    # an untyped value + anything: number addition or string concatenation, decided by the
                    # value at run time (v + 1 is 2 for 1 and "11" for "1")
                    return any_binary("+", self.conv(a, "*", "Any"), self.conv(b, "*", "Any"))
            parts = self.cat_parts(n)
            return E("AS3_CAT(%s)" % ", ".join(parts), "String")
        if op == "in":
            return E("dyn_has_in(AS3_SCOPE_PUBLIC, %s, %s)" % (self.conv(b, "*", "Any"), self.conv(a, "*", "Any")), "Boolean")
        if op in ("<", ">", "<=", ">="):
            if act == "const char *" and bct == "const char *":
                # as3_str_compare: by characters when both are strings, else as numbers (null -> 0; a NaN
                # makes every comparison false). strcmp crashed on a null String.
                return E("(as3_str_compare(%s, %s) %s 0)" % (a.c, b.c, op), "Boolean")
            na, nb = self.num(a), self.num(b)
            if self.mixed_sign(act, bct):
                na, nb = "(int64_t)%s" % self.paren(na), "(int64_t)%s" % self.paren(nb)
            return E("(%s %s %s)" % (na, op, nb), "Boolean")
        if op in ("<<", ">>", ">>>", "&", "|", "^"):
            ia, ib = self.conv(a, "int", "int32_t"), self.conv(b, "int", "int32_t")
            if op == ">>>":
                return E("AS3_SHR(%s, %s)" % (ia, ib), "uint")
            if op == ">>":
                return E("AS3_SAR(%s, %s)" % (ia, ib), "int")
            if op == "<<":
                return E("((int32_t)((uint32_t)%s << (%s & 31)))" % (self.paren(ia), ib), "int")
            # & | ^ give an int whatever the operands (AVM2 bitand / bitor / bitxor): uint(0xFFFFFFFF) & 1 is
            # int, -1 & a uint is negative. A uint result made 13 > (-7 | x) false (gen_fuzz.py, 2026-11-21).
            return E("(%s %s %s)" % (ia, op, ib), "int")
        # arithmetic
        na, nb = self.num(a), self.num(b)
        if op == "%":
            # always a Number: x % 0 is NaN, also for ints (as3_imod gave 0: gen_fuzz.py, 2026-11-21)
            return E("as3_mod(%s, %s)" % (na, nb), "Number")
        if op == "/":
            # parentheses, minus signs and (Number) casts around a 0: `1 / (-0.0)`, `1 / -(0)` (T_NegZero)
            if re.fullmatch(r"0+(\.0*)?|0[xX]0+", re.sub(r"\(Number\)|[\s()-]", "", nb)):
                # a constant 0: C compilers refuse to divide by it at compile time (AS3: Infinity / NaN)
                return E("as3_div(%s, %s)" % (na, nb), "Number")
            return E("((Number)%s / %s)" % (self.paren(na), self.paren(nb)), "Number")
        # AS3 computes int / uint arithmetic as Number and cuts only on a store into int / uint
        # (int.MAX + 1 == 2147483648, uint(0) - 1 == -1). + and -: exact in int64_t, the same value as
        # the double. *: always a double, as AS3 (see below).
        act, bct = a.ct or self.ctype(a.t), b.ct or self.ctype(b.t)
        exact = ("int32_t", "uint32_t", "int64_t")
        if act in exact and bct in exact and op in ("+", "-", "*"):
            if op in ("+", "-"):  # every int64_t value here is below 2^54: sums of them cannot overflow
                return E("((int64_t)%s %s %s)" % (self.paren(na), op, self.paren(nb)), "Number", "int64_t")
            # *: a double, as AS3 (0 * -5 is -0; an int64_t product lost the sign)
            return E("((Number)%s %s %s)" % (self.paren(na), op, self.paren(nb)), "Number")
        return E("(%s %s %s)" % (na, op, nb), "Number")

    XML_SETTINGS = {"prettyPrinting": ("Boolean", "bool"), "prettyIndent": ("int", "int32_t")}

    def xml_setting(self, n):
        """XML.prettyPrinting, XML.prettyIndent (as3xml.c): they were properties of the class object that nothing read"""
        return n.kind == "Member" and n.object.kind == "Name" and n.object.name == "XML" and n.name in self.XML_SETTINGS and \
            self.lookup_local("XML") is None

    def x_Member(self, n):
        if n.object.kind == "Super":
            m = self.w.find(self.cls.extends, n.name)
            if m is None:
                return E(self.todo(n, "super.%s" % n.name), "*", "Any")
            e = self.member_of(E("self", m.owner.name, self.cls.name + " *"), m, n)
            if m.kind == "method":  # a new E: E is immutable (the Typed IR direction)
                e = E(e.c, e.t, e.ct, "super_method", e.val)
            return e
        if n.object.kind == "Name" and n.object.name == "String" and n.name == "fromCharCode" and self.lookup_local("String") is None:
            return E("as3_fromCharCode_value()", "Function", "Any")
        if self.xml_setting(n):
            return E("Xml_" + n.name, *self.XML_SETTINGS[n.name])
        obj = self.expr(n.object)
        name = n.name
        if self.array_member(obj.t, name):
            obj = self.listify(obj)
        if obj.kind == "class":
            cname = obj.t
            m = self.w.find_static(cname, name) or self.w.find(cname, name + "=")
            if name == "length" and (m is None or not m.static):
                # a Class object's `length`: its constructor's parameters (AVM2); 1 for the built-in
                # classes (String.length, Array.length). String_length did not link (code scan KS-27)
                ci = self.w.classes.get(cname)
                if ci is None or ci.builtin or ci.engine:
                    return E("1", "int", "int32_t")
                ctor = ci.members.get("$ctor")
                count = len([p for p in (ctor.params or []) if not (len(p) > 3 and p[3])]) if ctor is not None else 0
                return E(str(count), "int", "int32_t")
            if m is None:
                # AVM2: a class object is a dynamic object with a prototype (Math.NaN = ...,
                # Array.prototype): by name at run time (as3rt.c class_extra)
                scope, obj, nm = self.scope_c(), self.class_value(cname), cstr(name)
                site = self.dyn_site()
                self.not_there.append((cname, True, n, self.cls, self.fn))
                return E("dyn_get_site(&%s, %s, %s, %s)" % (site, scope, obj, nm), "*", "Any",
                         kind="dyn_get", val=(site, scope, obj, nm))
            if cname == "Math" and m.kind == "method":
                # Math.floor as a value (the calls themselves are inlined C): as3rt.c as3_math_fn
                return E("as3_math_fn(%s)" % cstr(name), "Function", "Any")
            return self.static_member(m, n)
        oct_ = obj.ct or self.ctype(obj.t)
        if obj.t == "Namespace" and name == "uri":
            return E("any_str(%s)" % self.text(obj), "*", "Any")  # (a Namespace is its URI: x_New)
        if oct_ == "As3Bytes *" and name == "bytesAvailable":
            return E("As3Bytes_get_bytesAvailable(%s)" % obj.c, "uint", "uint32_t")
        if oct_ == "const char *":
            if name == "length":
                # null.length: TypeError #1009 in Flash (translated mode; as3_strlen itself takes null as "")
                s = obj.c
                if not s.startswith('"'):
                    s = "AS3_NN(const char *, %s)" % s
                return E("as3_strlen(%s)" % s, "int")
        if oct_ == "As3List *":
            if obj.t == "XMLList" and name != "length" and self.w.find("XMLList", name) is None and not getattr(n, "is_callee", False):
                # E4X: list.child, the children of that name of every element (Snailiad's save:
                # PlayState.saveData.xml.vars.savex; it was looked up as a member of an Array)
                return E("XmlList_child(%s, %s)" % (obj.c, cstr(name)), "XMLList", "As3List *")
            if name == "length":
                # a null Array: TypeError #1009 (code scan KS-02/KS-14: l->length read through NULL). An Array's
                # length counts an item far past the others too (as3rt.h As3List.farLength); a Vector has none
                if self.vector_elem(obj.t) or obj.t == "XMLList":
                    return E("%s->length" % self.null_checked(obj, "->"), "uint")
                return E("List_length(%s)" % self.null_checked(obj, "->"), "uint")
            if name == "fixed" and self.vector_elem(obj.t):
                return E("Vector_get_fixed(%s)" % obj.c, "Boolean", "bool")
        if oct_ in ("As3Array", "As3Array *") and name == "length":
            return E("%s%slength" % (self.paren(obj.c), "." if oct_ == "As3Array" else "->"), "uint")
        if oct_ in ("int32_t *", "const int32_t *") and name == "length":
            return E("%s_length" % obj.c, "uint")  # the engine keeps `frames` and `frames_length`
        if oct_ == "As3Xml *":
            # E4X: xml.child (its origin is kept: x_Index asks for one element at once)
            return E("Xml_child(%s, %s)" % (obj.c, cstr(name)), "XMLList", kind="xml_child", val=(obj.c, cstr(name)))
        t = obj.t if obj.t in self.w.classes else (oct_[:-2] if oct_.endswith(" *") and oct_[:-2] in self.w.classes else oct_ if oct_ in self.w.classes else None)
        if t is not None and oct_ != "Any":
            m = self.w.find(t, name) or self.w.find(t, name + "=")
            if m is not None:
                return self.member_of(obj, m, n)
            self.not_there.append((t, False, n, self.cls, self.fn))
        # untyped
        self.dyn_names.add(name)
        scope, o, nm = self.scope_c(), self.conv(obj, "*", "Any"), cstr(name)
        site = self.dyn_site()
        return E("dyn_get_site(&%s, %s, %s, %s)" % (site, scope, o, nm), "*", "Any",
                 kind="dyn_get", val=(site, scope, o, nm))

    def x_Attr(self, n):
        if n.object is None:
            if getattr(self, "e4x_item", None):
                key = cstr(n.name) if isinstance(n.name, str) else self.text(self.expr(n.name))
                return self.xml_attr(self.e4x_item, key)
            return E(self.todo(n, "@attribute outside an E4X filter"), "String")
        obj = self.expr(n.object)
        key = cstr(n.name) if isinstance(n.name, str) else self.text(self.expr(n.name))
        if self.is_proxy(obj):  # p.@name of a flash.utils.Proxy: its getProperty with an attribute's name
            return E("as3_proxyAttribute(%s, %s)" % (self.conv(obj, "*", "Any"), key), "*", "Any")
        if obj.t == "XMLList" and (obj.ct or self.ctype(obj.t)) == "As3List *":
            # x.item.@id: the attributes of every element (as3xml.c XmlList_attrList), "12" for two items as text. It was
            # the first element's ("1"), and its length() undefined. E.val's third item marks the list
            # (one of the three forms is written, so the list is read once)
            return E("XmlList_toString(XmlList_attrList(%s, %s))" % (obj.c, key), "String", kind="attr", val=(obj.c, key, True))
        return self.xml_attr(self.conv(obj, "XML"), key, obj.t == "XML")

    def xml_attr(self, obj_c, key, one=True):
        """x.@name: an E4X attribute (an XMLList in AS3) held as its text; == compares it as text (x_Binary_inner).
        Kind "attr", with the element and the name (E.val) when x is one XML: its length() and its XMLList are
        made from them (builtin_method_call, attr_list). Not for an XMLList's (`x.item.@id`): the text is its
        first element's, and so would be the count"""
        return E("Xml_attr(%s, %s)" % (obj_c, key), "String", kind="attr", val=(obj_c, key) if one else None)

    def is_proxy(self, obj):
        """an object whose class extends flash.utils.Proxy. An untyped one (`*`) is taken for XML by the E4X operators"""
        return obj.t in self.w.classes and self.w.is_subclass(obj.t, "Proxy")

    def set_proxy_attr(self, obj, target, v):
        """p.@name = v of a flash.utils.Proxy: its setProperty with an attribute's name"""
        key = cstr(target.name) if isinstance(target.name, str) else self.text(self.expr(target.name))
        return E("as3_proxySetAttribute(%s, %s, %s)" % (self.conv(obj, "*", "Any"), key, self.conv(v, "*", "Any")), "*", "Any")

    def x_Descend(self, n):
        obj = self.expr(n.object)
        if self.is_proxy(obj):  # p..name: its getDescendants
            return E("as3_proxyDescendants(%s, %s)" % (self.conv(obj, "*", "Any"), cstr("*" if n.name == "@" else n.name)), "*", "Any")
        return E("Xml_descendants(%s, %s)" % (self.conv(obj, "XML"), cstr(n.name)), "XMLList")

    def x_Filter(self, n):
        """xmlList.(condition): the nodes for which the condition is true. Inside the condition,
        @name and child names refer to the node being tested. Written as a loop before the
        statement (it must not be inside a loop condition: then the list would be stale)."""
        src = self.expr(n.object)
        sct = src.ct or self.ctype(src.t)
        if sct == "As3Xml *":
            src_c = "LIST(any_obj(%s))" % src.c
        else:
            src_c = self.conv(src, "XMLList", "As3List *")
        lst, i, item, out = self.new_tmp("As3List *"), self.new_tmp("uint32_t"), self.new_tmp("As3Xml *"), self.new_tmp("As3List *")
        saved_pre, saved_item = self.pre, getattr(self, "e4x_item", None)
        self.pre, self.e4x_item = [], item
        cond = self.as_bool(self.expr(n.cond))
        inner = self.pre
        self.pre, self.e4x_item = saved_pre, saved_item
        self.pre += ["%s = %s;" % (lst, src_c), "%s = List_new();" % out,
                     "for (%s = 0; %s != NULL && %s < %s->length; %s++) {" % (i, lst, i, lst, i),
                     "\t%s = (As3Xml *)any_to_obj(List_get(%s, (int32_t)%s));" % (item, lst, i)]
        self.pre += ["\t" + p for p in inner]
        self.pre += ["\tif (%s != NULL && %s)" % (item, cond), "\t\tList_push(%s, any_obj(%s));" % (out, item), "}"]
        return E(out, "XMLList", "As3List *")

    def list_index_get(self, obj, idx, ict):
        """a[i] on a typed Array or Vector. An int key is List_get's place. A Number or uint key on an Array goes
        through List_getN: a whole number 0 .. 2^31-2 is the same place, any other number is a name (a[1.5] is
        a["1.5"], a[-1] a["-1"]) or an item far past the others (as3rt.h As3List.farLength), as the text key is.
        The key was cut to an int: a[3000000000] read a[-1294967296] and a[1.5] read a[1]"""
        if ict == "uint32_t" and not self.vector_elem(obj.t):
            # a uint key (Flixel's `members[i++]` loops, every frame): the same rule with one integer compare
            return "List_getU(%s, %s)" % (obj.c, self.conv(idx, "uint", "uint32_t"))
        if ict not in INT_KEY_CT and not self.vector_elem(obj.t):
            return "List_getN(%s, %s)" % (obj.c, self.conv(idx, "Number", "Number"))
        return "List_get(%s, %s)" % (obj.c, self.conv(idx, "int", "int32_t"))

    def x_Index(self, n):
        e = self.ordered(n, ("object", "index"), self.x_Index)
        if e is not None:
            return e
        obj = self.listify(self.expr(n.object))
        idx = self.expr(n.index)
        oct_ = obj.ct or self.ctype(obj.t)
        if oct_ == "As3Bytes *" and (idx.ct or self.ctype(idx.t)) in NUM_CT:
            return E("As3Bytes_get(%s, %s)" % (obj.c, self.conv(idx, "int", "int32_t")), "int", "int32_t")
        ict = idx.ct or self.ctype(idx.t)
        self.note_computed_member(obj, idx)
        if oct_ == "As3List *":
            if ict in NUM_CT and obj.t == "XMLList" and obj.kind == "xml_child":
                # one element of xml.child(n): asked for at once (as3rt.h Xml_childAt; Typed IR)
                return E("Xml_childAt(%s, %s, %s)" % (obj.val[0], obj.val[1], self.conv(idx, "int", "int32_t")), "XML", "As3Xml *")
            if ict in NUM_CT and obj.t == "XMLList":
                # an item of an XMLList is an XML node: typed, so its methods are called directly
                return E("((As3Xml *)any_to_obj(List_get(%s, %s)))" % (obj.c, self.conv(idx, "int", "int32_t")), "XML", "As3Xml *")
            if ict in NUM_CT:
                got = E(self.list_index_get(obj, idx, ict), "*", "Any")
                et = self.vector_elem(obj.t)
                if et and (et in PRIM_CT or et in self.w.classes):
                    return E(self.conv(got, et), et)
                return got
            if ict == "Any":
                return E("List_index_in(%s, %s, %s)" % (self.scope_c(), obj.c, idx.c), "*", "Any", "list_index", (obj.c, idx.c))
            return E("dyn_index_in(%s, any_obj(%s), %s)" % (self.scope_c(), obj.c, self.conv(idx, "*", "Any")), "*", "Any")
        if oct_ in ("As3Array", "As3Array *"):
            return E("As3Array_get(%s%s, %s)" % ("&" if oct_ == "As3Array" else "", obj.c, self.conv(idx, "uint", "uint32_t")), "*ptr", "void *")
        if oct_ == "const char *":
            return E("as3_str_charAt(%s, %s)" % (obj.c, self.conv(idx, "int", "int32_t")), "String")
        if oct_ == "As3Dict *":
            return E("Dict_get(%s, %s)" % (obj.c, self.conv(idx, "*", "Any")), "*", "Any")
        joined = JOINED_KEY.match(idx.c)
        if joined and closes_at_end(joined.group(2)):
            return E("dyn_index_joined(%s, %s, %s, %s)" % (self.scope_c(), self.conv(obj, "*", "Any"), joined.group(1), joined.group(2)), "*", "Any")
        return E("dyn_index_in(%s, %s, %s)" % (self.scope_c(), self.conv(obj, "*", "Any"), self.conv(idx, "*", "Any")), "*", "Any")

    # ---- assignment

    def x_Assign(self, n):
        fixed = self.ffdec_flag_ternary(n)
        if fixed is not None:
            n = fixed
        op = n.op
        target = n.target
        if op == "=" and self.xml_setting(target):
            t, ct = self.XML_SETTINGS[target.name]
            return E("(Xml_%s = %s)" % (target.name, self.conv(self.expr(n.value), t, ct)), t, ct)
        if op == "=" and target.kind == "Name" and self.lookup_local(target.name) is None and target.name != "global" and \
                target.name not in self.w.classes and self.w.find(self.cls.name, target.name) is None and \
                self.w.find(self.cls.name, target.name + "=") is None and self.undefined_variable(target.name):
            me = self.undefined_self()
            owner = Node("Name", n.line, name="global") if me is None else \
                Node("CText", n.line, c="as3_undefined_owner(%s, %s)" % (me, cstr(target.name)), t="*", ct="Any")
            to = Node("Member", n.line, object=owner, name=target.name)
            return self.x_Assign(Node("Assign", n.line, op="=", target=to, value=n.value, unused=self.value_unused(n)))
        if op != "=":
            # a op= b  ->  a = a op b. The target is read and written: its object and index must be
            # computed once (arr[i++] += 5, next().x += 1), so those go into temporaries first.
            # a statement's assignment: the a = a op b it becomes is one too (its value is not used: x_Assign's setter)
            unused = self.value_unused(n)
            target, setup = self.stable_target(target)
            if setup:
                inner = self.x_Assign(Node("Assign", n.line, op=op, target=target, value=n.value, unused=unused))
                return E("(%s, %s)" % (", ".join(setup), inner.c), inner.t, inner.ct)
            binop = op[:-1]
            value = Node("Binary", n.line, op=binop, a=target, b=n.value)
            te = self.expr(target)
            tct = te.ct or self.ctype(te.t)
            if binop == "+" and target.kind == "Name" and tct == "const char *" and self.owned_string(target.name, te):
                parts = self.cat_parts(value)
                if len(parts) >= 2:
                    own = self.string_own(te.c)
                    return E("%s = AS3_CAT_OWN(&%s, %s)" % (te.c, own, ", ".join(parts)), te.t, tct, kind="assign")
            # x += f() where f changes x: Flash has read x before the call (T_CompoundOrder); C's x += f() may read it after. Only a
            # local that nothing in the value can reach is changed in place then
            reached = self.has_effects(n.value) and (
                target.kind != "Name" or self.lookup_local(target.name) is None or te.c.startswith("(*") or
                any(x.kind in ("Assign", "Postfix", "Unary") and target.name in (getattr(getattr(x, "target", None), "name", None),
                                                                                getattr(getattr(x, "value", None), "name", None))
                    for x in walk_nodes(n.value)))
            if self.simple_lvalue(target, te) and tct in NUM_CT and binop in ("+", "-", "*", "/") and not self.is_shown_field(target) and not reached:
                v = self.expr(n.value)
                vct = v.ct or self.ctype(v.t)
                # int += int: the same low 32 bits as AS3's int(i + j) (the builds use -fwrapv).
                # Not *=: AS3 multiplies as a double, rounded above 2^53.
                # Number += String concatenates first ("1" + "2", then 12): not in place (code scan KS-12)
                if (tct == "Number" and (binop != "+" or vct in NUM_CT or vct == "bool")) or                         (tct == vct and binop in ("+", "-") and tct == "int32_t"):
                    return E("%s %s %s" % (te.c, op, self.num(v)), te.t, te.ct, kind="assign")
            return self.x_Assign(Node("Assign", n.line, op="=", target=target, value=value, unused=unused))
        newRect = target.kind == "Index" and n.value is not None and n.value.kind == "New" and \
            getattr(n.value, "type", None) is not None and n.value.type.kind == "Name" and \
            n.value.type.name == "Rectangle" and len(n.value.args) == 4 and n is getattr(self, "stmt_expr", None)
        if newRect:
            # `a[i] = new Rectangle(x, y, w, h)` as a statement: the object, the index and the four numbers
            # in source order (temporaries only when one has an effect), then the rectangle is made in the
            # slot (List_setNewRect below). Ordering the `new` itself as one operand put it into a temporary,
            # and the slot form was never seen: 242 249 Rectangles of 32 bytes in Snailiad's world map,
            # 7.7 MB made and 9 MB more live (audit, 2026-11-26).
            hold = Node("RectSet", n.line, object=target.object, index=target.index,
                        a0=n.value.args[0], a1=n.value.args[1], a2=n.value.args[2], a3=n.value.args[3])

            def rebuild(p):
                m = self.with_fields(n, target=self.with_fields(target, object=p.object, index=p.index),
                                     value=self.with_fields(n.value, args=[p.a0, p.a1, p.a2, p.a3]))
                self.stmt_expr = m  # still a statement
                return self.x_Assign(m)
            e = self.ordered(hold, ("object", "index", "a0", "a1", "a2", "a3"), rebuild)
            if e is not None:
                return e
        elif target.kind == "Index":
            parts = self.with_fields(target, value=n.value)
            e = self.ordered(parts, ("object", "index", "value"), lambda p: self.x_Assign(self.with_fields(
                n, target=self.with_fields(target, object=p.object, index=p.index), value=p.value)))
            if e is not None:
                return e
        elif target.kind == "Member" and target.object.kind != "Super" and self.has_effects(n.value) \
                and target.object.kind not in ("CText",) + self.LITERALS:
            # obj().x = f(): AS3 evaluates the object once before the RHS; keep the RHS as a value
            # expression (an assignment or setter keeps its kind and value instead of becoming a C temp)
            obj_e = self.expr(target.object)
            obj_ct = obj_e.ct or self.ctype(obj_e.t)
            if obj_ct not in VALUE_STRUCTS:
                tmp = self.new_tmp(obj_ct)
                obj_node = Node("CText", target.object.line, c=tmp, t=obj_e.t, ct=obj_ct)
                inner = self.x_Assign(self.with_fields(n, target=self.with_fields(target, object=obj_node)))
                return E("(%s = %s, %s)" % (tmp, obj_e.c, inner.c), inner.t, inner.ct, inner.kind, inner.val)
        v = self.expr(n.value)
        if target.kind == "Index":
            obj = self.listify(self.expr(target.object))
            idx = self.expr(target.index)
            if (obj.ct or self.ctype(obj.t)) == "As3Bytes *" and (idx.ct or self.ctype(idx.t)) in NUM_CT:
                return E("As3Bytes_set(%s, %s, %s)" % (obj.c, self.conv(idx, "int", "int32_t"), self.conv(v, "int", "int32_t")), "void", "void")
            oct_ = obj.ct or self.ctype(obj.t)
            ict = idx.ct or self.ctype(idx.t)
            self.note_computed_member(obj, idx)
            if oct_ == "As3List *" and obj.t == "XMLList" and ict in NUM_CT:
                # x.b[0] = v: E4X writes into x (as3xml.c XmlList_setItem); it went into the list x.b had just made, and was lost
                target_c, name_c = obj.val if obj.kind == "xml_child" else ("NULL", "NULL")
                made = ""
                if obj.kind == "xml_child" and not re.fullmatch(r"\w+", target_c):
                    el = self.new_tmp("As3Xml *")
                    made, target_c = "%s = %s, " % (el, target_c), el
                    obj = E("Xml_child(%s, %s)" % (el, name_c), "XMLList")
                return E("(%sXmlList_setItem(%s, %s, %s, %s, %s))" % (made, target_c, name_c, obj.c, self.conv(idx, "int", "int32_t"),
                                                                      self.conv(v, "*", "Any")), "*", "Any")
            if oct_ == "As3List *" and ict in NUM_CT:
                et = self.vector_elem(obj.t)
                val = self.to_elem(v, et) if et else self.conv(v, "*", "Any")
                # `a[i] = new Rectangle(x, y, w, h)` as a statement: the rectangle may be kept in the item
                # itself (as3rt.h ANYBOX_T_RECT_IN; Flixel's FlxTilemap._rects: one Rectangle per tile)
                m = re.fullmatch(r"any_rect\(Rectangle_alloc\((.*)\)\)", val, re.S)
                if m and not et and n is getattr(self, "stmt_expr", None):
                    args = self.split_args(m.group(1))
                    if len(args) == 4:
                        return E("List_setNewRect(%s, %s, %s)" % (obj.c, self.conv(idx, "int", "int32_t"), ", ".join(args)), "void", "void")
                if ict == "uint32_t" and not et:
                    return E("List_setU(%s, %s, %s)" % (obj.c, self.conv(idx, "uint", "uint32_t"), val), "*", "Any")  # (list_index_get)
                if ict not in INT_KEY_CT and not et:
                    # a Number or uint key on an Array: List_setN (list_index_get)
                    return E("List_setN(%s, %s, %s)" % (obj.c, self.conv(idx, "Number", "Number"), val), "*", "Any")
                if (v.ct or self.ctype(v.t)) in NUM_CT and (et == "Number" or (et is None and ict in INT_KEY_CT)):
                    return E("List_setNum(%s, %s, %s)" % (obj.c, self.conv(idx, "int", "int32_t"), self.conv(v, "Number", "Number")), "Number", "Number")
                return E("List_set(%s, %s, %s)" % (obj.c, self.conv(idx, "int", "int32_t"), val), "*", "Any")
            if oct_ in ("As3Array", "As3Array *"):
                return E("As3Array_set(%s%s, %s, %s)" % ("&" if oct_ == "As3Array" else "", obj.c, self.conv(idx, "uint", "uint32_t"), self.conv(v, "*ptr", "void *")), "*ptr", "void *")
            if oct_ == "As3Dict *":
                return E("Dict_set(%s, %s, %s)" % (obj.c, self.conv(idx, "*", "Any"), self.conv(v, "*", "Any")), "*", "Any")
            return E("dyn_index_set_in(%s, %s, %s, %s)" % (self.scope_c(), self.conv(obj, "*", "Any"), self.conv(idx, "*", "Any"), self.conv(v, "*", "Any")), "*", "Any")
        if target.kind == "Member" and target.object.kind != "Super":
            sobj = self.expr(target.object)
            if (sobj.ct or self.ctype(sobj.t)) == "As3Xml *" and getattr(n, "op", "=") == "=":
                # E4X: xml.vars = list (Snailiad's PlayState.saveData.xml.vars = ...)
                return E("Xml_setChild(%s, %s, %s)" % (sobj.c, cstr(target.name), self.conv(v, "*", "Any")), "*", "Any")
            if (sobj.ct or self.ctype(sobj.t)) == "As3List *" and sobj.t == "XMLList" and getattr(n, "op", "=") == "=":
                # E4X: list.child = v sets it in the list's element (Snailiad's new game:
                # saveData.xml.vars.savex = start; it was a member write on an Array, lost, the player at 0, 0)
                # x.b.c = v when x has no <b>: E4X makes the <b/> first (as3rt.h Xml_childMade); the write was lost
                first = "Xml_childMade(%s, %s)" % sobj.val if sobj.kind == "xml_child" else self.xml_first(sobj)
                return E("Xml_setChild(%s, %s, %s)" % (first, cstr(target.name), self.conv(v, "*", "Any")), "*", "Any")
            sci = self.w.classes.get(sobj.t)
            setter = "%s_set_%s" % (sobj.t, target.name)
            if sci is not None and sci.builtin and setter in self.w.cprotos and sobj.kind != "class":
                # a property of an engine struct with a C setter (Rectangle.left, ColorTransform.color)
                p = self.w.cprotos[setter]
                pct = p.params[-1][0] if p.params else "Number"
                m = self.w.find(sobj.t, target.name)
                return E("%s(%s, %s)" % (setter, sobj.c, self.conv(v, m.type if m else "*", pct)), "void", "void")
        if target.kind == "Member" and target.name == "fixed":
            fobj = self.expr(target.object)
            if (fobj.ct or self.ctype(fobj.t)) == "As3List *" and self.vector_elem(fobj.t):
                return E("Vector_set_fixed(%s, %s)" % (fobj.c, self.conv(v, "Boolean", "bool")), "void", "void")
        if target.kind == "Member" and target.name == "length":
            lobj = self.expr(target.object)
            if self.array_member(lobj.t, "length"):
                lobj = self.listify(lobj)
            if self.array_member(lobj.t, "length") and self.is_array_sub(lobj.t, "ByteArray"):
                lobj = self.listify(lobj)
            if (lobj.ct or self.ctype(lobj.t)) == "As3Bytes *":
                return E("As3Bytes_set_length(%s, %s)" % (lobj.c, self.conv(v, "uint", "uint32_t")), "void", "void")
            if (lobj.ct or self.ctype(lobj.t)) == "As3List *":
                # arr.length = n: the array grows (new slots undefined, a Vector's default) or shrinks
                et = self.vector_elem(lobj.t)
                fill = self.elem_default(et) if et else "ANY_UNDEF"
                return E("List_setLength(%s, %s, %s)" % (lobj.c, self.conv(v, "uint", "uint32_t"), fill), "uint", "uint32_t")
        if target.kind == "Attr":
            obj = self.expr(target.object)
            if self.is_proxy(obj):
                return self.set_proxy_attr(obj, target, v)
            key = cstr(target.name) if isinstance(target.name, str) else self.text(self.expr(target.name))
            # x.item.@id = v when x has no <item>: made first, as for x.item.c = v (as3rt.h Xml_childMade)
            el = "Xml_childMade(%s, %s)" % obj.val if obj.kind == "xml_child" else self.conv(obj, "XML")
            return E("Xml_setAttr(%s, %s, %s)" % (el, key, self.text(v)), "String")
        setter = self.find_setter(target)
        if setter is not None:
            obj_c, m = setter
            owner = m.owner.name
            name = m.name.rstrip("=")
            p = self.w.cprotos.get("%s_set_%s" % (owner, name))
            pct = p.params[-1][0] if p and p.params else self.ctype(m.type)
            arg = self.conv(v, m.type, pct)
            if p is None and m.owner.engine and not m.static and self.w.cfield(owner, name) is not None:
                fct = self.w.cfield(owner, name)  # a setter in AS3, a plain field in C
                field = "%s->%s" % (self.paren(obj_c), name)
                return E(self.wb_assign(field, fct, self.conv(v, m.type, fct), True), m.type, fct, kind="assign")
            vv = E(arg, m.type, pct)
            base = v.val if v.kind == "setter" else v  # a = b.p = c: the value of b.p = c is c's
            bct = base.ct or self.ctype(base.t)
            # The value of `r = o.p = x` is x as it was before the setter's coercion (ASC: dup, setproperty), read
            # after the call (conv of a "setter"). Written again there, x was evaluated twice: next() ran twice, and
            # `o.p += 5` or `++o.p` read the getter again after the setter had changed it (T_SetterOnce). So x goes
            # into a temporary first, unless it is a constant. Only a scalar or a pointer: a C struct read by value
            # (As3Array) is converted through its address, which a temporary's assignment does not have.
            if self.value_unused(n):
                pass
            elif base.kind in ("method", "super_method"):
                # a method reference becomes its Function value once (`f = o.onDone = this.handler`: one closure,
                # and f == o.onDone)
                if pct == "Any" or pct.endswith("*"):
                    tmp = self.new_tmp(pct)
                    arg = "(%s = %s)" % (tmp, arg)
                    vv = E(tmp, m.type, pct)
            elif bct in NUM_CT or bct in ("bool", "Any") or (bct.endswith("*") and base.kind != "class"):
                text = self.conv(v, base.t, bct)
                if self.constant_text(text):
                    vv = E(text, base.t, bct)
                else:
                    tmp = self.new_tmp(bct)
                    arg = self.conv(E("(%s = %s)" % (tmp, text), base.t, bct), m.type, pct)
                    vv = E(tmp, base.t, bct)
            if not m.static and self.is_virtual(m.owner.name, m.name) and (getattr(target, "object", None) is None or target.object.kind != "Super"):
                root = self.w.root_owner(m.owner.name, m.name)
                return E("V_%s(%s, %s)" % (self.gslots[(root.name, m.name)], obj_c, arg), "void", "void", kind="setter", val=vv)
            if m.static:
                guard = None if m.owner.engine else self.init_guard(m.owner)
                cname = self.fn_cname(m.owner, m) if getattr(m, "static_twin", False) else "%s_set_%s" % (owner, name)
                call = "%s%s(%s)%s" % ("(%s, " % guard if guard else "", cname, arg, ")" if guard else "")
                return E(call, "void", "void", kind="setter", val=vv)
            return E("%s_set_%s(%s, %s)" % (owner, name, obj_c, arg), "void", "void", kind="setter", val=vv)
        target.is_set = True
        te = self.expr(target)
        if te.kind == "dyn_get":  # its origin, not the C text (Typed IR)
            site, scope, obj, nm = te.val
            return E("dyn_set_site(&%s, %s, %s, %s, %s)" % (site, scope, obj, nm, self.conv(v, "*", "Any")), "*", "Any")
        if te.c.startswith("AS2C_TODO"):
            return E(te.c, "*", "Any")
        tct = te.ct or self.ctype(te.t)
        vct = v.ct or self.ctype(v.t)
        if tct in ("int32_t", "uint32_t") and (vct in ("Number", "int64_t") or (vct in ("int32_t", "uint32_t") and vct != tct))                 and not self.value_unused(n):
            # An assignment used as a value: AS3 gives the value BEFORE the int/uint coercion of the target
            # (ASC: subtract, dup, convert_u, setlocal; the dup is tested). Fear Less!'s Gen.Determine picks
            # an obstacle with `if (0 >= (_loc7_ = _loc7_ - p))` on a uint: the coerced value wrapped to
            # 4 billion, never <= 0, and every obstacle was the fallback skull (2026-11-21).
            tmp = self.new_tmp("Number")
            return E("(%s = %s, %s = %s, %s)" % (tmp, self.num(v), te.c, self.conv(E(tmp, "Number", "Number"), te.t, tct), tmp),
                     "Number", "Number")
        obj_c = None
        if target.kind == "Name" and te.c.startswith("self->") and self.cls is not None and not self.fn_static:
            obj_c = self.field_object(te.c, self.cls.name)
        elif target.kind == "Member" and target.object.kind != "Super":
            obj_c = self.field_object(te.c, self.expr(target.object).t)
        value_c = self.conv(v, te.t, tct)
        store = self.wb_assign(te.c, tct, value_c, self.in_block(target), obj_c)
        if self.is_shown_field(target):
            store = self.shown_store(target, te.c, tct, value_c, store)
        return E(store, te.t, tct, kind="assign")

    def x_CText(self, n):
        return E(n.c, n.t, n.ct)

    def x_New(self, n):
        return self.with_seq(self.x_New_inner, n)

    def x_New_inner(self, n):
        tn = n.type
        if tn.kind == "Name":
            name = tn.name
            if getattr(tn, "full", False):
                return self.new_class(name, n)
            loc = self.lookup_local(name)
            if loc is None and name in ("int", "uint", "Number", "String", "Boolean") and len(n.args) <= 1:
                # `new int(x)` is `int(x)` (a value, not an object, in AS3); `new int()` is 0
                if not n.args:
                    return E({"String": '""', "Boolean": "false"}.get(name, "0"), name)
                return self.expr(Node("Call", n.line, callee=tn, args=n.args))
            if loc is None:
                m = self.w.find(self.cls.name, name)
                if m is not None and m.kind == "field" and m.embed:
                    return self.new_embed(m, n)
                if m is None or m.kind != "field":
                    return self.new_class(name, n)
        elif tn.kind == "This" and self.fn_static and self.cls is not None and not getattr(self, "nested_this", False):
            return self.new_class(self.cls.name, n)  # `new this(...)` in a static context: the class itself
        elif tn.kind == "Member":
            obj = self.expr(tn.object)
            if obj.kind == "class":
                m = self.w.find(obj.t, tn.name)
                if m is not None and m.embed:
                    return self.new_embed(m, n)
        cls = self.expr(tn)
        if cls.t in ("*", "Object", "Function") or getattr(cls, "kind", None) in ("method", "super_method"):
            # a value of no known class: a function value is a constructor, any other is TypeError (as3_new_value)
            return E("as3_new_value(%s, %s)" % (self.conv(cls, "*", "Any"), self.argv(n.args)), "*", "Any")
        return E("as3_newv(%s, %s)" % (self.conv(cls, "Class", "const void *"), self.argv(n.args)), "*", "Any")

    def x_Call(self, n):
        return self.with_seq(self.x_Call_inner, n)

    def x_Call_inner(self, n):
        while n.callee.kind == "Paren":
            # (o.m)(), (d.f)(): the same call as without the parentheses (the reference keeps its object, `this`
            # is o). The call of a parenthesized method was left untranslated (T_ParenValue)
            n.callee = n.callee.value
        callee = n.callee
        w = self.w
        if getattr(n, "numbers", False):  # split_numbers
            return E("as3_split_nums(%s, %s, %s)" % (self.conv(self.expr(callee.object), "*", "Any"), cstr(n.args[0].value), self.scope_c()), "Array")
        if callee.kind == "Member":
            callee.is_callee = True  # list.appendChild(x) is a method of the list, not its children (x_Member)
        if callee.kind == "Member" and callee.name in self.REGEXP_STRING_METHODS and n.args and self.lib_regexp() \
                and self.expr(n.args[0]).t == "RegExp" and self.expr(callee.object).t in ("String", "*"):
            return self.regexp_string_call(n)
        if callee.kind == "Member" and callee.name == "applyFilter" and len(n.args) == 4 and self.expr(callee.object).t == "BitmapData" \
                and self.is_lib_subclass(self.expr(n.args[3]).t, "BitmapFilter"):
            # a filter of the AS3 library (BlurFilter, GlowFilter...): filter.applyTo(bitmapData, source, rect, point).
            # The filter moves to the front: the bitmap, source, rect, point and filter are evaluated first, in
            # AS3's order, when any of them has an effect (2026-11-22)
            parts = self.in_order([callee.object] + list(n.args[:4]))
            return self.x_Call(Node("Call", n.line, callee=Node("Member", n.line, object=parts[4], name="applyTo"),
                                    args=parts[:4]))
        if callee.kind == "Member" and callee.name == "copyPixels" and len(n.args) > 3 and not getattr(n, "mapped", False) \
                and self.expr(callee.object).t == "BitmapData":
            # Flash: copyPixels(source, sourceRect, destPoint, alphaBitmapData, alphaPoint, mergeAlpha); the engine's
            # BitmapData_copyPixels has no alpha bitmap (mergeAlpha is its 4th argument): with an alpha bitmap
            # that is not a literal null, BitmapData_copyPixelsMasked (flash.h). The mask was dropped before.
            merge = n.args[5] if len(n.args) >= 6 else Node("False", n.line)
            if n.args[3].kind != "Null":
                apt = n.args[4] if len(n.args) >= 5 and n.args[4].kind != "Null" else \
                    Node("New", n.line, type=Node("Name", n.line, name="Point"), args=[])
                masked = Node("Member", n.line, object=callee.object, name="copyPixelsMasked")
                return self.x_Call(Node("Call", n.line, callee=masked, args=list(n.args[:4]) + [apt, merge], mapped=True))
            if len(n.args) >= 5:
                # the call without the alpha bitmap does not need alphaPoint, but AS3 still evaluates it, left to
                # right with the others (audit AUD-005, T_AuditOrder)
                parts = self.in_order([callee.object] + list(n.args[:5]) + [merge])
                callee = Node("Member", callee.line, object=parts[0], name=callee.name)
                return self.x_Call(Node("Call", n.line, callee=callee, args=parts[1:4] + [parts[6]], mapped=True))
            return self.x_Call(Node("Call", n.line, callee=callee, args=list(n.args[:3]) + [merge], mapped=True))
        if callee.kind == "Member" and callee.name == "drawWithQuality" and n.args and self.expr(callee.object).t == "BitmapData":
            # ADAPTATION: draw; the quality (its last argument, evaluated as Flash does) is not used: the engine has one
            parts = self.in_order([callee.object] + list(n.args)) if len(n.args) > 6 else [callee.object] + list(n.args)
            return self.x_Call(Node("Call", n.line, callee=Node("Member", callee.line, object=parts[0], name="draw"), args=parts[1:7]))
        if callee.kind == "Member" and callee.name == "draw" and n.args and self.expr(callee.object).t == "BitmapData":
            source = self.expr(n.args[0]).t
            if self.is_display(source) or self.is_unknown_drawable(source):
                return self.draw_display(n, not self.is_display(source))
        # super(...)
        if callee.kind == "Super":
            parent = self.cls.extends
            if parent == "ByteArray" and w.classes[parent].builtin:
                return E("As3Bytes_init((As3Bytes *)self)", "void")
            if parent == "Array" and w.classes[parent].builtin and n.args:
                return self.array_super(n)
            if parent is None or parent not in w.classes or parent == "Object" or (w.classes[parent].builtin and parent == "Array"):
                return E("/* super() */ (void)0", "void")
            ctor = w.find(parent, "$ctor") if "$ctor" in w.classes[parent].members else None
            cname = "%s_ctor" % parent
            sp = ctor.params if ctor else []
            parent_ci = w.classes[parent]
            if not parent_ci.builtin and not parent_ci.engine and len(n.args) < self.required_args(sp):
                return self.arg_count_error(n, sp, n.args, parent)
            argc = self.ctor_reads_arguments(w.classes[parent], ctor)
            args = self.call_args(n.args, sp, w.cprotos.get(cname), True, n, cname,
                                  engine=w.classes[parent].engine, order_all=argc)
            e = E("SUPER(%s(%s))" % (cname, ", ".join(["(%s *)self" % parent] + args)), "void")
            return self.argc_set(e, len(n.args)) if argc else e
        if callee.kind == "Name" and self.cls is not None and not self.fn_static and self.lookup_local(callee.name) is None \
                and self.array_member(self.cls.name, callee.name) and w.find("Array", callee.name) is not None:
            return self.x_Call(Node("Call", n.line, callee=Node("Member", n.line, object=Node("This", n.line), name=callee.name), args=n.args))
        if callee.kind == "Name" and getattr(self, "e4x_item", None) and callee.name in self.XML_M and self.lookup_local(callee.name) is None:
            # inside xmlList.(condition) the node tested is in front of every other scope: x.item.(text() == "5") calls
            # its method. It was an unknown function, the filter found nothing
            item = Node("CText", n.line, c=self.e4x_item, t="XML", ct="As3Xml *")
            return self.x_Call(Node("Call", n.line, callee=Node("Member", n.line, object=item, name=callee.name), args=n.args))
        if callee.kind == "Name":
            name = callee.name
            if getattr(callee, "full", False) or (self.lookup_local(name) is None and w.find(self.cls.name, name) is None):
                if name in self.GLOBAL_FUNCS or name in w.classes or name.startswith("Vector.<"):
                    return self.global_call(name, n)
                if name in ("hasOwnProperty", "propertyIsEnumerable", "toString", "toLocaleString", "valueOf") \
                        and self.cls is not None and not self.fn_static:
                    # Object's own methods called without `this.` (Anodyne's FlxSprite: hasOwnProperty("player"),
                    # T_ObjectToString: toString())
                    return self.x_Call(Node("Call", n.line, callee=Node("Member", n.line, object=Node("This", n.line), name=name),
                                            args=n.args))
                if not name[0].isupper() and self.undefined_function(name):
                    # the name is looked up before the arguments are evaluated: they are not (T_UndefinedCall)
                    self.undefined_calls.append(name)  # --strict fails on it as on a TODO (as2c.py)
                    return E(self.undefined_name(n, name), "*", "Any")
        if callee.kind == "Member":
            r = self.builtin_method_call(callee, n)
            if r is not None:
                return r
        f = self.expr(callee)
        if f.kind in ("method", "super_method"):
            return self.method_call(callee, f, n)
        if f.kind == "dyn_get":  # its origin, not the C text (Typed IR)
            site, scope, obj, nm = f.val
            return E("dyn_callv_site(&%s, %s, %s, %s, %s)" % (site, scope, obj, nm, self.argv(n.args)), "*", "Any")
        if f.kind == "list_index":  # a[key](): `this` is the array, as below
            return E("dyn_call_index_in(%s, any_obj(%s), %s, %s)" % ((self.scope_c(),) + f.val + (self.argv(n.args),)), "*", "Any")
        if f.c.startswith("dyn_index_in(") and callee.kind == "Index":
            return E("dyn_call_index_in(%s, %s)" % (f.c[len("dyn_index_in("):-1], self.argv(n.args)), "*", "Any")
        return E("any_callv(%s, %s)" % (self.conv(f, "*", "Any"), self.argv(n.args)), "*", "Any")

    def x_Binary_eq(self, a, b):
        """a switch case: AS3 compares with === (switch ("7") { case 7: } does not match)"""
        act, bct = a.ct or self.ctype(a.t), b.ct or self.ctype(b.t)
        num_like = NUM_CT + ("bool",)
        if (act == "const char *" and bct in num_like) or (bct == "const char *" and act in num_like) or \
                (act == "bool" and bct in NUM_CT) or (bct == "bool" and act in NUM_CT):
            return "false"
        if act == "const char *" and bct == "const char *":
            return "as3_streq(%s, %s)" % (a.c, b.c)
        if act == "Any" or bct == "Any" or act == "const char *" or bct == "const char *":
            return "any_strict_eq(%s, %s)" % (self.conv(a, "*", "Any"), self.conv(b, "*", "Any"))
        if self.mixed_sign(act, bct):
            return "((int64_t)%s == (int64_t)%s)" % (self.paren(a.c), self.paren(b.c))
        return "(%s == %s)" % (a.c, b.c)
