#!/usr/bin/env python3
"""AS3 source text out of a SWF's ABC blocks (partial, readable AS3, not a
full decompiler).

    python tools/as3export/export_as3.py INPUT.swf OUTDIR [--abc N] [--class Name]
                                             [--max-method-lines N]

Every DoABC block is parsed with tools/abcdump/abcfile.py and every class is
written as one .as file in its package directory (OUTDIR/starling/core/Starling.as).
A block without classes gets one file for its package functions. Fields,
constants, getters, setters, constructors and methods are declared from the
traits; a method body is reconstructed by tools/as3export/decompile.py and any
instruction it cannot rebuild is written as a `// pcode:` comment.

--abc N keeps one DoABC block (0-based). --class Name keeps the classes whose
short name, dotted name or pkg::Name is Name. --max-method-lines N cuts a
method body after N lines (a cut body counts as partial).

The last summary line is blocks, classes, methods and the percent fully
reconstructed; summary.json in OUTDIR has the same counts per file.
"""
import argparse
import json
import re
import sys
from dataclasses import dataclass, field
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "abcdump"))
sys.path.insert(0, str(HERE.parent / "avm1"))

import abcdump  # noqa: E402
from abcfile import NS_KINDS, MethodBody, parse  # noqa: E402
from as3names import Names, is_name, quote, rename_classes  # noqa: E402
from avm2_ops import disassemble  # noqa: E402
from decompile import MethodEmitter, debug_names  # noqa: E402
from body import Body  # noqa: E402
import membertypes  # noqa: E402

# the method body writer: "body" (structured AS3 that translates, body.py) or "old" (decompile.py, labels and goto)
CONTEXT = {"engine": "body", "class": None, "types": None, "global_slots": {},
           "ns_names": {}, "ns_used": set()}   # declared namespaces (main fills them) and the ones a class uses

ACCESS = {0x05: "private", 0x17: "internal", 0x18: "protected", 0x1A: "protected"}
TRAIT_METHODS = {1: "method", 2: "getter", 3: "setter"}


# -- names -----------------------------------------------------------------

def class_name_parts(abc, index, block_name):
    """(package, short name) of class `index`; a private class follows its block"""
    names = Names(abc)
    inst = abc.instances[index]
    short = names.short(inst.name)
    package = names.package(inst.name)
    if not package and "/" in block_name:
        package = block_name.rsplit("/", 1)[0].replace("/", ".")
    return package, short or "Class%d" % index


def block_parts(block_name):
    """(package, short name) of a DoABC block name like starling/core/Starling"""
    if "/" in block_name:
        package, short = block_name.rsplit("/", 1)
        return package.replace("/", "."), short
    return "", block_name or "script"


def access_of(abc, trait, static):
    """the AS3 access modifier of a trait, from its name's namespace"""
    base = "public"
    pool = abc.pool
    if trait is not None and 0 <= trait.name < len(pool.multinames):
        mn = pool.multinames[trait.name]
        if mn is not None and 0 <= mn.ns < len(pool.namespaces):
            ns = pool.namespaces[mn.ns]
            if ns is not None:
                uri = abc.string(ns.name) if ns.kind == 0x08 else None
                if uri is not None and uri in CONTEXT["ns_names"]:
                    # a member in a declared namespace: `mx_internal static const VERSION`,
                    # `override flash_proxy function getProperty` (the class gets its import and use namespace)
                    CONTEXT["ns_used"].add(uri)
                    base = CONTEXT["ns_names"][uri][1]
                elif ns.kind == 0x17:
                    base = "internal"
                elif ns.kind in (0x05, 0x18, 0x1A, 0x08):
                    base = "private" if ns.kind == 0x05 else (
                        "internal" if ns.kind == 0x08 else "protected")
    return base + (" static" if static else "")


def namespace_uri(abc, ns_index):
    pool = abc.pool
    if 0 <= ns_index < len(pool.namespaces) and pool.namespaces[ns_index] is not None:
        return abc.string(pool.namespaces[ns_index].name)
    return ""


# Flash's own namespace (flash.utils.flash_proxy): Proxy subclasses override its methods
BUILTIN_NAMESPACES = {"http://www.adobe.com/2006/actionscript/flash/proxy": ("flash.utils", "flash_proxy")}


def collect_namespaces(abcs):
    """uri -> (package, name) of every package-level `namespace x = "uri"` of the movie, and Flash's own"""
    out = dict(BUILTIN_NAMESPACES)
    for abc in abcs:
        names = Names(abc)
        for script in abc.scripts:
            for t in script.traits:
                if t.kind in (0, 6) and t.value is not None and t.value[1] in NS_KINDS:
                    uri = namespace_uri(abc, t.value[0])
                    if uri:
                        out.setdefault(uri, (names.package(t.name), names.short(t.name)))
    return out


def metadata_lines(abc, trait, embedded=False):
    """embedded: the SWF's own tags say what the class embeds; the compiler's note names a file of its computer"""
    out = []
    for index in trait.metadata:
        if 0 <= index < len(abc.metadata):
            md = abc.metadata[index]
            name = abc.string(md.name)
            if name.startswith("__") or (embedded and name == "Embed"):    # IDE/compiler hints, not source metadata
                continue
            # a value without a key ([Bindable("xChanged")]) has key index 0, the empty string
            items = ", ".join(("%s=%s" % (abc.string(k), quote(abc.string(v)))) if abc.string(k)
                              else quote(abc.string(v)) for k, v in md.items)
            out.append("[%s(%s)]" % (name, items) if items else "[%s]" % name)
    return out


# -- method signatures -----------------------------------------------------

def param_name(abc, m, k):
    if k < len(m.param_names):
        name = abc.string(m.param_names[k])
        # 2026-12-19: a Flex debug name can be a qualified string or path ("flash.display:Number",
        # "/Users/mesh/src/as3corelib/...", Doodle God): an identifier AS3 can parse, or FFDec's paramN
        if is_name(name):
            return name
    return "param%d" % (k + 1)   # FFDec's name: a port/ written against FFDec's text keeps working


def local_names(abc, m):
    """local 0 is this, then the parameters, then localN; debug names fill the rest.
    A method_info parameter name is used when it is a valid identifier and unique (Flex sometimes writes one
    name for every parameter: SimpleTimeline.renderTime's `timeline, timeline, timeline`, or a qualified name),
    and the debug opcodes' names for the parameter registers (time, suppressEvents, force) come first then."""
    out = ["this"]
    debug = {}
    if m.body is not None and 0 <= m.body < len(abc.bodies):
        body = abc.bodies[m.body]
        instructions, _errors = disassemble(body.code)
        debug = debug_names(abc, instructions, body.local_count)
    raw = [param_name(abc, m, k) for k in range(m.param_count)]
    counts = {}
    for name in raw:
        counts[name] = counts.get(name, 0) + 1
    used = set()
    for k in range(m.param_count):
        name = raw[k]
        # "args"/"arg1"/"local1" are Flex's placeholders (MochiScores.submit: args x 4, debug score/name/...)
        if counts[name] > 1 or not name or name.startswith(("arg", "local")):
            dbg = debug.get(k + 1)
            if dbg and is_name(dbg) and dbg not in used:
                name = dbg
            elif counts[name] > 1:
                name = "param%d" % (k + 1)
        while name in used:
            name += "_"
        used.add(name)
        out.append(name)
    for k, name in debug.items():
        if k + 1 <= m.param_count:
            continue
        while len(out) <= k:
            out.append(None)
        if is_name(name):
            out[k] = name
    return out


def param_list(abc, names, m):
    parts = []
    first_opt = m.param_count - len(m.optional)
    # the names the body uses: a debug opcode names a parameter that method_info calls "args"
    # (Flex's MochiScores.submit: score, name, callbackObj, callbackMethod)
    locals_ = local_names(abc, m)
    for k in range(m.param_count):
        t = names.type(m.param_types[k]) if k < len(m.param_types) else "*"
        name = locals_[k + 1] if k + 1 < len(locals_) and is_name(locals_[k + 1]) else param_name(abc, m, k)
        part = "%s:%s" % (name, t)
        if k >= first_opt and m.optional:
            vi, vk = m.optional[k - first_opt]
            part += " = " + abc.value_text(vi, vk)
        parts.append(part)
    if m.flags & 0x04:   # the rest parameter is not in param_count
        rest = locals_[m.param_count + 1] if m.param_count + 1 < len(locals_) else None
        parts.append("..." + (rest or "rest"))
    return ", ".join(parts)


def method_name(abc, m, index):
    name = abc.method_name(index)
    if name:
        return name
    return "method%d" % index


def emit_method(abc, names, m, decl, slots, max_lines, indent=2,
                with_return=True, interface=False, fields=None, static=False):
    """-> (lines, status): a method declaration and, when it has a body, its code. fields: (mode, names, {}) with
    mode "ctor" or "cinit": the field initialisers found in the body are taken out into the dict (body.py).
    static: a static method or the class initializer, whose register 0 is the class itself, not an instance"""
    if m is None:
        return [indent_text(decl + ";", indent)], "declared"
    head = "%s(%s)" % (decl, param_list(abc, names, m))
    if with_return:
        head += " : " + names.type(m.return_type)
    if interface:
        return [indent_text(head + ";", indent)], "declared"
    if m.body is None or not (0 <= m.body < len(abc.bodies)):
        return [indent_text(head + ";", indent)], "declared"
    body = abc.bodies[m.body]
    try:
        body_slots = dict(slots or {})
        body_slots.update({t.slot_id: names.short(t.name) for t in body.traits
                           if t.kind in (0, 6) and t.slot_id is not None})
        lnames = local_names(abc, m)
        if static and CONTEXT.get("class"):
            # register 0 of static code is the class: `new this(0, 0)` in Flex's EdgeMetrics.EMPTY is
            # `new EdgeMetrics(0, 0)` (FFDec writes the class name); `this` does not translate there
            lnames[0] = CONTEXT["class"]
        if CONTEXT["engine"] == "body":
            emitter = Body(names, abc, body, m, lnames, body_slots, CONTEXT["types"], CONTEXT["class"])
            emitter.exec.static_this = static
            if fields is not None:
                emitter.field_mode, emitter.fields = fields[0], set(fields[1])
            emitter.exec.global_slots = CONTEXT.get("global_slots") or {}
        else:
            emitter = MethodEmitter(names, abc, body, m, lnames, body_slots)
        lines, status, _info = emitter.run()
        if fields is not None:
            fields[2].update(getattr(emitter, "field_inits", {}))
            if decl is None:
                return [indent_text(line, indent) for line in lines], status
    except Exception as e:  # noqa: BLE001 - one bad method must not stop the export
        return ([indent_text(head, indent), indent_text("{", indent),
                 indent_text("// ERROR: emitter failed: %s: %s" % (type(e).__name__, e), indent + 1),
                 indent_text("}", indent)], "failed")
    if max_lines and len(lines) > max_lines:
        lines = lines[:max_lines] + [
            "// ... %d more lines cut by --max-method-lines %d" % (len(lines) - max_lines, max_lines)]
        if status != "failed":
            status = "partial"
    out = [indent_text(head, indent), indent_text("{", indent)]
    out += [indent_text(line, indent + 1) for line in lines]
    out.append(indent_text("}", indent))
    return out, status


def indent_text(text, indent):
    return "    " * indent + text if text else ""


# -- members ---------------------------------------------------------------

@dataclass
class Member:
    lines: list = field(default_factory=list)
    status: str = "declared"     # declared, full, partial, failed


@dataclass
class FileStats:
    name: str
    kind: str
    path: str = ""
    declared: int = 0
    full: int = 0
    partial: int = 0
    failed: int = 0

    @property
    def methods(self):
        return self.full + self.partial + self.failed

    def add(self, status):
        if status == "declared":
            self.declared += 1
        elif status == "full":
            self.full += 1
        elif status == "partial":
            self.partial += 1
        else:
            self.failed += 1

    def as_json(self):
        return {"name": self.name, "kind": self.kind, "path": self.path,
                "methods": self.methods, "full": self.full,
                "partial": self.partial, "failed": self.failed,
                "declared": self.declared}


def field_member(abc, names, trait, static, indent=2, initializer=None):
    lines = [indent_text(x, indent) for x in metadata_lines(abc, trait)]
    kind = "const" if trait.kind == 6 else "var"
    t = names.type(trait.type_name) if trait.type_name else "*"
    name = names.short(trait.name)
    access = access_of(abc, trait, static)
    if trait.value is not None and trait.value[1] in NS_KINDS:
        uri = namespace_uri(abc, trait.value[0])
        lines.append(indent_text("%s namespace %s%s;" % (access.replace(" static", ""), name,
                                                         (" = " + quote(uri)) if uri else ""), indent))
        return Member(lines, "declared")
    line = "%s %s %s:%s" % (access, kind, name, t)
    if initializer is not None:
        # the constructor's initialiser (moved from before super()) overrides the trait's default value
        # (Shopping Cart Hero 3's Cow: trait default null, mCow = new cow() in the constructor)
        line += " = " + initializer
    elif trait.value is not None:
        line += " = " + abc.value_text(*trait.value)
    lines.append(indent_text(line + ";", indent))
    return Member(lines, "declared")


def trait_method(abc, names, trait, static, slots, max_lines, interface=False):
    kind = TRAIT_METHODS.get(trait.kind, "method")
    attr = []
    if trait.flags & 0x10:
        attr.append("final")
    if trait.flags & 0x20:
        attr.append("override")
    access = "" if interface else access_of(abc, trait, static)
    name = names.short(trait.name)
    m = abc.methods[trait.method] if 0 <= trait.method < len(abc.methods) else None
    mods = " ".join(x for x in (" ".join(attr), access) if x)   # FFDec: override public function
    if kind == "getter":
        decl = "%s function get %s" % (mods, name)
    elif kind == "setter":
        decl = "%s function set %s" % (mods, name)
    else:
        decl = "%s function %s" % (mods, name)
    lines = [indent_text(x, 2) for x in metadata_lines(abc, trait)]
    body, status = emit_method(abc, names, m, decl.strip(), slots, max_lines,
                               interface=interface, static=static)
    return Member(lines + body, status)


def extract_static_initializers(abc, names, cls, inst, static_slots):
    """-> ({field: initializer text}, True) when the whole class initializer is
    just `findproperty F; <expr>; initproperty F` assignments"""
    if cls is None or cls.init == inst.init:
        return {}, False
    if not (0 <= cls.init < len(abc.methods)):
        return {}, False
    m = abc.methods[cls.init]
    if m.body is None or not (0 <= m.body < len(abc.bodies)):
        return {}, False
    body = abc.bodies[m.body]
    if trivial_body(body):
        return {}, True
    instructions, errors = disassemble(body.code)
    if errors:
        return {}, False
    noise = ("debug", "debugline", "debugfile", "label", "nop")
    k = 0
    while k < len(instructions) and instructions[k].name in noise:
        k += 1
    if k < len(instructions) and instructions[k].name == "getlocal_0":
        k += 1
    if k < len(instructions) and instructions[k].name == "pushscope":
        k += 1
    found = {}
    while k < len(instructions):
        ins = instructions[k]
        if ins.name in noise + ("returnvoid",):
            k += 1
            continue
        if ins.name != "findproperty":
            return {}, False
        target = names.short(ins.operands[0][1])
        start, k = k, k + 1
        end = None
        while k < len(instructions):
            cur = instructions[k]
            if cur.name in ("initproperty", "setproperty") \
                    and names.short(cur.operands[0][1]) == target:
                end = k
                break
            if cur.name in ("findproperty", "initproperty", "setproperty"):
                return {}, False
            k += 1
        if end is None:
            return {}, False
        code = b"".join(x.raw for x in instructions[start:end])
        fake = MethodBody(index=-1, method=m.index, local_count=body.local_count, code=code)
        sub = MethodEmitter(names, abc, fake, m, local_names(abc, m), static_slots)
        lines, status, _info = sub.run()
        # the findproperty scope stays under the initializer value
        if status != "full" or lines or len(sub.stack) != 2:
            return {}, False
        found[target] = sub.stack[-1].text
        k = end + 1
    if any(name not in set(static_slots.values()) for name in found):
        return {}, False
    return found, True


def class_members(abc, index, names, max_lines):
    """-> (member lines, FileStats): the constructor, fields and methods of one class"""
    inst = abc.instances[index]
    cls = abc.classes[index] if index < len(abc.classes) else None
    _package, short = class_name_parts(abc, index, "")
    CONTEXT["class"] = names.ref(inst.name, record=False)
    if CONTEXT["types"] is None or CONTEXT["types"].abc is not abc:
        CONTEXT["types"] = membertypes.MemberTypes(abc, names)
    interface = bool(inst.flags & 0x04)
    stats = FileStats(short, "class")
    out = []
    slots = {}
    for trait in inst.traits:
        if trait.kind in (0, 6) and trait.slot_id is not None:
            slots[trait.slot_id] = names.short(trait.name)
    static_slots = {}
    if cls:
        for trait in cls.traits:
            if trait.kind in (0, 6) and trait.slot_id is not None:
                static_slots[trait.slot_id] = names.short(trait.name)
    body_engine = CONTEXT["engine"] == "body"
    static_block = []
    if body_engine:
        initializers, folded = {}, True
        if cls and cls.init != inst.init and 0 <= cls.init < len(abc.methods):
            cm = abc.methods[cls.init]
            if cm.body is not None and 0 <= cm.body < len(abc.bodies) and not trivial_body(abc.bodies[cm.body]):
                lines, status = emit_method(abc, names, cm, None, static_slots, max_lines, indent=3,
                                            fields=("cinit", [names.short(t.name) for t in cls.traits if t.kind in (0, 6)], initializers),
                                            static=True)
                if any(line.strip() for line in lines):
                    static_block = lines
                    stats.add(status)
    else:
        initializers, folded = extract_static_initializers(abc, names, cls, inst, static_slots)
    instance_inits = {}
    ctor_lines = []
    if not interface:
        m = abc.methods[inst.init] if 0 <= inst.init < len(abc.methods) else None
        ctor_lines, ctor_status = emit_method(abc, names, m, "public function %s" % short, slots, max_lines,
                                              with_return=False,
                                              fields=("ctor", [names.short(t.name) for t in inst.traits if t.kind in (0, 6)], instance_inits) if body_engine else None)
    # instance fields and constants: fields with an initialiser in the order the constructor sets them
    # (trait order is not source order: Time 4 Cat's _md153 class reference must be set before _dx361 uses it)
    def ordered_fields(traits, inits):
        fields = [t for t in traits if t.kind in (0, 6)]
        if not inits:
            return fields
        by_name = {names.short(t.name): t for t in fields}
        out, seen = [], set()
        for nm in inits:
            t = by_name.get(nm)
            if t is not None and nm not in seen:
                out.append(t)
                seen.add(nm)
        return out + [t for t in fields if names.short(t.name) not in seen]

    for trait in ordered_fields(inst.traits, instance_inits):
        if trait.kind in (0, 6):
            out.extend(field_member(abc, names, trait, False,
                                    initializer=instance_inits.get(names.short(trait.name))).lines)
        elif trait.kind == 4:
            out.append(indent_text("// nested class %s -> class %d" %
                                   (names.short(trait.name), trait.class_index), 2))
    # constructor
    if not interface:
        out.append("")
        stats.add(ctor_status)
        out.extend(ctor_lines)
    # instance methods, getters, setters
    for trait in inst.traits:
        if trait.kind in TRAIT_METHODS:
            out.append("")
            member = trait_method(abc, names, trait, False, slots, max_lines, interface)
            stats.add(member.status)
            out.extend(member.lines)
    # static members
    if cls:
        for trait in ordered_fields(cls.traits, initializers):
            if trait.kind in (0, 6):
                out.append("")
                out.extend(field_member(
                    abc, names, trait, True,
                    initializer=initializers.get(names.short(trait.name))).lines)
        for trait in cls.traits:
            if trait.kind in TRAIT_METHODS:
                out.append("")
                member = trait_method(abc, names, trait, True, static_slots, max_lines, interface)
                stats.add(member.status)
                out.extend(member.lines)
        # the rest of the class initialiser: statements in the class body, run in order after the fields
        if static_block:
            out.append("")
            out.append(indent_text("{", 2))
            out.extend(static_block)
            out.append(indent_text("}", 2))
        # the static initializer, when it was not folded into the fields
        if not folded and 0 <= cls.init < len(abc.methods):
            cm = abc.methods[cls.init]
            if cm.body is not None and 0 <= cm.body < len(abc.bodies) \
                    and not trivial_body(abc.bodies[cm.body]):
                out.append("")
                body, status = emit_method(abc, names, cm,
                                           "private static function $cinit", static_slots,
                                           max_lines, with_return=False, static=True)
                stats.add(status)
                out.extend(body)
    return out, stats


def trivial_body(body):
    """a body that only sets up and returns: nothing to show as source"""
    if not body.code:
        return True
    ins, errors = disassemble(body.code)
    if errors:
        return False
    real = [i.name for i in ins
            if i.name not in ("debug", "debugfile", "debugline", "nop", "label")]
    while real and real[0] in ("getlocal_0", "pushscope"):
        real.pop(0)
    return real in ([], ["returnvoid"])


def import_lines(names, own_package):
    groups = {}
    for ref in names.references:
        if "." not in ref or "<" in ref:  # a type name (Vector.<T>): its dotted parts are imported instead
            continue
        package, short = ref.rsplit(".", 1)
        if package == own_package:
            continue
        groups.setdefault(short, set()).add(ref)
    out, clashes = [], []
    for short, refs in sorted(groups.items()):
        if len(refs) > 1:
            clashes.extend(sorted(refs))
        else:
            out.append("import %s;" % next(iter(refs)))
    if clashes:
        out.append("// not imported (name clash): %s" % ", ".join(clashes))
    return out


STRING_OR_CODE = re.compile(r'("(?:[^"\\]|\\.)*"|\'(?:[^\'\\]|\\.)*\')')


def short_names(names, own_package, own_full, members):
    """{dotted reference: short name} for the references a file may write short, as FFDec does: imported (one
    class of that short name among the file's references) or in the file's own package, and not the name of one
    of the class's members"""
    groups = {}
    for ref in names.references:
        if "." in ref and "<" not in ref:
            groups.setdefault(ref.rsplit(".", 1)[1], set()).add(ref)
    out = {}
    own_short = own_full.rsplit(".", 1)[-1]
    for short, refs in groups.items():
        if len(refs) != 1 or short in members:
            continue
        ref = next(iter(refs))
        if short == own_short and ref != own_full:
            continue
        out[ref] = short
    return out


def local_names_in(text):
    """the variables a file declares: a class of such a name keeps its package (a scrambler gives a class and a variable
    one name)"""
    return set(re.findall(r"\bvar ([\w$]+)", text))


def shorten(text, table):
    """write the references of `table` short, outside string literals (getDefinitionByName("a.b.C") stays)"""
    if not table:
        return text
    refs = sorted(table, key=len, reverse=True)
    pattern = re.compile(r"(?<![\w$.])(%s)(?![\w$])" % "|".join(re.escape(r) for r in refs))
    out = []
    for line in text.split("\n"):
        stripped = line.lstrip()
        if stripped.startswith(("import ", "package ", "//")):
            out.append(line)
            continue
        parts = STRING_OR_CODE.split(line)
        for k in range(0, len(parts), 2):
            parts[k] = pattern.sub(lambda m: table[m.group(1)], parts[k])
        out.append("".join(parts))
    return "\n".join(out)


# -- files -----------------------------------------------------------------

def class_file(abc, index, block_name, max_lines):
    names = Names(abc)
    package, short = class_name_parts(abc, index, block_name)
    inst = abc.instances[index]
    flags = inst.flags
    interface = bool(flags & 0x04)
    # the slots of the script that defines the class: getglobalscope; getslot N reads its classes and package
    # variables (TweenLite.overwriteManager = OverwriteManager was `/*global scope*/.slot1`)
    CONTEXT["global_slots"] = {}
    for script in abc.scripts:
        if any(t.kind == 4 and t.class_index == index for t in script.traits):
            CONTEXT["global_slots"] = {t.slot_id: names.short(t.name) for t in script.traits
                                       if t.kind in (0, 4, 6) and t.slot_id}
            break
    CONTEXT["ns_used"] = set()
    members, stats = class_members(abc, index, names, max_lines)
    attrs = []
    if interface:
        attrs.append("interface")
    else:
        if flags & 0x02:
            attrs.append("final")
        if not flags & 0x01:
            attrs.append("dynamic")
        attrs.append("class")
    head = "public %s %s" % (" ".join(attrs), short)
    interfaces = [names.ref(x) for x in inst.interfaces]
    if interface:
        if interfaces:
            head += " extends " + ", ".join(interfaces)
    else:
        if inst.super_name:
            sup = names.ref(inst.super_name)
            if sup != "Object":
                head += " extends " + sup
        if interfaces:
            head += " implements " + ", ".join(interfaces)
    lines = ["// %s" % (("%s.%s" % (package, short)) if package else short),
             "// from %s. Reconstructed from AVM2 bytecode by tools/as3export"
             " (not a full decompiler)." % block_name,
             ""]
    lines.append("package %s" % package if package else "package")
    lines.append("{")
    used_ns = sorted(CONTEXT["ns_names"][u] for u in CONTEXT["ns_used"])
    for ns_package, ns_name in used_ns:
        if ns_package and ns_package != package:
            names.references.add("%s.%s" % (ns_package, ns_name))
    imports = import_lines(names, package)
    if imports:
        lines.extend("    " + line for line in imports)
        lines.append("")
    if used_ns:
        lines.extend("    use namespace %s;" % n for _p, n in used_ns)
        lines.append("")
    if names.unresolved:
        for ref in sorted(names.unresolved)[:5]:
            lines.append("    // unresolved namespace, no import: %s" % ref)
        if len(names.unresolved) > 5:
            lines.append("    // ... %d more unresolved names" % (len(names.unresolved) - 5))
        lines.append("")
    # the class's own metadata ([Event], [Bindable]... on its script trait), then what the SWF says about it:
    # [SWF(...)] on the document class, [Embed(...)] on an asset class (FFDec's lines, the ones port.py reads)
    embeds = CONTEXT.get("embeds")
    full = ("%s.%s" % (package, short)) if package else short
    embedded = embeds.class_metadata(full) if embeds is not None else []
    for script in abc.scripts:
        for t in script.traits:
            if t.kind == 4 and t.class_index == index:
                lines.extend("    " + x for x in metadata_lines(abc, t, bool(embedded)))
    lines.extend("    " + x for x in embedded)
    lines.append("    " + head)
    lines.append("    {")
    lines.extend(members)
    lines.append("    }")
    lines.append("}")
    # FFDec's short names: `Lib.current` with `import flash.Lib;`, not `flash.Lib.current` (LevelUp's haXe package
    # `flash` read as Flash's own by as2c: removeChild, stage... unknown)
    full = ("%s.%s" % (package, short)) if package else short
    cls = abc.classes[index] if index < len(abc.classes) else None
    members = {names.short(t.name) for t in inst.traits} | ({names.short(t.name) for t in cls.traits} if cls else set())
    text = "\n".join(lines) + "\n"
    return shorten(text, short_names(names, package, full, members | local_names_in(text))), stats


def script_trait_lines(abc, names, trait, slots, max_lines, stats):
    """the text of one script trait that is not a class (the class has its own file)"""
    if trait.kind in (0, 6):
        return field_member(abc, names, trait, False, indent=1).lines
    if trait.kind in (1, 2, 3, 5):
        index = trait.method if trait.kind in (1, 2, 3) else trait.function
        m = abc.methods[index] if index is not None and 0 <= index < len(abc.methods) else None
        access = access_of(abc, trait, False)
        if trait.kind == 2:
            decl = "%s function get %s" % (access, names.short(trait.name))
        elif trait.kind == 3:
            decl = "%s function set %s" % (access, names.short(trait.name))
        else:
            decl = "%s function %s" % (access, names.short(trait.name))
        body, status = emit_method(abc, names, m, decl, slots, max_lines, indent=1)
        stats.add(status)
        return body
    return []


def script_file(abc, block_name, max_lines):
    names = Names(abc)
    package, short = block_parts(block_name)
    stats = FileStats(short, "script")
    out = []
    slots = {}
    for script in abc.scripts:
        for trait in script.traits:
            if trait.kind in (0, 6) and trait.slot_id is not None:
                slots[trait.slot_id] = names.short(trait.name)
        for trait in script.traits:
            out.extend(script_trait_lines(abc, names, trait, slots, max_lines, stats))
        # top-level code: only when it does something
        if 0 <= script.init < len(abc.methods):
            m = abc.methods[script.init]
            if m.body is not None and 0 <= m.body < len(abc.bodies) \
                    and not trivial_body(abc.bodies[m.body]):
                out.extend(emit_method(abc, names, m, "public function $init",
                                       slots, max_lines, indent=1)[0])
    lines = ["// %s" % (("%s.%s" % (package, short)) if package else short),
             "// package-level script of %s. Reconstructed from AVM2 bytecode by tools/as3export."
             % block_name,
             ""]
    lines.append("package %s" % package if package else "package")
    lines.append("{")
    imports = import_lines(names, package)
    if imports:
        lines.extend("    " + line for line in imports)
        lines.append("")
    lines.extend(out if out else ["    // empty ABC block: no classes or functions"])
    lines.append("}")
    return "\n".join(lines) + "\n", stats


# -- export ----------------------------------------------------------------

@dataclass
class Summary:
    input: str = ""
    blocks: int = 0
    classes: int = 0
    files: int = 0
    declared: int = 0
    full: int = 0
    partial: int = 0
    failed: int = 0
    assets: int = 0
    errors: list = field(default_factory=list)
    per_file: list = field(default_factory=list)
    entries: list = field(default_factory=list)  # the classes whose run() is a block's entry script (entry_file)

    @property
    def methods(self):
        return self.full + self.partial + self.failed

    def percent(self):
        return 100.0 * self.full / self.methods if self.methods else 100.0

    def add_file(self, stats, path):
        stats.path = path
        self.files += 1
        self.declared += stats.declared
        self.full += stats.full
        self.partial += stats.partial
        self.failed += stats.failed
        self.per_file.append(stats)

    def as_json(self):
        return {"input": self.input, "blocks": self.blocks, "classes": self.classes,
                "files": self.files,
                "methods": {"total": self.methods, "full": self.full,
                            "partial": self.partial, "failed": self.failed,
                            "declared": self.declared},
                "percent_full": round(self.percent(), 1),
                "assets": self.assets,
                "errors": self.errors,
                "entries": self.entries,
                "per_file": [s.as_json() for s in self.per_file]}


def safe_name(name):
    """a class or package name as a file name. A leading underscore is the name's own (Microputt's _-0h, LevelUp's
    package _ModPlayer): as2c looks for the class in the file of its name, as FFDec writes it"""
    out = re.sub(r"[^\w$.\-]+", "_", name).strip(".")
    return out if out.strip("_") else "script"


def drop_scrambled_param_names(abc):
    """a code scrambler gives the parameters any strings of the pool (`ready, ready, ready`, a class name:
    `overlapBeginHandler(B2OverlapEvent:B2OverlapEvent)`, Big Pixel Racing). When most methods with several
    parameters repeat a name, which no source can, none of the block's names is used: FFDec's paramN instead.
    True when they were dropped."""
    several = [m for m in abc.methods if len(m.param_names) >= 2]
    repeat = sum(1 for m in several if len(set(m.param_names)) < len(m.param_names))
    if len(several) < 4 or repeat * 2 <= len(several):
        return False
    for m in abc.methods:
        m.param_names = []
    return True


def write_file(outdir, package, name, text, used):
    parts = [safe_name(part) for part in package.split(".") if part] if package else []
    base = Path(*parts) if parts else Path()
    path = outdir / base / (safe_name(name) + ".as")
    n = 2
    while path in used:
        path = outdir / base / ("%s_%d.as" % (safe_name(name), n))
        n += 1
    used.add(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text, encoding="utf-8")
    return path


def class_matches(query, package, short):
    if not query:
        return True
    q = query.strip()
    return (q == short or q == ("%s.%s" % (package, short) if package else short)
            or q == ("%s::%s" % (package, short) if package else short)
            or q == short + ".as")


def is_private_name(abc, mn_index):
    """a class named in a private namespace: one only its own script sees (GTween's TargetProxy)"""
    pool = abc.pool
    if 0 <= mn_index < len(pool.multinames):
        mn = pool.multinames[mn_index]
        if mn.kind in (0x07, 0x0D) and 0 <= mn.ns < len(pool.namespaces):
            return pool.namespaces[mn.ns].kind == 0x05
    return False


def outside_package(text):
    """a class file as FFDec writes a script's private class: after the public class's package block, the
    imports and the class at column 0, without `public`"""
    lines = text.rstrip("\n").split("\n")
    start = next(i for i, x in enumerate(lines) if x.startswith("package"))
    end = max(i for i, x in enumerate(lines) if x == "}")
    out = []
    for x in lines[start + 2:end]:
        out.append(x[4:] if x.startswith("    ") else x)
    for i, x in enumerate(out):
        m = re.match(r"(?:\[.*\]$)", x)
        if m:
            continue
        if re.match(r"public ((?:final |dynamic )*(?:class|interface) )", x):
            out[i] = x[len("public "):]
            break
    return "\n".join(out) + "\n"


def trait_file(abc, script, trait, slots, max_lines, inits=None, private=()):
    """one package-level definition (a function, variable, constant or namespace) in a file of its own, as FFDec
    writes it (mx/core/mx_internal.as); inits: the values the script's init code gives its variables
    (`decodeJson:Function = initDecodeJson()`); private: the script's private functions, written after the
    package block without an access modifier (FFDec's decodeJson.as)"""
    names = Names(abc)
    CONTEXT["ns_used"] = set()
    package = names.package(trait.name)
    short = names.short(trait.name)
    stats = FileStats(short, "script")
    inits = inits or {}
    if trait.kind in (0, 6) and isinstance(inits.get(short), str):
        out = field_member(abc, names, trait, False, indent=1, initializer=inits[short]).lines
    elif isinstance(inits.get(short), list):
        out = ["    " + x for x in inits[short]]
    else:
        out = script_trait_lines(abc, names, trait, slots, max_lines, stats)
    after = []
    for t in private:
        after.append("")
        own = names.short(t.name)
        if isinstance(inits.get(own), list):
            after.extend(inits[own])
            continue
        for line in script_trait_lines(abc, names, t, slots, max_lines, stats):
            line = line[4:] if line.startswith("    ") else line
            if line.startswith(("private function ", "private var ", "private const ")):
                line = line[len("private "):]
            after.append(line)
    used_ns = sorted(CONTEXT["ns_names"][u] for u in CONTEXT["ns_used"] if u in CONTEXT["ns_names"])
    for ns_package, ns_name in used_ns:
        if ns_package and ns_package != package:
            names.references.add("%s.%s" % (ns_package, ns_name))
    lines = ["package %s" % package if package else "package", "{"]
    imports = import_lines(names, package)
    if imports:
        lines.extend("    " + line for line in imports)
        lines.append("")
    if used_ns:
        lines.extend("    use namespace %s;" % n for _p, n in used_ns)
        lines.append("")
    lines.extend(out)
    lines.append("}")
    lines.extend(after)
    return package, short, "\n".join(lines) + "\n", stats


def script_inits(abc, script, max_lines):
    """what a classless script's init code gives its own variables: {name: value text} for `name = value;`, and
    {name: [lines]} for `name = function(...) : T { ... };`, which FFDec writes `function name(...) : T { ... }`
    (Fear Less! decodeJson.as: `decodeJson:Function = initDecodeJson();` and the function initDecodeJson)"""
    names = Names(abc)
    if not 0 <= script.init < len(abc.methods):
        return {}
    own = {names.short(t.name) for t in script.traits if t.kind in (0, 6)}
    if not own and not any(t.kind == 4 for t in script.traits):
        return {}
    lines, status = emit_method(abc, names, abc.methods[script.init], "function $init", {}, None, indent=0)
    if status == "failed" or len(lines) < 3:
        return {}
    body = lines[2:-1]
    inits = {}
    k = 0
    while k < len(body):
        line = body[k]
        m = re.match(r"    (\w+) = (.*);$", line)
        if m and m.group(1) in own:
            inits[m.group(1)] = m.group(2)
            k += 1
            continue
        m = re.match(r"    (\w+) = function(\(.*)$", line)
        # (beside a class the function may have no trait: Away3D's Debug.as, `function dotrace` under the package)
        if m and (m.group(1) in own or any(t.kind == 4 for t in script.traits)) and k + 1 < len(body) and body[k + 1] == "    {":
            end = k + 2
            while end < len(body) and body[end] != "    };":
                end += 1
            if end < len(body):
                inits[m.group(1)] = ["function %s%s" % (m.group(1), m.group(2)), "{"] + \
                    [x[4:] for x in body[k + 2:end]] + ["}"]
                k = end + 1
                continue
        k += 1
    return inits


def export_block(abc, block, outdir, summary, only_class, max_lines, used):
    block_name = block.name or ("abc%d" % block.index)
    if not abc.instances and not abc.scripts:
        return
    drop_scrambled_param_names(abc)
    if CONTEXT["engine"] == "body":
        # DoABC2's flag 1 is kDoAbcLazyInitializeFlag: without it Flash Player runs the block's last script (its
        # entry point) when the tag is reached; a DoABC (tag 72) has no flags and runs it too
        lazy = bool((getattr(block, "flags", 0) or 0) & 1)
        export_scripts(abc, block_name, outdir, summary, only_class, max_lines, used, entry=not lazy)
        return
    for index, inst in enumerate(abc.instances):
        package, short = class_name_parts(abc, index, block_name)
        if not class_matches(only_class, package, short):
            continue
        text, stats = class_file(abc, index, block_name, max_lines)
        path = write_file(outdir, package, short, text, used)
        summary.classes += 1
        summary.add_file(stats, str(path.relative_to(outdir)))
    # package-level script file: a block with no classes, or extra script traits
    has_extra = any(t.kind != 4 for s in abc.scripts for t in s.traits)
    if (not abc.instances or has_extra) and not only_class:
        text, stats = script_file(abc, block_name, max_lines)
        package, short = block_parts(block_name)
        path = write_file(outdir, package, short, text, used)
        summary.add_file(stats, str(path.relative_to(outdir)))


def entry_file(abc, m, package, short, block_name, max_lines):
    """the top-level code of a block's entry script that defines nothing (no class, function or variable), as a
    hand-made SWF has it: Flash Player runs it when the DoABC tag is reached, before the frame's display list is
    built. It is written as the static function run() of a class of its own, which the document class calls first
    (summary.json "entries"; tools/swftimeline/symbols.py root_source for a SWF that links no document class)"""
    names = Names(abc)
    stats = FileStats(short, "script")
    body, status = emit_method(abc, names, m, "public static function run", {}, max_lines, indent=2)
    stats.add(status)
    lines = ["// %s" % (("%s.%s" % (package, short)) if package else short),
             "// the top-level code of the entry script of %s, which defines nothing. Flash Player runs it when the"
             % block_name,
             "// DoABC tag is reached. Reconstructed from AVM2 bytecode by tools/as3export.",
             ""]
    lines.append("package %s" % package if package else "package")
    lines.append("{")
    imports = import_lines(names, package)
    if imports:
        lines.extend("    " + line for line in imports)
        lines.append("")
    lines.append("    public class %s" % short)
    lines.append("    {")
    lines.extend(body)
    lines.append("    }")
    lines.append("}")
    return "\n".join(lines) + "\n", stats


def export_scripts(abc, block_name, outdir, summary, only_class, max_lines, used, entry=False):
    """FFDec's files, script by script: a public class in its own file, the script's private classes after its
    package block, every other package-level definition in a file of its own. A script's top-level code is not
    written (the compiler's: it only creates the classes), except the code of an entry script with no traits at
    all, as a hand-made SWF has it (entry: the block runs its last script when loaded; entry_file)"""
    written = set()

    def write_class(index, extra=""):
        package, short = class_name_parts(abc, index, block_name)
        text, stats = class_file(abc, index, block_name, max_lines)
        path = write_file(outdir, package, short, text + extra, used)
        summary.classes += 1
        summary.add_file(stats, str(path.relative_to(outdir)))
        written.add(index)
        return path

    for script in abc.scripts:
        classes = [t.class_index for t in script.traits
                   if t.kind == 4 and t.class_index is not None and 0 <= t.class_index < len(abc.instances)]
        public = [i for i in classes if not is_private_name(abc, abc.instances[i].name)]
        private = [i for i in classes if i not in public]
        host = next((i for i in public if class_matches(only_class, *class_name_parts(abc, i, block_name))), None)
        extra = ""
        if host is not None:
            for i in private:
                text, stats = class_file(abc, i, block_name, max_lines)
                extra += "\n" + outside_package(text)
                summary.classes += 1
                package, short = class_name_parts(abc, i, block_name)
                summary.add_file(stats, "%s (after %s)" % (short, class_name_parts(abc, host, block_name)[1]))
                written.add(i)
        if host is not None:
            for value in script_inits(abc, script, max_lines).values():
                if isinstance(value, list):  # a function under the package, for this file alone
                    extra += "\n" + "\n".join(value) + "\n"
        for i in public:
            if class_matches(only_class, *class_name_parts(abc, i, block_name)):
                write_class(i, extra if i == host else "")
        for i in private:
            if i not in written and class_matches(only_class, *class_name_parts(abc, i, block_name)):
                write_class(i)
        if only_class:
            continue
        slots = {t.slot_id: Names(abc).short(t.name) for t in script.traits
                 if t.kind in (0, 4, 6) and t.slot_id}
        public_traits = [t for t in script.traits if t.kind != 4 and not is_private_name(abc, t.name)]
        private_traits = [t for t in script.traits if t.kind != 4 and is_private_name(abc, t.name)]
        inits = script_inits(abc, script, max_lines) if public_traits and not classes else {}
        for k, t in enumerate(public_traits):
            package, short, text, stats = trait_file(abc, script, t, slots, max_lines, inits,
                                                     private_traits if k == 0 and not classes else ())
            path = write_file(outdir, package, short, text, used)
            summary.add_file(stats, str(path.relative_to(outdir)))
    last = abc.scripts[-1] if abc.scripts else None
    if entry and not only_class and last is not None and not last.traits and 0 <= last.init < len(abc.methods):
        m = abc.methods[last.init]
        if m.body is not None and 0 <= m.body < len(abc.bodies) and not trivial_body(abc.bodies[m.body]):
            package, short = block_parts(block_name)
            short = safe_name(short + "_script")
            text, stats = entry_file(abc, m, package, short, block_name, max_lines)
            path = write_file(outdir, package, short, text, used)
            summary.add_file(stats, str(path.relative_to(outdir)))
            summary.entries.append(("%s.%s" % (package, path.stem)) if package else path.stem)
    for index in range(len(abc.instances)):
        if index not in written and class_matches(only_class, *class_name_parts(abc, index, block_name)):
            write_class(index)      # a class no script defines (a damaged block)


def main(argv=None):
    ap = argparse.ArgumentParser(
        prog="export_as3.py",
        description="Export a SWF's AVM2 (AS3) ABC blocks as readable AS3 text (partial).")
    ap.add_argument("input", help="a .swf (FWS/CWS) or a raw .abc file")
    ap.add_argument("outdir", help="where the .as files and summary.json go")
    ap.add_argument("--abc", type=int, metavar="N", help="only DoABC block N (0-based)")
    ap.add_argument("--class", dest="only_class", metavar="Name",
                    help="only this class (short, dotted or pkg::Name)")
    ap.add_argument("--engine", choices=("body", "old"), default="body",
                    help="body: structured AS3 that translates (default); old: the reading-only text with goto")
    ap.add_argument("--no-assets", action="store_true",
                    help="no _assets folder and no [Embed]/[SWF] lines (only the code)")
    ap.add_argument("--max-method-lines", type=int, default=0, metavar="N",
                    help="cut a method body after N lines, for reading (default 0: no cut, the text must translate)")
    args = ap.parse_args(argv)
    max_lines = args.max_method_lines if args.max_method_lines > 0 else None
    CONTEXT["engine"] = args.engine

    try:
        blocks = abcdump.abc_blocks(args.input)
    except (OSError, ValueError, IndexError) as e:
        print("export_as3: %s: %s" % (args.input, e), file=sys.stderr)
        return 2
    if args.abc is not None:
        if not 0 <= args.abc < len(blocks):
            print("export_as3: --abc %d: %s has %d DoABC block(s)" %
                  (args.abc, args.input, len(blocks)), file=sys.stderr)
            return 2
        chosen = [blocks[args.abc]]
    else:
        chosen = blocks
    if not chosen:
        print("%s: no DoABC tags (an AS2/AVM1 movie?)" % args.input, file=sys.stderr)
        return 2

    outdir = Path(args.outdir)
    outdir.mkdir(parents=True, exist_ok=True)
    summary = Summary(input=str(args.input))
    CONTEXT["embeds"] = None
    with open(args.input, "rb") as f:
        is_swf = f.read(3) in (b"FWS", b"CWS", b"ZWS")
    if not args.no_assets and is_swf:
        # the [Embed] files next to the classes, named as FFDec names them (embeds.py)
        try:
            import embeds
            CONTEXT["embeds"] = embeds.Embeds(args.input)
            only = None
            if args.only_class:
                only = {n for n in CONTEXT["embeds"].by_class
                        if class_matches(args.only_class, *(n.rsplit(".", 1) if "." in n else ("", n)))}
            written = CONTEXT["embeds"].write(outdir / "_assets", only)
            summary.assets = len(written)
        except Exception as e:  # noqa: BLE001 - the classes are still worth writing
            summary.errors.append("%s: the _assets export stopped: %s: %s" % (args.input, type(e).__name__, e))
    used = set()
    parsed = [(block, parse(block.data, source="%s #%d" % (args.input, block.index))) for block in chosen]
    renamed = rename_classes([abc for _b, abc in parsed])
    if CONTEXT["embeds"] is not None:
        CONTEXT["embeds"].rename(renamed)
    if renamed:  # (tools/swftimeline/symbols.py reads it: the SWF's own tables have the old names)
        (outdir / "names.json").write_text(json.dumps(renamed, indent=1, ensure_ascii=False) + "\n", encoding="utf-8")
    CONTEXT["ns_names"] = collect_namespaces([abc for _b, abc in parsed])
    for block, abc in parsed:
        summary.blocks += 1
        for where, why in abc.errors:
            summary.errors.append("%s #%d %s: %s" % (args.input, block.index, where, why))
        try:
            export_block(abc, block, outdir, summary, args.only_class, max_lines, used)
        except Exception as e:  # noqa: BLE001 - one bad block must not stop the rest
            summary.errors.append("%s #%d: %s: %s" %
                                  (args.input, block.index, type(e).__name__, e))
    (outdir / "summary.json").write_text(
        json.dumps(summary.as_json(), indent=2, ensure_ascii=False), encoding="utf-8")

    for s in summary.per_file:
        if s.methods or s.declared:
            print("  %-60s %3d methods: %3d full, %3d partial, %3d failed%s" %
                  (s.path, s.methods, s.full, s.partial, s.failed,
                   ", %d declared" % s.declared if s.declared else ""))
    print("%s: %d ABC blocks, %d classes, %d files, %d methods: %d full, "
          "%d partial, %d failed, %d declared (%.1f%% fully reconstructed)" %
          (Path(args.input).name, summary.blocks, summary.classes, summary.files,
           summary.methods, summary.full, summary.partial, summary.failed,
           summary.declared, summary.percent()))
    for error in summary.errors[:10]:
        print("  ERROR %s" % error)
    if len(summary.errors) > 10:
        print("  ... %d more errors" % (len(summary.errors) - 10))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
