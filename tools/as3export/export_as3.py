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
from as3names import Names, quote  # noqa: E402
from avm2_ops import disassemble  # noqa: E402
from decompile import MethodEmitter, debug_names  # noqa: E402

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
                if ns.kind == 0x17:
                    base = "internal"
                elif ns.kind in (0x05, 0x18, 0x1A, 0x08):
                    base = "private" if ns.kind == 0x05 else (
                        "internal" if ns.kind == 0x08 else "protected")
    return base + (" static" if static else "")


def metadata_lines(abc, trait):
    out = []
    for index in trait.metadata:
        if 0 <= index < len(abc.metadata):
            md = abc.metadata[index]
            name = abc.string(md.name)
            if name.startswith("__"):    # IDE/compiler hints, not source metadata
                continue
            items = ", ".join("%s=%s" % (abc.string(k), quote(abc.string(v)))
                              for k, v in md.items)
            out.append("[%s(%s)]" % (name, items) if items else "[%s]" % name)
    return out


# -- method signatures -----------------------------------------------------

def param_name(abc, m, k):
    if k < len(m.param_names):
        name = abc.string(m.param_names[k])
        if name:
            return name
    return "arg%d" % (k + 1)


def local_names(abc, m):
    """local 0 is this, then the parameters, then localN; debug names fill the rest"""
    out = ["this"]
    for k in range(m.param_count):
        out.append(param_name(abc, m, k))
    if m.body is not None and 0 <= m.body < len(abc.bodies):
        body = abc.bodies[m.body]
        instructions, _errors = disassemble(body.code)
        for k, name in debug_names(abc, instructions, body.local_count).items():
            while len(out) <= k:
                out.append(None)
            if not out[k] or out[k].startswith(("arg", "local")):
                out[k] = name
    return out


def param_list(abc, names, m):
    parts = []
    first_opt = m.param_count - len(m.optional)
    for k in range(m.param_count):
        t = names.type(m.param_types[k]) if k < len(m.param_types) else "*"
        part = "%s:%s" % (param_name(abc, m, k), t)
        if k >= first_opt and m.optional:
            vi, vk = m.optional[k - first_opt]
            part += " = " + abc.value_text(vi, vk)
        parts.append(part)
    if m.flags & 0x04:   # the rest parameter is not in param_count
        locals_ = local_names(abc, m)
        rest = locals_[m.param_count + 1] if m.param_count + 1 < len(locals_) else None
        parts.append("..." + (rest or "rest"))
    return ", ".join(parts)


def method_name(abc, m, index):
    name = abc.method_name(index)
    if name:
        return name
    return "method%d" % index


def emit_method(abc, names, m, decl, slots, max_lines, indent=2,
                with_return=True, interface=False):
    """-> (lines, status): a method declaration and, when it has a body, its code"""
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
        emitter = MethodEmitter(names, abc, body, m, local_names(abc, m), body_slots)
        lines, status, _info = emitter.run()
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
        lines.append(indent_text("%s namespace %s;" % (access.replace(" static", ""), name),
                                 indent))
        return Member(lines, "declared")
    line = "%s %s %s:%s" % (access, kind, name, t)
    if trait.value is not None:
        line += " = " + abc.value_text(*trait.value)
    elif initializer is not None:
        line += " = " + initializer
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
    mods = " ".join(x for x in (access, " ".join(attr)) if x)
    if kind == "getter":
        decl = "%s function get %s" % (mods, name)
    elif kind == "setter":
        decl = "%s function set %s" % (mods, name)
    else:
        decl = "%s function %s" % (mods, name)
    lines = [indent_text(x, 2) for x in metadata_lines(abc, trait)]
    body, status = emit_method(abc, names, m, decl.strip(), slots, max_lines,
                               interface=interface)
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
    initializers, folded = extract_static_initializers(abc, names, cls, inst, static_slots)
    # instance fields and constants
    for trait in inst.traits:
        if trait.kind in (0, 6):
            out.extend(field_member(abc, names, trait, False).lines)
        elif trait.kind == 4:
            out.append(indent_text("// nested class %s -> class %d" %
                                   (names.short(trait.name), trait.class_index), 2))
    # constructor
    if not interface:
        m = abc.methods[inst.init] if 0 <= inst.init < len(abc.methods) else None
        out.append("")
        body, status = emit_method(abc, names, m, "public function %s" % short,
                                   slots, max_lines, with_return=False)
        stats.add(status)
        out.extend(body)
    # instance methods, getters, setters
    for trait in inst.traits:
        if trait.kind in TRAIT_METHODS:
            out.append("")
            member = trait_method(abc, names, trait, False, slots, max_lines, interface)
            stats.add(member.status)
            out.extend(member.lines)
    # static members
    if cls:
        for trait in cls.traits:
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
        # the static initializer, when it was not folded into the fields
        if not folded and 0 <= cls.init < len(abc.methods):
            cm = abc.methods[cls.init]
            if cm.body is not None and 0 <= cm.body < len(abc.bodies) \
                    and not trivial_body(abc.bodies[cm.body]):
                out.append("")
                body, status = emit_method(abc, names, cm,
                                           "private static function $cinit", static_slots,
                                           max_lines, with_return=False)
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
        if "." not in ref:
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


# -- files -----------------------------------------------------------------

def class_file(abc, index, block_name, max_lines):
    names = Names(abc)
    package, short = class_name_parts(abc, index, block_name)
    inst = abc.instances[index]
    flags = inst.flags
    interface = bool(flags & 0x04)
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
    imports = import_lines(names, package)
    if imports:
        lines.extend("    " + line for line in imports)
        lines.append("")
    if names.unresolved:
        for ref in sorted(names.unresolved)[:5]:
            lines.append("    // unresolved namespace, no import: %s" % ref)
        if len(names.unresolved) > 5:
            lines.append("    // ... %d more unresolved names" % (len(names.unresolved) - 5))
        lines.append("")
    lines.append("    " + head)
    lines.append("    {")
    lines.extend(members)
    lines.append("    }")
    lines.append("}")
    return "\n".join(lines) + "\n", stats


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
            if trait.kind in (0, 6):
                out.extend(field_member(abc, names, trait, False, indent=1).lines)
            elif trait.kind in (1, 2, 3, 5):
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
                out.extend(body)
            elif trait.kind == 4:
                continue   # the class file of that class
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
    errors: list = field(default_factory=list)
    per_file: list = field(default_factory=list)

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
                "errors": self.errors,
                "per_file": [s.as_json() for s in self.per_file]}


def safe_name(name):
    return re.sub(r"[^\w$.\-]+", "_", name).strip("._") or "script"


def write_file(outdir, package, name, text, used):
    base = Path(*package.split(".")) if package else Path()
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


def export_block(abc, block, outdir, summary, only_class, max_lines, used):
    block_name = block.name or ("abc%d" % block.index)
    if not abc.instances and not abc.scripts:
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


def main(argv=None):
    ap = argparse.ArgumentParser(
        prog="export_as3.py",
        description="Export a SWF's AVM2 (AS3) ABC blocks as readable AS3 text (partial).")
    ap.add_argument("input", help="a .swf (FWS/CWS) or a raw .abc file")
    ap.add_argument("outdir", help="where the .as files and summary.json go")
    ap.add_argument("--abc", type=int, metavar="N", help="only DoABC block N (0-based)")
    ap.add_argument("--class", dest="only_class", metavar="Name",
                    help="only this class (short, dotted or pkg::Name)")
    ap.add_argument("--max-method-lines", type=int, default=400, metavar="N",
                    help="cut a method body after N lines (default 400, 0 = no cut)")
    args = ap.parse_args(argv)
    max_lines = args.max_method_lines if args.max_method_lines > 0 else None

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
    used = set()
    for block in chosen:
        summary.blocks += 1
        abc = parse(block.data, source="%s #%d" % (args.input, block.index))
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
