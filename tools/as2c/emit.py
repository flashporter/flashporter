"""as2c: syntax tree + World -> C in the engine's conventions (docs/PORTING_GUIDE.md section 7).

Every expression becomes an E: C text, AS3 type, C type. Conversions are inserted from the types.
What the tool cannot translate is written as  AS2C_TODO("reason")  and counted in the report.
"""
import os
import re
from collections import OrderedDict

from parse import Node, NAMESPACES
from emit_opt import EmitOptimize
from emit_stmt import EmitStatements
from emit_types import EmitTypes
from emit_classes import EmitClasses
from emit_expressions import EmitExpressions
from emit_calls import EmitCalls
from emit_config import EmitConfig
from emit_base import E, NUMERIC, NUM_CT, PRIM_CT, VALUE_STRUCTS, cid, cstr, fcid, lid, scid, walk_nodes

# int64_t: the exact value of an int/uint + or -. AS3 computes these as Number
# (int.MAX + 1 is 2147483648) and cuts only when the result is stored into an int / uint; in the C
# int32_t the sum overflowed (undefined behaviour, and the wrong Number). The AS3 type of such an
# expression is "Number", its C type int64_t (cheap on ARM, exact; ax3 got this wrong: int + int is
# Int there; as3-js right by construction: JS doubles + coerce on store).
# the classes of the AS3 language and Flash Player that need no import (the top level)
AS3_TOP_LEVEL = {"ArgumentError", "Array", "Boolean", "Class", "Date", "DefinitionError", "Error", "EvalError", "Function",
                 "JSON", "Math", "Namespace", "Number", "Object", "QName", "RangeError", "ReferenceError", "RegExp",
                 "SecurityError", "String", "SyntaxError", "TypeError", "URIError", "Vector", "VerifyError", "XML", "XMLList"}
# the display classes whose methods FLASH_FUNCTIONS lists in full (Object stands for the end of every chain)
FLASH_DISPLAY_CLASSES = {"Object", "EventDispatcher", "DisplayObject", "InteractiveObject", "DisplayObjectContainer",
                         "Sprite", "MovieClip"}
# every function a bare name() can mean in Flash Player besides the program's own: the top level, the package
# functions, the methods of FLASH_DISPLAY_CLASSES (Emitter.undefined_function)
FLASH_FUNCTIONS = set("""
    trace int uint Number String Boolean Object Array Date XML XMLList RegExp Error Class Function Vector
    parseInt parseFloat isNaN isFinite isXMLName escape unescape encodeURI decodeURI encodeURIComponent
    decodeURIComponent
    getTimer setTimeout clearTimeout setInterval clearInterval describeType getDefinitionByName
    getQualifiedClassName getQualifiedSuperclassName escapeMultiByte unescapeMultiByte flash_proxy
    navigateToURL sendToURL registerClassAlias getClassByAlias fscommand profile showRedrawRegions
    enterDebugger
    hasOwnProperty isPrototypeOf propertyIsEnumerable setPropertyIsEnumerable toString toLocaleString valueOf
    addEventListener removeEventListener dispatchEvent hasEventListener willTrigger
    getBounds getRect globalToLocal globalToLocal3D localToGlobal localToGlobal3D local3DToGlobal
    hitTestObject hitTestPoint requestSoftKeyboard
    addChild addChildAt removeChild removeChildAt removeChildren getChildAt getChildByName getChildIndex
    setChildIndex swapChildren swapChildrenAt contains getObjectsUnderPoint areInaccessibleObjectsUnderPoint
    stopAllMovieClips
    startDrag stopDrag startTouchDrag stopTouchDrag
    play stop gotoAndPlay gotoAndStop nextFrame prevFrame nextScene prevScene addFrameScript
""".split())
# the properties of FLASH_DISPLAY_CLASSES: such a name is a gap of the library when nothing declares it, not an undefined one
# (Emitter.undefined_variable)
FLASH_PROPERTIES = set("""
    constructor prototype length accessibilityProperties alpha blendMode blendShader cacheAsBitmap cacheAsBitmapMatrix filters
    height loaderInfo mask metaData mouseX mouseY name opaqueBackground parent root rotation rotationX rotationY rotationZ
    scale9Grid scaleX scaleY scaleZ scrollRect stage transform visible width x y z
    accessibilityImplementation contextMenu doubleClickEnabled focusRect mouseEnabled needsSoftKeyboard softKeyboard
    softKeyboardInputAreaOfInterest tabEnabled tabIndex mouseChildren numChildren tabChildren textSnapshot buttonMode dropTarget
    graphics hitArea soundTransform useHandCursor currentFrame currentFrameLabel currentLabel currentLabels currentScene enabled
    framesLoaded isPlaying scenes totalFrames trackAsMenu arguments undefined global
""".split())
# the names as2c gives its own temporaries (new_tmp _t1, switch _s1, dyn sites _ds1...): a game's
# variable of that name gets a "_" (code scan KS-18: `var _t1:int` was declared twice)
class Emitter(EmitOptimize, EmitStatements, EmitTypes, EmitClasses, EmitExpressions, EmitCalls, EmitConfig):
    @property
    def cls(self):
        """the class whose code is translated now: World.find sees its private members"""
        return self._cls

    @cls.setter
    def cls(self, ci):
        self._cls = ci
        self.w.seen_from = ci.name if ci is not None else None

    def __init__(self, world, src_root):
        self.w = world
        self.src_root = src_root
        self.allow_undefined = []  # names no source defines: reading one throws, as in Flash (as2c.py --allow-undefined)
        self.replace_texts = {}  # a long string literal -> what is written in its place (as2c.py --replace-texts)
        self.todos = []          # (file, line, reason)
        self.ctl = []            # see stmt / try_leaves
        self.loop_labels = []    # labelled loops around the current statement (break/continue label)
        self.case_fixes = []     # embedded file names whose letter case was corrected
        self.missing_c = {}      # engine C function that is called but not declared -> count
        self.h_macros = []       # #define lines of gen.h (embeds, *_FIELDS)
        self.closure_fns = set() # C functions that are used as Function values
        self.dyn_names = set()   # member names used on untyped values
        self.noted = None        # as2c.py --faults: [(node, its C, function)] of every expression (faults.py)
        self.not_there = []      # (type, on the class itself?, node, class, function): its type is known and has no such member (faults.py)
        self.reflect_all = set() # classes whose members are reached with a computed name: obj[expr]
        self.env_cnames = set()  # C names of variables kept in a function's environment (a collector block)
        self.gslots = OrderedDict()  # (root class, method) -> slot name
        self.cls = None
        self.fn = None
        self.scopes = []
        self.tmp = 0
        self.memo = {}
        self.in_condition = False
        self.seq_stack = []
        self.no_flatten = set()
        self.pre = []
        self.hoisted = []
        self.fn_static = False
        self.find_game_virtuals()

    # ------------------------------------------------------------ helpers
    undefined = None
    undefined_calls = None  # bare calls nothing resolves (undefined_function)

    def todo(self, node, reason, api=None):
        """an untranslated place: AS2C_TODO(reason), or AS2C_MISSING_API(name, why) when the API
        registry has it as a missing API (api = (name, why): the report tells the two apart)"""
        line = getattr(node, "line", 0)
        self.todos.append((self.cls.file.rel if self.cls else "?", line, reason if api is None else "API %s %s" % api))
        if api is not None:
            return "AS2C_MISSING_API(%s, %s)" % (cstr(api[0]), cstr(api[1]))
        return 'AS2C_TODO(%s)' % cstr(reason)

    def missing_api(self, cls, name):
        """the API registry's word on what the sources do not have: (name, why) for AS2C_MISSING_API,
        or None (not known there: an ordinary untranslated place)"""
        import flash_api
        reg = flash_api.registry()
        if reg is None:
            return None
        name = name.rstrip("=")
        if cls is None:
            key = name if name in reg else next((k for k in reg if k.split(".")[-1] == name), None)
            e = reg.get(key) if key else None
            return (name, "unsupported") if e is not None and e["status"] == "unsupported" else None
        e = reg.get(cls) or next((v for k, v in reg.items() if k.split(".")[-1] == cls), None)
        if e is None:
            return None
        if e["status"] == "unsupported":
            return ("%s.%s" % (cls, name), "unsupported")
        if e["status"] == "implemented" and name not in (e.get("members") or {}):
            return ("%s.%s" % (cls, name), "not in the API registry")
        return None

    def end_return(self):
        """the end of a function that returns a value: AS3 returns undefined when the code runs off the
        end (`function f():* { if (a) g(); }`, as Flash converts it to the declared type). C returned
        whatever was in the register: The Blocks Cometh's blockCollidePlayer (type *, no return) made
        FlxQuadTree call any_to_bool on garbage and crash on the first collision (2026-11-21)."""
        if self.fn_rct == "void":
            return []
        if self.fn_rct in VALUE_STRUCTS:
            return ["\treturn (%s){0};" % self.fn_rct]
        return ["\treturn %s;" % self.default_value(self.fn_rtype)]

    def game_class(self, name):
        ci = self.w.classes.get(name)
        return ci is not None and not ci.engine

    def find_game_virtuals(self):
        """methods that are overridden somewhere and are not one of the engine's fixed slots; and every method
        of an interface: a call through an interface type goes to the method of the object's own class"""
        w = self.w
        for ci in w.classes.values():
            if ci.engine:
                continue
            if ci.interface:
                for name, m in ci.members.items():
                    if m.kind in ("method", "get", "set") and not m.static:
                        self.gslots.setdefault((ci.name, name), self.slot_name(ci.name, m))
                continue
            for name, m in ci.members.items():
                # getters and setters too: an overridden `get x` read through the parent's type is the child's
                if m.kind not in ("method", "get", "set") or m.static or name == "$ctor":
                    continue
                root = w.root_owner(ci.name, name)
                if root is ci and not w.overridden_below(ci.name, name):
                    continue
                if root.builtin or root.engine:
                    continue
                self.gslots.setdefault((root.name, name), self.slot_name(root.name, m))

    @staticmethod
    def slot_name(cls, m):
        """the C name of a virtual member: Class_method, Class_get_x, Class_set_x"""
        if m.kind == "get":
            return "%s_get_%s" % (cls, m.name)
        if m.kind == "set":
            return "%s_set_%s" % (cls, m.name.rstrip("="))
        return "%s_%s" % (cls, m.name)

    def is_virtual(self, owner, name):
        root = self.w.root_owner(owner, name)
        return root is not None and (root.name, name) in self.gslots

    # ------------------------------------------------------------ conversions
    @staticmethod
    def list_get_as(c, fn):
        """`List_get(l, i)` (alone, or last in a comma expression that orders its operands: `(_t1 = a,
        _t2 = b, List_get(_t1, _t2))`) read via `fn` (List_getObj / List_getNum: no Any). None otherwise."""
        k = c.rfind("List_get(")
        if k < 0 or (k > 0 and (c[k - 1].isalnum() or c[k - 1] == "_")):
            return None
        depth = 0
        end = -1
        for j in range(k + len("List_get"), len(c)):
            if c[j] == "(":
                depth += 1
            elif c[j] == ")":
                depth -= 1
                if depth == 0:
                    end = j
                    break
        if end < 0:
            return None
        rest = c[end + 1:]
        if k == 0 and rest == "":
            return fn + "(" + c[k + len("List_get("):]
        # the ordered form: "(" + assignments to temporaries + ", " + List_get(...) + ")"
        if rest == ")" and c.startswith("(_t") and c[k - 2:k] == ", ":
            depth = 0
            for j, ch in enumerate(c):  # the first "(" must close at the very end
                depth += ch == "("
                depth -= ch == ")"
                if depth == 0 and j < len(c) - 1:
                    return None
            return c[:k] + fn + "(" + c[k + len("List_get("):]
        return None

    @staticmethod
    def list_get_obj(c):
        return Emitter.list_get_as(c, "List_getObj")

    @staticmethod
    def list_get_num(c):
        return Emitter.list_get_as(c, "List_getNum")

    as_text = False  # conv() makes a text, not a value for a String variable (text())

    def text(self, e):
        """e as a text (`+`, trace, String(x), a key): undefined is "undefined" there; conv(e, "String") is a store"""
        saved, self.as_text = self.as_text, True
        try:
            return self.conv(e, "String")
        finally:
            self.as_text = saved

    def as_bool(self, e):
        if e.kind == "setter":
            # The C setter is void, but its AS3 assignment has the assigned value.
            return self.conv(e, "Boolean", "bool")
        if e.t == "void" or e.ct == "void":
            return "((void)(%s), false)" % e.c  # a void call in a condition: undefined, false
        return self.conv(e, "Boolean", "bool")

    @staticmethod
    def is_lvalue(c):
        """can C take the address of this text? (a variable or a member chain, no call)"""
        return re.match(r"^\(?\*?[A-Za-z_][\w\.\->\[\]]*\)?$", c) is not None

    def closure(self, e):
        """a method reference used as a value"""
        self.closure_fns.add(e.c.split(", (void *)")[-1])
        return E("any_fn(%s)" % e.c, "Function", "Any")

    # ------------------------------------------------------------ names
    def lookup_local(self, name):
        for sc in reversed(self.scopes):
            if name in sc:
                return sc[name]
        return None

    def name(self, n):
        name = n.name
        full = getattr(n, "full", False)  # written with its package: a class (names.py)
        loc = None if full else self.lookup_local(name)
        if loc is not None:
            return E(loc[1], loc[0], self.ctype(loc[0]))
        if self.cls is not None and not self.fn_static and self.array_member(self.cls.name, name) \
                and self.w.find("Array", name) is not None:
            return self.expr(Node("Member", n.line, object=Node("This", n.line), name=name))
        m = self.w.find_static(self.cls.name, name) if self.fn_static else self.w.find(self.cls.name, name)
        if m is None and (name + "=") in [k for ci in self.w.chain(self.cls.name) for k in ci.members]:
            m = self.w.find(self.cls.name, name + "=")
        if full:
            m = None
        if m is not None and self.fn_static and not (m.static or (m.kind == "field" and m.embed)):
            # AVM2: a static method's scope is the class object, not an instance: an instance member's
            # name is not found there (the rules below: the class object's own `length`, a global...)
            m = None
        if m is not None:
            this = E("self", self.cls.name, self.cls.name + " *")
            if m.static or (m.kind == "field" and m.embed):
                return self.static_member(m, n)
            return self.member_of(this, m, n)
        if name in self.w.classes:
            ci = self.w.classes[name]
            if (name + "_class") not in self.w.cnames and (ci.builtin or ci.engine):
                # a class of the runtime without a C class object (String, Object, int, XML...): the runtime's
                # one for that name. &Object_class did not link (code scan KS-07, T_ScanLang)
                return E('as3_builtin_class("%s")' % name, name, "const void *", kind="class")
            return E("&%s_class" % name, name, "const void *", kind="class")
        if name == "NaN":
            return E("NAN", "Number")
        if name == "Infinity":
            return E("INFINITY", "Number")
        if name == "length" and self.cls is not None:
            # the class's static scope is its Class object, whose `length` is the number of the
            # constructor's parameters (AVM2). Flixel 2.55 FlxObject.overlaps loops `while(i < length)`
            # and so looks at the group's first 4 members, in Flash as here.
            ctor = self.cls.members.get("$ctor")
            count = len([p for p in (ctor.params or []) if not (len(p) > 3 and p[3])]) if ctor is not None else 0
            return E(str(count), "int", "int32_t")
        if name in NAMESPACES:
            # a namespace as a value (new QName(mx_internal, "x")): its URI, what Namespace.toString gives
            return E(cstr(NAMESPACES[name]), "String")
        if name == "global":
            # a script's global object (FFDec writes `global.Void = ...` in a script's initialiser)
            return E("as3_global()", "Object", "Any")
        if getattr(self, "e4x_item", None):
            # inside xmlList.(condition): a name is the children of that name of the node tested
            return E("Xml_child(%s, %s)" % (self.e4x_item, cstr(name)), "XMLList", "As3List *")
        if self.undefined_class_name(name) or self.undefined_variable(name) or name in self.allow_undefined:
            return E(self.undefined_name(n, name), "*", "Any")
        return E(self.todo(n, "unknown name %s" % name, self.missing_api(None, name)), "*", "Any")

    def undefined_class_name(self, name):
        """a class name (capitalised) that no source and no library defines, and that is not a Flash
        Player class (an import from flash.*: a gap of the library, a TODO) nor a class whose file did not
        parse (a parse error)"""
        if not name or not name[0].isupper() or "." in name or "<" in name or name in getattr(self, "unparsed", ()):
            return False
        if name in AS3_TOP_LEVEL:
            return False
        imports = getattr(self.cls.file, "imports", None) or [] if self.cls is not None else []
        return not any(i.startswith("flash.") and (i.endswith("." + name) or i.endswith(".*")) for i in imports)

    def undefined_function(self, name, dynamic=False):
        """a bare call name() that nothing can resolve (Naya's Quest: Main calls an init() no class has):
        Flash Player throws ReferenceError #1065 when the code reaches it. Only where that is certain: a
        function of Flash's the library lacks stays a TODO, so it is not turned into a run-time error
        nobody asked for. The name must not be a Flash function (the top level, a package, a method of the
        display classes), and the class's chain must be the game's own classes and those display classes,
        none of them dynamic (a dynamic object may get the property at run time), unless `dynamic` allows it."""
        if self.cls is None or name in FLASH_FUNCTIONS or name in getattr(self, "unparsed", ()) \
                or self.missing_api(None, name):
            return False
        imports = getattr(self.cls.file, "imports", None) or []
        if any(i.endswith("." + name) for i in imports):
            return False
        chain = self.w.chain(self.cls.name)
        if not chain or (chain[-1].extends or "Object") != "Object":
            return False  # a superclass nothing declares: what it has is not known
        for ci in chain:
            flash = ci.builtin or ci.engine or getattr(ci, "lib", False)
            if flash and ci.name not in FLASH_DISPLAY_CLASSES:
                return False
            if not dynamic and self.is_dynamic(ci):
                return False
        return True

    def is_dynamic(self, ci):
        return not (ci.builtin or ci.engine or getattr(ci, "lib", False)) and \
            "dynamic" in (getattr(ci.node, "mods", None) or ())

    def undefined_self(self):
        """the object whose own properties an undeclared name can be: that of a dynamic class's method, else None"""
        if self.cls is None or self.fn_static or not any(self.is_dynamic(ci) for ci in self.w.chain(self.cls.name)):
            return None
        return "any_obj(self)"

    def undefined_variable(self, name):
        """a bare name read or set that nothing can resolve (undefined_function's rule). Read, it is #1065; set, it becomes a
        property of the script's global object, and is read from there (Demons vs Fairyland: a scrambler renamed a function's
        variables, but not the names its inner functions use)"""
        return name.isidentifier() and name not in FLASH_PROPERTIES and self.undefined_function(name, dynamic=True)

    def undefined_name(self, node, name):
        """a name the program's sources do not have (Kingdom's MochiWrapper, kept out of its repository):
        Flash Player throws ReferenceError #1065 when the code reaches it (as3rt.c as3_undefined_name);
        listed in gen_report.txt"""
        self.undefined.append((self.cls.file.rel if self.cls else "?", getattr(node, "line", 0), name))
        me = self.undefined_self()
        return "as3_undefined_name_in(%s, %s)" % (me, cstr(name)) if me else "as3_undefined_name(%s)" % cstr(name)

    def static_member(self, m, n):
        owner = m.owner.name
        if m.kind == "field":
            if m.embed:
                return E("%s_%s" % (owner, scid(m)), "Class", "const void *")
            if m.owner.engine and not m.owner.builtin:
                full = "%s_%s" % (owner, m.name)
                if full not in self.w.cnames and m.name in self.w.cnames:
                    return E(m.name, m.type, self.ctype(m.type))  # an enum member of the engine: LEFT, FLOOR...
                if full not in self.w.cnames:
                    self.missing_c[full + " (constant)"] = self.missing_c.get(full + " (constant)", 0) + 1
                return E(full, m.type, self.ctype(m.type))
            if owner == "Math":
                return E("Math_%s" % m.name, "Number")
            if owner in ("Number", "int", "uint"):
                k = {"int_MAX_VALUE": "2147483647", "int_MIN_VALUE": "(-2147483647 - 1)", "uint_MAX_VALUE": "4294967295u", "uint_MIN_VALUE": "0u",
                     "Number_MAX_VALUE": "1.7976931348623157e+308", "Number_MIN_VALUE": "AS3_NUMBER_MIN_VALUE", "Number_NaN": "NAN",
                     "Number_POSITIVE_INFINITY": "INFINITY", "Number_NEGATIVE_INFINITY": "(-INFINITY)"}["%s_%s" % (owner, m.name)]
                return E(k, owner)
            guard = self.init_guard(m.owner) if (not self.static_is_const(m) or "$static" in m.owner.members) else None
            if guard:
                return E("(*(%s, &%s_%s))" % (guard, owner, scid(m)), m.type, self.ctype(m.type))
            return E("%s_%s" % (owner, scid(m)), m.type, self.ctype(m.type))
        if m.kind == "get":
            p = self.w.cprotos.get("%s_get_%s" % (owner, m.name))
            call = "%s()" % (self.fn_cname(m.owner, m) if getattr(m, "static_twin", False) else "%s_get_%s" % (owner, m.name))
            guard = None if m.owner.engine else self.init_guard(m.owner)  # a static getter of another class: it is initialised first
            if guard:
                call = "(%s, %s)" % (guard, call)
            return E(call, m.type, p.ret if p else self.ctype(m.type))
        if m.kind == "method":
            cname = self.fn_cname(m.owner, m) if getattr(m, "static_twin", False) else "%s_%s" % (owner, m.name)
            return E("NULL, (void *)%s" % cname, "Function", kind="method")
        return E(self.todo(n, "static %s" % m.name), "*", "Any")

    def member_of(self, obj, m, n):
        """obj.m for a resolved member"""
        owner = m.owner.name
        cstruct = m.owner.name
        deref = "." if (obj.ct in VALUE_STRUCTS) else "->"
        if m.static or (m.kind == "field" and m.embed):
            return self.static_member(m, n)
        if m.kind == "field":
            ct = None
            if m.owner.engine:
                ct = self.w.cfield(cstruct, m.name)
                if ct is None and ("%s_get_%s" % (owner, m.name)) in self.w.cprotos:
                    # an AS3 field that the engine keeps differently
                    p = self.w.cprotos["%s_get_%s" % (owner, m.name)]
                    return E("%s_get_%s(%s)" % (owner, m.name, self.conv(obj, m.owner.name, cstruct + " *")), m.type, p.ret)
                if ct is None and not m.owner.builtin:
                    # an engine class (tools/as2c/lib_native: declarations of C) without that field in C: the
                    # declaration and the C struct disagree
                    return E(self.todo(n, "field %s.%s is not in the C struct %s" % (m.owner.name, m.name, cstruct)), "*", "Any")
                cnt = self.w.count_field(cstruct, m.name) if ct is not None else None
                if cnt is not None:
                    # a C array of objects with its count beside it: read as an Array (a copy)
                    raw = obj.c
                    if not self.is_lvalue(raw):
                        tmp = self.new_tmp(obj.ct or self.ctype(obj.t))
                        assign = "%s = %s" % (tmp, raw)
                        if self.seq_stack:
                            self.seq_stack[-1].append(assign)
                        else:
                            self.pre.append(assign + ";")
                        raw = tmp
                    o = self.paren(raw)
                    if ct.replace(" ", "").endswith("**"):
                        return E("List_ofPointers((void *const *)%s%s%s, %s%s%s)" % (o, deref, m.name, o, deref, cnt), "Array", "As3List *")
                    return E("List_ofInts((const int32_t *)%s%s%s, %s%s%s, %s)" % (o, deref, m.name, o, deref, cnt,
                             "true" if "uint32_t" in ct else "false"), "Array", "As3List *")
                if ct is not None:
                    return E("%s%s%s" % (self.paren(obj.c), deref, m.name), m.type, ct)  # an engine field: its C name as it is
            if ct is None:
                ct = self.ctype(m.type)
            return E("%s%s%s" % (self.null_checked(obj, deref), deref, fcid(m)), m.type, ct)
        if m.kind in ("get", "set"):
            getter = self.w.find(owner, m.name) if m.kind == "set" else m
            name = m.name.rstrip("=")
            p = self.w.cprotos.get("%s_get_%s" % (owner, name))
            if p is None and m.owner.engine and self.w.cfield(cstruct, name) is not None:
                return E("%s%s%s" % (self.paren(obj.c), deref, cid(name)), m.type, self.w.cfield(cstruct, name))  # a plain field in C
            if getter is not None and getter.kind == "get" and not getter.static and self.is_virtual(getter.owner.name, name) \
                    and getattr(n, "kind", None) != "Super" and not (n is not None and getattr(n, "object", None) is not None and n.object.kind == "Super"):
                root = self.w.root_owner(getter.owner.name, name)
                return E("V_%s(%s)" % (self.gslots[(root.name, name)], obj.c), m.type, self.ctype(m.type))
            return E("%s_get_%s(%s)" % (owner, name, self.conv(obj, m.owner.name, cstruct + " *")), m.type, p.ret if p else self.ctype(m.type))
        if m.kind == "method":
            if m.owner.builtin and m.owner.name in ("Array", "String", "XML", "XMLList", "Object", "ByteArray"):
                # a built-in method taken as a value (arr.splice.apply(null, args) in Bite Jacker): there
                # is no C function Array_splice; a bound method closure calls the runtime's dispatch
                return E("as3_bound_method(%s, %s)" % (self.conv(obj, "*", "Any"), cstr(m.name)), "Function", "Any")
            via_super = getattr(n, "kind", None) == "Super" or (n is not None and getattr(n, "object", None) is not None
                                                                 and n.object.kind == "Super")
            root = self.w.root_owner(m.owner.name, m.name)
            if not m.static and not via_super and root is not None and not root.interface and self.is_virtual(m.owner.name, m.name) \
                    and self.is_lvalue(obj.c):
                # a method that a subclass overrides, taken as a value: the object's own override (AS3 binds
                # `create` in FlxGame's addEventListener(ENTER_FRAME, create) to Core.create). It was always
                # the class's own function: Fear Less!'s Core.create never ran, Core.MCscore stayed null and
                # every button of the results screen stopped at it (2026-11-23, T_MethodValue)
                slot = self.gslots[(root.name, m.name)]
                for ci in self.w.classes.values():
                    om = ci.members.get(m.name) if not ci.engine and not ci.builtin else None
                    if om is not None and om.kind == "method" and self.w.root_owner(ci.name, m.name) is root:
                        self.closure_fns.add(self.fn_cname(ci, om))  # their thunks (reflect.py)
                return E("%s, (void *)VF_%s(%s)" % (obj.c, slot, obj.c), "Function", kind="method")
            if not m.static and not via_super and root is not None and root.interface and self.is_lvalue(obj.c) \
                    and (root.name, m.name) in self.gslots:
                # a method taken as a value through an interface: the object's class's own (its interface slot).
                # IScanRun_go is no function: the C did not compile (code scan KS-06, T_ScanLang)
                slot = self.gslots[(root.name, m.name)]
                for ci in self.w.classes.values():
                    om = ci.members.get(m.name) if not ci.engine and not ci.builtin and not ci.interface else None
                    if om is not None and om.kind == "method" and self.w.implements(ci.name, root.name):
                        self.closure_fns.add(self.fn_cname(ci, om))  # their thunks (reflect.py)
                return E("%s, (void *)VF_%s(%s)" % (obj.c, slot, obj.c), "Function", kind="method")
            return E("%s, (void *)%s_%s" % (obj.c, owner, m.name), "Function", kind="method")
        return E(self.todo(n, "member %s" % m.name, self.missing_api(m.owner.name, m.name)), "*", "Any")

    def null_checked(self, obj, deref):
        """obj in obj->field checked for null (Flash: TypeError #1009, as3rt.h AS3_NN).
        Not `self` (a method checks it once, AS3_SELF) nor a value struct."""
        c = obj.c
        if deref != "->" or c == "self" or re.match(r"^\(\([\w ]+\*\)self\)$", c):
            return self.paren(c)
        ct = obj.ct or self.ctype(obj.t)
        if not ct or not ct.endswith("*") or ct in ("void *", "const void *"):
            return self.paren(c)
        return "AS3_NN(%s, %s)" % (ct, c)

    def class_value(self, cname):
        """a class as an Any value: its class object; a built-in class (Math, String...) through
        as3_builtin_class"""
        ci = self.w.classes.get(cname)
        if (cname + "_class") in self.w.cnames or (ci is not None and not ci.builtin and not ci.engine):
            return "any_class(&%s_class)" % cname
        return "any_class(as3_builtin_class(%s))" % cstr(cname)

    def scope_c(self):
        """the class whose code reaches members by name (as3rt.h dyn_get_in): Flash finds a private
        member only from its own class. NULL: a class without private members (no private member of
        any class is reached)."""
        ci = self.cls
        if ci is None or not any(m.access == "'p'" for m in ci.members.values()):
            return "NULL"
        return "&%s_class" % ci.name

    @staticmethod
    def paren(c):
        return c if re.match(r"^[\w\.\->\[\]]+$", c) or (c.startswith("(") and c.endswith(")")) else "(%s)" % c

    # ------------------------------------------------------------ expressions
    def expr(self, n):
        # every node is translated once: the code below often asks for the same sub-expression
        # again (to look at its type), and translating twice would also repeat its side effects
        # The node itself is stored with the result: the translator makes temporary nodes
        # (`a += b` becomes `a = a + b`), and Python gives the id of a freed node to the next one.
        key = (id(n), self.in_condition)
        hit = self.memo.get(key)
        if hit is None or hit[0] is not n:
            hit = (n, getattr(self, "x_" + n.kind)(n))
            self.memo[key] = hit
            if self.noted is not None:
                self.noted.append((n, hit[1].c, getattr(self.fn, "node", None)))
        return hit[1]

    def all_member_names(self):
        if getattr(self, "_member_names", None) is None:
            self._member_names = {m.rstrip("=") for ci in self.w.classes.values() if not ci.builtin for m in ci.members}
        return self._member_names

    def lib_regexp(self):
        """the AS3 library's RegExp (tools/as2c/lib/RegExp.as) is part of the program"""
        ci = self.w.classes.get("RegExp")
        return ci is not None and not ci.engine and not ci.builtin

    def regexp_string_call(self, n):
        """s.match / search / replace / split with a RegExp of the library -> RegExp.stringMatch(s, re, ...)"""
        callee = n.callee
        helper = self.REGEXP_STRING_METHODS[callee.name]
        call = Node("Call", n.line, callee=Node("Member", n.line, object=Node("Name", n.line, name="RegExp"), name=helper),
                    args=[callee.object] + list(n.args))
        return self.x_Call(call)

    def constant_table(self, items):
        """a long literal of constants only -> (C table name, "Nums" / "Strs"), the table declared at file
        level; else None"""
        if len(items) < 32:
            return None

        def num(x):
            return x.kind == "Num" or (x.kind == "Unary" and x.op == "-" and x.value.kind == "Num")
        if all(num(x) for x in items):
            kind, ctype = "Nums", "Number"
        elif all(x.kind == "Str" for x in items):
            kind, ctype = "Strs", "const char *const"
        else:
            return None
        self.table_uid = getattr(self, "table_uid", 0) + 1
        name = "_table%d" % self.table_uid
        vals = [self.expr(x).c for x in items]
        lines = ["static const %s %s[%d] = {" % (ctype, name, len(vals))]
        for k in range(0, len(vals), 16):
            lines.append("\t" + ", ".join(vals[k:k + 16]) + ",")
        lines.append("};")
        self.nested_decls += lines
        return name, kind

    def in_order_texts(self, nodes, texts, ct):
        """the C texts of AS3 expressions that C would evaluate in any order (the items of LIST(...) /
        Dict_of(...) / AS3_CAT(...)): when a later one has an effect, the ones up to it go into temporaries
        first, as call_args does with arguments. [n(), n()] and {a: n(), b: n()} came out reversed with MSVC
        (audit, T_AuditLang). The temporaries ride in the enclosing seq frame (with_seq), else before the
        statement."""
        last = max([j for j, x in enumerate(nodes) if self.has_effects(x)], default=-1)
        out = []
        for j, (x, t) in enumerate(zip(nodes, texts)):
            if j <= last and j < len(nodes) - 1 and x.kind not in ("Num", "Str", "Undefined", "Null", "True", "False"):
                tmp = self.new_tmp(ct)
                if self.seq_stack:
                    self.seq_stack[-1].append("%s = %s" % (tmp, t))
                else:
                    self.pre.append("%s = %s;" % (tmp, t))
                t = tmp
            out.append(t)
        return out

    def common(self, a, b):
        act, bct = a.ct or self.ctype(a.t), b.ct or self.ctype(b.t)
        if act == bct:
            return a.t, act
        # null with a number or a Boolean: an untyped value (code scan KS-16: `c ? null : 5` gave 0)
        if a.c == "NULL":
            return (b.t, bct) if bct not in NUM_CT and bct != "bool" else ("*", "Any")
        if b.c == "NULL":
            return (a.t, act) if act not in NUM_CT and act != "bool" else ("*", "Any")
        if act in NUM_CT and bct in NUM_CT:
            return "Number", "Number"
        if self.is_ptr(act) and self.is_ptr(bct) and act != "Any" and bct != "Any":
            for ci in self.w.chain(a.t):
                if self.w.is_subclass(b.t, ci.name):
                    return ci.name, ci.name + " *"
            return "*ptr", "void *"
        return "*", "Any"

    @staticmethod
    def has_effects(node):
        """can evaluating this expression change something (a call, ++, an assignment, new)?"""
        return any(n.kind in ("Call", "New", "Assign", "Postfix") or (n.kind == "Unary" and n.op in ("++", "--", "delete"))
                   for n in walk_nodes(node, skip=("FunctionExpr",)))

    def stable_target(self, target):
        """-> (target node whose object/index are temporaries, [C assignments to do first])"""
        parts = []
        if target.kind == "Index":
            parts = [("object", target.object), ("index", target.index)]
        elif target.kind == "Member":
            parts = [("object", target.object)]
        if not any(self.has_effects(p) for _, p in parts):
            return target, []
        setup = []
        fields = dict(target.__dict__)
        for key, part in parts:
            e = self.expr(part)
            ct = e.ct or self.ctype(e.t)
            if ct in VALUE_STRUCTS:
                return target, []  # a struct value cannot be copied into a temporary and written back
            tmp = self.new_tmp(ct)
            name = "$" + tmp
            self.scopes[-1][name] = (e.t, tmp)
            setup.append("%s = %s" % (tmp, e.c))
            fields[key] = Node("Name", part.line, name=name)
        kind = fields.pop("kind")
        line = fields.pop("line")
        return Node(kind, line, **fields), setup

    def incdec(self, target, op, prefix, node):
        stable, setup = self.stable_target(target)
        if setup:
            inner = self.incdec(stable, op, prefix, node)
            return E("(%s, %s)" % (", ".join(setup), inner.c), inner.t, inner.ct)
        t = self.expr(target)
        if self.simple_lvalue(target, t) and not self.is_shown_field(target):
            if (t.ct or self.ctype(t.t)) in NUM_CT:
                return E(("%s%s" if prefix else "%s%s") % ((op, t.c) if prefix else (t.c, op)), t.t, t.ct)
        # setter / dynamic target: x = Number(x) + 1. ++ and -- turn the old value into a Number first,
        # so a String "5" gives 6, not the "51" of x += 1 (SWFRecomp-CC avm2_typed_value_ops)
        one = Node("Num", node.line, text="1")
        value = Node("Binary", node.line, op="+" if op == "++" else "-",
                     a=Node("Unary", node.line, op="+", value=target), b=one)
        assign = self.x_Assign(Node("Assign", node.line, op="=", target=target, value=value,
                                    unused=not prefix or self.value_unused(node)))
        if prefix:
            return assign
        # a postfix expression is the OLD value, as a number (SharedObject.decode: s.charAt(at[0]++))
        old = self.new_tmp("Number")
        return E("(%s = %s, %s, %s)" % (old, self.conv(t, "Number", "Number"), assign.c, old), "Number", "Number")

    def value_unused(self, node):
        """is the value of this expression not used: a statement (s_Expr), or an assignment made of one (x_Assign's
        a op= b, incdec)"""
        return node is getattr(self, "stmt_expr", None) or getattr(node, "unused", False)

    @staticmethod
    def constant_text(c):
        """a C constant: evaluating it twice costs nothing and gives the same value"""
        return re.fullmatch(r'\(?-?(\d+(\.\d*)?([eE][-+]?\d+)?|\.\d+([eE][-+]?\d+)?|0[xX][0-9a-fA-F]+)[uU]?\)?|"(?:[^"\\]|\\.)*"|NULL|true|false|ANY_UNDEF|ANY_NULL',
                            c.strip()) is not None

    def simple_lvalue(self, node, e):
        """is e.c something C can assign to?"""
        c = e.c
        return not c.endswith(")") or c.startswith("(*")

    def inst(self, v):
        """the operand of `is` / `as` as a pointer to an object with a class (as3rt.h any_to_inst), else NULL"""
        if getattr(v, "kind", None) in ("method", "super_method"):
            # `new C().m is Function`: the method as a value (two C values, `obj, (void *)C_m`, until then)
            v = self.closure(v)
        if (v.ct or self.ctype(v.t)) == "Any":
            return "any_to_inst(%s)" % v.c
        return self.conv(v, "*ptr", "void *")

    @staticmethod
    def mixed_sign(act, bct):
        """one side uint32_t, the other a signed integer: C would turn the signed one into unsigned
        (uint(4294967295) > -1 was false); AS3 compares the values"""
        signed = ("int32_t", "int", "int16_t", "int64_t")
        return (act == "uint32_t" and bct in signed) or (bct == "uint32_t" and act in signed)

    def num(self, e):
        ct = e.ct or self.ctype(e.t)
        if ct in NUM_CT:
            return e.c
        if e.c == "NULL":
            return "0"
        return self.conv(e, "Number", "Number")

    def cat_parts(self, n):
        """flatten a + b + c of strings (iteratively along the left spine)"""
        spine = []
        cur = n
        while cur.kind == "Binary" and cur.op == "+":
            a, b = self.expr(cur.a), self.expr(cur.b)
            act, bct = a.ct or self.ctype(a.t), b.ct or self.ctype(b.t)
            if act != "const char *" and bct != "const char *":
                spine.append(("leaf", self.text(self.expr(cur))))
                cur = None
                break
            chain = cur.a.kind == "Binary" and cur.a.op == "+" and act == "const char *" and id(cur.a) not in self.no_flatten
            right = self.text(b)
            if bct == "const char *" and act in NUM_CT and not right.startswith('"'):
                right = "as3_str_or_empty(%s)" % right
            if not chain and act == "const char *" and bct == "Any" and not self.text(a).startswith('"'):
                spine.append(("leaf", "as3_str_add_any(%s, %s)" % (self.text(a), b.c)))
                cur = None
                break
            if not chain and act == "const char *" and bct == "bool" and not self.text(a).startswith('"'):
                spine.append(("leaf", "as3_str_add_any(%s, any_bool(%s))" % (self.text(a), b.c)))
                cur = None
                break
            if bct == "const char *" and act == "bool" and not right.startswith('"'):
                spine.append(("leaf", "as3_any_add_str(any_bool(%s), %s)" % (a.c, right)))
                cur = None
                break
            if bct == "const char *" and act == "Any" and not right.startswith('"'):
                spine.append(("leaf", "as3_any_add_str(%s, %s)" % (a.c, right)))
                cur = None
                break
            spine.append(("right", right))
            if chain:
                cur = cur.a
            else:
                left = self.text(a)
                if act == "const char *" and bct in NUM_CT and not left.startswith('"'):
                    left = "as3_str_or_empty(%s)" % left
                spine.append(("leaf", left))
                cur = None
                break
        if cur is not None:
            spine.append(("leaf", self.text(self.expr(cur))))
        parts = []
        for _, text in reversed(spine):
            parts.append(text)
        return parts

    def new_tmp(self, ct):
        self.tmp += 1
        name = "_t%d" % self.tmp
        self.hoisted.append("%s %s;" % (ct, name) if not ct.endswith("*") else "%s%s;" % (ct, name))
        return name

    # ---- member / index
    def note_computed_member(self, obj, idx):
        """`obj[name]` on an object of a known class: every field of that class (and of the
        classes it extends) must be in the reflection table, the name is only known at run time"""
        ict = idx.ct or self.ctype(idx.t)
        if ict in NUM_CT:
            return
        ci = self.w.classes.get(obj.t)
        while ci is not None and not ci.builtin:
            self.reflect_all.add(ci.name)
            ci = self.w.classes.get(ci.extends) if ci.extends else None

    def ffdec_flag_ternary(self, n):
        """FFDec writes `frame = (this.list = flag) ? 0 : 2` (AVM2: getlocal flag; dup; setlocal; initproperty
        list; getlocal; iffalse ...) without the parentheses: `frame = this.list = flag ? 0 : 2`, which in AS3
        stores Boolean(0 or 2) in list. Fear Less!'s MenuBtn.Set (checked against the SWF's bytecode with
        kingdom-3ds tools/abc_dump.py): the tutorial switched itself off at the first start and the option
        buttons showed the wrong frames (2026-11-21). Read that shape as the bytecode means it: a Boolean
        target in the middle, a number target outside, two number literals."""
        v = n.value
        if self.cls is None or not getattr(self.cls.file, "decompiled", False):
            return None  # in a hand-written source the shape means what AS3 says (LSCAN-01)
        if n.op != "=" or v is None or v.kind != "Assign" or v.op != "=" or v.value is None or v.value.kind != "Cond":
            return None
        c = v.value
        if c.a.kind != "Num" or c.b.kind != "Num":
            return None
        inner, outer = self.expr(v.target), self.expr(n.target)
        if inner.t != "Boolean" or outer.t == "Boolean" or (outer.ct or self.ctype(outer.t)) not in NUM_CT:
            return None
        cond = Node("Assign", v.line, op="=", target=v.target, value=c.cond)
        return Node("Assign", n.line, op="=", target=n.target, value=Node("Cond", c.line, cond=cond, a=c.a, b=c.b))

    @staticmethod
    def wb_assign(target_c, ct, value_c, into_block, obj_c=None):
        """Stores into object and closure fields with the incremental write barrier.
        into_block: the target is in collector memory (an object field, a closure's environment, a list
        item), not a local variable or a global. The caller decides from what the target IS, not from
        the text of the C it wrote (a store written another way used to miss the barrier, 2026-12-07).
        obj_c: the object whose field it is, when that is an instance of a translated class (made by its _new, so
        a block of the collector with its header in front) named without side effects (it is evaluated twice):
        AS3_STORE_FIELD reads whether it is young from that header instead of finding the block (as3.h).
        Probe builds also record the destination field for pointer and Any stores."""
        if into_block:
            if ct == "Any":
                return "AS3_STORE_WB_ANY(%s, %s)" % (target_c, value_c)
            if ct.endswith("*") and ct not in ("int32_t *", "uint32_t *", "Number *", "const int32_t *"):
                if obj_c is not None:
                    return "AS3_STORE_FIELD(%s, %s, %s, %s)" % (ct, obj_c, target_c, value_c)
                return "AS3_STORE_WB(%s, %s, %s)" % (ct, target_c, value_c)
        return "%s = %s" % (target_c, value_c)

    # the numbers of a DisplayObject that place it (and visible: a button measures its state only when it is seen); a Graphics counts its
    # changes itself
    PLACE = {"x", "y", "scaleX", "scaleY", "visible", "_rotation", "_rotCos", "_rotSin", "_skew", "_ma", "_mb", "_mc", "_md", "_parent"}
    OF_CONTENT = ("contentBox", "contentRect", "addBounds")

    def content_fields(self, owner):
        """the fields of a display class of the library that its content's box is made of: those that its own contentBox, contentRect or
        addBounds read, also through its other functions"""
        kept = self.__dict__.setdefault("_content_fields", {})
        if owner.name not in kept:
            seen, todo, fields = set(), list(self.OF_CONTENT), set()
            while todo:
                name = todo.pop()
                m = owner.members.get(name)
                if m is None or name in seen:
                    continue
                seen.add(name)
                if m.kind == "field":
                    fields.add(name)
                elif m.node is not None:
                    todo += [x.name for x in walk_nodes(m.node.body) if x.kind in ("Name", "Member")]
            kept[owner.name] = fields
        return kept[owner.name]

    def shown_kind(self, target):
        """what a store into the target changes of a display object of the library: "place" (x, scaleX..), "content" (its picture, its size,
        its drawing), or None: nothing that its bounds are made of. Such a store is noted (shown_store)"""
        if target.kind == "Name":
            if self.cls is None or self.lookup_local(target.name) is not None:
                return None
            m = self.w.find(self.cls.name, target.name)
        elif target.kind == "Member" and target.object.kind != "Super":
            m = self.w.find(self.expr(target.object).t, target.name)
        else:
            return None
        if m is None or m.kind != "field" or m.static or not getattr(m.owner, "lib", False):
            return None
        name = m.owner.name
        if name == "Graphics":
            return "content" if target.name == "_version" else None
        if name == "DisplayObject":
            return "place" if target.name in self.PLACE else None
        # (a container notes the changes of its list itself: DisplayObjectContainer, GraphicsRaster.shownChildren)
        if name == "DisplayObjectContainer" or not any(ci.name == "DisplayObject" for ci in self.w.chain(name)):
            return None
        return "content" if target.name in self.content_fields(m.owner) else None

    def is_shown_field(self, target):
        return self.shown_kind(target) is not None

    SHOWN_STORE = {"Number": "num", "int32_t": "int", "uint32_t": "uint", "bool": "bool"}

    def shown_store(self, target, target_c, ct, value_c, store):
        """a store into such a field, with as3rt.h as3_displayStamp counted: hitTestObject measures again after it
        (T_HitBoxKept)"""
        owner = self.cls.name if target.kind == "Name" else self.expr(target.object).t
        field = re.search(r"->([A-Za-z_][A-Za-z_0-9]*)$", target_c)
        content = self.shown_kind(target) == "content"
        if ct in self.SHOWN_STORE and field and owner in self.w.classes:
            return "as3_shown_%s(&%s, offsetof(%s, %s)%s, %s)" % (
                self.SHOWN_STORE[ct], target_c, self.ctype(owner).rstrip(" *"), field.group(1), " - 1" if content else "", value_c)
        if field and self.FIELD_OBJECT.match(target_c):
            obj = target_c[:field.start()]
            obj = "AS3_SHOWN_IN(%s)" % obj if content else obj
            if ct == "Any":
                return "as3_shown_any(%s, %s)" % (obj, store)
            if ct.endswith("*"):
                return "(%s)as3_shown_ptr(%s, %s)" % (ct, obj, store)
        return "(as3_shown(NULL), %s)" % store

    # the object of a field store, as2c's own C for it: self, a local, or AS3_NN(T *, local) (no side effects)
    FIELD_OBJECT = re.compile(r"^(self|[A-Za-z_][A-Za-z_0-9]*|AS3_NN\([A-Za-z_][A-Za-z_0-9]* \*, [A-Za-z_][A-Za-z_0-9]*\))->[A-Za-z_][A-Za-z_0-9]*$")

    def field_object(self, target_c, class_name):
        """obj_c for wb_assign: the object of target_c (obj->field) when it is an instance of the translated class
        class_name (not the engine's, not a built-in) and named without side effects; else None"""
        ci = self.w.classes.get(class_name) if class_name else None
        if ci is None or ci.builtin or ci.engine or getattr(ci, "interface", False):
            return None
        m = self.FIELD_OBJECT.match(target_c)
        return m.group(1) if m else None

    def in_block(self, target):
        """is the store's destination in collector memory? A local variable and a global are not (the
        collector scans the stack and the globals); an object field, a closure's environment field and
        a list item are. A bare name is read as name() reads it: a local, a closure's environment, an
        instance field of this class (self->x) or a static (a global, the class object)"""
        if target.kind == "Name":
            loc = self.lookup_local(target.name)
            if loc is not None:
                return loc[1] in self.env_cnames  # a function's environment (own or an outer one): a block
            if self.cls is None or self.fn_static:
                return False  # a static function's scope is the class object (a global)
            if self.array_member(self.cls.name, target.name) and self.w.find("Array", target.name) is not None:
                return True  # this.x of a class extending Array (name() makes it a Member of this)
            m = self.w.find(self.cls.name, target.name)
            if m is None and (target.name + "=") in [k for ci in self.w.chain(self.cls.name) for k in ci.members]:
                m = self.w.find(self.cls.name, target.name + "=")
            return m is not None and not m.static and m.kind in ("field", "get", "set")  # self->x
        if target.kind == "Member":
            return self.expr(target.object).kind != "class"  # a static member is a global
        return target.kind == "Index"  # its items (most are handled before; LIST_PUT has its own barrier)

    def find_setter(self, target):
        """-> (object C text, Member) when the target is a property with a setter"""
        w = self.w
        if target.kind == "Name":
            if self.lookup_local(target.name) is not None:
                return None
            m = w.find(self.cls.name, target.name + "=")
            f = w.find(self.cls.name, target.name)
            if m is not None and (f is None or f.kind != "field"):
                return ("(%s *)self" % m.owner.name, m)
            if f is not None and f.kind == "field" and f.owner.engine and not f.static and not f.owner.builtin:
                if w.cfield(f.owner.name, f.name) is None and ("%s_set_%s" % (f.owner.name, f.name)) in w.cprotos:
                    return ("(%s *)self" % f.owner.name, self.fake_setter(f))
            return None
        if target.kind == "Member":
            if target.object.kind == "Super":
                # super.v = x: the parent's setter itself (not the virtual one)
                m = w.find(self.cls.extends, target.name + "=") if self.cls.extends else None
                return ("(%s *)self" % m.owner.name, m) if m is not None and m.kind == "set" else None
            obj = self.expr(target.object)
            if obj.kind == "class":
                m = w.find_static(obj.t, target.name + "=")
                return ("", m) if m is not None and m.static else None
            oct_ = obj.ct or self.ctype(obj.t)
            t = obj.t if obj.t in w.classes else (oct_[:-2] if oct_.endswith(" *") else None)
            if t is None or t not in w.classes or oct_ == "Any":
                return None
            m = w.find(t, target.name + "=")
            f = w.find(t, target.name)
            if m is not None and (f is None or f.kind != "field"):
                return (self.conv(obj, m.owner.name), m)
            if f is not None and f.kind == "field" and f.owner.engine and not f.static and not f.owner.builtin:
                if w.cfield(f.owner.name, f.name) is None and ("%s_set_%s" % (f.owner.name, f.name)) in w.cprotos:
                    return (self.conv(obj, f.owner.name), self.fake_setter(f))
        return None

    @staticmethod
    def fake_setter(f):
        from model import Member
        return Member(f.owner, f.name + "=", "set", f.type)

    # ---- calls
    def in_order(self, nodes):
        """nodes that a rewritten call uses in another order (applyFilter -> filter.applyTo): when any has an
        effect, each is evaluated into a temporary now, left to right (in the call's ordered frame), and
        stands for it as a CText node"""
        if not self.seq_stack or not any(self.has_effects(x) for x in nodes):
            return list(nodes)
        out = []
        for x in nodes:
            if x.kind in ("Num", "Str", "Undefined", "Null", "True", "False", "This", "CText"):
                out.append(x)
                continue
            e = self.expr(x)
            ct = e.ct or self.ctype(e.t)
            tmp = self.new_tmp(ct)
            self.seq_stack[-1].append("%s = %s" % (tmp, e.c))
            out.append(Node("CText", x.line, c=tmp, t=e.t, ct=ct))
        return out

    @staticmethod
    def with_fields(n, **fields):
        """a copy of node n with these fields replaced"""
        import copy
        m = copy.copy(n)
        for k, v in fields.items():
            setattr(m, k, v)
        return m

    def ordered(self, n, names, fn):
        """AS3 evaluates the operands `names` of n left to right; C passes them in any order (MSVC and the
        3DS's GCC differ: audit LSCAN-05/09, 2026-11-25). When one of them has an effect, each goes into a
        temporary first, in source order, and fn gets n with those temporaries; else None (fn not needed)"""
        nodes = [getattr(n, k) for k in names]
        if sum(1 for x in nodes if x is not None and x.kind not in self.LITERALS) < 2 or \
                not any(x is not None and self.has_effects(x) for x in nodes):
            return None

        def go(n):
            got = self.in_order([x for x in nodes if x is not None])
            it = iter(got)
            return fn(self.with_fields(n, **{k: (next(it) if x is not None else None) for k, x in zip(names, nodes)}))
        return self.with_seq(go, n)

    def with_seq(self, fn, n):
        """fn(n) with a frame for the ordered call arguments (call_args): (t1 = a, t2 = b, call)"""
        self.seq_stack.append([])
        try:
            e = fn(n)
        finally:
            seq = self.seq_stack.pop()
        if not seq:
            return e
        if e is None or e.kind is not None:
            # a value that is not plain C text (a method reference, a setter...): before the statement
            self.pre += [x + ";" for x in seq]
            return e
        return E("(%s, %s)" % (", ".join(seq), e.c), e.t, e.ct)

    def new_embed(self, m, n):
        mime = m.embed[1]
        ref = "%s_%s" % (m.owner.name, m.name)
        if mime and "octet" in mime:
            return E("Embed_bytes(%s)" % ref, "ByteArray")
        return E("Embed_object(%s)" % ref, "*", "Any")

    def new_class(self, name, n):
        w = self.w
        if name == "Array":
            if len(n.args) == 1:
                # new Array(3) has 3 empty places, new Array("text") has ONE item "text"
                a = self.expr(n.args[0])
                act = a.ct or self.ctype(a.t)
                if act in NUM_CT:
                    # -1 or 1.5 is RangeError #1005 (audit LSCAN-12): the Number, checked at run time
                    return E("List_newLength(%s)" % self.conv(a, "Number", "Number"), "Array")
                if act == "Any":
                    return E("List_new1(%s)" % a.c, "Array")  # decided at run time
                return self.x_Array(Node("Array", n.line, items=n.args))
            if not n.args:
                return E("List_new()", "Array")
            return self.x_Array(Node("Array", n.line, items=n.args))
        if name.startswith("Vector."):
            vt = name if name.startswith("Vector.<") else None
            if n.args and vt is not None:
                # new Vector.<T>(length, fixed): a Vector (As3List.vector: bounds, fixed length)
                elem = self.vector_elem(vt)
                fixed = self.conv(self.expr(n.args[1]), "Boolean", "bool") if len(n.args) > 1 else "false"
                fn = "List_filledInts" if elem == "int" else ("List_filledUints" if elem == "uint" else "List_filled")
                return E("Vector_make(%s(%s, %s), %s)" % (fn, self.conv(self.expr(n.args[0]), "int", "int32_t"),
                         self.elem_default(elem), fixed), vt, "As3List *")
            if vt is not None:
                elem = self.vector_elem(vt)
                if elem == "Number":
                    return E("Vector_make(List_newNums(), false)", vt, "As3List *")
                if elem == "int":
                    return E("Vector_make(List_newInts(), false)", vt, "As3List *")
                if elem == "uint":
                    return E("Vector_make(List_newUints(), false)", vt, "As3List *")
                return E("Vector_make(List_new(), false)", vt, "As3List *")
            return E("List_new()", "Array", "As3List *")
        if name == "Object":
            return E("any_obj(Dict_new())", "Object", "Any")
        if name == "Dictionary":
            if n.args:
                # new Dictionary(weakKeys): the argument is evaluated, and weak keys are kept weakly (LSCAN-08)
                return E("Dict_newWeak(%s)" % self.conv(self.expr(n.args[0]), "Boolean", "bool"), "Dictionary")
            return E("Dict_new()", "Dictionary")
        if name == "XML":
            if not n.args:
                return E('Xml_parse("")', "XML")
            e = self.expr(n.args[0])
            if e.t == "String":
                return E("Xml_parseStrict(%s)" % self.text(e), "XML")
            # an XML / XMLList argument is copied, not turned into its text (as3rt.c Xml_new, T_XmlNew)
            return E("Xml_new(%s)" % self.conv(e, "*", "Any"), "XML")
        if name == "XMLList":
            # new XMLList(v): a copy of an XMLList, an XML in a list, a text read (as3xml.c XmlList_new; there was no constructor)
            if not n.args:
                return E("List_new()", "XMLList", "As3List *")
            e = self.expr(n.args[0])
            if e.t == "String":
                return E("XmlList_parse(%s)" % self.text(e), "XMLList", "As3List *")
            return E("XmlList_new(%s, true)" % self.conv(e, "*", "Any"), "XMLList", "As3List *")
        if name == "String":
            return E(self.text(self.expr(n.args[0])) if n.args else '""', "String")
        if name == "Function":
            # new Function(): an empty function (as3rt.c as3_new_function); the arguments are evaluated first
            side = ["(void)%s" % self.expr(x).c for x in n.args]
            return E("(%s)" % ", ".join(side + ["as3_new_function(%d)" % len(n.args)]), "Function", "Any")
        ci = w.classes.get(name)
        if ci is None and name == "Namespace":
            # a Namespace is its URI here (NAMESPACES, as3rt.h Xml_namespace): new Namespace(uri), new Namespace(prefix, uri);
            # a QName gives its uri. ADAPTATION: the prefix is evaluated and dropped
            uri = self.expr(n.args[-1]) if n.args else E('""', "String")
            if uri.t == "QName":
                c = "(%s)->uri" % self.conv(uri, "QName", "QName *")
            else:
                c = self.text(uri)
            for x in reversed(n.args[:-1]):
                c = "((void)%s, %s)" % (self.expr(x).c, c)
            return E("any_str(%s)" % c, "*", "Any")
        if ci is None:
            if self.undefined_class_name(name):
                return E(self.undefined_name(n, name), "*", "Any")
            return E(self.todo(n, "new %s: unknown class" % name), "*", "Any")
        ctor = w.find(name, "$ctor") if "$ctor" in ci.members else None
        cname = "%s_alloc" % name if name in VALUE_STRUCTS else "%s_new" % (name if ci.builtin else name)
        if name in ("Matrix", "ColorTransform"):
            # new Matrix(a=1, b=0, c=0, d=1, tx=0, ty=0), new ColorTransform(1, 1, 1, 1, 0, 0, 0, 0): the
            # defaults of the Flash constructors (the C Matrix_new() takes no arguments)
            dflt = {"Matrix": ["1", "0", "0", "1", "0", "0"], "ColorTransform": ["1", "1", "1", "1", "0", "0", "0", "0"]}[name]
            vals = [self.conv(self.expr(x), "Number", "Number") for x in n.args[:len(dflt)]] + dflt[len(n.args):]
            return E("as3_copy((%s[]){{%s}}, sizeof(%s))" % (name, ", ".join(vals), name), name, name + " *")
        if name == "ByteArray":
            return E("As3Bytes_new()", "ByteArray")
        params = ctor.params if ctor is not None else []
        if not ci.builtin and not ci.engine and len(n.args) < self.required_args(params):
            return self.arg_count_error(n, params, n.args, name)
        if name in VALUE_STRUCTS and cname not in w.cprotos and (name + "_new") in w.cprotos:
            args = self.call_args(n.args, params, w.cprotos.get(name + "_new"), False, n, name + "_new", engine=True)
            return E("as3_copy((%s[]){%s_new(%s)}, sizeof(%s))" % (name, name, ", ".join(args), name), name, name + " *")
        argc = self.ctor_reads_arguments(ci, ctor)
        args = self.call_args(n.args, params, w.cprotos.get(cname), False, n, cname, engine=ci.engine, order_all=argc)
        e = E("%s(%s)" % (cname, ", ".join(args)), name, self.ctype(name))
        return self.argc_set(e, len(n.args)) if argc else e

    def ctor_reads_arguments(self, ci, ctor):
        """a translated constructor that reads `arguments`: new and super() set as3_argc as a method call
        does, or arguments.length counted the defaults too (audit AUD-004, T_AuditInit)"""
        node = getattr(ctor, "node", None) if ctor is not None else None
        body = getattr(node, "body", None) if node is not None else None
        return not ci.builtin and not ci.engine and body is not None and self.uses_own(body, "Name", "arguments")

    def has_dyn_slot(self, ci):
        """the class or one of its translated parents is declared `dynamic`: its objects have the _dyn
        dictionary (AS3: only a class declared dynamic takes new properties; the slot is inherited)"""
        seen = set()
        while ci is not None and ci.name not in seen and not ci.engine:
            seen.add(ci.name)
            if ci.node is not None and "dynamic" in (getattr(ci.node, "mods", None) or ()):
                return True
            ci = self.w.classes.get(ci.extends) if ci.extends else None
        return False

    def is_array_sub(self, t, base="Array"):
        """a class of the program that extends Array (Flixel 1.x FlxArray) or ByteArray (a SWF's binary
        asset, ByteArrayAsset): its objects are As3Lists / As3Bytes"""
        seen = set()
        while t and t in self.w.classes and t not in seen:
            seen.add(t)
            ci = self.w.classes[t]
            if ci.builtin:
                return False
            if ci.extends == base:
                return True
            t = ci.extends
        return False

    def listify(self, e):
        """an object of an Array / ByteArray subclass used as one (index, length, push, readInt...)"""
        if e.t and self.is_array_sub(e.t):
            return E("((As3List *)%s)" % self.paren(e.c), "Array", "As3List *")
        if e.t and self.is_array_sub(e.t, "ByteArray"):
            return E("((As3Bytes *)%s)" % self.paren(e.c), "ByteArray", "As3Bytes *")
        return e

    def array_member(self, t, name):
        """does `name` on an object of class t mean the Array's own member (not one the class declares)?"""
        if not (self.is_array_sub(t) or self.is_array_sub(t, "ByteArray")):
            return False
        m = self.w.find(t, name) or self.w.find(t, name + "=")
        return m is None or m.owner.builtin

    def is_lib_subclass(self, t, base):
        """t is base or a translated class below it (not an engine struct)"""
        seen = set()
        while t and t in self.w.classes and t not in seen:
            seen.add(t)
            ci = self.w.classes[t]
            if ci.engine or ci.builtin:
                return False
            if t == base:
                return True
            t = ci.extends
        return False

    def is_display(self, t):
        """a class of the AS3 library's display list (DisplayObject and below), not an engine struct"""
        seen = set()
        while t and t in self.w.classes and t not in seen:
            seen.add(t)
            ci = self.w.classes[t]
            if ci.engine:
                return False
            if t == "DisplayObject":
                return True
            t = ci.extends
        return False

    def is_unknown_drawable(self, t):
        """the source of a BitmapData.draw that can be a display object or a bitmap (untyped: seen when it runs)"""
        return t in ("*", "Object", "IBitmapDrawable") and self.is_display("DisplayObject")

    def draw_display(self, n, unknown=False):
        """bitmapData.draw(displayObject, matrix, colorTransform, ...) -> displayObject.drawOnto(bitmapData,
        hasMatrix, matrix, hasColorTransform, colorTransform): the library draws its display objects
        (TextField, Sprite...); the engine's BitmapData_draw takes only a BitmapData"""
        line = n.line
        # the bitmap, then the arguments, in AS3's order (the rewrite made the source the receiver and C
        # evaluated it first: audit GFX-04, 2026-11-25)
        parts = self.in_order([n.callee.object] + list(n.args))
        target, args = parts[0], parts[1:]
        def given(i):
            return i < len(args) and args[i].kind not in ("Null", "Undefined")
        def dflt(cls):
            return Node("New", line, type=Node("Name", line, name=cls), args=[])
        new_args = [target,
                    Node("True" if given(1) else "False", line), args[1] if given(1) else dflt("Matrix"),
                    Node("True" if given(2) else "False", line), args[2] if given(2) else dflt("ColorTransform")]
        # blendMode, clipRect, smoothing: passed on (they were dropped, and not evaluated: GFX-03)
        for i in (3, 4, 5):
            if i < len(args):
                new_args.append(args[i])
        if unknown:
            # DisplayObject.drawSource(target, source, ...)
            fn = Node("Member", line, object=Node("Name", line, name="DisplayObject", full=True), name="drawSource")
            return self.x_Call(Node("Call", line, callee=fn, args=[target, args[0]] + new_args[1:]))
        call = Node("Call", line, callee=Node("Member", line, object=args[0], name="drawOnto"), args=new_args)
        return self.x_Call(call)

    def comments_before(self, line, ind):
        out = []
        cs = self.comments
        while self.cpos < len(cs) and cs[self.cpos][0] < line:
            out.extend(self.comment_lines(cs[self.cpos][1], ind))
            self.cpos += 1
        return out

    @staticmethod
    def comment_lines(text, ind):
        if text.startswith("//"):
            body = text[2:].strip().replace("*/", "* /")
            return ["%s/* %s */" % (ind, body)] if body else []
        body = text.replace("\r", "")
        lines = [l.strip() for l in body.split("\n")]
        return [ind + (l if i == 0 else " " + l) for i, l in enumerate(lines)]

    def block_lines(self, n, ind):
        """statements of a Block or a single statement, without the braces"""
        body = n.body if n.kind == "Block" else [n]
        out = []
        tracing = getattr(self, "tracing", False) and ind == "\t"
        for s in body:
            if tracing:
                # as2c --trace: a log line before each statement of the function's top level
                out.append('%sif (As3_stepHook) As3_stepHook("%s line %d");' % (ind, self.cls.file.rel, s.line))
            out.extend(self.stmt(s, ind))
        if n.kind == "Block":
            out.extend(self.comments_before(n.end_line, ind))
        return out

    def type_null_locals(self, node):
        """`var x:* = null as T`: how a decompiler writes a local whose type (T) the bytecode knows (a Haxe
        program's locals are typed, their first value is a null of that type). With T a class of the game and
        every value given to it one that can be a T, the variable is a T: its members are read as fields,
        not looked up by name (LevelUp's MOD player, 60 look-ups for each sound sample: two frames of more
        than 6 s on the 3DS, 2026-12-04; T_NullAsLocal)"""
        found, other = {}, set()

        def can_be(v):
            """an expression that can be an object of the class (not a number, a text, a sum, another class's new)"""
            return v.kind in ("Index", "Member", "Call", "Name", "Null", "This")

        def walk(n, own):
            if isinstance(n, Node):
                if n.kind in ("FunctionExpr", "LocalFunction", "Function"):
                    own = False
                if n.kind == "VarDecl":
                    for name, typ, init in n.decls:
                        if own and typ == "*" and init is not None and init.kind == "TypeOp" and init.op == "as" \
                                and init.value.kind == "Null" and init.type.kind == "Name" and name not in found:
                            found[name] = init.type.name
                        elif not (init is None and typ == "*" and own):
                            other.add(name)
                if n.kind == "Assign" and n.target.kind == "Name":
                    v = n.value
                    while v.kind == "Assign" and v.op == "=":  # a = b = value
                        v = v.value
                    same = v.kind == "New" and getattr(v.type, "kind", "") == "Name" and v.type.name == found.get(n.target.name)
                    if n.op != "=" or not (can_be(v) or same):
                        other.add(n.target.name)
                if n.kind in ("Postfix", "Unary") and getattr(n, "op", "") in ("++", "--", "delete"):
                    v = getattr(n, "value", None)
                    if v is not None and v.kind == "Name":
                        other.add(v.name)
                if n.kind == "ForIn" and n.target is not None and n.target.kind == "Name":
                    other.add(n.target.name)
                for v in n.__dict__.values():
                    walk(v, own)
            elif isinstance(n, (list, tuple)):
                for v in n:
                    walk(v, own)
        walk(node, True)
        types = {}
        for name, t in found.items():
            ci = self.w.classes.get(t)
            if name not in other and ci is not None and not ci.builtin and not ci.engine and not ci.interface:
                types[name] = t
        if not types:
            return

        def retype(n):
            if isinstance(n, Node):
                if n.kind in ("FunctionExpr", "LocalFunction", "Function"):
                    return
                if n.kind == "VarDecl":
                    n.decls = [(name, types.get(name, typ), init) for name, typ, init in n.decls]
                for v in n.__dict__.values():
                    retype(v)
            elif isinstance(n, (list, tuple)):
                for v in n:
                    retype(v)
        retype(node)

    NUMBER_CALLS = ("int", "uint", "Number", "parseInt", "parseFloat")

    def type_value_locals(self, node):
        """Untyped locals whose type their values show (T_ValueLocals):
        `var x:* = 0` with a number in every later value is a Number: its sums are plain C, not Any values;
        `var t:* = wave` with no other value, used only as `t[i]` (FFDec's copies of the operand stack), has the
        type of the value when that is a ByteArray, an Array or a Vector (s_VarDecl): `t[i] = v` is a store, not a
        look-up (two of them for each sound sample of LevelUp's MOD player, 2026-12-04).
        Only a variable that is never read before its declaration ran (it is undefined there, a Number NaN) and
        that no inner function uses."""
        FN = ("FunctionExpr", "LocalFunction", "Function")
        decls, values, mentions, bad, indexed, first = {}, {}, {}, set(), {}, {}

        def see(name, place):
            mentions.setdefault(name, []).append(place)

        def walk(n, place, inner):
            """place: the statement lists around the node, each with the number of its statement"""
            if isinstance(n, (list, tuple)):
                for v in n:
                    walk(v, place, inner)
                return
            if not isinstance(n, Node):
                return
            if n.kind in FN:
                inner = True
            if n.kind == "Name":
                see(n.name, place)
                if inner:
                    bad.add(n.name)
            elif n.kind == "VarDecl":
                for name, typ, init in n.decls:
                    if inner:
                        bad.add(name)
                        walk(init, place, inner)
                        continue
                    walk(init, place, inner)  # `var x = x`: read before it has a value
                    if name not in first:
                        first[name] = (place, init is not None and not mentions.get(name))
                    see(name, place)
                    decls.setdefault(name, []).append((n, typ, init))
                    if init is not None:
                        values.setdefault(name, []).append(init)
                return
            elif n.kind == "Assign" and n.target.kind == "Name":
                values.setdefault(n.target.name, []).append(n)
            elif n.kind == "Index" and n.object.kind == "Name":
                indexed[n.object.name] = indexed.get(n.object.name, 0) + 1
            elif n.kind == "Unary" and n.op == "delete" and n.value.kind == "Name":
                bad.add(n.value.name)
            elif n.kind in ("Unary", "Postfix") and n.op in ("++", "--") and n.value.kind == "Name":
                values.setdefault(n.value.name, []).append(n)
            elif n.kind == "ForIn":
                for name in [n.target.name] if n.target is not None and n.target.kind == "Name" else \
                        [d[0] for d in n.decl.decls] if n.decl is not None else []:
                    bad.add(name)
            elif n.kind == "Try":
                for c in n.catches:
                    bad.update(x for x in (c if isinstance(c, (list, tuple)) else c.__dict__.values()) if isinstance(x, str))
            for v in n.__dict__.values():
                if n.kind == "Block" and isinstance(v, list):
                    in_list(v, place, inner)
                elif n.kind == "Switch" and isinstance(v, list):
                    for e, body in v:
                        walk(e, place, inner)
                        in_list(body, place, inner)
                elif v is not getattr(n, "init", None) and isinstance(v, Node) and v.kind in ("VarDecl", "Expr") \
                        and n.kind in ("If", "While", "DoWhile", "For", "ForIn", "Labelled"):
                    in_list([v], place, inner)  # `if (c) var x = 1;` without braces
                else:
                    walk(v, place, inner)

        def in_list(body, place, inner):
            for i, x in enumerate(body):
                walk(x, place + ((id(body) if len(body) > 1 else id(x), i),), inner)
        walk(node, (), False)

        def runs_first(name):
            """the first mention is the declaration, and every other one is in or after its statement, in the same list"""
            place, starts = first[name]
            if not starts or not place:
                return False
            depth, (which, at) = len(place) - 1, place[-1]
            return all(len(m) > depth and m[:depth] == place[:depth] and m[depth][0] == which and m[depth][1] >= at
                       for m in mentions[name])

        free = {name for name, d in decls.items()
                if name not in bad and self.lookup_local(name) is None and all(x[1] == "*" for x in d) and runs_first(name)}
        numbers = {name for name in free if values.get(name)}

        def number(v):
            """a value that is a number whatever the program does"""
            k = v.kind
            if k == "Num":
                return True
            if k == "Paren":
                return number(v.value)
            if k == "Name":
                if v.name in numbers:
                    return True
                if v.name in decls:
                    return all(d[1] in NUMERIC for d in decls[v.name])
                loc = self.lookup_local(v.name)
                if loc is not None:
                    return loc[0] in NUMERIC
                if self.cls is None or self.nested_this:
                    return False
                m = self.w.find_static(self.cls.name, v.name) if self.fn_static else self.w.find(self.cls.name, v.name)
                return m is not None and m.kind == "field" and not m.embed and m.type in NUMERIC
            if k == "Unary":
                return v.op in ("-", "+", "~", "++", "--")
            if k == "Postfix":
                return v.op in ("++", "--")
            if k == "Binary":
                return v.op in ("-", "*", "/", "%", "&", "|", "^", "<<", ">>", ">>>") or v.op == "+" and number(v.a) and number(v.b)
            if k == "Cond":
                return number(v.a) and number(v.b)
            if k == "Assign":
                if v.op == "=":
                    return number(v.value)
                if v.op == "+=":
                    return number(v.target) and number(v.value)
                return v.op not in ("&&=", "||=")
            if k == "Call":
                c = v.callee
                if c.kind == "Name":
                    return c.name in self.NUMBER_CALLS and c.name not in decls and self.lookup_local(c.name) is None
                return c.kind == "Member" and c.object.kind == "Name" and c.object.name == "Math" and "Math" not in decls
            return False
        while True:
            wrong = {name for name in numbers if not all(number(v) for v in values[name])}
            if not wrong:
                break
            numbers -= wrong
        for name in free:
            if name in numbers:
                for n, _typ, _init in decls[name]:
                    n.decls = [(a, "Number" if a == name else b, c) for a, b, c in n.decls]
            elif len(decls[name]) == 1 and len(values[name]) == 1 and indexed.get(name, 0) == len(mentions[name]) - 1 > 0:
                n = decls[name][0][0]
                n.by_value = getattr(n, "by_value", ()) + (name,)

    def split_numbers(self, node):
        """A local Array that only ever is `text.split(",")` (or null) and is only read as `uint(a[i])`, int or
        Number, and `a.length`: the rows of a tile map's CSV in every Flixel. The program never sees the pieces, so
        split gives their numbers at once (as3rt.h as3_split_nums; T_MapNumbers). Snailiad's four maps, 2.5 MB,
        were most of its 11 s world setup on the 3DS (2026-12-04)."""
        calls, bad = {}, set()
        declared = set()

        def value(name, v):
            if v.kind == "Call" and v.callee.kind == "Member" and v.callee.name == "split" and len(v.args) == 1 \
                    and v.args[0].kind == "Str" and v.args[0].value in (",", ";", "|", ":", "\t"):
                calls.setdefault(name, []).append(v)
                walk(v.callee.object, False)
            else:
                if v.kind != "Null":
                    bad.add(name)
                walk(v, False)

        def walk(n, inner):
            if isinstance(n, (list, tuple)):
                for v in n:
                    walk(v, inner)
                return
            if not isinstance(n, Node):
                return
            if n.kind in ("FunctionExpr", "LocalFunction", "Function"):
                inner = True
            if n.kind == "Name":
                bad.add(n.name)  # any use but the ones below
                return
            if not inner:
                if n.kind == "VarDecl":
                    for name, typ, init in n.decls:
                        declared.add(name)
                        if typ != "Array":
                            bad.add(name)
                            walk(init, inner)
                        elif init is not None:
                            value(name, init)
                    return
                if n.kind == "ForIn" and n.decl is not None:
                    bad.update(d[0] for d in n.decl.decls)
                if n.kind == "Expr" and n.expr.kind == "Assign" and n.expr.op == "=" and n.expr.target.kind == "Name":
                    value(n.expr.target.name, n.expr.value)
                    return
                if n.kind in ("Assign", "Postfix", "Unary"):
                    t = n.target if n.kind == "Assign" else n.value
                    if t.kind == "Member" and t.object.kind == "Name":
                        bad.add(t.object.name)
                if n.kind == "Call" and n.callee.kind == "Name" and n.callee.name in ("uint", "int", "Number") and len(n.args) == 1 \
                        and n.args[0].kind == "Index" and n.args[0].object.kind == "Name":
                    walk(n.callee, inner)
                    walk(n.args[0].index, inner)
                    return
                if n.kind == "Member" and n.name == "length" and n.object.kind == "Name":
                    return
            for v in n.__dict__.values():
                walk(v, inner)
        walk(node, False)
        if not {"uint", "int", "Number"} & declared:
            for name in (set(calls) & declared) - bad:
                if self.lookup_local(name) is None:
                    for c in calls[name]:
                        c.numbers = True

    def hoist_vars(self, node):
        """AS3 `var` belongs to the whole function, wherever it is written: a variable can be used
        above its declaration (it is 0 / null / NaN there). Declare all of them first."""
        self.type_null_locals(node)
        self.type_value_locals(node)
        self.split_numbers(node)
        for n in walk_nodes(node, skip=("FunctionExpr", "LocalFunction")):
            if n.kind == "VarDecl":
                for name, typ, init in n.decls:
                    if name in getattr(n, "by_value", ()):
                        continue  # s_VarDecl declares it with the type of its value
                    if self.lookup_local(name) is None or (name in getattr(self, "outer_names", ()) and name not in self.fn_locals):
                        self.declare(name, typ)

    def declare(self, name, typ):
        """a local variable: declared once at the top of the function (AS3 variables are function scoped)"""
        cap = getattr(self, "captured_map", {}).get(name)
        if cap is not None:  # used by a closure: a field of the function's environment (setup_env)
            self.scopes[-1][name] = cap
            self.scopes[0][name] = cap
            return cap[1]
        param = getattr(self, "fn_params", {}).get(name)
        if param is not None and name not in self.fn_locals:
            # `function f(x) { var x = ... }`: the var is the parameter itself in AS3 (ECMA-262 10.1.3),
            # with the parameter's type. A C local of the same name was a redeclaration (Ruffle date_parse)
            self.scopes[-1][name] = param
            self.scopes[0].setdefault(name, param)
            return param[1]
        cname = lid(name)
        known = self.fn_locals.get(name)
        if known is None:
            self.fn_locals[name] = [(typ, cname)]
        else:
            for t, c in known:
                if self.ctype(t) == self.ctype(typ):
                    cname = c
                    break
            else:
                cname = "%s_%d" % (lid(name), len(known) + 1)
                known.append((typ, cname))
        self.scopes[-1][name] = (typ, cname)
        # function scoped in AS3: visible in the outer blocks as well
        self.scopes[0].setdefault(name, (typ, cname))
        return cname

    def name_search(self, cond, body, ind):
        """`while (i < n) { if (list[i].name == key) { ... } i++; }`, the search for a named item (FlxSprite.play
        of every Flixel): the items before the first that may match are passed over in one call (as3rt.h
        List_seek_site), which reads only plain String fields, so nothing the program can see is left out.
        Snailiad's mini map searches 572 x 240 times, 57 % of its 10 s world setup on the 3DS (2026-12-03).
        Returns the lines to put before the body, or []."""
        m = re.match(r"(\w+) < (\w+)$", cond)
        if m is None or len(body) < 3:
            return []
        i, n = m.groups()
        f = re.match(re.escape(ind) + r"if \(as3_streq\(any_to_str\(dyn_get_in\((\w+|&\w+), List_get\(((?:self->)?\w+), \(int32_t\)\(%s\)\), "
                     r"(\"\w+\")\)\), ((?:self->)?\w+)\)\) \{$" % re.escape(i), body[0])
        if f is None or body[-1] != "%s%s++;" % (ind, i):
            return []
        # one statement before the step: the if, without an else (only its closing line stands at this depth)
        if [l for l in body[1:-1] if not l.startswith(ind + "\t")] != [ind + "}"]:
            return []
        scope, lst, name, key = f.groups()
        return ["%s%s = List_seek_in(%s, %s, %s, %s, %s, %s);" % (ind, i, scope, lst, i, n, name, key),
                "%sif (!(%s))" % (ind, cond), ind + "\tbreak;"]

    def push_numbers(self, cond, body, ind):
        """`while (i < n) data.push(uint(row[i++]));`, also with i++ as a statement of its own: the items that are
        short whole numbers already are copied in one call (as3rt.h List_pushShorts), the loop does the rest.
        Returns the lines to put before the body, or []."""
        m = re.match(r"(\w+) < ((?:self->)?\w+)$", cond)
        if m is None or not 1 <= len(body) <= 2 or not body[0].startswith(ind + "List_push("):
            return []
        i, n = m.groups()
        f = re.match(re.escape(ind) + r"List_push\((AS3_NN\(As3List \*, .*?\)), any_num\(AS3_U?INT\(any_to_num\((.*)\)\)\)\);$", body[0])
        if f is None:
            return []
        to, item = f.groups()
        if len(body) == 1:
            g = re.match(r"\((\w+) = (\w+), (\w+) = %s\+\+, List_get\(\1, (?:\(int32_t\)\(\3\)|\3)\)\)$" % i, item)
            row = g and g.group(2)
        else:
            g = re.match(r"List_get\((\w+), (?:\(int32_t\)\(%s\)|%s)\)$" % (i, i), item)
            row = g and body[1] == "%s%s++;" % (ind, i) and g.group(1)
        if not row or re.search(r"[^\w\s*>()-]|\w+\(\w", to.replace("AS3_NN(As3List *, ", "", 1)):
            return []  # only a variable or a field of the object
        return ["%s%s = List_pushShorts(%s, %s, %s, %s);" % (ind, i, to, row, i, n), "%sif (!(%s)) {" % (ind, cond), ind + "\tbreak;", ind + "}"]

    def strip_paren(self, c):
        if c.startswith("(") and c.endswith(")") and self.balanced(c[1:-1]):
            return c[1:-1]
        return c

    def has_try(self, node):
        found = []

        def walk(x):
            if found:
                return
            if isinstance(x, Node):
                if x.kind in ("FunctionExpr", "LocalFunction"):
                    return
                if x.kind == "Try":
                    found.append(x)
                    return
                for v in x.__dict__.values():
                    walk(v)
            elif isinstance(x, (list, tuple)):
                for v in x:
                    walk(v)
        walk(node)
        return bool(found)

    @staticmethod
    def nested_functions(roots):
        """Function nodes of the function expressions / local functions in roots (not inside them)"""
        found = []

        def walk(x):
            if isinstance(x, Node):
                if x.kind in ("FunctionExpr", "LocalFunction"):
                    found.append(x.function)
                    return
                for v in x.__dict__.values():
                    walk(v)
            elif isinstance(x, (list, tuple)):
                for v in x:
                    walk(v)
        for r in roots:
            walk(r)
        return found

    @staticmethod
    def used_names(fnode):
        """names a nested function may take from outside: every Name inside it (at any depth) minus
        the names it or its own nested functions declare (parameters, var, local function names)"""
        used, own = set(), set()

        def walk(x):
            if isinstance(x, Node):
                if x.kind == "Name":
                    used.add(x.name)
                elif x.kind == "VarDecl":
                    for name, typ, init in x.decls:
                        own.add(name)
                elif x.kind == "Function":
                    for p in x.params:
                        own.add(p.name)
                    if x.name:
                        own.add(x.name)
                for v in x.__dict__.values():
                    walk(v)
            elif isinstance(x, (list, tuple)):
                for v in x:
                    walk(v)
        walk(fnode.params)
        walk(fnode.body)
        for p in fnode.params:
            own.add(p.name)
        return used - own

    def setup_env(self, cname, roots, params, penv_type):
        """the environment of a function that contains closures: -> C lines for the start of its body"""
        nested = self.nested_functions(roots)
        if not nested:
            self.env = None
            return []
        used = set()
        for f in nested:
            used |= self.used_names(f)
        local_fns = [f for f in nested if f.name and self.is_local_function(roots, f)]
        mine = OrderedDict()  # name -> AS3 type, of this function's own variables that closures use
        for (pn, pt, pd, rest) in params:
            if pn in used:
                mine[pn] = "Array" if rest else pt
        for name, variants in list(self.fn_locals.items()):
            if name in used and name not in mine:
                mine[name] = variants[0][0]
        for f in local_fns:
            if f.name in used:
                mine[f.name] = "Function"
        # a catch variable a closure uses lives in the environment too (code scan KS-21: `catch (e) {
        # return function() { return e.message; } }` was "unknown name e")
        for name, typ in self.catch_vars(roots):
            if name in used and name not in mine:
                mine[name] = typ
        etype = "%s_env" % cname
        fields = ["\t%s *up;" % penv_type if penv_type else "\tvoid *up;"]
        if not self.fn_static:
            fields.append("\t%s *self;" % self.cls.name)
        for name, typ in mine.items():
            ct = self.ctype(typ)
            fields.append("\t%s%s%s;" % (ct, "" if ct.endswith("*") else " ", cid(name)))
        self.nested_decls += ["typedef struct %s %s;" % (etype, etype), "struct %s {" % etype] + fields + ["};"]
        self.env = {"type": etype}
        lines = ["\t%s *_env = as3_alloc_obj(sizeof *_env);" % etype, "\t_env->up = %s;" % ("_penv" if penv_type else "NULL")]
        if not self.fn_static:
            lines.append("\t_env->self = self;")
        param_names = {p[0] for p in params}
        for name, typ in mine.items():
            text = "_env->%s" % cid(name)
            self.captured_map[name] = (typ, text)
            self.env_cnames.add(text)
            if name in param_names:
                lines.append("\t%s = %s;" % (text, lid(name)))
                self.scopes[0][name] = (typ, text)
            elif name in self.fn_locals:
                del self.fn_locals[name]
                self.scopes[0][name] = (typ, text)
                lines.append("\t%s = %s;" % (text, self.default_value(typ)))
            else:
                self.scopes[0][name] = (typ, text)
        # local functions exist from the start of the function (AS3 hoists them)
        for f in local_fns:
            fcname, thunk = self.emit_nested(f)
            if f.name not in self.captured_map:
                self.declare(f.name, "Function")
            target = self.lookup_local(f.name)[1]
            lines.append("\t%s;" % self.wb_assign(target, "Any", "any_fn4(_env, (void *)%s, %s, %d)" % (fcname, thunk, self.fn_length(f)), target in self.env_cnames))
        return lines

    def catch_type(self, typ):
        """the AS3 type of a catch variable (s_Try): its class or primitive type, else untyped"""
        if typ in ("*", "Object", None):
            return "*"
        if typ in PRIM_CT or (typ in self.w.classes and not self.w.classes[typ].builtin):
            return typ
        return "*"

    def catch_vars(self, roots):
        """(name, AS3 type) of the catch variables of these statements, not inside nested functions"""
        found = OrderedDict()

        def walk(x):
            if isinstance(x, Node):
                if x.kind in ("FunctionExpr", "LocalFunction"):
                    return
                if x.kind == "Try":
                    for (name, typ, _block) in x.catches:
                        ct = self.catch_type(typ)
                        found[name] = ct if found.get(name, ct) == ct else "*"
                for v in x.__dict__.values():
                    walk(v)
            elif isinstance(x, (list, tuple)):
                for v in x:
                    walk(v)
        walk(roots)
        return list(found.items())

    @staticmethod
    def is_local_function(roots, fnode):
        found = []

        def walk(x):
            if isinstance(x, Node):
                if x.kind == "LocalFunction" and x.function is fnode:
                    found.append(1)
                    return
                if x.kind == "FunctionExpr":
                    return
                for v in x.__dict__.values():
                    walk(v)
            elif isinstance(x, (list, tuple)):
                for v in x:
                    walk(v)
        for r in roots:
            walk(r)
        return bool(found)

    CTX = ("fn", "fn_body", "fn_static", "fn_rtype", "fn_rct", "fn_locals", "hoisted", "tmp", "memo", "in_condition", "ctl",
           "scopes", "pre", "captured_map", "env", "outer_names", "tracing", "nested_this", "seq_stack", "self_fn", "fn_params")

    @staticmethod
    def fn_length(fnode):
        """Function.length: the declared parameters without ...rest"""
        return len([p for p in fnode.params if not p.rest])

    def owned_string(self, name, te):
        """`name += ...` may grow its string in place (AS3_CAT_OWN, as3/as3.h): a local of this function
        (not captured: no _env->), and every use of it in the function is `name = ...`, `name += ...` or
        `return name`. Its string then never reaches anyone else while it grows. Flixel's
        FlxTilemap.arrayToCSV builds a level map tile by tile with `csv += ", " + index`: each step copied
        the whole string so far, Robot Wants Kitty ~940 MB in one frame, out of memory on the 3DS
        (2026-11-21). Not in a function with try (a longjmp could leave the length behind)."""
        body = getattr(self, "fn_body", None)
        if body is None or not re.match(r"^[A-Za-z_]\w*$", te.c) or self.has_try(body):
            return False
        key = (id(body), name)
        cache = self.__dict__.setdefault("owned_cache", {})
        if key in cache:
            return cache[key]
        ok = [True]

        def walk(x, parent, field, nested):
            if not ok[0]:
                return
            if isinstance(x, Node):
                inner = nested or x.kind in ("FunctionExpr", "LocalFunction")
                if x.kind == "Name" and getattr(x, "name", None) == name:
                    allowed = not nested and parent is not None and (
                        (parent.kind == "Assign" and field == "target" and parent.op in ("=", "+=")) or
                        (parent.kind == "Return" and field == "value"))
                    if not allowed:
                        ok[0] = False
                    return
                for k, v in x.__dict__.items():
                    walk(v, x, k, inner)
            elif isinstance(x, (list, tuple)):
                for v in x:
                    walk(v, parent, field, nested)
        walk(body, None, None, False)
        cache[key] = ok[0]
        return ok[0]

    def string_own(self, cname):
        """the companion of a local grown by AS3_CAT_OWN: its block and length (declared once a function)"""
        own = cname + "_own"
        decl = "As3StrOwn %s = {0};" % own
        if decl not in self.hoisted:
            self.hoisted.append(decl)
        return own

    @staticmethod
    def uses_own(body, kind, name=None):
        """does the function body itself (not a function nested in it) use a node of this kind
        (`This`), or the Name `name` (`arguments`)?"""
        return any(x.kind == kind and (name is None or getattr(x, "name", None) == name)
                   for x in walk_nodes(body, skip=("FunctionExpr", "LocalFunction")))

    def reads_callee(self, body):
        """does the body read arguments.callee, or arguments[a name worked out when it runs]? (Battle Panic's address
        lock: arguments[secret(-844)])"""
        def named(key):
            if key.kind == "Name":
                local = self.lookup_local(key.name)
                return local is not None and local[0] in ("String", "Object", "*")
            return key.kind in ("Str", "Call", "Member")
        for x in walk_nodes(body, skip=("FunctionExpr", "LocalFunction")):
            of = getattr(x, "object", None)
            if x.kind in ("Member", "Index") and getattr(of, "kind", None) == "Name" and of.name == "arguments" \
                    and (x.name == "callee" if x.kind == "Member" else named(x.index)):
                return True
        return False

    def arguments_lines(self, body, params, name=None, callee=None):
        """`arguments` used in the body: an Array of the arguments the caller passed (AVM2): the declared
        parameters up to as3_argc (the C caller fills every default in; the call sets as3_argc, see
        argc_set) and the ...rest items. A method of a name some other class reads `arguments` in only
        resets as3_argc (a virtual call sets it for whichever override runs)."""
        if body is None or any(p[0] == "arguments" for p in params) or "arguments" in self.fn_locals \
                or not self.uses_own(body, "Name", "arguments"):
            return ["\tas3_argc = -1, as3_argv = NULL;"] if name is not None and name in self.args_names() else []
        fixed = [self.conv(E(lid(pn), pt, None), "*", "Any") for (pn, pt, pd, rest) in params if not rest]
        rest = [lid(pn) for (pn, pt, pd, r) in params if r]
        lst = "LIST(%s)" % ", ".join(fixed) if fixed else "List_new()"
        self.scopes[0]["arguments"] = ("Array", "arguments")
        lines = ["\tint32_t _argc = as3_argc;", "\tconst Any *_argv = as3_argv;", "\tas3_argc = -1, as3_argv = NULL;",
                 "\tAs3List *arguments = %s;" % lst]
        if any(pd is not None for (pn, pt, pd, r) in params if not r):
            # left-out parameters with a default are not in `arguments` (arguments.length counts the passed ones)
            lines.append("\tif (_argc >= 0 && _argc < %d) List_setLength(arguments, (uint32_t)_argc, ANY_UNDEF);" % len(fixed))
        else:
            lines.append("\t(void)_argc;")
        if rest:
            lines += ["\t(void)_argv;", "\targuments = List_concat(arguments, any_obj(%s));" % rest[0]]
        else:
            lines += ["\tfor (int32_t _a = %d; _argv != NULL && _a < _argc; _a++) {" % len(fixed), "\t\tList_push(arguments, _argv[_a]);", "\t}"]
        if callee == "as3_callee" and self.reads_callee(body):
            lines.insert(0, "\tvoid *_callee = as3_callee;")  # before anything else is called
            callee = "_callee"
        if callee is not None and self.reads_callee(body):
            lines.append("\tAS3_STORE_WB(void *, arguments->callee, %s);" % callee)
        return lines

    def args_names(self):
        """names of the methods of the program (not the engine's or the library's C) that read `arguments`"""
        names = getattr(self.w, "_args_names", None)
        if names is None:
            names = set()
            for ci in self.w.classes.values():
                if ci.builtin:
                    continue
                for mname, m in getattr(ci, "members", {}).items():
                    node = getattr(m, "node", None)
                    body = getattr(node, "body", None) if node is not None else None
                    if body is not None and m.kind == "method" and self.uses_own(body, "Name", "arguments"):
                        names.add(mname)
            self.w._args_names = names
        return names

    def argc_needed(self, m):
        owner = getattr(m, "owner", None)
        return owner is not None and not owner.builtin and getattr(m, "name", None) in self.args_names()

    def argc_set(self, e, count):
        """the call e sets as3_argc = count right before it runs (its arguments are in temporaries
        already: call_args order_all)"""
        if self.seq_stack:
            self.seq_stack[-1].append("as3_argc = %d" % count)
            return e
        return E("(as3_argc = %d, %s)" % (count, e.c), e.t, e.ct)

    def emit_nested(self, fnode):
        """a function expression / local function -> (C function name, thunk name); its code goes to
        self.nested_decls (prototype) and self.nested_defs (body)"""
        saved = {k: getattr(self, k, None) for k in self.CTX}
        penv = self.env["type"] if self.env else None
        visible = {}
        for sc in saved["scopes"] or []:
            for name, (typ, text) in sc.items():
                if text.startswith("_env->") or text.startswith("_penv->"):
                    visible[name] = (typ, text)
        self.nested_uid += 1
        cname = "%s_fn%d" % (self.cls.name, self.nested_uid)
        self.self_fn = (cname, self.fn_length(fnode))
        try:
            params = [(p.name, p.type or "*", p.default, p.rest) for p in fnode.params]
            rtype = fnode.rtype or "*"
            self.fn_rtype = "void" if rtype == "void" else rtype
            self.fn_rct = self.ctype(self.fn_rtype)
            self.fn_locals, self.hoisted, self.tmp, self.memo = OrderedDict(), [], 0, {}
            self.fn_body = fnode.body
            self.in_condition, self.ctl, self.pre, self.tracing, self.seq_stack = False, [], [], False, []
            self.captured_map, self.env = {}, None
            self.scopes = [{}]
            for name, (typ, text) in visible.items():
                # one environment further out: _env (of the outer function) is our _penv, its _penv our _penv->up
                if text.startswith("_penv->"):
                    text = "_penv->up->" + text[len("_penv->"):]
                else:
                    text = "_penv->" + text[len("_env->"):]
                self.scopes[0][name] = (typ, text)
                self.env_cnames.add(text)
            self.outer_names = set(visible)
            self.fn_params = {}
            for (pn, pt, pd, rest) in params:
                self.scopes[0][pn] = self.fn_params[pn] = ("Array" if rest else pt, lid(pn))
            self.hoist_vars(fnode.body)
            self.nested_this = self.uses_own(fnode.body, "This")
            body = self.arguments_lines(fnode.body, params, callee="as3_callee")
            body += self.setup_env(cname, [fnode.body], params, penv)
            if not self.fn_static and penv:
                body.insert(0, "\t%s *self = _penv->self;" % self.cls.name)
                body.insert(1, "\t(void)self;")
            body += self.block_lines(fnode.body, "\t")
            body += self.end_return()
            vol = "volatile " if self.has_try(fnode.body) else ""
            decls = []
            for name, variants in self.fn_locals.items():
                for typ, vc in variants:
                    ct = self.ctype(typ)
                    v = vol if ct not in VALUE_STRUCTS else ""
                    decls.append("\t%s%s%s%s = %s;" % (ct, " " if not ct.endswith("*") else "", v, vc,
                                                       self.default_value(typ) if ct not in VALUE_STRUCTS else "{0}"))
            decls += ["\t" + h for h in self.hoisted]
            plist = ["%s *_penv" % penv if penv else "void *_penv"]
            uses_this = self.nested_this
            if uses_this:
                plist.append("Any _this")
            for (pn, pt, pd, rest) in params:
                ct = "As3List *" if rest else self.ctype(pt)
                plist.append(ct + ("" if ct.endswith("*") else " ") + lid(pn))
            rct = self.fn_rct
            head = "static %s%s%s(%s)" % (rct, "" if rct.endswith("*") else " ", cname, ", ".join(plist))
            self.nested_decls.append(head + ";")
            # body ends with end_return(): a second `return` after it was never reached (audit
            # CODE_REVIEW_TOOLS_C 2026-12-08, emit.py:1746 and 1768)
            fn_lines = [head, "{", "\t(void)_penv;"] + decls + body + ["}", ""]
            # the thunk: any_callv(f, argc, argv) -> the typed function
            thunk = cname + "_thunk"
            self.pre, self.scopes = [], [{}]
            args = ["_penv"] + (["_this"] if uses_this else [])
            for i, (pn, pt, pd, rest) in enumerate(params):
                if rest:
                    args.append("List_of((uint32_t)(argc > %d ? argc - %d : 0), argv + %d)" % (i, i, i))
                    break
                ct = self.ctype(pt)
                val = self.conv(E("argv[%d]" % i, "*", "Any"), pt, ct)
                dflt = None
                if pd is not None:
                    try:
                        dflt = self.conv(self.expr(pd) if isinstance(pd, Node) else self.default_text(pd, pt), pt, ct)
                    except Exception:
                        dflt = None
                if dflt is None or "AS2C_TODO" in dflt:
                    dflt = self.conv(E("ANY_UNDEF", "*", "Any"), pt, ct)
                args.append("(argc > %d ? %s : %s)" % (i, val, dflt))
            call = "%s(%s)" % (cname, ", ".join(args))
            th = ["static Any %s(void *_penv, int argc, const Any *argv)" % thunk, "{", "\t(void)argc, (void)argv;"]
            if self.uses_own(fnode.body, "Name", "arguments"):
                th.append("\tas3_argc = argc, as3_argv = argv; /* arguments (arguments_lines) */")
            if uses_this:
                th.append("\tAny _this = as3_take_this();")
            if rct == "void":
                th += ["\t%s;" % call, "\treturn ANY_UNDEF;"]
            else:
                th.append("\treturn %s;" % self.conv(E(call, self.fn_rtype, rct), "*", "Any"))
            th += ["}", ""]
            self.nested_decls.append("static Any %s(void *_penv, int argc, const Any *argv);" % thunk)
            self.nested_defs += fn_lines + th
            return cname, thunk
        finally:
            for k, v in saved.items():
                setattr(self, k, v)

    # ------------------------------------------------------------ classes
    def embed_path(self, ci, source):
        if source.startswith(("/", "\\")):
            # Flex/AS3 treats a leading slash as relative to the source root, not the filesystem root.
            base = ""
            source = source.lstrip("/\\")
        else:
            base = os.path.dirname(ci.file.rel)
        path = os.path.normpath(os.path.join(base, source)).replace("\\", "/")
        path = self.real_case(path)
        # a file above the sources ([Embed(source="../../sfx/dustpoof.mp3")]: Anodyne keeps its sounds
        # next to src/): "_up" for each "..", the name tools/port.py assets packs it under. Before, the
        # name kept its "..", nothing was packed and the game had no sound at all (2026-11-21).
        parts = path.split("/")
        k = 0
        while k < len(parts) and parts[k] == "..":
            parts[k] = "_up"
            k += 1
        return "/".join(parts)

    def real_case(self, path):
        """the path with the letter case the file really has. Windows and the Flash compiler do not
        care ([Embed(source="csv/Bedroom_BG.csv")] finds BEDROOM_BG.csv); the 3DS file system does."""
        parts = path.split("/")
        here = str(self.src_root)
        out = []
        for i, part in enumerate(parts):
            if part in ("..", "."):
                out.append(part)
                here = os.path.normpath(os.path.join(here, part))
                continue
            try:
                names = os.listdir(here)
            except OSError:
                return "/".join(out + parts[i:])  # outside the sources (not packed): keep it
            if part not in names:
                match = [n for n in names if n.lower() == part.lower()]
                if match:
                    self.case_fixes.append("%s -> %s" % ("/".join(parts), "/".join(out + [match[0]] + parts[i + 1:])))
                    part = match[0]
            out.append(part)
            here = os.path.join(here, part)
        return "/".join(out)

    def fn_cname(self, ci, m):
        cn = ci.name
        if m.name == "$ctor":
            return "%s_ctor" % cn
        twin = "_static" if getattr(m, "static_twin", False) else ""  # model.add_member
        if m.kind == "get":
            return "%s_get_%s%s" % (cn, m.name, twin)
        if m.kind == "set":
            return "%s_set_%s%s" % (cn, m.name[:-1], twin)
        return "%s_%s%s" % (cn, m.name, twin)

    def fn_signature(self, ci, m, names=True, volatile=False):
        """volatile: the parameters are volatile (a function with try: setjmp/longjmp, see emit_function)"""
        params = []
        if not m.static:
            params.append("%s *self" % ci.name)
        for (pn, pt, pd, rest) in (m.params or []):
            ct = "As3List *" if rest else self.ctype(pt)
            v = "volatile " if volatile and ct not in VALUE_STRUCTS else ""
            params.append((ct + ("" if ct.endswith("*") else " ") + v + lid(pn)) if names else ct)
        rct = "void" if m.name == "$ctor" or m.kind == "set" else self.ctype(m.type)
        return rct, "%s(%s)" % (self.fn_cname(ci, m), ", ".join(params) if params else "void")

    def calls_super(self, block):
        return any(x.kind == "Call" and x.callee.kind == "Super" for x in walk_nodes(block))

    def lib_fields_function(self, ci):
        """X_fields(self) of a library class (flash.display.DisplayObjectContainer...): its field
        initialisers. They stand for the Flash Player's native classes, whose objects are complete as
        soon as they exist: a game's constructor may use them before super() (Snailiad's Preloader:
        addChild(bg); ... super()). Every X_new runs the X_fields of its library ancestors first."""
        self.fn = None
        self.fn_static = False
        self.fn_rtype, self.fn_rct = "void", "void"
        self.fn_locals = OrderedDict()
        self.hoisted = []
        self.tmp = 0
        self.memo = {}
        self.in_condition = False
        self.ctl = []
        self.scopes = [{}]
        self.fn_params = {}
        self.captured_map, self.env, self.outer_names = {}, None, set()
        body = self.field_inits(ci)
        decls = ["\t" + h for h in self.hoisted]
        return ["/* the field initialisers of a library class: run by every X_new before the constructors */",
                "void %s_fields(%s *self)" % (ci.name, ci.name), "{"] + decls + body + ["}", ""]

    def lib_ancestors(self, ci):
        """the library classes among ci and its ancestors, the root first (their X_fields)"""
        out = []
        for a in self.w.chain(ci.name):
            if getattr(a, "lib", False) and not a.builtin and not a.engine and not a.interface:
                out.append(a.name)
        return list(reversed(out))

    def comment_pos(self, line):
        """index of the first comment that belongs to the function starting at `line`"""
        cs = self.comments
        k = 0
        while k < len(cs) and cs[k][0] < line:
            k += 1
        # go back over the comment block directly above the function
        j = k
        last = line
        while j > 0 and cs[j - 1][0] >= last - 1 - cs[j - 1][1].count("\n") - 1 and cs[j - 1][2]:
            last = cs[j - 1][0]
            j -= 1
        self._fn_comments = cs[j:k]
        return k

    def comments_before_fn(self, line):
        out = []
        for (_, text, _) in self._fn_comments:
            out.extend(self.comment_lines(text, ""))
        return out
