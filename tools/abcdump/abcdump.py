#!/usr/bin/env python3
"""ABC (AVM2 bytecode container) inspector for SWF files: the constant pools,
classes, methods and P-code of every DoABC block.

    python tools/abcdump/abcdump.py INPUT.swf [--abc N] [--strings] [--classes] [--methods] [--pcode] [--json]
    python tools/abcdump/abcdump.py INPUT.swf --extract OUTDIR

Without a section flag a block's summary is printed. --abc N chooses one
DoABC block (0-based; all of them without it). --extract writes the selected
blocks as .abc files ("<index>_<name>.abc"). --json prints the whole parse of
each block as JSON (with --pcode also the code and its instructions).

    python tools/abcdump/abcdump.py game.swf --classes --methods
    python tools/abcdump/abcdump.py game.swf --strings | Select-String Sprite
    python tools/abcdump/abcdump.py game.swf --extract build/abc

A raw .abc file (the output of --extract) is read too: it is one block.
The SWF's tag stream comes from tools/avm1/swf.py (FWS/CWS only, as there);
DoABC (82: u32 flags, name, ABC) and the older DoAbc (72: ABC only) are read
here. Everything else in the SWF is skipped.
"""
import argparse
import json
import re
import struct
import sys
import zlib
from dataclasses import dataclass
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(HERE.parent / "avm1"))

from abcfile import (  # noqa: E402
    METHOD_FLAGS, MN_KINDS, NS_KINDS, escape_string, parse,
)
from avm2_ops import disassemble  # noqa: E402
from swf import read_rect, tag_stream  # noqa: E402

CLASS_FLAGS = [(0x01, "sealed"), (0x02, "final"), (0x04, "interface"), (0x08, "protected-ns")]


@dataclass
class AbcBlock:
    index: int
    tag: int                 # 82 DoABC/DoABC2, 72 DoAbc, 0 a raw .abc file
    place: str               # "root", "root/sprite 3"
    offset: int              # in that tag stream
    flags: int = None
    name: str = ""
    data: bytes = b""
    error: str = None


# -- SWF -------------------------------------------------------------------
def swf_tag_stream(path):
    """the SWF's whole tag stream (root and sprites), or ValueError"""
    data = Path(path).read_bytes()
    if len(data) < 8:
        raise ValueError("shorter than a SWF header")
    sig = data[:3]
    if sig == b"CWS":
        try:
            body = zlib.decompress(data[8:])
        except zlib.error as e:
            raise ValueError("CWS body does not inflate: %s" % e)
    elif sig == b"FWS":
        body = data[8:]
    elif sig == b"ZWS":
        # the 8-byte header, the compressed length (u32), the 5 LZMA properties
        # bytes, then a raw LZMA1 stream (as swfexport.decompress)
        import lzma
        if len(data) < 17:
            raise ValueError("ZWS shorter than its header")
        size = struct.unpack_from("<I", data, 8)[0]
        stream = data[12:12 + size]
        if len(stream) < 5:
            raise ValueError("ZWS with a compressed length of %d" % size)
        props, dict_size = stream[0], struct.unpack_from("<I", stream, 1)[0]
        filters = [{"id": lzma.FILTER_LZMA1, "dict_size": max(dict_size, 4096),
                    "lc": props % 9, "lp": (props // 9) % 5, "pb": props // 45}]
        body = lzma.LZMADecompressor(format=lzma.FORMAT_RAW, filters=filters).decompress(stream[5:])
    else:
        raise ValueError("%r is not read (FWS, CWS or ZWS)" % sig)
    if len(body) < 5:
        raise ValueError("SWF body shorter than its frame header")
    _w, _h, at = read_rect(body, 0)
    return body[at + 4:]


def iter_tags(body, place="root"):
    """(Tag, place) of a tag stream and of every DefineSprite inside it"""
    stack = [(body, place)]
    while stack:
        data, where = stack.pop()
        for t in tag_stream(data):
            yield t, where
            if t.code == 39 and len(t.body) >= 4:   # DefineSprite: id, frames, tags
                sid = struct.unpack_from("<H", t.body, 0)[0]
                stack.append((t.body[4:], "%s/sprite %d" % (where, sid)))


def abc_blocks(path):
    """-> [AbcBlock]: every DoABC/DoAbc tag of a SWF, or the file as one raw ABC"""
    path = Path(path)
    data = path.read_bytes()
    if data[:3] not in (b"FWS", b"CWS", b"ZWS"):
        return [AbcBlock(0, 0, "file", 0, name=path.stem, data=data)]
    blocks = []
    for t, place in iter_tags(swf_tag_stream(path)):
        if t.code not in (72, 82):
            continue
        b = AbcBlock(len(blocks), t.code, place, t.offset)
        if t.code == 82:   # DoABC: u32 flags, NUL-terminated name, ABC
            if len(t.body) < 4:
                b.error = "DoABC shorter than its flags (%d bytes)" % len(t.body)
                blocks.append(b)
                continue
            b.flags = struct.unpack_from("<I", t.body, 0)[0]
            rest = t.body[4:]
            nul = rest.find(b"\0")
            if nul < 0:
                b.error = "DoABC name has no end: the rest is read as ABC"
                b.data = rest
            else:
                b.name = rest[:nul].decode("utf-8", "replace")
                b.data = rest[nul + 1:]
        else:              # DoAbc (SWF 9): the ABC bytes only
            b.data = t.body
        blocks.append(b)
    return blocks


def extract(blocks, outdir):
    outdir = Path(outdir)
    outdir.mkdir(parents=True, exist_ok=True)
    written = []
    for b in blocks:
        base = re.sub(r"[^\w.\-]+", "_", b.name).strip("._") or ("DoABC" if b.tag == 82 else "DoAbc")
        p = outdir / ("%03d_%s.abc" % (b.index, base[:60]))
        p.write_bytes(b.data)
        written.append(p)
    return written


# -- names -----------------------------------------------------------------
def flag_names(value, table):
    return [name for bit, name in table if value & bit]


def namespace_full(pool, i):
    if i <= 0 or i >= len(pool.namespaces) or pool.namespaces[i] is None:
        return ""
    ns = pool.namespaces[i]
    return "%s:%s" % (NS_KINDS.get(ns.kind, "kind0x%02X" % ns.kind), pool.string(ns.name))


def method_sig(abc, m):
    parts = []
    first_opt = m.param_count - len(m.optional)
    for i in range(m.param_count):
        t = m.param_types[i] if i < len(m.param_types) else 0
        s = abc.type_name(t)
        if i >= first_opt and m.optional:
            vi, vk = m.optional[i - first_opt]
            s += " = %s" % abc.value_text(vi, vk)
        if i < len(m.param_names):
            s = "%s: %s" % (abc.string(m.param_names[i]), s)
        parts.append(s)
    return "%s(%s) : %s" % (abc.string(m.name), ", ".join(parts), abc.type_name(m.return_type))


def trait_text(abc, t):
    name = abc.multiname(t.name)
    k = t.kind
    if k in (0, 6):
        s = "%s #%d %s: %s" % (t.kind_name, t.slot_id, name, abc.type_name(t.type_name))
        if t.value is not None:
            s += " = %s" % abc.value_text(t.value[0], t.value[1])
    elif k in (1, 2, 3):
        s = "%s %s -> m%d (disp %d)" % (t.kind_name, name, t.method, t.disp_id)
    elif k == 4:
        s = "class %s -> class %d (slot %d)" % (name, t.class_index, t.slot_id)
    elif k == 5:
        s = "function %s -> m%d (slot %d)" % (name, t.function, t.slot_id)
    else:
        s = "%s %s" % (t.kind_name, name)
    attrs = []
    if t.flags & 0x10:
        attrs.append("final")
    if t.flags & 0x20:
        attrs.append("override")
    if t.metadata:
        attrs.append("metadata %s" % ",".join(str(x) for x in t.metadata))
    if attrs:
        s += " [%s]" % " ".join(attrs)
    return s


# -- text output -----------------------------------------------------------
def show_summary(abc):
    p = abc.pool
    print("   pools: %d ints, %d uints, %d doubles, %d strings, %d namespaces, "
          "%d namespace sets, %d multinames" %
          (max(0, len(p.ints) - 1), max(0, len(p.uints) - 1), max(0, len(p.doubles) - 1),
           max(0, len(p.strings) - 1), max(0, len(p.namespaces) - 1),
           max(0, len(p.ns_sets) - 1), max(0, len(p.multinames) - 1)))
    print("   methods %d, metadata %d, classes %d, scripts %d, method bodies %d" %
          (len(abc.methods), len(abc.metadata), len(abc.instances), len(abc.scripts), len(abc.bodies)))
    names = [abc.class_name(i) for i in range(min(len(abc.instances), 10))]
    if names:
        print("   classes: %s%s" % (", ".join(names), ", ..." if len(abc.instances) > 10 else ""))


def show_strings(abc):
    strings = abc.pool.strings
    print("   strings: %d entries (index 0 is the implicit empty string)" % max(0, len(strings) - 1))
    for i, s in enumerate(strings):
        print("      [%d] %s" % (i, escape_string(s)))


def show_classes(abc):
    for i, inst in enumerate(abc.instances):
        cls = abc.classes[i] if i < len(abc.classes) else None
        line = "   class %d: %s" % (i, abc.multiname(inst.name))
        if inst.super_name:
            line += " extends %s" % abc.multiname(inst.super_name)
        if inst.interfaces:
            line += " implements %s" % ", ".join(abc.multiname(x) for x in inst.interfaces)
        print(line)
        flags = flag_names(inst.flags, CLASS_FLAGS)
        if flags:
            print("       flags: %s" % " ".join(flags))
        print("       ctor m%d, static init %s" % (inst.init, "m%d" % cls.init if cls else "?"))
        for t in inst.traits:
            print("       instance trait %s" % trait_text(abc, t))
        if cls:
            for t in cls.traits:
                print("       static trait   %s" % trait_text(abc, t))


def show_methods(abc):
    for m in abc.methods:
        flags = flag_names(m.flags, METHOD_FLAGS)
        print("   [%3d] %s%s%s" % (m.index, method_sig(abc, m),
                                   " [%s]" % " ".join(flags) if flags else "",
                                   " body %d" % m.body if m.body is not None else ""))


def operand_text(abc, kind, value, offset):
    if kind == "branch":
        # relative to the end of the branch (1 opcode byte + 3 offset bytes), as the AVM2 counts it
        return "%+d -> %d" % (value, offset + 4 + value)
    if kind == "switch":
        default, targets = value
        parts = ["default %+d -> %d" % (default, offset + default)]
        parts += ["%+d -> %d" % (t, offset + t) for t in targets]
        return "; ".join(parts)
    if kind == "multiname":
        return "#%d %s" % (value, abc.multiname(value))
    if kind == "string":
        return "#%d %s" % (value, escape_string(abc.string(value)))
    if kind == "namespace":
        return "#%d %s" % (value, namespace_full(abc.pool, value) or "?")
    if kind == "method":
        return "m%d %s" % (value, abc.method_name(value))
    if kind == "class":
        return "class %d %s" % (value, abc.class_name(value))
    if kind == "exception":
        return "catch %d" % value
    if kind == "int":
        return "#%d %d" % (value, abc.pool.int_at(value))
    if kind == "uint":
        return "#%d %d" % (value, abc.pool.uint_at(value))
    if kind == "double":
        return "#%d %r" % (value, abc.pool.double_at(value))
    return str(value)


def instruction_line(abc, ins):
    if ins.name is None:
        return "%6d  %-16s %s" % (ins.offset, "<unknown 0x%02X>" % ins.opcode, ins.raw.hex())
    detail = ", ".join(operand_text(abc, k, v, ins.offset) for k, v in ins.operands)
    return "%6d  %-16s %s" % (ins.offset, ins.name, detail)


def show_bodies(abc):
    for b in abc.bodies:
        print("   body %d: m%d %s  max_stack %d, locals %d, scope %d..%d, "
              "code %d bytes, %d exceptions" %
              (b.index, b.method, abc.method_name(b.method), b.max_stack, b.local_count,
               b.init_scope_depth, b.max_scope_depth, len(b.code), len(b.exceptions)))
        for e in b.exceptions:
            print("       catch %d..%d -> %d type %s var %s" %
                  (e.from_offset, e.to_offset, e.target_offset,
                   abc.multiname(e.type_name), abc.multiname(e.var_name)))
        for t in b.traits:
            print("       trait %s" % trait_text(abc, t))
        instructions, errors = disassemble(b.code)
        for ins in instructions:
            print("      " + instruction_line(abc, ins))
        for at, why in errors:
            print("       ERROR +%d: %s" % (at, why))


def show_block(abc, block, args):
    tag = {82: "DoABC", 72: "DoAbc", 0: "ABC"}[block.tag]
    extra = ""
    if block.tag == 82 and block.flags is not None:
        extra = " flags=0x%08X name=%s" % (block.flags, escape_string(block.name))
    print("== %s #%d at %s +%d: %d bytes%s" %
          (tag, block.index, block.place, block.offset, len(block.data), extra))
    if block.error:
        print("   ERROR %s" % block.error)
    print("   ABC %d.%d" % (abc.major, abc.minor))
    if args.strings:
        show_strings(abc)
    if args.classes:
        show_classes(abc)
    if args.methods:
        show_methods(abc)
    if args.pcode:
        show_bodies(abc)
    if not (args.strings or args.classes or args.methods or args.pcode):
        show_summary(abc)
    for where, why in abc.errors:
        print("   ERROR %s: %s" % (where, why))


# -- JSON ------------------------------------------------------------------
def double_json(v):
    if v != v or v in (float("inf"), float("-inf")):
        return repr(v)
    return v


def namespace_json(pool, i):
    ns = pool.namespaces[i] if i < len(pool.namespaces) else None
    if ns is None:
        return None
    return {"kind": ns.kind, "kind_name": NS_KINDS.get(ns.kind, "0x%02X" % ns.kind),
            "name": ns.name, "uri": pool.string(ns.name)}


def multiname_json(pool, i):
    mn = pool.multinames[i] if i < len(pool.multinames) else None
    if mn is None:
        return None
    d = {"kind": mn.kind, "kind_name": MN_KINDS.get(mn.kind, "0x%02X" % mn.kind),
         "resolved": pool.multiname_text(i)}
    if mn.kind in (0x07, 0x0D, 0x09, 0x0E, 0x0F, 0x10, 0x11, 0x12, 0x1B, 0x1C, 0x1D):
        d["name"] = mn.name
        d["name_text"] = pool.string(mn.name)
    if mn.kind in (0x07, 0x0D):
        d["namespace"] = mn.ns
    if mn.kind in (0x09, 0x0E, 0x1B, 0x1C):
        d["namespace_set"] = mn.ns_set
    if mn.kind == 0x1D:
        d["parameters"] = mn.params
    return d


def method_json(abc, m):
    return {
        "index": m.index,
        "name": m.name, "name_text": abc.string(m.name),
        "param_count": m.param_count,
        "return_type": m.return_type, "return_type_text": abc.type_name(m.return_type),
        "param_types": m.param_types,
        "param_types_text": [abc.type_name(t) for t in m.param_types],
        "flags": m.flags, "flag_names": flag_names(m.flags, METHOD_FLAGS),
        "optional": [{"value": v, "kind": k, "text": abc.value_text(v, k)} for v, k in m.optional],
        "param_names": m.param_names,
        "body": m.body,
    }


def trait_json(abc, t):
    d = {
        "name": t.name, "name_text": abc.multiname(t.name),
        "kind": t.kind, "kind_name": t.kind_name, "flags": t.flags,
        "final": bool(t.flags & 0x10), "override": bool(t.flags & 0x20),
    }
    if t.slot_id is not None:
        d["slot_id"] = t.slot_id
    if t.type_name is not None:
        d["type_name"] = t.type_name
        d["type_text"] = abc.type_name(t.type_name)
    if t.value is not None:
        d["value"] = {"index": t.value[0], "kind": t.value[1], "text": abc.value_text(*t.value)}
    if t.method is not None:
        d["method"] = t.method
        d["method_name"] = abc.method_name(t.method)
        d["disp_id"] = t.disp_id
    if t.class_index is not None:
        d["class"] = t.class_index
    if t.function is not None:
        d["function"] = t.function
    if t.metadata:
        d["metadata"] = t.metadata
    return d


def class_json(abc, i):
    inst = abc.instances[i]
    cls = abc.classes[i] if i < len(abc.classes) else None
    return {
        "index": i,
        "name": inst.name, "name_text": abc.multiname(inst.name),
        "super": inst.super_name,
        "super_text": abc.multiname(inst.super_name) if inst.super_name else "",
        "flags": inst.flags, "flag_names": flag_names(inst.flags, CLASS_FLAGS),
        "protected_ns": inst.protected_ns,
        "interfaces": inst.interfaces,
        "interfaces_text": [abc.multiname(x) for x in inst.interfaces],
        "iinit": inst.init, "cinit": cls.init if cls else None,
        "traits": [trait_json(abc, t) for t in inst.traits],
        "class_traits": [trait_json(abc, t) for t in cls.traits] if cls else [],
    }


def body_json(abc, b, with_pcode):
    d = {
        "index": b.index, "method": b.method, "method_name": abc.method_name(b.method),
        "max_stack": b.max_stack, "local_count": b.local_count,
        "init_scope_depth": b.init_scope_depth, "max_scope_depth": b.max_scope_depth,
        "code_size": len(b.code),
        "exceptions": [{"from": e.from_offset, "to": e.to_offset, "target": e.target_offset,
                        "type": e.type_name, "type_text": abc.multiname(e.type_name),
                        "var": e.var_name, "var_text": abc.multiname(e.var_name)}
                       for e in b.exceptions],
        "traits": [trait_json(abc, t) for t in b.traits],
    }
    if with_pcode:
        instructions, errors = disassemble(b.code)
        d["code"] = b.code.hex()
        d["instructions"] = [
            {"offset": ins.offset, "opcode": ins.opcode, "name": ins.name,
             "operands": [{"kind": k, "value": v} for k, v in ins.operands], "size": ins.size}
            for ins in instructions]
        d["pcode_errors"] = [{"offset": at, "why": why} for at, why in errors]
    return d


def abc_json(abc, with_pcode):
    p = abc.pool
    return {
        "version": {"major": abc.major, "minor": abc.minor},
        "trailing_bytes": abc.trailing,
        "errors": [{"where": w, "why": y} for w, y in abc.errors],
        "counts": {
            "ints": max(0, len(p.ints) - 1), "uints": max(0, len(p.uints) - 1),
            "doubles": max(0, len(p.doubles) - 1), "strings": max(0, len(p.strings) - 1),
            "namespaces": max(0, len(p.namespaces) - 1),
            "namespace_sets": max(0, len(p.ns_sets) - 1),
            "multinames": max(0, len(p.multinames) - 1),
            "methods": len(abc.methods), "metadata": len(abc.metadata),
            "instances": len(abc.instances), "classes": len(abc.classes),
            "scripts": len(abc.scripts), "method_bodies": len(abc.bodies),
        },
        "pools": {
            "ints": p.ints, "uints": p.uints,
            "doubles": [double_json(v) for v in p.doubles],
            "strings": p.strings,
            "namespaces": [namespace_json(p, i) for i in range(len(p.namespaces))],
            "namespace_sets": p.ns_sets,
            "multinames": [multiname_json(p, i) for i in range(len(p.multinames))],
        },
        "methods": [method_json(abc, m) for m in abc.methods],
        "metadata": [{"index": md.index, "name": md.name, "name_text": abc.string(md.name),
                      "items": [{"key": k, "key_text": abc.string(k),
                                 "value": v, "value_text": abc.string(v)}
                                for k, v in md.items]} for md in abc.metadata],
        "classes": [class_json(abc, i) for i in range(len(abc.instances))],
        "scripts": [{"index": s.index, "init": s.init,
                     "init_method_name": abc.method_name(s.init),
                     "traits": [trait_json(abc, t) for t in s.traits]} for s in abc.scripts],
        "method_bodies": [body_json(abc, b, with_pcode) for b in abc.bodies],
    }


def block_json(abc, block, with_pcode):
    return {
        "index": block.index, "tag": block.tag,
        "tag_name": {82: "DoABC", 72: "DoAbc", 0: "ABC"}[block.tag],
        "place": block.place, "offset": block.offset,
        "flags": block.flags, "name": block.name,
        "abc_size": len(block.data), "read_error": block.error,
        "abc": abc_json(abc, with_pcode),
    }


# -- main ------------------------------------------------------------------
def main(argv=None):
    ap = argparse.ArgumentParser(
        prog="abcdump.py",
        description="ABC (AVM2) inspector for SWF files: pools, classes, methods, P-code.")
    ap.add_argument("input", help="a .swf (FWS/CWS) or a raw .abc file")
    ap.add_argument("--abc", type=int, metavar="N", help="only DoABC block N (0-based)")
    ap.add_argument("--strings", action="store_true", help="print the string constant pool")
    ap.add_argument("--classes", action="store_true",
                    help="print class / instance names, base classes, interfaces and traits")
    ap.add_argument("--methods", action="store_true", help="print method signatures")
    ap.add_argument("--pcode", action="store_true", help="disassemble the method bodies")
    ap.add_argument("--json", action="store_true", help="print everything as JSON")
    ap.add_argument("--extract", metavar="OUTDIR", help="write the DoABC blocks as .abc files")
    args = ap.parse_args(argv)

    try:
        blocks = abc_blocks(args.input)
    except (OSError, ValueError, IndexError) as e:
        print("abcdump: %s: %s" % (args.input, e), file=sys.stderr)
        return 1
    if args.abc is not None:
        if not 0 <= args.abc < len(blocks):
            print("abcdump: --abc %d: %s has %d DoABC block(s)" %
                  (args.abc, args.input, len(blocks)), file=sys.stderr)
            return 2
        chosen = [blocks[args.abc]]
    else:
        chosen = blocks
    if not blocks:
        print("%s: no DoABC tags (an AS2/AVM1 movie?)" % args.input)
        return 0
    if args.extract:
        for p in extract(chosen, args.extract):
            print("wrote %s" % p)
    if args.json:
        doc = {"input": str(args.input), "doabc_count": len(blocks),
               "blocks": [block_json(parse(b.data, source="%s #%d" % (args.input, b.index)),
                                     b, args.pcode) for b in chosen]}
        print(json.dumps(doc, indent=2, ensure_ascii=False))
        return 0
    for b in chosen:
        show_block(parse(b.data, source="%s #%d" % (args.input, b.index)), b, args)
    return 0


if __name__ == "__main__":
    sys.exit(main())
