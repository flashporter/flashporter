"""The type system of the Emitter: an AS3 type to its C type, and the conversions between them
(E carries both). A responsibility group of emit.py, mixed into Emitter; it decides no C text."""
import re

from emit_base import E, CtlTry, NUM_CT, PRIM_CT, VALUE_PART, VALUE_STRUCTS


class EmitTypes:
    def xml_first(self, e):
        """the first element of an XMLList: Xml_first, or Xml_childAt(x, name, 0) when the list is
        xml.child(n) (its origin, Typed IR) - what the xml_lists text pass did"""
        if e.kind == "xml_child":
            return "Xml_childAt(%s, %s, 0)" % e.val
        return "Xml_first(%s)" % e.c

    def ctype(self, t):
        if t in PRIM_CT:
            return PRIM_CT[t]
        if t is None:
            return "Any"
        if t.startswith("Vector."):
            return "As3List *"
        ci = self.w.classes.get(t)
        if ci is None:
            return "Any"
        if ci.interface:
            return "void *"
        return t + " *"

    def value_base(self, ct):
        """the Flash value struct that the class of a C pointer type extends (Vector2D * -> Point), or None"""
        name = ct[:-2] if ct is not None and ct.endswith(" *") else None
        if name is None or name in VALUE_STRUCTS or name not in self.w.classes:
            return None
        found = self.w.value_bases.get(name, 0)
        if found == 0:
            found = next((ci.name for ci in self.w.chain(name) if ci.name in VALUE_PART), None)
            self.w.value_bases[name] = found
        return found

    def value_part(self, c, ct):
        """an object of a class that extends Point, as a Point *: the struct inside the object, not its start, where its class
        is (T_PointSubclass: Demons vs Fairyland's enemies walked by an angle made of a class pointer)"""
        part = VALUE_PART[self.value_base(ct)]
        if c == "self":
            return "&self->%s" % part
        if not re.match(r"^[A-Za-z_]\w*$", c):
            tmp = self.new_tmp(ct)
            return "((%s = %s) != NULL ? &%s->%s : NULL)" % (tmp, c, tmp, part)
        return "(%s != NULL ? &%s->%s : NULL)" % (c, c, part)

    def any_struct_fn(self, base):
        """how a value without a type becomes a Point *: any_to_obj, or where the program has a class that extends Point, the
        function that looks whether the value is an object of one (flash/geom.c)"""
        if self.w.extended_values is None:
            self.w.extended_values = {self.value_base(name + " *") for name, ci in list(self.w.classes.items())
                                      if not ci.interface}
        return "any_to_%s" % base if base in self.w.extended_values else "any_to_obj"

    def is_ptr(self, ct):
        return ct is not None and ct.endswith("*") and ct != "const char *"

    def is_interface(self, t):
        """an interface-typed value is a void * to an object with a class header (as3rt.h any_obj)"""
        ci = self.w.classes.get(t)
        return ci is not None and ci.interface

    @staticmethod
    def vector_elem(t):
        """Vector.<T> -> T (None for anything else). A Vector is an As3List of Any in C; its element type
        is applied by the translation, as as3-js's analyzer does (Identifier.vectorType): every store
        coerces to T (Vector.<int>.push(1.7) stores 1), every read is typed T."""
        if t and t.startswith("Vector.<") and t.endswith(">"):
            return t[len("Vector.<"):-1].strip()
        return None

    def to_elem(self, e, et):
        """an item stored into a Vector.<et>, as an Any"""
        if et in ("int", "uint", "Number", "Boolean", "String") or et in self.w.classes:
            return self.conv(E(self.conv(e, et), et), "*", "Any")
        return self.conv(e, "*", "Any")

    def elem_default(self, et):
        if et in ("int", "uint", "Number"):
            return "any_num(0)"
        if et == "Boolean":
            return "any_bool(false)"
        return "ANY_NULL"

    def default_value(self, t):
        if t in ("int", "uint"):
            return "0"
        if t == "Number":
            return "NAN"
        if t == "Boolean":
            return "false"
        if t in ("Object", "Function"):
            return "ANY_NULL"  # only * starts undefined; an Object or Function is null (audit AUD-030, T_AuditInit)
        if self.ctype(t) == "Any":
            return "ANY_UNDEF"
        return "NULL"

    def attr_list(self, e):
        """x.@name as the XMLList it is in AS3: the attribute nodes of that name (Xml_attributes' items: copies, with
        no parent: ADAPTATION, the run time keeps an element's attributes as names and texts). It was its text cast
        to a list (`(As3List *)Xml_attr(...)`: a string read as a list, which crashed: T_XmlAttrList).
        A loop before the statement, like a filter (x_Filter), so only for an element held in a variable and a name
        that is a constant or a variable: reading them earlier changes nothing. Else an untranslated place"""
        el, key = e.val[:2]
        if len(e.val) > 2:  # of an XMLList: every element's (as3xml.c XmlList_attrList)
            return "XmlList_attrList(%s, %s)" % (el, key)
        if key == '"*"':
            return "Xml_attributes(%s)" % el
        if not re.fullmatch(r"\w+", el) or not (re.fullmatch(r'"[\w.\-]*"', key) or re.fullmatch(r"\w+", key)):
            return self.todo(None, "an XML attribute of an expression as an XMLList (hold the XML in a variable first)")
        k, all_, out, i, a = (self.new_tmp(t) for t in ("const char *", "As3List *", "As3List *", "uint32_t", "As3Xml *"))
        self.pre += ["%s = %s;" % (k, key), "if (%s == NULL) {" % k, '\t%s = "null";' % k, "}",
                     "%s = Xml_attributes(%s);" % (all_, el), "%s = List_new();" % out,
                     "for (%s = 0; %s < %s->length; %s++) {" % (i, i, all_, i),
                     "\t%s = (As3Xml *)any_to_obj(List_get(%s, (int32_t)%s));" % (a, all_, i),
                     '\tif (%s != NULL && (strcmp(%s, "*") == 0 || strcmp(%s->name, %s) == 0)) {' % (a, k, a, k),
                     "\t\tList_push(%s, any_obj(%s));" % (out, a),
                     "\t}",
                     "}"]
        return out

    def conv(self, e, t, ct=None, node=None):
        """E -> C text of type (t, ct)"""
        if ct is None:
            ct = self.ctype(t)
        sct = e.ct or self.ctype(e.t)
        c = e.c
        if c.startswith("AS2C_TODO("):
            sct = "Any"
        if ct == "As3Array" and c == "List_new()":
            return "AS3_ARRAY()"  # `new Array()` into an array field of an engine class (Kingdom: _animations = new Array())
        if e.kind in ("method", "super_method"):  # (super.f as a value: the parent's f, bound to this)
            e = self.closure(e)
            sct, c = e.ct, e.c
        if e.kind == "class":
            if ct == "Any":
                return "any_class(%s)" % c
            if ct == "const char *":
                # "[class Name]" (code scan KS-07: the class object's bytes were read as text)
                return "any_to_str(any_class(%s))" % c
            return c
        if e.kind == "setter":
            # a = b.solid = false: the setter call, then the value
            return "(%s, %s)" % (c, self.conv(e.val, t, ct))
        if e.kind == "assign":
            e = E("(%s)" % c, e.t, e.ct)
            c = e.c
        if e.kind == "attr" and e.val is not None and ct == "As3List *":
            return self.attr_list(e)
        if sct == ct:
            return c
        base = self.value_base(sct)
        if base is not None and c != "NULL":
            if ct == "const char *" and self.w.find(sct[:-2], "toString") in (None, self.w.find(base, "toString")):
                return "%s_toString(%s)" % (base, self.value_part(c, sct))  # Point's own: (x=1, y=2)
            if ct in (base, base + " *", "const " + base + " *"):
                return ("*" if ct == base else "") + self.value_part(c, sct)
        if sct.endswith(" *") and sct[:-2] in VALUE_STRUCTS:
            # a value struct (no class header) as a String or a Number: Flash's toString, NaN (code scan
            # KS-03: as3_obj_str / as3_obj_num read its first number as a class pointer)
            if ct == "const char *":
                return "%s_toString(%s)" % (sct[:-2], c)
            if ct in NUM_CT:
                return "as3_struct_num(%s)" % c if ct == "Number" else "((void)(%s), 0)" % c
        if sct in ("Point", "Rectangle", "Matrix", "ColorTransform") and (ct == "const char *" or ct in NUM_CT):
            # the value itself (a getter's result: rect.size, rect.topLeft): its address, then as above
            ptr = "&%s" % c if self.is_lvalue(c) else "(%s[]){%s}" % (sct, c)
            return self.conv(E(ptr, e.t, sct + " *"), t, ct)
        if ct == "As3List *" and sct.replace("const ", "") in ("int32_t *", "uint32_t *", "Number *"):
            # a C array has no length: casting it to an Array would read garbage
            raise ValueError("C array %s used as an AS3 Array: an engine function must return an As3List" % c)
        if sct.startswith("As3Array"):
            arr = "&" + self.paren(c) if sct == "As3Array" else c
            if ct == "As3List *":
                return "List_fromArray(%s)" % arr
            if ct == "Any":
                return "any_obj(List_fromArray(%s))" % arr
            if ct == "bool":
                return "true"
        if ct == "void":
            return c
        if sct == "void":
            # the result of a void function used as a value: undefined (code scan KS-20: any_obj(f()) did not
            # compile)
            undef = {"Any": "ANY_UNDEF", "Number": "NAN", "bool": "false"}.get(ct, "0" if ct in NUM_CT else "NULL")
            return "((void)(%s), %s)" % (c, undef)
        if ct == "Any":
            if e.t == "Class" and sct in ("const void *", "const As3Class *"):
                return "any_classref(%s)" % c  # a class or an embedded file: decided at run time
            if sct in NUM_CT:
                return "any_num(%s)" % c
            if sct == "bool":
                return "any_bool(%s)" % c
            if sct == "const char *":
                return "any_str(%s)" % c
            if sct in VALUE_STRUCTS:
                ptr = "&%s" % c if self.is_lvalue(c) else "as3_copy((%s[]){%s}, sizeof(%s))" % (sct, c, sct)
                return "%s(%s)" % (self.box_fn(sct), ptr)
            if sct == "As3Callback0":
                return "any_cb0(%s)" % c
            return "%s(%s)" % (self.box_fn(sct.replace("const ", "").replace(" *", "").strip()), c)
        if sct == "Any":
            if ct == "Number":
                direct_n = self.list_get_num(c)
                return direct_n if direct_n is not None else "any_to_num(%s)" % c
            if ct == "int32_t":
                direct_n = self.list_get_num(c)
                return "AS3_INT(%s)" % (direct_n if direct_n is not None else "any_to_num(%s)" % c)
            if ct == "uint32_t":
                direct_n = self.list_get_num(c)
                return "AS3_UINT(%s)" % (direct_n if direct_n is not None else "any_to_num(%s)" % c)
            if ct == "bool":
                return "any_to_bool(%s)" % c
            if ct == "const char *":
                return "%s(%s)" % ("any_to_str" if self.as_text else "any_coerce_str", c)
            if ct in ("As3Callback0", "As3Callback2", "As3AnimCallback"):
                return "any_to_%s(%s)" % (ct[3:].lower(), c)
            if ct in VALUE_STRUCTS:
                return "(*(%s *)%s(%s))" % (ct, self.any_struct_fn(ct), c)
            if ct == "const void *" and t == "Class":
                return "any_to_classref(%s)" % c  # a class object or an embedded file's path
            if ct == "As3Xml *":
                # checked: an XML object, a String parsed (XML(text)), else null. A save file's Object
                # read as XML crashed Anodyne's Registry.patch_some_tree (load.data.stateful)
                return "any_to_xml(%s)" % c
            if ct.endswith(" *") and ct[:-2] in VALUE_STRUCTS and self.any_struct_fn(ct[:-2]) != "any_to_obj":
                return "((%s)%s(%s))" % (ct, self.any_struct_fn(ct[:-2]), c)
            ci = self.w.classes.get(t)
            checked = ci is not None and ct == t + " *" and not (ci.engine or ci.builtin or ci.interface) and t not in VALUE_STRUCTS
            if (checked or (t == "Array" and ct == "As3List *")) and any(isinstance(x, CtlTry) for x in self.ctl):
                # in a try the program can catch the TypeError #1034 of the wrong kind of value: checked on every
                # platform (Battle Panic's address lock opens the game in that catch, T_CastInTry)
                return "((%s)any_cast(%s, &%s_class))" % (ct, c, "As3List" if t == "Array" else t)
            direct = self.list_get_obj(c)
            if direct is not None:
                if checked:
                    return "AS3_ITEM_TO(%s, %s, %s, &%s_class)" % (ct, c, direct, t)
                return "((%s)%s)" % (ct, direct)
            if checked:
                # a game class: checked on the PC (as3rt.h AS3_ANY_TO), a plain cast in a game's 3DS build
                return "AS3_ANY_TO(%s, %s, &%s_class)" % (ct, c, t)
            return "((%s)any_to_obj(%s))" % (ct, c)
        if ct == "bool":
            if sct in NUM_CT:
                # a C double or float (an engine field) can be NaN too, which is false in AS3 (audit
                # CODE_REVIEW_TOOLS_C 2026-12-08: `(x != 0)` is true for NaN)
                return "as3_truthy(%s)" % c if sct in ("Number", "double", "float") else "(%s != 0)" % c
            if sct == "const char *":
                return "as3_str_truthy(%s)" % c
            return "(%s != NULL)" % c
        if ct in NUM_CT:
            if sct == "bool":
                return "(%s)(%s)" % (ct, c)
            if sct == "const char *":
                inner = "as3_str_num(%s)" % c
                return inner if ct == "Number" else ("AS3_INT(%s)" if ct == "int32_t" else "AS3_UINT(%s)") % inner
            if sct in NUM_CT:
                if re.match(r"^\d+$", c) and ct in ("uint32_t", "int32_t", "Number"):
                    return c
                if sct == "int64_t" and ct in ("int32_t", "uint32_t"):
                    # an exact integer: ToInt32 / ToUint32 are its low 32 bits
                    return "(int32_t)(uint32_t)(%s)" % c if ct == "int32_t" else "(uint32_t)(%s)" % c
                if ct == "int32_t":
                    return "AS3_INT(%s)" % c if sct in ("Number", "double", "float") else "(int32_t)(%s)" % c
                if ct == "uint32_t":
                    return "AS3_UINT(%s)" % c if sct in ("Number", "double", "float", "int32_t") else "(uint32_t)(%s)" % c
                return c if sct in ("int32_t", "float", "double", "int", "uint8_t", "int16_t", "uint16_t") else "(Number)(%s)" % c
            if c == "NULL":
                return "0"
            if sct == "As3Xml *" or (sct == "As3List *" and e.t == "XMLList"):
                # Number(xml): the number its text reads as (int(vars.savex) in Snailiad's save); the
                # pointer was taken for the number
                inner = "as3_str_num(%s(%s))" % ("Xml_toString" if sct == "As3Xml *" else "XmlList_toString", c)
                return inner if ct == "Number" else ("AS3_INT(%s)" if ct == "int32_t" else "AS3_UINT(%s)") % inner
            if e.t not in ("Class", "Function") and sct.endswith("*") and (sct not in ("void *", "const void *") or self.is_interface(e.t)):
                # an object as a number: its valueOf() (as3rt.c as3_obj_num); the address was compared before
                # (`new Date(5) < new Date(6)`, T_Date)
                inner = "as3_obj_num(%s)" % c
                return inner if ct == "Number" else ("AS3_INT(%s)" if ct == "int32_t" else "AS3_UINT(%s)") % inner
            return "(%s)(intptr_t)(%s)" % (ct, c)
        if ct == "const char *":
            if sct in ("const void *", "void *"):
                if e.t == "Class" and c != "NULL" and not c.startswith('"'):
                    # a class ("[class Name]") or an embedded file (its path): decided at run time
                    return "any_to_str(any_classref(%s))" % c
                if self.is_interface(e.t):
                    return c if c == "NULL" else "as3_obj_str(%s)" % c
                return c if c == "NULL" or c.startswith('"') or e.t == "Class" else "(const char *)%s" % c
            if sct in NUM_CT:
                return "as3_num_str(%s)" % c
            if sct == "bool":
                return "as3_bool_str(%s)" % c
            if sct == "As3Xml *":
                return "Xml_toString(%s)" % c
            if sct == "As3List *":
                # an XMLList is its text or its XML (two elements: their XML on two lines, not "1,2": code
                # scan KS-35)
                return "%s(%s)" % ("XmlList_toString" if e.t == "XMLList" else "List_toString", c)
            if c == "NULL":
                return c
            if e.t == "Class":  # a class object (getDefinitionByName): "[class Name]", not an object's text
                return "any_to_str(any_classref(%s))" % c
            return "as3_obj_str(%s)" % c
        if ct == "As3Xml *" and sct == "As3List *":
            return self.xml_first(e)
        if ct == "As3Xml *" and sct == "const char *":
            # AVM2's coerce XML parses a String, and a null one stays null (XML_AUDIT X-19): the pointer cast
            # below read the text's memory as an As3Xml
            return "any_to_xml(any_str(%s))" % c
        if ct in VALUE_STRUCTS:
            if sct == ct + " *" or sct == "const " + ct + " *":
                # `copyPixels(b, r, new Point(x, y))`: the value itself, no block of memory for it (Naya's Quest made
                # 400 Points a frame so)
                new = ct + "_alloc("
                if ct in ("Point", "Rectangle") and c.startswith(new) and self.closing(c, len(new)) == len(c):
                    return "%s_new(%s" % (ct, c[len(new):])
                return "(*%s)" % c
            if c == "NULL":
                return "(%s){0}" % ct
            return "(*(%s *)%s)" % (ct, c)
        if sct in VALUE_STRUCTS:
            if ct.endswith("*"):
                if self.is_lvalue(c):
                    addr = "&%s" % c
                else:
                    # a value struct kept as a pointer: a collector block, which lives as long as
                    # anything points to it (a compound literal died at the end of its block:
                    # a field set from a function's Point dangled after the function returned)
                    p = self.new_tmp(sct + " *")
                    self.pre.append("%s = as3_alloc(sizeof(%s));" % (p, sct))
                    self.pre.append("*%s = %s;" % (p, c))
                    addr = p
                return addr if sct + " *" == ct or "const " + sct + " *" == ct else "(%s)%s" % (ct, addr)
        if ct in ("As3Callback0", "As3Callback2", "As3AnimCallback"):
            if c == "NULL":
                return "(%s)AS3_NULL_FN" % ct
            return "any_to_%s(%s)" % (ct[3:].lower(), self.conv(e, "*", "Any"))
        if self.is_ptr(ct) or ct == "const void *":
            if c == "NULL" or sct in ("void *", "const void *"):
                return c
            if sct in NUM_CT or sct == "bool":
                return "(%s)(intptr_t)(%s)" % (ct, c)
            return "(%s)%s" % (ct, c)
        return "(%s)%s" % (ct, c)

    HAS_KLASS = {"As3List", "As3Dict", "As3Xml", "As3Bytes", "As3Closure", "NativeBitmap", "void", "As3Object"}

    def box_fn(self, base):
        """which any_* function boxes a pointer to C struct `base`"""
        # the engine's value structs only: a translated Flixel's FlxPoint / FlxRect are objects with a class
        # header (not in VALUE_STRUCTS, so they fall through to any_obj); boxed as a Point, a write to .x went
        # over the class pointer (Anodyne's Frog: EventScripts.scale_vector(this, player, b.velocity, ...), a
        # crash later)
        if base == "Point":
            return "any_point"   # {Number x, y}: no class header in C
        if base == "Rectangle":
            return "any_rect"    # {Number x, y, width, height}
        if base == "Matrix":
            return "any_matrix"
        if base == "ColorTransform":
            return "any_colorTransform"
        if base in self.HAS_KLASS or self.game_class(base) or (base + "_class") in self.w.cnames:
            return "any_obj"
        ci = self.w.classes.get(base)
        if ci is not None and not ci.engine:
            return "any_obj"
        return "any_raw"         # an engine struct without a class header (BitmapData, FlxAnim...): opaque
