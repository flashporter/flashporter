"""The classes of the Emitter: one generated class's C and H - fields, statics, its virtual table
(GVT) and interface checks. A responsibility group of emit.py, mixed into Emitter."""
import copy
import re
from collections import OrderedDict

from emit_base import E, VALUE_STRUCTS, cid, cstr, fcid, lid, scid
from parse import Node


class EmitClasses:
    def class_embed_lines(self, ci):
        """[Embed(source="...")] on a class (the asset classes of a compiled SWF, as FFDec writes them:
        `class X_ImgFoo extends BitmapAsset`): the Flex compiler fills the asset in the constructor; here
        the picture becomes its bitmapData, a sound is loaded into it (Sound.loadEmbedded)"""
        meta = [mt for mt in (getattr(ci.node, "meta", None) or []) if mt.name == "Embed"]
        if not meta:
            return []
        source = meta[0].args.get("source") or meta[0].args.get("")
        if not source:
            return []
        # "/x" is from the source root, anything else from the class's folder. The root case was first looked up
        # in the class's folder too, and a file there with the name in another case went into the report as
        # a letter-case fix that was not made (audit CODE_REVIEW_TOOLS_C 2026-12-08, emit_classes.py:22-24)
        path = self.real_case(source.lstrip("/")) if source.startswith("/") else self.embed_path(ci, source)
        ext = path.rsplit(".", 1)[-1].lower()
        if ext in ("png", "jpg", "jpeg", "gif") and self.w.find(ci.name, "bitmapData") is not None:
            owner = self.w.find(ci.name, "bitmapData").owner.name
            return ["\t%s_set_bitmapData((%s *)self, Embed_bitmapData(%s));" % (owner, owner, cstr(path))]
        if ext in ("png", "jpg", "jpeg", "gif") and self.is_array_sub(ci.name, "BitmapData"):
            # `class FlxLoaderPlay extends BitmapData` with [Embed]: the picture, whatever size the
            # constructor was given (Flash does the same)
            return ["\tBitmapData_fromEmbed((BitmapData *)self, %s);" % cstr(path)]
        if self.is_array_sub(ci.name, "ByteArray"):
            return ["\tAs3Bytes_loadEmbedded((As3Bytes *)self, %s);" % cstr(path)]
        if ext in ("mp3", "wav") and self.w.find(ci.name, "loadEmbedded") is not None:
            owner = self.w.find(ci.name, "loadEmbedded").owner.name
            return ["\t%s_loadEmbedded((%s *)self, %s);" % (owner, owner, cstr(path))]
        if ext == "swf":
            # a movie embedded in the SWF (a sponsor intro): the console cannot play SWF frames, the asset
            # stays an empty MovieClip (as flash.display.Loader gives for a SWF, tools/as2c/lib)
            return ["\t/* embedded movie %s: an empty MovieClip on the console */" % path]
        if ext in ("ttf", "otf"):
            # a font: its glyphs are made by the asset step (tools/port.py convert_font) under its fontName
            return ["\t/* embedded font %s */" % path]
        return ["\t/* %s */" % self.todo(ci.node, "embedded %s asset class %s" % (ext, ci.name))]

    def emit_function(self, ci, m):
        self.fn = m
        self.fn_body = m.node.body if m.node is not None else None
        self.fn_static = m.static
        self.fn_rtype = "void" if m.name == "$ctor" or m.kind == "set" else m.type
        self.fn_rct = self.ctype(self.fn_rtype)
        self.fn_locals = OrderedDict()
        self.hoisted = []
        self.tmp = 0
        self.memo = {}
        self.in_condition = False
        self.ctl = []  # loops, switches and try bodies around the current statement (try_leaves)
        self.scopes = [{}]
        self.fn_params = {}
        for (pn, pt, pd, rest) in (m.params or []):
            self.scopes[0][pn] = self.fn_params[pn] = ("Array" if rest else pt, lid(pn))
        self.captured_map, self.env, self.outer_names = {}, None, set()
        self.nested_this = False
        if m.node is not None and m.node.body is not None:
            self.hoist_vars(m.node.body)
        # setjmp/longjmp (s_Try): a parameter changed in the try body and read after the jump is volatile too, as
        # the locals below (C leaves it undefined otherwise, seen with optimization: audit AUD-006, T_AuditOrder).
        # (A qualifier on a parameter is not part of the function's type: the prototypes stay as they are.)
        rct, sig = self.fn_signature(ci, m, volatile=m.node is not None and m.node.body is not None and self.has_try(m.node.body))
        node = m.node
        body = []
        if node is not None and node.body is not None:
            body += self.arguments_lines(node.body, m.params, m.name,
                                         "any_fn(%s, (void *)%s).u.p" % ("NULL" if m.static else "self", self.fn_cname(ci, m)))
            roots = [node.body] + ([f.node.init for f in ci.members.values() if m.name == "$ctor" and f.kind == "field"
                                    and not f.static and f.node is not None and getattr(f.node, "init", None) is not None])
            body += self.setup_env(self.fn_cname(ci, m), roots, m.params, None)
        if m.name == "$ctor":
            if not getattr(ci, "lib", False):
                body += self.field_inits(ci, slots=False)
            has_super = self.calls_super(node.body)
            parent = ci.extends
            if not has_super and parent and parent in self.w.classes and parent != "Object":
                # AS3 calls super() itself when a constructor does not: the same call as a written super()
                # (a built-in parent such as Array or ByteArray has its own rule there)
                self.pre = []
                call = self.expr(Node("Call", node.line, callee=Node("Super", node.line), args=[]))
                body += ["\t" + p for p in self.pre]
                body.append("\t%s;" % call.c)
        self.tracing = self.fn_cname(ci, m) in getattr(self, "trace", ())
        body += self.block_lines(node.body, "\t")
        if node is not None and node.body is not None:
            body += self.end_return()
        self.tracing = False
        if m.name == "$ctor":
            body += self.class_embed_lines(ci)
        body = [self.push_rect(line) if "any_rect(Rectangle_alloc(" in line else line for line in body]
        stackDecls = []
        if node is not None and node.body is not None and not self.has_try(node.body):
            # (after a longjmp a variable that changed is undefined: a function with try keeps its objects)
            names = [(cname, typ) for variants in self.fn_locals.values() for typ, cname in variants if typ in VALUE_STRUCTS]
            hoisted = "\n".join(self.hoisted)
            names = [(c, t) for c, t in names if not re.search(r"\b%s\b" % re.escape(c), hoisted)]
            stackDecls, body = self.stack_locals(body, names)
            body = [self.stack_arguments(line) if "_alloc(" in line or "Point" in line or "_clone(" in line or "as3_copy(" in line
                    or "Rectangle_" in line else line for line in body]
        if any("Xml_child" in line for line in body):
            body = [self.xml_lists(line) for line in body]
            text = "\n".join(body)
            self.hoisted = [h for h in self.hoisted if not (g := re.search(r"\b(_t\d+);$", h)) or re.search(r"\b%s\b" % g.group(1), text)]
        siteDecls, body = self.site_caches(body, self.dyn_seq)
        self.dyn_seq += len(siteDecls)
        decls = list(siteDecls) + stackDecls
        # setjmp/longjmp (s_Try): a local changed in the try body and read after the jump must not live
        # only in a register
        vol = "volatile " if node is not None and node.body is not None and self.has_try(node.body) else ""
        if not vol and any("List_getNum(" in line or "List_setNum(" in line for line in body):
            body = self.hoist_num_lists(body)
        for name, variants in self.fn_locals.items():
            for typ, cname in variants:
                ct = self.ctype(typ)
                v = vol if ct not in VALUE_STRUCTS else ""
                decls.append("\t%s%s%s%s = %s;" % (ct, " " if not ct.endswith("*") else "", v, cname, self.default_value(typ) if ct not in VALUE_STRUCTS else "{0}"))
        decls += ["\t" + h for h in self.hoisted]
        if not m.static and m.name != "$ctor" and "self" in sig:
            # a method called on null (obj.f() with obj null): Flash throws TypeError #1009
            decls.append("\tAS3_SELF(self);")
        head = "%s%s%s" % (rct, "" if rct.endswith("*") else " ", sig)
        return [head, "{"] + decls + body + ["}", ""]

    def slot_default(self, m):
        """C text of an instance field's value when the object is made, or None: in AVM2 a field without an
        initialiser or with a literal one has that value from the start (the slot's default), before any
        constructor runs; only the other initialisers run in the class's constructor. "" = nothing to set
        (the zeroed memory is the value)."""
        if m.node.init is None:
            dv = self.default_value(m.type)
            return "" if dv in ("NULL", "0", "false", "ANY_UNDEF") else dv
        k = self.const_init(m.node.init)
        if k is None:
            return None
        return self.conv(k, m.type)

    def slot_defaults(self, ci):
        """X_new: the slot defaults of ci and its translated ancestors (the root first), so a subclass's
        initialiser or its code before super() sees the parent's constant values (y = x + 1 read 0), and the
        parent's constructor does not set them again over what the subclass wrote (audit AUD-029, T_AuditInit)"""
        out = []
        for a in reversed(self.w.chain(ci.name)):
            if getattr(a, "lib", False) or a.builtin or a.engine or a.interface:
                continue
            for m in a.members.values():
                if m.kind != "field" or m.static or m.embed:
                    continue
                v = self.slot_default(m)
                if v:
                    out.append("\t%s;" % self.wb_assign("self->%s" % fcid(m), self.ctype(m.type), v, True,
                                                        self.field_object("self->%s" % fcid(m), ci.name)))
        return out

    def field_inits(self, ci, slots=True):
        """instance field initialisers: they run before the constructor body. slots=False: without the
        slot defaults (X_new sets those: slot_defaults)"""
        out = []
        self.pre = []
        for m in ci.members.values():
            if m.kind != "field" or m.static or m.embed:
                continue
            if not slots and self.slot_default(m) is not None:
                continue
            if m.node.init is not None:
                e = self.expr(m.node.init)
                out += self.with_pre("\t", "\t%s;" % self.wb_assign("self->%s" % fcid(m), self.ctype(m.type), self.conv(e, m.type), True,
                                                                     self.field_object("self->%s" % fcid(m), ci.name)))
            elif m.type == "Number":
                out.append("\tself->%s = NAN;" % fcid(m))
            elif self.ctype(m.type) == "Any":
                out.append("\tself->%s = %s;" % (fcid(m), self.default_value(m.type)))
        return out

    def const_init(self, node):
        """C constant text of a literal initialiser, or None"""
        if node is None:
            return None
        if node.kind in ("Num", "Str", "True", "False", "Null"):
            return self.expr(node)
        if node.kind == "Unary" and node.op == "-" and node.value.kind == "Num":
            return self.expr(node)
        return None

    # ---- static initialisers: AS3 initialises a class before its first use. A class whose statics are
    # computed at run time gets a guard (X_inited), runs its parent's first, and is initialised when code
    # first reaches it: a static field, a static method, `new X`. (Before: all in name order at start,
    # so A's initialiser could read B's statics before B's ran.)
    CONST_TEXT = re.compile(r'^(-?[\w\.]+u?|\(-[\w\.]+\)|".*"|NULL|true|false)$')

    def static_is_const(self, m):
        """is this static field fully set by its C initialiser (no code in X_static_init)?"""
        if m.node is None or m.owner.builtin or m.owner.engine or getattr(m.node, "init", None) is None:
            return True
        k = self.const_init(m.node.init)
        if k is None:
            return False
        try:
            ktext = self.conv(k, m.type)
        except Exception:
            return False
        return self.ctype(m.type) != "Any" and self.CONST_TEXT.match(ktext) is not None

    def gc_exact_refs(self, ci):
        """Exact (field_name, kind) list for pure translated AS3 classes (0=pointer, 1=Any), or None for conservative."""
        chain = list(reversed(self.w.chain(ci.name)))
        if any((a.engine or a.builtin) and a.name != "Object" for a in chain):
            return None
        refs = []
        seen = set()
        if any(self.has_dyn_slot(a) for a in chain):
            refs.append(("_dyn", 0))
            seen.add("_dyn")
        for a in chain:
            for m in a.members.values():
                if m.kind != "field" or m.static or m.embed or getattr(m, "inherited_field", None):
                    continue
                ct = self.ctype(m.type)
                if ct in ("Number", "int32_t", "uint32_t", "bool", "const As3Class *"):
                    continue
                fname = fcid(m)
                if fname in seen:
                    continue
                if ct == "Any":
                    refs.append((fname, 1))
                elif ct.endswith("*"):
                    refs.append((fname, 0))
                else:
                    return None
                seen.add(fname)
        return refs

    def needs_static_init(self, ci):
        memo = self.__dict__.setdefault("_needs_init", {})
        if ci.name in memo:
            return memo[ci.name]
        memo[ci.name] = False
        r = False
        if not ci.engine and not ci.builtin and not ci.interface:
            r = "$static" in ci.members or any(m.kind == "field" and m.static and not m.embed and not self.static_is_const(m)
                                              for m in ci.members.values())
            parent = self.w.classes.get(ci.extends) if ci.extends else None
            if parent is not None and self.needs_static_init(parent):
                r = True
        memo[ci.name] = r
        return r

    def init_guard(self, owner_ci):
        """C text that initialises owner first, for code outside it (None when not needed)"""
        if owner_ci is None or owner_ci is self.cls or not self.needs_static_init(owner_ci):
            return None
        return "(%s_inited ? (void)0 : %s_static_init())" % (owner_ci.name, owner_ci.name)

    def emit_statics(self, ci, h, c):
        """the static variables of a class: declarations into h, definitions into c.
        -> (statics, static_init lines, hoisted, locals) for X_static_init"""
        name = ci.name
        statics = [m for m in ci.members.values() if m.kind == "field" and m.static and not m.embed]
        static_init = []
        self.fn_static = True
        self.env, self.captured_map, self.outer_names = None, {}, set()  # a function expression here captures nothing
        self.memo = {}
        self.fn_locals = OrderedDict()
        self.hoisted = []
        self.scopes = [{}]
        self.fn_params = {}
        self.in_condition = False
        self.pre = []
        for m in statics:
            ct = self.ctype(m.type)
            sp = "" if ct.endswith("*") else " "
            h.append("extern %s%s%s_%s;" % (ct, sp, name, scid(m)))
            k = self.const_init(m.node.init)
            ktext = self.conv(k, m.type) if k is not None else None
            if ktext is not None and ct != "Any" and re.match(r'^(-?[\w\.]+u?|\(-[\w\.]+\)|".*"|NULL|true|false)$', ktext):
                c.append("%s%s%s_%s = %s;" % (ct, sp, name, scid(m), ktext))
            else:
                dv = self.default_value(m.type)
                if dv == "ANY_NULL":
                    dv = "{.tag = ANY_T_NULL}"  # (a constant initialiser at file scope, not a compound literal)
                c.append("%s%s%s_%s%s;" % (ct, sp, name, scid(m), " = " + dv if dv not in ("NULL", "0", "false", "ANY_UNDEF") else ""))
                if m.node.init is not None:
                    e = self.expr(m.node.init)
                    # (its source line: emit_class runs these in order with the class body's statements)
                    static_init.append((m.node.line, self.with_pre("\t", "\t%s_%s = %s;" % (name, scid(m), self.conv(e, m.type)))))
        static_hoisted = self.hoisted
        static_locals = self.fn_locals
        if statics:
            c.append("")
        return statics, static_init, static_hoisted, static_locals

    def fields_macro_of(self, name):
        """The #define of a class's struct fields: NAME_FIELDS. Two classes whose names differ only in case
        (Box2D's b2ContactListener and the game's B2ContactListener, which extends it; Big Pixel Racing) would
        get one macro: then the case of each letter is in the name too."""
        names = self.__dict__.get("_fields_macro_groups")
        if names is None:
            names = {}
            for cname in self.w.classes:
                names.setdefault(cname.upper(), []).append(cname)
            self._fields_macro_groups = names
        if len(names.get(name.upper(), ())) > 1:
            return "%s_%s_FIELDS" % (name.upper(), "".join("U" if ch.isupper() else "L" for ch in name))
        return "%s_FIELDS" % name.upper()

    def emit_class(self, ci):
        """-> (c_lines, h_lines) for one game class"""
        self.cls = ci
        self.comments = ci.file.comments if hasattr(ci.file, "comments") else []
        self.cpos = 0
        self.dyn_seq, self.dyn_decls = 0, []  # the dynamic access sites of this class (dyn_site, emitted below)
        w = self.w
        name = ci.name
        parent = ci.extends if ci.extends in w.classes else None
        h, c = [], []
        hm = self.h_macros
        c.append("/* %s (translated by as2c: do not edit, fix the tool) */" % ci.file.rel)
        c.append('#include "../game.h"')
        c.append("")
        # function expressions and local functions (closures): their environment structs and prototypes
        # go here, their bodies at the end (emit_nested)
        self.nested_decls, self.nested_defs, self.nested_uid = [], [], 0
        nested_at = len(c)
        h.append("/* ---- %s ---- */" % ci.file.rel)
        # embeds
        for m in ci.members.values():
            if m.kind == "field" and m.embed:
                epath = self.embed_path(ci, m.embed[0])
                sym = m.embed[2] if len(m.embed) > 2 else None
                if sym and epath.lower().endswith(".swf"):
                    epath = "%s#%s" % (epath, sym)
                if ci.interface:
                    hm.append("#define %s_%s %s" % (name, scid(m), cstr(epath)))
                else:
                    # one array per embed: `cls == SomeClass.Embedded` compares addresses, and two copies
                    # of the same string literal need not have the same address
                    hm.append("extern const char %s_%s[];" % (name, scid(m)))
                    c.append("const char %s_%s[] = %s;" % (name, scid(m), cstr(epath)))
        if ci.interface:
            return [], h
        # struct
        fields_macro = self.fields_macro_of(name)
        parent_macro = self.fields_macro_of(parent) if parent and parent != "Object" else "AS3_OBJECT_FIELDS"
        own = [m for m in ci.members.values() if m.kind == "field" and not m.static and not m.embed
               and not getattr(m, "inherited_field", None)]
        # a `dynamic` class: the properties added at run time (dyn_set on a name the class does not
        # declare) live in a dictionary of the object (as3rt.c dyn_props; offset in the reflection table)
        own_c = [("struct As3Dict *", "_dyn")] if self.has_dyn_slot(ci) and not self.has_dyn_slot(w.classes.get(parent)) else []
        own_c += [(self.ctype(m.type), fcid(m)) for m in own]
        hm.append("#define %s \\" % fields_macro)
        hm.append("\t%s%s" % (parent_macro, " \\" if own_c else ""))
        for k, (ct, fname) in enumerate(own_c):
            hm.append("\t%s%s%s;%s" % (ct, "" if ct.endswith("*") else " ", fname, " \\" if k < len(own_c) - 1 else ""))
        h.append("struct %s {" % name)
        h.append("\t%s" % fields_macro)
        h.append("};")
        h.append("extern const As3Class %s_class;" % name)
        statics, static_init, static_hoisted, static_locals = self.emit_statics(ci, h, c)
        # prototypes
        methods = [m for m in ci.members.values() if m.kind in ("method", "get", "set") and m.node.body is not None and m.name != "$static"]
        ctor = ci.members.get("$ctor")
        if ctor is None:
            from model import Member
            ctor = Member(ci, "$ctor", "method", "void", False, Node("Function", ci.node.line, name=name, params=[], rtype="void",
                          body=Node("Block", ci.node.line, body=[], end_line=ci.node.line), mods=set(), meta=[], accessor=None))
            ctor.params = []
            methods.insert(0, ctor)
        nparams = ", ".join((lambda ct, pn: ct + ("" if ct.endswith("*") else " ") + lid(pn))("As3List *" if rest else self.ctype(pt), pn) for (pn, pt, pd, rest) in ctor.params)
        h.append("%s *%s_new(%s);" % (name, name, nparams or "void"))
        for m in methods:
            rct, sig = self.fn_signature(ci, m)
            h.append("%s%s%s;" % (rct, "" if rct.endswith("*") else " ", sig))
        h.append("void %s_static_init(void);" % name)
        # class object
        construct = "(void *(*)(void))%s_new" % name if not ctor.params else "NULL"
        gvt = self.gvt_init(ci)
        if gvt:
            c.append("static const GameVT %s_gvt = {" % name)
            c += ["\t%s," % g for g in gvt]
            c.append("};")
        gc_refs = self.gc_exact_refs(ci)
        if gc_refs:
            c.append("static const As3GcRef %s_gcRefs[] = {" % name)
            for fname, kind in gc_refs:
                c.append("\t{(uint16_t)offsetof(%s, %s), %d}," % (name, fname, kind))
            c.append("};")
        c.append("const As3Class %s_class = {" % name)
        # the class's AS3 name (getDefinitionByName("main"), getQualifiedClassName), not the C key of a
        # renamed class (main_, flash_ui_Mouse)
        as3name = getattr(ci.node, "simple", None) or name
        c.append("\t%s, %s, %s," % (cstr(as3name), "&%s_class" % parent if parent and parent != "Object" else "NULL", construct))
        if gvt:
            c.append("\t.gvt = &%s_gvt," % name)
        if gc_refs is not None:
            c.append("\t.gcRefs = %s," % ("%s_gcRefs" % name if gc_refs else "as3_gc_no_refs"))
            c.append("\t.gcRefCount = %d," % len(gc_refs))
        if getattr(ci.node, "qualified", None):
            c.append("\t.qualified = %s," % cstr(ci.node.qualified))
        c.append("};")
        c.append("")
        # new
        c.append("%s *%s_new(%s)" % (name, name, nparams or "void"))
        c.append("{")
        if self.needs_static_init(ci):
            c.append("\tif (!%s_inited)" % name)
            c.append("\t\t%s_static_init();" % name)
        # as3_alloc_class_obj / as3_alloc_obj: may be young (as3gc.c the nursery); every store into it goes through AS3_STORE_WB*
        alloc_fn = "as3_alloc_class_obj" if gc_refs is not None else "as3_alloc_obj"
        c.append("\t%s *self = %s(sizeof *self);" % (name, alloc_fn))
        c.append("\tself->klass = &%s_class;" % name)
        for a in self.lib_ancestors(ci):  # the library's (native) part of the object first
            c.append("\t%s_fields((%s *)self);" % (a, a))
        c += self.slot_defaults(ci)
        c.append("\t%s_ctor(%s);" % (name, ", ".join(["self"] + [lid(p[0]) for p in ctor.params])))
        c.append("\treturn self;")
        c.append("}")
        c.append("")
        for m in methods:
            self.cpos = self.comment_pos(m.node.line)
            c += self.comments_before_fn(m.node.line)
            c += self.emit_function(ci, m)
        if getattr(ci, "lib", False):
            h.append("void %s_fields(%s *self);" % (name, name))
            c += self.lib_fields_function(ci)
        # static init
        if self.needs_static_init(ci):
            h.append("extern bool %s_inited;" % name)
            c.append("bool %s_inited;" % name)
        c.append("void %s_static_init(void)" % name)
        c.append("{")
        if self.needs_static_init(ci):
            c += ["\tif (%s_inited)" % name, "\t\treturn;", "\t%s_inited = true;" % name]
            if parent and self.needs_static_init(w.classes[parent]):
                c.append("\t%s_static_init();" % parent)
        for variants in static_locals.values():
            for typ, cn in variants:
                c.append("\t%s %s;" % (self.ctype(typ), cn))
        c += ["\t" + x for x in static_hoisted]
        # the static variables' initialisers and the statements of the class body (parse.static_statement) run
        # in source order: `static var a = 1; { a = 5; } static var b = a;` gives b 5. They all ran after
        # every initialiser (b was 1: code scan KS-24). The statements stay one function unless an
        # initialiser lies between them (the class body is one scope in AS3: a local of one block is seen
        # by the next).
        st = ci.members.get("$static")
        stmts = list(st.node.body.body) if st is not None and st.node is not None and st.node.body is not None else []
        chunks = []  # [statement, ...] per function, each called in its place
        events = sorted([(ln, 0, lines) for ln, lines in static_init] + [(s.line, 1, s) for s in stmts], key=lambda e: e[:2])
        pending = None
        for ln, kind, x in events:
            if kind == 0:
                pending = None
                c += x
            else:
                if pending is None:
                    pending = []
                    chunks.append(pending)
                    c.append("\t%s_static_block%s();" % (name, len(chunks) if len(chunks) > 1 else ""))
                pending.append(x)
        c.append("}")
        for k, chunk in enumerate(chunks):
            node = st.node
            part = copy.copy(st)  # the same member with only this part of the statements
            part.node = Node("Function", node.line, name=node.name, params=[], rtype="void",
                             body=Node("Block", chunk[0].line, body=chunk, end_line=getattr(node.body, "end_line", chunk[-1].line)),
                             mods=node.mods, meta=[], accessor=None)
            lines = self.emit_function(ci, part)
            lines[0] = "static void %s_static_block%s(void)" % (name, k + 1 if k > 0 else "")
            at = c.index("void %s_static_init(void)" % name)
            c[at:at] = ["/* the statements written in the class body (outside any function) */"] + lines
        if self.nested_decls:
            c[nested_at:nested_at] = self.nested_decls + [""]
            c += [""] + self.nested_defs
        if self.dyn_decls:
            c[nested_at:nested_at] = self.dyn_decls + [""]
        return c, h

    def emit_interface_checks(self):
        """`x is I` / `x as I` for each interface I: true for the classes that implement it and their subclasses"""
        h = []
        for ci in sorted(self.w.classes.values(), key=lambda c: c.name):
            if not ci.interface or ci.engine:
                continue
            impl = self.w.implementers(ci.name)
            test = " || ".join("as3_is(o, &%s_class)" % c for c in impl) or "false"
            h.append("/* interface %s: %s */" % (ci.name, ", ".join(impl) or "no class implements it"))
            # the interface as a value (`instanceClass:Class = IEffectInstance`): defined in classes.c
            h.append("extern const As3Class %s_class;" % ci.name)
            h.append("static inline bool as3_is_%s(const void *o) { return o != NULL && (%s); }" % (ci.name, test))
            h.append("static inline %s *as3_as_%s(const void *o) { return as3_is_%s(o) ? (%s *)o : NULL; }" % (ci.name, ci.name, ci.name, ci.name))
        return h

    def gvt_init(self, ci):
        """entries of this class in the game's own virtual table"""
        out = []
        w = self.w
        for (root, mname), slot in self.gslots.items():
            if not w.is_subclass(ci.name, root):
                continue
            m = w.find_instance(ci.name, mname)
            if w.cut_off(ci.name, root, mname) or w.cut_off(ci.name, root, mname.rstrip("=")):
                # (the nearest class above the last one that declared its own)
                m = next((c.members[mname] for c in w.chain(ci.name) if mname in c.members and not c.members[mname].static
                          and not w.cut_off(c.name, root, mname)), None)
            if m is not None and m.access == "'p'" and m.owner.name != root:
                # a subclass's private member of this name is another member, not the override (audit
                # CODE_REVIEW_TOOLS_B 2026-12-08, T_PrivateNotOverride): the slot keeps the inherited one
                m = next((c.members[mname] for c in w.chain(ci.name)
                          if mname in c.members and not c.members[mname].static
                          and (c.members[mname].access != "'p'" or c.name == root)), None)
            if m is None and mname.endswith("="):
                m = w.find_instance(ci.name, mname[:-1])
                if m is not None and m.kind != "field":
                    m = None
            if m is None or m.owner.engine:
                continue
            if m.kind == "field":
                # an interface getter / setter that the class has as a plain variable (Flex's
                # IFlexDisplayObject.visible is DisplayObject's field): a small function reads / writes it
                out.append(".%s = (void *)%s" % (slot, self.field_thunk(ci, m, slot, w.classes[root].members[mname])))
                continue
            out.append(".%s = (void *)%s" % (slot, self.fn_cname(w.classes[m.owner.name], m)))
        return out

    def field_thunk(self, ci, field, slot, im):
        """static function <Class>__<slot> for gvt_init: the variable `field` behind interface member `im`"""
        name = "%s__%s" % (ci.name, slot)
        owner = field.owner.name
        fct = self.ctype(field.type)
        if im.kind == "set":
            pt = im.params[0][1] if im.params else field.type
            v = self.conv(E("v", pt, self.ctype(pt)), field.type, fct)
            pct = self.ctype(pt)
            self.nested_defs += ["static void %s(void *self, %s%sv)" % (name, pct, "" if pct.endswith("*") else " "),
                                 "{", "\t%s;" % self.wb_assign("((%s *)self)->%s" % (owner, fcid(field)), fct, v, True), "}"]
        else:
            rct = self.ctype(im.type)
            v = self.conv(E("((%s *)self)->%s" % (owner, fcid(field)), field.type, fct), im.type, rct)
            self.nested_defs += ["static %s%s%s(void *self)" % (rct, "" if rct.endswith("*") else " ", name),
                                 "{", "\treturn %s;" % v, "}"]
        self.nested_decls.append("static %s;" % self.nested_defs[-4].replace("static ", "", 1))
        return name

    def emit_gvt_header(self):
        """GameVT struct and the V_ dispatch functions"""
        h = ["/* ---- virtual methods of the translated classes ---- */",
             "typedef struct GameVT {"]
        if not self.gslots:
            # C refuses an empty struct; a game whose virtual methods are never called through
            # the game's own dispatch table still needs a valid type here
            h.append("\tint _unused;")
        for (root, mname), slot in self.gslots.items():
            h.append("\tvoid *%s;" % slot)
        h.append("} GameVT;")
        h.append("#define GVT(object) ((const GameVT *)((const As3Object *)(object))->klass->gvt)")
        return h

    def emit_gvt_dispatch(self):
        w = self.w
        h = []
        for (root, mname), slot in self.gslots.items():
            rci = w.classes[root]
            m = rci.members.get(mname)
            self.cls = rci
            field = m if m is not None and m.kind == "field" else None
            if m is None and mname.endswith("="):
                field = rci.members.get(mname[:-1])
            if field is not None:
                # the root class has a plain variable that a subclass overrides with a getter / setter
                # (Flash's Event.target is a getter; the library has a field): without an override,
                # the variable itself
                fct = self.ctype(field.type)
                ref = "((%s *)self)->%s" % (root, fcid(field))
                h.append("static inline %s V_%s(void *self%s)" % (
                    "void" if mname.endswith("=") else fct, slot, (", %s%sa0" % (fct, "" if fct.endswith("*") else " ")) if mname.endswith("=") else ""))
                h.append("{")
                h.append("\tconst GameVT *t = GVT(self);")
                if mname.endswith("="):
                    h.append("\tif (t != NULL && t->%s != NULL) { ((void (*)(void *, %s))t->%s)(self, a0); return; }" % (slot, fct, slot))
                    h.append("\t%s = a0;" % ref)
                else:
                    h.append("\tif (t != NULL && t->%s != NULL) return ((%s (*)(void *))t->%s)(self);" % (slot, fct, slot))
                    h.append("\treturn %s;" % ref)
                h.append("}")
                continue
            rct, _ = self.fn_signature(rci, m)
            pts = ["As3List *" if rest else self.ctype(pt) for (pn, pt, pd, rest) in (m.params or [])]
            names = ["a%d" % i for i in range(len(pts))]
            fnptr = "%s (*)(%s)" % (rct, ", ".join(["void *"] + pts))
            decl = ", ".join(["void *self"] + ["%s%s%s" % (t, "" if t.endswith("*") else " ", nm) for t, nm in zip(pts, names)])
            call_args = ", ".join(["self"] + names)
            fallback = "%s(%s)" % (self.fn_cname(rci, m), ", ".join(["(%s *)self" % root] + names))
            if rci.interface:  # an object whose class does not implement it (Flash: a TypeError before the call)
                fallback = "(void)0" if rct == "void" else self.default_value(m.type)
            h.append("static inline %s V_%s(%s)" % (rct, slot, decl))
            h.append("{")
            h.append("\tAS3_SELF(self); /* Flash: TypeError #1009 */")
            h.append("\tconst GameVT *t = GVT(self);")
            ret = "" if rct == "void" else "return "
            h.append("\tif (t != NULL && t->%s != NULL) { %s((%s)t->%s)(%s); %s}" % (slot, ret, fnptr, slot, call_args, "return; " if rct == "void" else ""))
            h.append("\t%s%s;" % (ret, fallback))
            h.append("}")
            if m.kind == "method":
                # the method as a VALUE (obj.method, `create` passed to addEventListener): the override of
                # the object's class, as AS3 binds it (member_ref); through an interface the implementing
                # class's method (none: null)
                h.append("static inline void *VF_%s(const void *self)" % slot)
                h.append("{")
                h.append("\tconst GameVT *t = self != NULL ? GVT(self) : NULL;")
                h.append("\treturn t != NULL && t->%s != NULL ? t->%s : %s;" % (
                    slot, slot, "NULL" if rci.interface else "(void *)" + self.fn_cname(rci, m)))
                h.append("}")
        return h
