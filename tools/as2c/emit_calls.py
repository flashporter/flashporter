"""The calls of the Emitter: a call node to its C - argument order and conversions, method
resolution, callbacks, default arguments. A responsibility group of emit.py, mixed into Emitter."""

import re

from emit_base import E, NUMERIC, NUM_CT, VALUE_STRUCTS, cstr
from parse import Node


class EmitCalls:
    def argv(self, arg_nodes):
        """`count, array of Any` for the runtime's ...v functions"""
        if not arg_nodes:
            return "0, NULL"
        return "%d, (Any[]){%s}" % (len(arg_nodes), ", ".join(self.conv(self.expr(a), "*", "Any") for a in arg_nodes))

    @staticmethod
    def required_args(params):
        """how many arguments a call must pass: parameters without a default that are not ...rest"""
        return sum(1 for p in params if p[2] is None and not p[3])

    def arg_count_error(self, node, params, arg_nodes, display, prefix=None):
        """a call that leaves out a required parameter: AS3 evaluates the receiver and the arguments given
        (left to right), then throws ArgumentError #1063 without entering the function (avmplus
        MethodEnv::argcError; as3rt.c as3_arg_count_error). It was an AS2C_TODO "missing argument"
        (Hack Slash Crawl's SwfSymbols: new hud(); T_ArgCount)."""
        parts = []
        if prefix is not None:
            parts.append("(void)(%s)" % prefix)
        for i, a in enumerate(arg_nodes):
            p = params[i] if i < len(params) else None
            e = self.conv(self.expr(a), p[1]) if p is not None else self.conv(self.expr(a), "*", "Any")
            parts.append("(void)(%s)" % e)
        parts.append("as3_arg_count_error(%s, %d, %d)" % (cstr(display), self.required_args(params), len(arg_nodes)))
        return E("(" + ", ".join(parts) + ")", "*", "Any")

    def call_args(self, arg_nodes, params, proto, has_self, node, cname, engine=False, order_all=False):
        """C argument texts (without self). params: AS3 [(name, type, default, rest)] or None."""
        out = []
        cparams = None
        if proto is not None:
            cparams = proto.params[1:] if has_self else list(proto.params)
        elif engine:
            self.missing_c[cname] = self.missing_c.get(cname, 0) + 1
        ci = 0  # index into cparams
        nparams = len(params) if params is not None else len(arg_nodes)
        # AS3 evaluates the arguments from left to right, C in any order (MSVC and the 3DS's GCC differ):
        # when a later argument has an effect (`addKey(String.fromCharCode(i), i++)`, and calls:
        # `new FlxSprite(FlxG.random() * 40, FlxG.random() * 30)` put FlxCollisions' blocks elsewhere on
        # the 3DS than on the PC, 2026-11-20), the arguments up to it go into temporaries, in order (the
        # effectful one too, so that the arguments after it see what it did). The assignments ride in a
        # comma expression around the call (x_Call / x_New), so a call in a condition stays in place.
        last_write = max([j for j, a in enumerate(arg_nodes) if self.has_effects(a)], default=-1)
        if order_all and last_write >= 0:
            last_write = len(arg_nodes)  # as3_argc is set after the arguments (argc_set): all of them first

        def ordered(text, ct, j):
            if j > last_write or (j == len(arg_nodes) - 1 and not order_all) or                     arg_nodes[j].kind in ("Num", "Str", "Undefined", "Null", "True", "False"):
                return text
            tmp = self.new_tmp(ct)
            if self.seq_stack:
                self.seq_stack[-1].append("%s = %s" % (tmp, text))
            else:
                self.pre.append("%s = %s;" % (tmp, text))
            return tmp
        i = 0
        while i < max(nparams, len(arg_nodes)):
            p = params[i] if params is not None and i < len(params) else None
            if p is None and params is not None and not engine and proto is None:
                break  # more arguments than the AS3 function declares (decompiled code): AS3 would not compile it
            if p is not None and p[3]:  # ...rest
                rest = [self.conv(self.expr(a), "*", "Any") for a in arg_nodes[i:]]
                out.append("LIST(%s)" % ", ".join(rest) if rest else "List_new()")
                break
            if i < len(arg_nodes):
                e = self.expr(arg_nodes[i])
                anode = arg_nodes[i]
            elif p is not None and p[2] is not None:
                d = p[2]
                anode = d if isinstance(d, Node) else None
                e = self.default_expr(d, cname) if isinstance(d, Node) else self.default_text(d, p[1])
            elif p is not None and cparams is not None and ci < len(cparams):
                cct = cparams[ci][0]  # the AS3 call leaves it out (an AS3 default that the C function spells out)
                if cct in self.w.C_ARRAYS and ci + 1 < len(cparams) and cparams[ci + 1][0] in ("uint32_t", "int32_t"):
                    out.append("NULL")
                    out.append("0")
                    ci += 2
                    i += 1
                    continue
                out.append("false" if cct == "bool" else "0" if cct in NUM_CT else "(%s){0}" % cct if cct in VALUE_STRUCTS else "NULL")
                ci += 1
                i += 1
                continue
            elif p is not None:
                e = E(self.todo(node, "missing argument %s of %s" % (p[0], cname)), p[1])
                anode = None
            else:
                break
            pt = p[1] if p is not None else "*"
            if cparams is not None and ci >= len(cparams) and (p is None or not p[3]):
                if i < len(arg_nodes):
                    self.missing_c[cname + " (AS3 passes more arguments than C takes)"] = self.missing_c.get(cname + " (AS3 passes more arguments than C takes)", 0) + 1
                break
            if cparams is not None and ci < len(cparams):
                cct = cparams[ci][0]
                # Array -> pointer + length
                if cct in ("const int32_t *", "int32_t *") and ci + 1 < len(cparams) and cparams[ci + 1][0] == "uint32_t" and (e.ct or self.ctype(e.t)) in ("As3List *", "Any", "void *"):
                    if anode is not None and anode.kind == "Array" and all(x.kind in ("Num", "Unary") for x in anode.items) and anode.items:
                        out.append("ARR(%s)" % ", ".join(self.conv(self.expr(x), "int", "int32_t") for x in anode.items))
                    else:
                        lc = self.conv(e, "Array", "As3List *")
                        if anode is not None and self.has_effects(anode):
                            tmp = self.new_tmp("As3List *")
                            if self.seq_stack:
                                self.seq_stack[-1].append("%s = %s" % (tmp, lc))
                            else:
                                self.pre.append("%s = %s;" % (tmp, lc))
                            lc = tmp
                        out.append("LIST_INTS(%s)" % lc)
                    ci += 2
                    i += 1
                    continue
                # Array -> a C array of uint / Number / Point, and its count when the next C parameter is one
                # (Kingdom: perlinNoise(..., [offset]) went to C as `(const Point *)LIST(...), 0`)
                single_point = cct in ("const Point *", "Point *") and not (ci + 1 < len(cparams) and cparams[ci + 1][0] in ("uint32_t", "int32_t")) \
                    and e.t in ("*", "Object", "Point")
                # (a Point parameter with no count after it is one Point, not an array of them: Point.distance(list[i], p),
                # Big Pixel Racing's Vehicle.setPathInfo, went through List_c_points and crashed)
                if cct in self.w.C_ARRAYS and not single_point and (e.ct or self.ctype(e.t)) in ("As3List *", "Any", "void *"):
                    elem = cct.replace("const ", "").replace("*", "").strip()
                    has_count = ci + 1 < len(cparams) and cparams[ci + 1][0] in ("uint32_t", "int32_t")
                    if anode is not None and anode.kind == "Array" and anode.items:
                        astype = {"int32_t": "int", "uint32_t": "uint", "Number": "Number", "Point": "Point"}[elem]
                        items = []
                        for x in anode.items:
                            xc = self.conv(self.expr(x), astype, elem + (" *" if elem == "Point" else ""))
                            items.append("*%s" % self.paren(xc) if elem == "Point" else xc)
                        out.append("((%s[]){%s})" % (cct.replace("*", "").strip(), ", ".join(items)))
                        count = str(len(anode.items))
                    else:
                        lc = self.conv(e, "Array", "As3List *")
                        if anode is not None and self.has_effects(anode):
                            tmp = self.new_tmp("As3List *")
                            if self.seq_stack:
                                self.seq_stack[-1].append("%s = %s" % (tmp, lc))
                            else:
                                self.pre.append("%s = %s;" % (tmp, lc))
                            lc = tmp
                        out.append("List_c_%s(%s)" % ({"int32_t": "ints", "uint32_t": "uints", "Number": "nums", "Point": "points"}[elem], lc))
                        # a null array (perlinNoise(..., null) in Happy Wheels Demo) has no ->length: C
                        # type-checks both arms of ?:, so `((NULL) ? (NULL)->length : 0)` did not compile
                        count = "0" if lc == "NULL" else "((%s) ? (%s)->length : 0)" % (lc, lc)
                    if has_count:
                        out.append(count)
                        ci += 1
                    ci += 1
                    i += 1
                    continue
                if cct in ("As3Callback0", "As3Callback2", "As3AnimCallback", "fnptr"):
                    out.append(self.callback(e, cct, anode if anode is not None else node))
                else:
                    out.append(self.conv(e, pt, cct) if i >= len(arg_nodes) else ordered(self.conv(e, pt, cct), cct, i))
                ci += 1
            else:
                if cparams is not None and i >= len(arg_nodes):
                    break  # the C function has fewer parameters than AS3 declares defaults for
                out.append(self.conv(e, pt) if i >= len(arg_nodes) else ordered(self.conv(e, pt), self.ctype(pt), i))
            i += 1
        if cparams is not None and ci < len(cparams):
            # the C function takes more than the AS3 declaration: neutral values, and a note in the report
            self.missing_c[cname + " (C has extra parameters)"] = self.missing_c.get(cname + " (C has extra parameters)", 0) + 1
            for cct, _ in cparams[ci:]:
                out.append("false" if cct == "bool" else "0" if cct in NUM_CT else "(%s)AS3_NULL_FN" % cct if cct.startswith("As3") and "Callback" in cct else "NULL")
        return out

    def default_expr(self, d, cname):
        """a default argument that is an expression (`AutoTile:uint = OFF`): its names belong to
        the class that declares the function, not to the class that calls it"""
        owner = None
        for name in self.w.classes:
            if cname.startswith(name + "_") and (owner is None or len(name) > len(owner.name)):
                owner = self.w.classes[name]
        if owner is None or owner is self.cls:
            return self.expr(d)
        saved = (self.cls, self.scopes, self.fn_static)
        self.cls, self.scopes, self.fn_static = owner, [{}], True
        try:
            return self.expr(d)
        finally:
            self.cls, self.scopes, self.fn_static = saved

    def default_text(self, d, t):
        if d in ("null",):
            return E("NULL", "null", "void *")
        if d in ("true", "false"):
            return E(d, "Boolean")
        if d.startswith("'") or d.startswith('"'):
            return E(cstr(d[1:-1]), "String")
        return E(d, t if t in NUMERIC else "Number")

    def callback_fits(self, node, cct):
        """can this method be called by the engine as `fn(self, ...)` of callback type cct?"""
        m = self.resolve_method(node) if node is not None and node.kind in ("Name", "Member") else None
        if m is None or m.static or m.kind != "method":
            return False
        cts = [self.ctype(p[1]) for p in m.params]
        if any(p[3] for p in m.params):
            return False
        ret = self.ctype(m.type)
        if cct == "As3Callback0":
            return not cts and ret == "void"
        if cct == "As3Callback2":
            return len(cts) == 2 and all(ct.endswith(" *") and ct != "const char *" for ct in cts) and ret in ("bool", "void")
        if cct == "As3AnimCallback":
            return cts == ["const char *", "uint32_t", "uint32_t"] and ret == "void"
        return False

    def callback(self, e, cct, node):
        if e.c == "NULL":
            return "(%s)AS3_NULL_FN" % cct if cct != "fnptr" else "NULL"
        if e.kind == "method" and cct != "fnptr" and not self.callback_fits(node, cct):
            # a static function or other parameter types: through a closure and a trampoline (as3rt.h)
            return "any_to_%s(%s)" % (cct[3:].lower(), self.conv(e, "*", "Any"))
        if e.kind == "method":
            # the object may hold ", (void *)" itself (as in method_call): the function is after the last one
            # (audit CODE_REVIEW_TOOLS_C 2026-12-08, emit_calls.py:180)
            obj, fn = e.c.rsplit(", (void *)", 1)
            if cct == "fnptr":
                return "(void *)%s" % fn
            sig = {"As3Callback0": "void (*)(void *)", "As3Callback2": "bool (*)(void *, FlxObject *, FlxObject *)",
                   "As3AnimCallback": "void (*)(void *, const char *, uint32_t, uint32_t)"}[cct]
            return "(%s)AS3_FN(%s, (%s)%s)" % (cct, obj, sig, fn)
        if cct == "fnptr" and node is not None and node.kind == "Name" and node.name in self.w.classes \
                and not self.w.classes[node.name].engine and not self.lookup_local(node.name):
            # a class where C takes its constructor (FlxGame(w, h, InitialState): FlxState *(*)(void))
            return "(void *)%s_new" % node.name
        if cct == "fnptr":
            return self.todo(node, "function value where C wants a function pointer")
        return "any_to_%s(%s)" % (cct[3:].lower(), self.conv(e, "*", "Any"))

    GLOBAL_FUNCS = {"trace", "int", "uint", "Number", "String", "Boolean", "parseInt", "parseFloat", "isNaN", "getTimer", "Array",
                    "XML", "isFinite", "getQualifiedClassName", "getQualifiedSuperclassName", "getDefinitionByName", "describeType",
                    "§§push", "§§pop", "§§newclass"}

    def method_call(self, callee, f, n):
        w = self.w
        # the object expression itself may contain ", (void *)" (a callback argument in a `new`
        # expression, e.g. `new MenuBtn(..., any_fn(self, (void *)State_open)).hasState`): the
        # method reference is always the LAST part
        obj_c, fn = f.c.rsplit(", (void *)", 1)
        # owner names may contain underscores: find the member again
        m = self.resolve_method(callee)
        if m is None:
            return E(self.todo(n, "call of %s" % fn), "*", "Any")
        owner = m.owner.name
        cname = self.fn_cname(m.owner, m) if getattr(m, "static_twin", False) else "%s_%s" % (owner, m.name)
        if m.params is not None and not m.owner.builtin and not m.owner.engine \
                and len(n.args) < self.required_args(m.params):
            prefix = None
            if not m.static and m.kind != "constructor" and callee.kind == "Member" and callee.object.kind != "Super" and ", (void *)" in f.c:
                prefix = f.c.rsplit(", (void *)", 1)[0]
            return self.arg_count_error(n, m.params, n.args, "%s.%s" % (owner, m.name), prefix)
        proto = w.cprotos.get(cname)
        # AS3 evaluates the object before the arguments: when both have effects (`next().copyPixels(src(),
        # ...)`), the object goes into a temporary first, in the same ordered frame as the arguments
        # (call_args); in C it was evaluated last (2026-11-22)
        if callee.kind == "Member" and callee.object.kind != "Super" and not m.static and self.seq_stack \
                and self.has_effects(callee.object) and any(self.has_effects(a) for a in n.args):
            oe = self.expr(callee.object)
            if (oe.ct or self.ctype(oe.t)) not in VALUE_STRUCTS and (oe.ct is None or oe.ct.endswith("*")):
                tmp = self.new_tmp(oe.ct or self.ctype(oe.t))
                self.seq_stack[-1].append("%s = %s" % (tmp, obj_c))
                obj_c = tmp
        is_super = f.kind == "super_method"
        # a virtual call takes its arguments as the root method declares them (below): only once, the
        # arguments with effects ran twice when both lists were made (applyFilter -> filter.applyTo, 2026-11-22)
        virtual = not m.static and not is_super and self.is_virtual(owner, m.name)
        argc = self.argc_needed(m)
        if virtual:
            args = None
        else:
            args = self.call_args(n.args, m.params, proto, not m.static, n, cname, engine=m.owner.engine, order_all=argc)
        if argc:
            return self.argc_set(self.method_call_rest(callee, f, n, m, owner, cname, proto, obj_c, is_super, virtual, args),
                                 len(n.args))
        return self.method_call_rest(callee, f, n, m, owner, cname, proto, obj_c, is_super, virtual, args)

    def method_call_rest(self, callee, f, n, m, owner, cname, proto, obj_c, is_super, virtual, args):
        w = self.w
        if virtual:
            root = w.root_owner(owner, m.name)
            rm = root.members[m.name]
            rargs = self.call_args(n.args, rm.params, w.cprotos.get("%s_%s" % (root.name, m.name)), True, n, cname,
                                   engine=root.engine, order_all=self.argc_needed(m))
            return E("V_%s_%s(%s)" % (root.name, m.name, ", ".join([obj_c] + rargs)), rm.type, self.ctype(rm.type))
        rct = proto.ret if proto else self.ctype(m.type)
        if m.static:
            guard = self.init_guard(m.owner) if not m.owner.engine else None
            if guard:
                return E("(%s, %s(%s))" % (guard, cname, ", ".join(args)), m.type, rct)
            return E("%s(%s)" % (cname, ", ".join(args)), m.type, rct)
        selfarg ="(%s *)%s" % (m.owner.name, self.paren(obj_c))
        if m.owner.name in VALUE_STRUCTS:
            own = self.expr(callee.object) if callee.kind == "Member" and callee.object.kind != "Super" else None
            own = self.cls.name + " *" if own is None else own.ct or self.ctype(own.t)
            if self.value_base(own) is not None:
                selfarg = self.value_part(obj_c, own)
        if callee.kind == "Member" and callee.object.kind != "Super":
            oe = self.expr(callee.object)
            if (oe.ct or self.ctype(oe.t)) in VALUE_STRUCTS:
                selfarg = self.conv(oe, m.owner.name, m.owner.name + " *")
            elif oe.ct is not None and not oe.ct.endswith("*") and oe.ct in w.ctypedefs and m.owner.builtin:
                selfarg = "&%s" % self.paren(oe.c)  # a struct field (Shape.graphics): its address
        if is_super:
            return E("SUPER(%s(%s))" % (cname, ", ".join([selfarg] + args)), m.type, rct)
        call ="%s(%s)" % (cname, ", ".join([selfarg] + args))
        return E(call, m.type, rct)

    def resolve_method(self, callee):
        w = self.w
        if callee.kind == "Name":
            return (w.find_static if self.fn_static else w.find)(self.cls.name, callee.name)
        if callee.kind == "Member":
            if callee.object.kind == "Super":
                return w.find(self.cls.extends, callee.name)
            obj = self.expr(callee.object)
            if obj.kind == "class" and obj.t in w.classes:
                return w.find_static(obj.t, callee.name)
            oct_ = obj.ct or self.ctype(obj.t)
            t = obj.t if obj.t in w.classes else (oct_[:-2] if oct_.endswith(" *") else oct_)
            return w.find(t, callee.name)
        return None

    NO_ARG_CALLS = {"int": ("0", "int"), "uint": ("0", "uint"), "Number": ("0.0", "Number"), "String": ('""', "String"),
                    "Boolean": ("false", "Boolean"), "isNaN": ("true", "Boolean"), "isFinite": ("false", "Boolean"),
                    "parseInt": ("NAN", "Number"), "parseFloat": ("NAN", "Number")}

    def global_call(self, name, n):
        args = [self.expr(a) for a in n.args]
        if not args and name == "XML":
            return E('Xml_parse("")', "XML")
        if not args and name in ("describeType", "getQualifiedClassName", "getQualifiedSuperclassName"):
            args = [E("ANY_UNDEF", "*", "Any")]
        if not args and name in self.NO_ARG_CALLS:
            # int(), String(), isNaN()... called with nothing: the type's empty value, or the value of the
            # parameter's default (AVM2: isNaN(n:Number = undefined), parseInt(s:String = "NaN")). args[0]
            # crashed the translator (CODE_REVIEW_TOOLS_C, emit_calls.py:288)
            return E(*self.NO_ARG_CALLS[name])
        if name == "getDefinitionByName" and args:
            # a class of the game or the engine by its name; ReferenceError when there is none
            return E("as3_getDefinitionByName(%s)" % self.text(args[0]), "Class", "const As3Class *")
        if name == "trace":
            if not args:
                return E("(void)0", "void")
            texts = [self.text(x) for x in args]
            # every argument is evaluated even when trace output is off (trace(f()) still calls f()), but only for
            # what it does: the text of one without a call, a getter or an assignment is made only when it is shown.
            # Games leave trace("x " + this.x) in code that runs every frame, and that was a new String each time
            parts = []
            vals = []
            acts = [self.has_effects(a) or re.search(r"_get_|\bV_|\bdyn_|=", re.sub(r'"(?:[^"\\]|\\.)*"', "", t)) is not None
                    for a, t in zip(n.args, texts)]
            for i, (a, t) in enumerate(zip(n.args, texts)):
                # (one that stands before an argument that acts is read first: trace(x, x++))
                if a.kind in ("Num", "Str", "Undefined", "Null", "True", "False") or not any(acts[i:]):
                    vals.append(t)
                else:
                    tmp = self.new_tmp("const char *")
                    parts.append("%s = %s" % (tmp, t))
                    vals.append(tmp)
            text = vals[0] if len(vals) == 1 else "AS3_CAT(%s)" % ", ".join(
                p for i, s in enumerate(vals) for p in ([s] if i == 0 else ['" "', s]))
            call = "(As3_traceOn ? as3_trace(%s) : (void)0)" % text
            if parts:
                call = "(%s, %s)" % (", ".join(parts), call)
            return E(call, "void")
        if name == "int":
            return E(self.conv(args[0], "int", "int32_t"), "int")
        if name == "uint":
            return E(self.conv(args[0], "uint", "uint32_t"), "uint")
        if name == "Number":
            return E(self.conv(args[0], "Number", "Number"), "Number")
        if name == "String":
            # the conversion function: String(null) == "null", String(undefined) == "undefined"
            sct = args[0].ct or self.ctype(args[0].t)
            if sct in NUM_CT or sct == "bool":
                return E(self.text(args[0]), "String")
            if sct == "const char *":
                return E("as3_String(%s)" % args[0].c, "String")
            if (sct.endswith(" *") and sct[:-2] in ("Point", "Rectangle", "Matrix", "ColorTransform")) or \
                    (sct == "As3List *" and args[0].t == "XMLList"):
                # their own text (an XMLList's XML: as an untyped value it would be an Array's, "1,2")
                return E("as3_String(%s)" % self.text(args[0]), "String")
            return E("any_String(%s)" % self.conv(args[0], "*", "Any"), "String")
        if name == "Boolean":
            return E(self.as_bool(args[0]), "Boolean")
        if name == "parseInt":
            # the argument is a String: undefined is null there, read as "null" (as3.h parseIntRadix), not "undefined"
            s = self.conv(args[0], "String")
            if len(args) > 1:  # the radix (as3.h parseIntRadix; it was dropped: T_ParseInt)
                return E("parseIntRadix(%s, %s)" % (s, self.conv(args[1], "int", "int32_t")), "Number")
            return E("parseInt(%s)" % s, "Number")
        if name == "parseFloat":
            return E("as3_parseFloat(%s)" % self.text(args[0]), "Number")
        if name == "isNaN":
            # (Number): C's isnan / isfinite take only a floating-point value, and an int or null stays an integer
            # in C after conv (gcc refused isnan(0), T_IsNaNTyped)
            return E("isnan((Number)%s)" % self.paren(self.conv(args[0], "Number", "Number")), "Boolean")
        if name == "isFinite":
            return E("isfinite((Number)%s)" % self.paren(self.conv(args[0], "Number", "Number")), "Boolean")
        if name == "getTimer":
            return E("as3_getTimer()", "int")
        if name == "Array":
            return self.new_class("Array", n)
        if name == "XML":
            e = args[0]
            if e.t == "String":  # XML("<break />") reads the text; it was a cast of the characters' address (T_XmlIndex)
                return E("Xml_parseStrict(%s)" % self.text(e), "XML")
            if e.t not in ("XML", "XMLList") and e.c != "NULL":
                return E("Xml_convert(%s)" % self.conv(e, "*", "Any"), "XML")
            return E(self.conv(e, "XML"), "XML")
        if name == "XMLList":
            # XMLList(v): an XMLList is itself, anything else is read (as3xml.c XmlList_new). It was a cast: XMLList("<a/><b/>")
            # read the String's characters as a list (AddressSanitizer global-buffer-overflow)
            e = args[0] if args else None
            if e is None:
                return E("List_new()", "XMLList", "As3List *")
            if e.t == "XMLList" and (e.ct or self.ctype(e.t)) == "As3List *":
                return E(e.c, "XMLList", "As3List *")
            if e.t == "String":
                return E("XmlList_parse(%s)" % self.text(e), "XMLList", "As3List *")
            return E("XmlList_new(%s, false)" % self.conv(e, "*", "Any"), "XMLList", "As3List *")
        if name == "describeType":
            # flash.utils.describeType(SomeClass): the list of its variables, from the reflection table
            if args[0].kind == "class":
                self.reflect_all.add(args[0].t)
            return E("as3_describeType(%s)" % self.conv(args[0], "*", "Any"), "XML")
        if name == "§§push":  # FFDec: the AVM2 operand stack across statements (as3rt.c as3_dstack_*)
            return E("as3_dstack_push(%s)" % self.conv(args[0], "*", "Any"), "void", "void")
        if name == "§§pop":
            return E("as3_dstack_pop()", "*", "Any")
        if name == "§§newclass":  # FFDec: a script defines its class: the class object
            return args[0]
        if name == "getQualifiedClassName":
            return E("any_qualifiedClassName(%s)" % self.conv(args[0], "*", "Any"), "String")
        if name == "getQualifiedSuperclassName":
            return E("any_superclassName(%s)" % self.conv(args[0], "*", "Any"), "String")
        if name.startswith("Vector.<") and name.endswith(">") and len(n.args) == 1:
            # Vector.<T>(array): a new Vector of the items, each converted to T
            elem = name[len("Vector.<"):-1]
            if n.args[0].kind == "Array":
                return self.x_VectorLit(Node("VectorLit", n.line, type=elem, items=n.args[0].items))
            return E("List_toVector(%s, %s)" % (self.conv(args[0], "Array", "As3List *"), cstr(elem)), name, "As3List *")
        if name == "RegExp" and self.lib_regexp():
            # RegExp("a+", "g") called as a function is new RegExp("a+", "g"), and RegExp(re) of a RegExp with no
            # flags is re itself (ECMA-262 15.10.3.1, avmplus RegExpClass::call). As a cast it read the String's
            # characters as a RegExp object and crashed (T_RegExpCall)
            if len(args) == 1 and args[0].t == "RegExp":
                return args[0]
            if len(args) == 1 and (args[0].ct or self.ctype(args[0].t)) == "Any":
                # an untyped argument is decided at run time: a String in a `*` variable is a new RegExp (the
                # checked cast it had threw TypeError #1034), a RegExp is itself
                tmp = self.new_tmp("Any")
                made = self.new_class("RegExp", Node("Call", n.line, args=[Node("CText", n.line, c=tmp, t="*", ct="Any")]))
                return E("(%s = %s, as3_is(any_to_inst(%s), &RegExp_class) ? (RegExp *)any_to_inst(%s) : %s)" %
                         (tmp, args[0].c, tmp, tmp, made.c), "RegExp", made.ct)
            return self.new_class("RegExp", n)
        if name in self.w.classes:  # a cast: Player(x)
            ci = self.w.classes[name]
            if ci.builtin and name not in VALUE_STRUCTS:
                return E(self.conv(args[0], name), name)
            act = args[0].ct or self.ctype(args[0].t)
            known = args[0].t in self.w.classes and any(c.name == name for c in self.w.chain(args[0].t))
            if not known and not ci.engine and not ci.builtin and name not in VALUE_STRUCTS and (act == "Any" or act.endswith(" *")) \
                    and act not in ("const char *", "const void *"):
                if ci.interface:
                    t = self.new_tmp("void *")
                    v = self.conv(args[0], "*ptr", "void *")
                    return E("(%s = %s, %s == NULL || as3_is_%s(%s) ? (%s *)%s : (%s *)as3_cast_fail(any_obj(%s), %s))" %
                             (t, v, t, name, t, name, t, name, t, cstr(name)), name, name + " *")
                return E("((%s *)%s(%s, &%s_class))" % (name, "any_cast" if act == "Any" else "as3_cast",
                                                         args[0].c if act == "Any" else "(void *)" + self.paren(args[0].c), name), name, name + " *")
            if name in VALUE_STRUCTS and (act == "Any" or self.value_base(act) is not None):
                return E(self.conv(args[0], name, name + " *"), name, name + " *")
            return E("((%s *)%s)" % (name, self.conv(args[0], "*ptr", "void *")), name, name + " *")
        return E(self.todo(n, "global function %s" % name), "*", "Any")

    STRING_M = {"charAt", "charCodeAt", "indexOf", "lastIndexOf", "substr", "substring", "slice", "split", "toLowerCase", "toUpperCase",
                "replace", "toString", "concat", "search", "match"}
    LIST_M = {"push", "pop", "shift", "unshift", "indexOf", "join", "concat", "slice", "splice", "reverse", "sort", "sortOn", "toString", "lastIndexOf"}
    XML_M = {"name", "namespace", "attribute", "child", "children", "elements", "descendants", "appendChild", "toXMLString", "toString", "parent", "length", "attributes", "copy", "localName", "text", "hasOwnProperty", "childIndex", "setName", "nodeKind", "hasSimpleContent", "hasComplexContent",
             "insertChildAfter", "insertChildBefore", "prependChild", "setChildren", "replace", "normalize", "contains", "setLocalName"}

    def object_method_inherited(self, cname, name):
        """an instance of cname (a class of the program, or Object when None) takes Object.prototype's method
        `name`: no class of its chain declares an instance member of that name"""
        if cname is None or cname == "Object":
            return True
        chain = self.w.chain(cname)
        if not chain or any(ci.builtin or ci.engine or ci.interface for ci in chain) or \
                (chain[-1].extends not in (None, "Object")):
            return False  # a built-in or engine class (or one unknown) up the chain may have its own
        m = self.w.find(cname, name)
        return m is None or getattr(m, "static", False)

    def declared_below(self, cname, name):
        """a subclass of cname declares an instance member `name` (the object may be one of those)"""
        for ci in self.w.classes.values():
            m = ci.members.get(name) if ci.name != cname else None
            if m is not None and not getattr(m, "static", False) and any(c.name == cname for c in self.w.chain(ci.name)):
                return True
        return False

    def builtin_method_call(self, callee, n):
        """String / Array / XML / Math / Object methods; None = not one of them"""
        name = callee.name
        if callee.object.kind == "Super":
            if name in ("toString", "toLocaleString") and not n.args and self.cls is not None and not self.fn_static \
                    and self.object_method_inherited(self.cls.extends, name):
                # super.toString() where no parent declares one: Object's, with the class the object really is
                # ("C:" + super.toString() is "C:[object C]"). as3_obj_str would call this class's own toString again
                return E('AS3_CAT("[object ", ((As3Object *)self)->klass->name, "]")', "String")
            return None
        if callee.object.kind == "Name" and callee.object.name == "Math" and self.lookup_local("Math") is None:
            args = [self.conv(self.expr(a), "Number", "Number") for a in n.args]
            fn = {"floor": "as3_floor", "ceil": "ceil", "sin": "sin", "cos": "cos", "tan": "tan", "atan": "atan", "asin": "asin", "acos": "acos",
                  "exp": "exp", "log": "log"}.get(name, "Math_" + name)
            if name in ("max", "min") and len(args) < 2:
                # Math.max() is -Infinity, Math.min() Infinity; one argument: that number
                return E(args[0] if args else ("(-INFINITY)" if name == "max" else "INFINITY"), "Number")
            if name in ("max", "min") and len(args) > 2:
                c = args[0]
                for a in args[1:]:
                    c = "Math_%s(%s, %s)" % (name, c, a)
                return E(c, "Number")
            return E("%s(%s)" % (fn, ", ".join(args)), "Number")
        if callee.object.kind == "Name" and callee.object.name == "String" and name == "fromCharCode":
            if not n.args:
                return E('""', "String")
            parts = ["as3_fromCharCode(%s)" % self.conv(self.expr(a), "int", "int32_t") for a in n.args]
            return E(parts[0] if len(parts) == 1 else "AS3_CAT(%s)" % ", ".join(parts), "String")
        obj = self.expr(callee.object)
        if self.array_member(obj.t, name):
            obj = self.listify(obj)
        if obj.kind == "class":
            return None
        oct_ = obj.ct or self.ctype(obj.t)
        if obj.kind == "attr" and obj.val is not None and name == "length" and not n.args:
            # x.@name.length(): an XMLList of the attribute in AS3, 1 when the element has it (even empty), else 0;
            # x.@*.length() is the number of attributes. Held as its text, the call was the String's length
            # called as a function ("call of a value that is not a function", undefined: T_XmlAttrList)
            el, key = obj.val[:2]
            if len(obj.val) > 2:  # of an XMLList: every element's (x.item.@id.length() was undefined)
                return E("(int32_t)XmlList_attrList(%s, %s)->length" % (el, key), "int")
            if key == '"*"':
                return E("(int32_t)Xml_attributes(%s)->length" % el, "int")
            if re.fullmatch(r'"[\w.\-]*"', key):
                return E("(int32_t)Xml_hasOwnProperty(%s, %s)" % (el, cstr("@" + key[1:-1])), "int")
            # a name known at run time: "*" is every attribute, null the one named "null" (as Xml_attr)
            k = self.new_tmp("const char *")
            return E('(%s = %s, %s = %s != NULL ? %s : "null", strcmp(%s, "*") == 0 ? (int32_t)Xml_attributes(%s)->length : '
                     '(int32_t)Xml_hasOwnProperty(%s, AS3_CAT("@", %s)))' % (k, key, k, k, k, k, el, el, k), "int")
        if oct_ == "As3Xml *" and name == "namespace" and len(n.args) <= 1:
            # a Namespace is its URI (emit.py NAMESPACES): x.namespace() and x.namespace(prefix), as3rt.h Xml_namespace
            if not n.args:
                return E("any_str(Xml_namespace(%s))" % obj.c, "*", "Any")
            ns = self.new_tmp("const char *")
            return E("(%s = Xml_namespacePrefix(%s, %s), %s != NULL ? any_str(%s) : ANY_UNDEF)"
                     % (ns, obj.c, self.text(self.expr(n.args[0])), ns, ns), "*", "Any")
        if oct_ == "As3Xml *" and name == "attribute" and len(n.args) == 1:
            arg = self.expr(n.args[0])
            if arg.t == "QName":
                # x.attribute(new QName(uri, local)): the attribute of that namespace (as3rt.h Xml_attrQ)
                q = self.new_tmp("QName *")
                return E("(%s = %s, %s != NULL ? Xml_attrQ(%s, %s->uri, %s->localName) : Xml_attr(%s, \"null\"))"
                         % (q, self.conv(arg, "QName", "QName *"), q, obj.c, q, q, obj.c), "String")
            # x.attribute("name") is x.@name
            return self.xml_attr(obj.c, self.text(arg))
        if name == "hasOwnProperty" and n.args:
            self.note_computed_member(obj, self.expr(n.args[0]))
            return E("dyn_has_in(AS3_SCOPE_PUBLIC, %s, %s)" % (self.conv(obj, "*", "Any"), self.conv(self.expr(n.args[0]), "*", "Any")), "Boolean")
        if name in ("toString", "toLocaleString", "valueOf") and not n.args and oct_ == obj.t + " *" \
                and self.object_method_inherited(obj.t, name) and not self.has_dyn_slot(self.w.classes[obj.t]):
            # Object.prototype's method, inherited by a class of the program that declares none. As a dynamic call
            # it was "no such method" and undefined (T_ObjectToString). Not for a dynamic class: a toString stored
            # in an instance at run time is found by the dynamic call.
            if name == "toString" or (name == "toLocaleString" and not self.declared_below(obj.t, name)):
                # Object.prototype.toLocaleString is the same function as its toString (avmplus core/Object.as:
                # prototype.toString = prototype.toLocaleString = function() { return _toString(this) }; Ruffle
                # alike): "[object Name]" even when the class declares a toString of its own
                if name == "toLocaleString" or not self.declared_below(obj.t, "toString"):
                    # "[object Name]", Name the class the object really is (as3_obj_str would also take a static
                    # toString of the class for the instance's)
                    return E('AS3_CAT("[object ", ((As3Object *)%s)->klass->name, "]")' % self.null_checked(obj, "->"), "String")
                # the toString of the subclass the object may be (as3_obj_str; ADAPTATION: one that returns null
                # gives "null" here, not null)
                return E("as3_obj_str(%s)" % self.null_checked(obj, "->"), "String")
            if name == "valueOf" and not self.declared_below(obj.t, name):
                return E(self.null_checked(obj, "->"), obj.t, oct_)  # the object itself
        if oct_ in ("As3Array", "As3Array *") and name in ("indexOf", "push"):
            arr = "&" + self.paren(obj.c) if oct_ == "As3Array" else obj.c
            arg = self.conv(self.expr(n.args[0]), "*ptr", "void *")
            if name == "indexOf":
                return E("As3Array_indexOf(%s, %s)" % (arr, arg), "int")
            return E("(As3Array_push(%s, %s), (%s)->length)" % (arr, arg, arr), "uint")
        if oct_ == "const char *" and (name == "concat" or name in self.STRING_M) \
                and not obj.c.startswith('"'):
            # a method of a null String: TypeError #1009 in Flash (the as3_str_ functions take null as "")
            obj = E("AS3_NN(const char *, %s)" % obj.c, obj.t, obj.ct)
        if oct_ == "const char *" and name == "concat":
            parts = [obj.c] + [self.text(self.expr(a)) for a in n.args]
            return E("AS3_CAT(%s)" % ", ".join(parts), "String")
        if oct_ in ("As3Array", "As3Array *") and name in self.LIST_M:
            # any other Array method on an engine array (FlxGroup.members.splice...): through a list
            # view of it; List_fromArray writes every change back into the engine array
            arr = "&" + self.paren(obj.c) if oct_ == "As3Array" else obj.c
            view = E("List_fromArray(%s)" % arr, "Array", "As3List *")
            self.tmp += 1
            vname = "$view%d" % self.tmp  # unique: members.unshift(members.pop()) nests two of them
            fake = Node("Member", callee.line, object=Node("Name", callee.line, name=vname), name=name)
            scope = self.scopes[-1]
            scope[vname] = ("Array", view.c)
            try:
                return self.builtin_method_call(fake, n)
            finally:
                scope.pop(vname, None)
        if oct_ == "const char *" and name == "toXMLString":
            return obj  # xml.@name.toXMLString(): an attribute is already a String here
        if oct_ == "const char *" and name == "split" and not n.args:
            return E("as3_str_split1(%s)" % obj.c, "Array")  # the whole String (code scan KS-13)
        if oct_ == "const char *" and name == "split" and self.lib_regexp():
            sep = self.expr(n.args[0])
            if sep.t in ("*", "Object"):
                # an untyped separator may be a RegExp: decided at run time (T_SplitRegExp; a RegExp typed as
                # RegExp went to RegExp.stringSplit already, emit.py regexp_string_call)
                limit = self.conv(self.expr(n.args[1]), "int", "int32_t") if len(n.args) > 1 else "INT32_MAX"
                return E("as3_str_split_any(%s, %s)" % (", ".join([obj.c, self.conv(sep, "*", "Any")]), limit), "Array")
        if oct_ == "const char *" and name in self.STRING_M:
            m = self.w.find("String", name)
            args = self.simple_args(n.args, m)
            return E("as3_str_%s(%s)" % (name, ", ".join([obj.c] + args)), m.type)
        if oct_ == "As3List *" and obj.t == "XMLList" and name in ("toXMLString", "toString", "attribute", "children", "contains", "copy", "normalize",
                                                                    "hasSimpleContent", "hasComplexContent"):
            # E4X methods of XMLList: before the generic Array branch (XMLList.toString is the XML text,
            # not the comma-joined List_toString; T_XmlListToString)
            m = self.w.find("XMLList", name)
            args = self.simple_args(n.args, m)
            return E("XmlList_%s(%s)" % (name, ", ".join([self.null_checked(obj, "->")] + args)), m.type)
        if oct_ == "As3List *" and name in self.LIST_M:
            # a method of a null Array: TypeError #1009 in Flash (code scan KS-02: List_push read through NULL)
            obj = E(self.null_checked(obj, "->"), obj.t, obj.ct)
            if name in ("push", "unshift"):
                et = self.vector_elem(obj.t)
                items = [self.to_elem(self.expr(a), et) if et else self.conv(self.expr(a), "*", "Any") for a in n.args]
                if len(items) == 1:
                    return E("List_%s(%s, %s)" % (name, obj.c, items[0]), "uint")
                if not items:
                    return E(("%s->length" if et else "List_length(%s)") % obj.c, "uint")

                def several(_):
                    # one call for all the items: the receiver once, the items left to right, and inside a
                    # condition only when it is taken (code scan KS-05: each push went before the statement)
                    recv = obj.c
                    if self.has_effects(callee.object) and any(self.has_effects(a) for a in n.args):
                        tmp = self.new_tmp("As3List *")
                        self.seq_stack[-1].append("%s = %s" % (tmp, recv))
                        recv = tmp
                    texts = self.in_order_texts(n.args, items, "Any")
                    return E("List_%sAll(%s, %d, (Any[]){%s})" % (name, recv, len(texts), ", ".join(texts)), "uint")
                return self.with_seq(several, n)
            if name in ("pop", "shift", "reverse", "toString"):
                t = {"pop": "*", "shift": "*", "reverse": "Array", "toString": "String"}[name]
                et = self.vector_elem(obj.t)
                if et and name in ("pop", "shift"):
                    return E(self.conv(E("List_%s(%s)" % (name, obj.c), "*", "Any"), et), et)
                return E("List_%s(%s)" % (name, obj.c), obj.t if (et and name == "reverse") else t)
            if name in ("indexOf", "lastIndexOf"):
                if len(n.args) > 1:  # fromIndex (it was dropped: audit AUD-031, T_AuditArgs)
                    return E("List_%sFrom(%s, %s, %s)" % (name, obj.c, self.conv(self.expr(n.args[0]), "*", "Any"),
                                                          self.conv(self.expr(n.args[1]), "Number")), "int")
                return E("List_%s(%s, %s)" % (name, obj.c, self.conv(self.expr(n.args[0]), "*", "Any")), "int")
            if name == "join":
                return E("List_join(%s, %s)" % (obj.c, self.text(self.expr(n.args[0])) if n.args else '","'), "String")
            if name == "slice":
                a0 = self.conv(self.expr(n.args[0]), "int", "int32_t") if n.args else "0"
                a1 = self.conv(self.expr(n.args[1]), "int", "int32_t") if len(n.args) > 1 else "16777215"
                return E("List_slice(%s, %s, %s)" % (obj.c, a0, a1), "Array")
            if name == "splice":
                a0 = self.conv(self.expr(n.args[0]), "int", "int32_t")
                a1 = self.conv(self.expr(n.args[1]), "int", "int32_t") if len(n.args) > 1 else "16777215"
                et = self.vector_elem(obj.t)
                ins = ", ".join(self.to_elem(self.expr(a), et) if et else self.conv(self.expr(a), "*", "Any") for a in n.args[2:])
                if n is getattr(self, "stmt_expr", None):
                    # a statement: the Array of the removed items is not used (audit 2026-11-26)
                    return E("List_spliceDrop(%s, %s, %s, %s)" % (obj.c, a0, a1, "LIST(%s)" % ins if ins else "NULL"), "void", "void")
                return E("List_splice(%s, %s, %s, %s)" % (obj.c, a0, a1, "LIST(%s)" % ins if ins else "NULL"), "Array")
            if name == "concat":
                # concat(a, b, c): each argument in turn (only the first was kept: audit AUD-031)
                c = obj.c if n.args else "List_slice(%s, 0, 0x7fffffff)" % obj.c  # concat(): a copy
                for a in n.args:
                    c = "List_concat(%s, %s)" % (c, self.conv(self.expr(a), "*", "Any"))
                return E(c, "Array")
            if name in ("sort", "sortOn"):
                args = ", ".join(self.conv(self.expr(a), "*", "Any") for a in n.args)
                return E("List_%s(%s, %d%s)" % (name, obj.c, len(n.args), ", " + args if args else ""), "Array")
        if oct_ == "As3Bytes *" and self.w.find("ByteArray", name) is not None:
            m = self.w.find("ByteArray", name)
            args = self.simple_args(n.args, m)
            return E("As3Bytes_%s(%s)" % (name, ", ".join([obj.c] + args)), m.type)
        if oct_ == "As3Xml *" and name in self.XML_M:
            m = self.w.find("XML", name)
            args = self.simple_args(n.args, m)
            return E("Xml_%s(%s)" % (name, ", ".join([obj.c] + args)), m.type)
        if oct_ == "As3List *" and obj.t == "XMLList" and name in ("length",):
            return E("(int32_t)%s->length" % self.null_checked(obj, "->"), "int")
        if oct_ == "As3List *" and obj.t == "XMLList" and name in ("appendChild", "name", "localName", "setName", "childIndex", "parent", "setLocalName", "nodeKind",
                                                                    "insertChildAfter", "insertChildBefore", "prependChild", "setChildren", "replace"):
            # E4X: a method of XML called on an XMLList of one element is that element's (Snailiad's save:
            # PlayState.saveData.xml.vars.appendChild(<hasWonBossRush>true</hasWonBossRush>))
            m = self.w.find("XML", name)
            args = self.simple_args(n.args, m)
            return E("Xml_%s(%s)" % (name, ", ".join([self.xml_first(obj)] + args)), m.type)
        if oct_.endswith(" *") and oct_[:-2] in ("Point", "Rectangle", "Matrix", "ColorTransform") and name == "toString" and not n.args:
            return E("%s_toString(%s)" % (oct_[:-2], self.null_checked(obj, "->")), "String")
        if oct_ in NUM_CT and name in ("toString", "toFixed", "toExponential", "toPrecision"):
            if name == "toPrecision" and n.args:
                a0 = self.expr(n.args[0])
                if (a0.ct or self.ctype(a0.t)) not in NUM_CT + ("bool",):
                    # an argument that may be undefined or null: Flash gives String(n) for those (as3_num_toPrecision_any)
                    return E("as3_num_toPrecision_any(%s, %s)" % (obj.c, self.conv(a0, "*", "Any")), "String")
            a = self.conv(self.expr(n.args[0]), "int", "int32_t") if n.args else {"toString": "10"}.get(name, "0")
            return E("as3_num_%s(%s, %s)" % (name, obj.c, a), "String")
        if oct_ == "Any" and name == "toString" and not n.args:
            # with an argument (a Number's radix) the call is made at run time (T_UntypedRadix)
            return E("any_to_str(%s)" % obj.c, "String")
        return None

    def simple_args(self, arg_nodes, m):
        out = []
        for i, p in enumerate(m.params):
            if i < len(arg_nodes):
                out.append(self.conv(self.expr(arg_nodes[i]), p[1]))
            elif p[2] is not None:
                out.append(self.default_text(p[2], p[1]).c)
        return out
