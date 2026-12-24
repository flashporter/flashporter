"""AVM2 method bodies to AS3-like statements with a symbolic stack.

    from decompile import MethodEmitter
    em = MethodEmitter(names, abc, body, method, local_names, slots)
    lines, status, info = em.run()

The emitter follows the operand stack: a value keeps its AS3 text and the
precedence it was built with. Branch offsets in AVM2 count from the end of the
branch instruction (a lookupswitch's from its start). An `if` becomes a block
when the range it covers is stack-balanced and has no other entry; otherwise it
stays a label and `goto`. An instruction that is not reconstructed becomes a
`// pcode:` comment with the raw disassembly, never a silent drop.

status: "full" (every instruction reconstructed), "partial" (some fell back or
the stack had to be repaired) or "failed" (nothing could be emitted).
"""
from dataclasses import dataclass
import re

import abcdump
from as3names import IDENT, is_name, number_text, quote
from avm2_ops import disassemble

# expression precedence, high binds tighter
P_ATOM = 100
P_MEMBER = 90
P_UNARY = 80
P_MUL = 70
P_ADD = 60
P_SHIFT = 55
P_REL = 50
P_EQ = 40
P_BITAND = 35
P_BITXOR = 34
P_BITOR = 33
P_AND = 30
P_OR = 20


@dataclass
class Value:
    """one symbolic stack value: its AS3 text and how tightly it binds"""
    text: str
    prec: int = P_ATOM
    kind: str = "value"    # value, str, num, local, member, call, new, scope, global, unknown
    raw: object = None


EFFECT_KINDS = ("call", "new", "delete", "assign", "member", "function")


def has_effect(v):
    return getattr(v, "effect", False) or getattr(v, "kind", None) in EFFECT_KINDS


def paren(v, prec):
    return "(%s)" % v.text if v.prec < prec else v.text


def binary(a, op, b, prec):
    r = Value("%s %s %s" % (paren(a, prec), op, paren(b, prec + 1)), prec)
    r.bin = (a, op, b)       # for `x op= y` (body.py emit)
    if has_effect(a) or has_effect(b):
        r.effect = True
    return r


def not_value(v):
    if v.prec == P_UNARY and v.text.startswith("!"):
        inner = v.text[1:]
        if inner.startswith("(") and inner.endswith(")"):
            inner = inner[1:-1]
        flipped = _flip_comparison(inner)
        return Value(flipped, P_EQ if flipped != inner else P_UNARY)
    if v.prec in (P_EQ, P_REL):
        flipped = _flip_comparison(v.text)
        if flipped != v.text:
            return Value(flipped, v.prec)
    return Value("!(%s)" % v.text, P_UNARY)


_NEGATED = [("===", "!=="), ("!==", "==="), ("==", "!="), ("!=", "=="),
            ("<=", ">"), (">=", "<"), ("<", ">="), (">", "<=")]


def _flip_comparison(text):
    """a == b -> a != b, when the text holds exactly one comparison"""
    hits = [(op, neg) for op, neg in _NEGATED if text.count(" %s " % op)]
    if len(hits) == 1 and text.count(" %s " % hits[0][0]) == 1:
        op, neg = hits[0]
        return text.replace(" %s " % op, " %s " % neg, 1)
    return text


def strip_bool(v):
    """Boolean(Boolean(x)) -> x, for the dup/convertb short-circuit pattern"""
    while v.text.startswith("Boolean(") and v.text.endswith(")"):
        v = Value(v.text[8:-1], P_MEMBER, "value")
    return v


UNKNOWN = Value("/*?*/", kind="unknown")


# ---- stack shapes --------------------------------------------------------

SIMPLE_SHAPES = {
    "nop": (0, 0), "bkpt": (0, 0), "label": (0, 0), "timestamp": (0, 0),
    "debug": (0, 0), "debugline": (0, 0), "debugfile": (0, 0), "bkptline": (0, 0),
    "dxns": (0, 0), "dxnslate": (1, 0), "kill": (0, 0),
    "throw": (1, 0), "returnvalue": (1, 0), "returnvoid": (0, 0),
    "pop": (1, 0), "dup": (0, 1), "swap": (0, 0),
    "pushnull": (0, 1), "pushundefined": (0, 1), "pushtrue": (0, 1),
    "pushfalse": (0, 1), "pushnan": (0, 1), "pushbyte": (0, 1),
    "pushshort": (0, 1), "pushstring": (0, 1), "pushint": (0, 1),
    "pushuint": (0, 1), "pushdouble": (0, 1), "pushnamespace": (0, 1),
    "pushscope": (1, 0), "pushwith": (1, 0), "popscope": (0, 0),
    "getlocal": (0, 1), "setlocal": (1, 0),
    "getlocal_0": (0, 1), "getlocal_1": (0, 1), "getlocal_2": (0, 1), "getlocal_3": (0, 1),
    "setlocal_0": (1, 0), "setlocal_1": (1, 0), "setlocal_2": (1, 0), "setlocal_3": (1, 0),
    "getglobalscope": (0, 1), "getscopeobject": (0, 1), "getouterscope": (0, 1),
    "getproperty": (1, 1), "setproperty": (2, 0), "initproperty": (2, 0),
    "deleteproperty": (1, 1), "getdescendants": (1, 1),
    "getsuper": (1, 1), "setsuper": (2, 0),
    "getslot": (1, 1), "setslot": (2, 0), "getglobalslot": (0, 1), "setglobalslot": (1, 0),
    "coerce": (1, 1), "coerce_b": (1, 1), "coerce_a": (1, 1), "coerce_i": (1, 1),
    "coerce_d": (1, 1), "coerce_s": (1, 1), "coerce_u": (1, 1), "coerce_o": (1, 1),
    "convertb": (1, 1), "converti": (1, 1), "convertu": (1, 1), "convertd": (1, 1),
    "converts": (1, 1), "converto": (1, 1),
    "astype": (1, 1), "astypelate": (2, 1), "istype": (1, 1), "istypelate": (2, 1),
    "checkfilter": (1, 1), "escxattr": (1, 1), "escxelem": (1, 1),
    "negate": (1, 1), "negate_i": (1, 1), "increment": (1, 1), "decrement": (1, 1),
    "increment_i": (1, 1), "decrement_i": (1, 1),
    "inclocal": (0, 0), "declocal": (0, 0), "inclocal_i": (0, 0), "declocal_i": (0, 0),
    "typeof": (1, 1), "not": (1, 1), "bitnot": (1, 1),
    "sxi1": (1, 1), "sxi8": (1, 1), "sxi16": (1, 1),
    "add": (2, 1), "subtract": (2, 1), "multiply": (2, 1), "divide": (2, 1),
    "modulo": (2, 1), "lshift": (2, 1), "rshift": (2, 1), "urshift": (2, 1),
    "bitand": (2, 1), "bitor": (2, 1), "bitxor": (2, 1),
    "equals": (2, 1), "strictequals": (2, 1), "lessthan": (2, 1), "lessequals": (2, 1),
    "greaterthan": (2, 1), "greaterequals": (2, 1), "instanceof": (2, 1), "in": (2, 1),
    "add_i": (2, 1), "subtract_i": (2, 1), "multiply_i": (2, 1),
    "li8": (1, 1), "li16": (1, 1), "li32": (1, 1), "lf32": (1, 1), "lf64": (1, 1),
    "si8": (2, 0), "si16": (2, 0), "si32": (2, 0), "sf32": (2, 0), "sf64": (2, 0),
    "newfunction": (0, 1), "newclass": (1, 1), "newactivation": (0, 1),
    "findpropstrict": (0, 1), "findproperty": (0, 1), "finddef": (0, 1), "getlex": (0, 1),
    "hasnext": (2, 1), "hasnext2": (0, 1), "nextname": (2, 1), "nextvalue": (2, 1),
    "jump": (0, 0), "lookupswitch": (1, 0),
    "iftrue": (1, 0), "iffalse": (1, 0), "ifnlt": (2, 0), "ifnle": (2, 0),
    "ifngt": (2, 0), "ifnge": (2, 0), "ifeq": (2, 0), "ifne": (2, 0), "iflt": (2, 0),
    "ifle": (2, 0), "ifgt": (2, 0), "ifge": (2, 0), "ifstricteq": (2, 0),
    "ifstrictne": (2, 0),
}


def _argc(ins):
    return ins.operands[-1][1] if ins.operands else 0


def stack_shape(ins):
    """(pops, pushes) of one instruction, or None when not known"""
    n = ins.name
    if n is None:
        return None
    if n in SIMPLE_SHAPES:
        return SIMPLE_SHAPES[n]
    argc = _argc(ins)
    if n in ("callproperty", "callproplex"):
        return (argc + 1, 1)
    if n == "call":              # function, receiver, arguments
        return (argc + 2, 1)
    if n == "callpropvoid":
        return (argc + 1, 0)
    if n in ("callstatic", "callmethod"):     # the receiver, arguments
        return (argc + 1, 1)
    if n == "callsuper":
        return (argc + 1, 1)
    if n == "callsupervoid":
        return (argc + 1, 0)
    if n in ("construct", "constructprop"):
        return (argc + 1, 1)
    if n == "constructsuper":
        return (argc + 1, 0)
    if n == "applytype":
        return (argc + 1, 1)
    if n == "newobject":
        return (2 * argc, 1)
    if n == "newarray":
        return (argc, 1)
    if n == "newcatch":
        return (0, 1)
    return None


COND1 = {"iftrue", "iffalse", "ifnlt", "ifnle", "ifngt", "ifnge"}
COND2 = {"ifeq", "ifne", "iflt", "ifle", "ifgt", "ifge", "ifstricteq", "ifstrictne"}
COND = COND1 | COND2

COND2_OPS = {
    "ifeq": ("==", P_EQ), "ifne": ("!=", P_EQ),
    "iflt": ("<", P_REL), "ifle": ("<=", P_REL),
    "ifgt": (">", P_REL), "ifge": (">=", P_REL),
    "ifstricteq": ("===", P_EQ), "ifstrictne": ("!==", P_EQ),
}

BINARY_OPS = {
    "add": ("+", P_ADD), "subtract": ("-", P_ADD), "multiply": ("*", P_MUL),
    "divide": ("/", P_MUL), "modulo": ("%", P_MUL),
    "lshift": ("<<", P_SHIFT), "rshift": (">>", P_SHIFT), "urshift": (">>>", P_SHIFT),
    "bitand": ("&", P_BITAND), "bitor": ("|", P_BITOR), "bitxor": ("^", P_BITXOR),
    "equals": ("==", P_EQ), "strictequals": ("===", P_EQ),
    "lessthan": ("<", P_REL), "lessequals": ("<=", P_REL),
    "greaterthan": (">", P_REL), "greaterequals": (">=", P_REL),
    "instanceof": ("instanceof", P_REL), "in": ("in", P_REL),
    "add_i": ("+", P_ADD), "subtract_i": ("-", P_ADD), "multiply_i": ("*", P_MUL),
}

SKIP = {"nop", "label", "bkpt", "debug", "debugline", "debugfile", "bkptline",
        "timestamp", "dxns", "kill", "popscope"}

RUNTIME_NAME_KINDS = (0x0F, 0x10, 0x11, 0x12, 0x1B, 0x1C)
ATTRIBUTE_KINDS = (0x0D, 0x0E, 0x10, 0x12, 0x1C)


def debug_names(abc, instructions, local_count):
    """local index -> name from the `debug` opcodes (register N there is local N+1). Not a name that the body looks up in
    its scopes: a local of that name would be found instead (a scrambler gives a class and a local one name)"""
    names = {}
    looked_up = set()
    for ins in instructions:
        if ins.name in ("getlex", "findpropstrict", "findproperty", "finddef") and ins.operands:
            mn = ins.operands[0][1]
            if 0 < mn < len(abc.pool.multinames) and getattr(abc.pool.multinames[mn], "name", None):
                looked_up.add(abc.string(abc.pool.multinames[mn].name))
    for ins in instructions:
        if ins.name != "debug" or len(ins.operands) != 4:
            continue
        kind, name_index, reg = ins.operands[0][1], ins.operands[1][1], ins.operands[2][1]
        name = abc.string(name_index)
        k = reg + 1
        if kind == 1 and is_name(name) and name not in looked_up and k < local_count:
            names.setdefault(k, name)
    return names


GLOBAL_SCOPE = "/*global scope*/"


class MethodEmitter:
    """one method body, walked with a symbolic stack"""

    MAX_DEPTH = 40

    def __init__(self, names, abc, body, method, local_names, slots=None):
        self.names = names
        self.abc = abc
        self.body = body
        self.method = method
        self.local_names = list(local_names)
        self.slots = slots or {}
        self.global_slots = {}      # slot id -> name in the script object (getglobalscope; getslot)
        self.ins, errors = disassemble(body.code)
        self._read_debug_names()
        self.index_of = {ins.offset: k for k, ins in enumerate(self.ins)}
        self.bad_offsets = {at for at, _why in errors}
        self.errors = errors
        self.targets = {}       # instruction index -> set of target indexes
        self.edges = []         # (source index or -1, target index)
        self.exception_targets = set()
        self._collect_edges()
        self.depths, self.depth_notes = self._compute_depths()
        self.used = set()
        self.pass_labels = False
        self.after_if = 0
        self.after_loop = 0
        self.after_try = 0
        self.in_try = False
        self.in_loop = False
        self.rebuilt_exceptions = set()
        self.catch_names = {}
        self.is_target = {t for _src, t in self.edges}

    # -- control flow tables ----------------------------------------------

    def _read_debug_names(self):
        """the `debug` opcodes name the locals: register N there is local N+1"""
        for k, name in debug_names(self.abc, self.ins, self.body.local_count).items():
            while len(self.local_names) <= k:
                self.local_names.append(None)
            cur = self.local_names[k]
            if not cur or cur.startswith(("arg", "local")):
                self.local_names[k] = name

    def _target_offsets(self, ins):
        if ins.name in COND and ins.operands:
            yield ins.offset + ins.size + ins.operands[0][1]
        elif ins.name == "jump" and ins.operands:
            yield ins.offset + ins.size + ins.operands[0][1]
        elif ins.name == "lookupswitch" and ins.operands:
            default, targets = ins.operands[0][1]
            yield ins.offset + default
            for delta in targets:
                yield ins.offset + delta

    def _collect_edges(self):
        for k, ins in enumerate(self.ins):
            for offset in self._target_offsets(ins):
                t = self.index_of.get(offset)
                if t is None:
                    continue
                self.targets.setdefault(k, set()).add(t)
                self.edges.append((k, t))
        for e in self.body.exceptions:
            t = self.index_of.get(e.target_offset)
            if t is not None:
                self.edges.append((-1, t))
                self.exception_targets.add(t)

    def _compute_depths(self):
        """stack depth at each instruction, from a worklist over the edges"""
        depths = {}
        notes = []
        if self.ins:
            depths[0] = 0
        for t in self.exception_targets:
            depths.setdefault(t, 1)
        work = list(depths)
        while work:
            k = work.pop()
            d = depths[k]
            shape = self.shape(self.ins[k])
            if shape is None:
                continue
            pops, pushes = shape
            nd = d - pops + pushes
            if nd < 0:
                notes.append((self.ins[k].offset,
                              "negative stack depth at +%d" % self.ins[k].offset))
                nd = 0
            name = self.ins[k].name
            if name in COND or name in ("jump", "lookupswitch"):
                succ = list(self.targets.get(k, ()))
                if name in COND:
                    succ.append(k + 1)
            elif name in ("returnvalue", "returnvoid", "throw"):
                succ = []
            else:
                succ = [k + 1]
            for s in succ:
                if s >= len(self.ins):
                    continue
                if s not in depths:
                    depths[s] = nd
                    work.append(s)
                elif depths[s] != nd:
                    notes.append((self.ins[s].offset,
                                  "stack depth %d vs %d at +%d" %
                                  (depths[s], nd, self.ins[s].offset)))
        notes.sort()
        return depths, [message for _offset, message in notes]

    def range_ok(self, a, b):
        """no branch of [a, b) leaves it, no branch from outside enters it"""
        if a >= b:
            return True
        for src in range(a, b):
            for t in self.targets.get(src, ()):
                if not (a <= t <= b):
                    return False
        for src, tgt in self.edges:
            if a < tgt < b and not (a <= src < b):
                return False
        return True

    def net_effect(self, a, b):
        total = 0
        for k in range(a, b):
            shape = self.shape(self.ins[k])
            if shape is None:
                return None
            total += shape[1] - shape[0]
        return total

    def final_jump_only(self, a, b, join):
        """only the jump at b-1 targets join, no other instruction of [a, b)"""
        for src in range(a, b):
            for t in self.targets.get(src, ()):
                if t == join and src != b - 1:
                    return False
        return True

    # -- small helpers ----------------------------------------------------

    def ind(self, indent):
        return "    " * indent

    def offset_of(self, stop):
        if stop < len(self.ins):
            return self.ins[stop].offset
        return self.ins[-1].offset + self.ins[-1].size if self.ins else 0

    def use_label(self, offset):
        self.used.add(offset)

    def record_branch(self, offset):
        """keep the stack a branch arrives with, to merge it at its label"""
        values = [Value(v.text, v.prec, v.kind, v.raw) for v in self.stack]
        if offset in self.emitted_labels:
            old = self.label_stacks.get(offset)
            if old is not None and [v.text for v in old] != [v.text for v in values]:
                self.note("stack differs at L%d" % offset)
            return
        self.snapshots.setdefault(offset, []).append(values)

    def merge_stacks(self, cur, other, offset):
        if len(cur) != len(other):
            self.note("stack depth %d vs %d at L%d" % (len(cur), len(other), offset))
            return cur
        merged, changed = [], False
        for a, b in zip(cur, other):
            if a.text == b.text:
                merged.append(a)
            else:
                merged.append(Value("(%s or %s)" % (a.text, b.text), P_OR, "merge"))
                changed = True
        if changed:
            self.note("merged stack values at L%d" % offset)
        return merged

    def sync_label(self, offset):
        """merge the branch stacks of a label into the linear one (or adopt them
        when the linear path is dead, e.g. after a return)"""
        snaps = self.snapshots.pop(offset, [])
        stack = None if self.dead else list(self.stack)
        for snap in snaps:
            stack = list(snap) if stack is None else self.merge_stacks(stack, snap, offset)
        if stack is None:
            stack = list(self.stack)
        self.stack = stack
        self.dead = False
        self.label_stacks[offset] = [Value(v.text, v.prec, v.kind, v.raw) for v in stack]

    def label_lines(self, offset, indent):
        if offset not in self.used:
            return []
        if offset not in self.emitted_labels:
            self.sync_label(offset)
        if not self.pass_labels or offset in self.emitted_labels:
            return []
        self.emitted_labels.add(offset)
        return [self.ind(max(indent - 1, 0)) + "L%d:" % offset]

    def local(self, index):
        if 0 <= index < len(self.local_names) and self.local_names[index]:
            return self.local_names[index]
        return "local%d" % index

    def method_name(self, index):
        name = self.abc.method_name(index)
        return name or "$method%d" % index

    def runtime_name(self, mn_index):
        pool = self.abc.pool
        if not (0 <= mn_index < len(pool.multinames)) or pool.multinames[mn_index] is None:
            return False
        return pool.multinames[mn_index].kind in RUNTIME_NAME_KINDS

    def attribute(self, mn_index):
        """"@" for an XML attribute name (QNameA, MultinameA, RTQNameA, RTQNameLA, MultinameLA): classInfo.@name"""
        pool = self.abc.pool
        if not (0 <= mn_index < len(pool.multinames)) or pool.multinames[mn_index] is None:
            return ""
        return "@" if pool.multinames[mn_index].kind in ATTRIBUTE_KINDS else ""

    def runtime_count(self, mn_index):
        """how many values a runtime multiname takes from the stack: RTQName its namespace, MultinameL its name,
        RTQNameL both"""
        if not self.runtime_name(mn_index):
            return 0
        return 2 if self.abc.pool.multinames[mn_index].kind in (0x11, 0x12) else 1

    def pop_runtime(self, mn, ins):
        """(namespace Value or None, name Value or None) of a runtime multiname, taken from the stack"""
        kind = self.abc.pool.multinames[mn].kind if self.runtime_name(mn) else None
        index = self.pop(ins) if kind in (0x11, 0x12, 0x1B, 0x1C) else None
        ns = self.pop(ins) if kind in (0x0F, 0x10, 0x11, 0x12) else None
        return ns, index

    def runtime_member(self, obj, mn, ns, index):
        """obj.ns::name (RTQName: LevelUp's `mx_internal::backupApplicationDomain`), obj.ns::[name] (RTQNameL) or
        obj[name] (MultinameL)"""
        at = self.attribute(mn)
        if ns is not None:
            part = "%s%s::%s" % (at, ns.text, "[%s]" % index.text if index is not None else self.names.short(mn))
            if obj.kind == "scope":
                return part
            return "%s.%s" % (paren(obj, P_MEMBER), part)
        if at:
            return "%s.@[%s]" % (paren(obj, P_MEMBER), index.text)
        return "%s[%s]" % (paren(obj, P_MEMBER), index.text)

    def named_member(self, obj, mn):
        """obj.name, or obj.@name for an attribute"""
        if self.attribute(mn):
            return Value("%s.@%s" % (paren(obj, P_MEMBER), self.names.short(mn) or "*"), P_MEMBER, "member")
        return self.member_value(obj, self.names.short(mn))

    def shape(self, ins):
        """stack_shape(), plus the extra name and namespace values of a runtime multiname"""
        shape = stack_shape(ins)
        if shape is not None and ins.name in (
                "getproperty", "setproperty", "initproperty", "deleteproperty", "findpropstrict", "findproperty",
                "callproperty", "callproplex", "callpropvoid") and ins.operands:
            extra = self.runtime_count(ins.operands[0][1])
            if extra:
                return (shape[0] + extra, shape[1])
        return shape

    def member_value(self, obj, name):
        if IDENT.match(name):
            return Value("%s.%s" % (paren(obj, P_MEMBER), name), P_MEMBER, "member")
        return Value("%s[%s]" % (paren(obj, P_MEMBER), quote(name)), P_MEMBER, "member")

    def member_text(self, obj, name):
        if obj.kind == "scope":
            return name
        return self.member_value(obj, name).text

    def pop(self, ins=None):
        if self.stack:
            return self.stack.pop()
        self.note("stack empty at +%d" % (ins.offset if ins else 0))
        return UNKNOWN

    def note(self, why):
        if why not in self.notes:
            self.notes.append(why)

    def sync(self, k):
        want = self.depths.get(k)
        if want is None or len(self.stack) == want:
            return
        self.note("stack %d at +%d, %d followed" %
                  (len(self.stack), self.ins[k].offset, want))
        if len(self.stack) > want:
            del self.stack[want:]
        else:
            self.stack.extend(Value("/*?*/", kind="unknown")
                              for _ in range(want - len(self.stack)))

    # -- run --------------------------------------------------------------

    def run(self):
        self._walk()
        self.pass_labels = True
        self._walk()
        for offset in sorted(self.used):
            if offset not in self.emitted_labels:
                self.lines.append("L%d:" % offset)
        for why in self.notes[:10]:
            self.lines.append("// note: " + why)
        if len(self.notes) > 10:
            self.lines.append("// note: ... %d more" % (len(self.notes) - 10))
        if self.fallbacks:
            status = "partial" if self.handled else "failed"
        elif self.notes:
            status = "partial"
        elif self.handled:
            status = "full"
        else:
            status = "failed"
        return self.lines, status, {"instructions": len(self.ins),
                                    "handled": self.handled,
                                    "fallbacks": self.fallbacks,
                                    "notes": len(self.notes)}

    def _walk(self):
        self.stack = []
        self.emitted_labels = set()
        self.snapshots = {}
        self.label_stacks = {}
        self.handled = 0
        self.fallbacks = 0
        self.dead = False
        self.has_activation = False
        self.rebuilt_exceptions = set()
        self.notes = list(self.depth_notes)
        self.lines = self.emit_seq(0, len(self.ins), 0)
        prefix = []
        for index, e in enumerate(self.body.exceptions):
            if index in self.rebuilt_exceptions:
                continue
            prefix.append("// exception: try +%d..+%d catch +%d (%s%s)" %
                          (e.from_offset, e.to_offset, e.target_offset,
                           self.abc.multiname(e.type_name) if e.type_name else "*",
                           " " + self.abc.multiname(e.var_name) if e.var_name else ""))
        if prefix:
            self.note("exception handler: flat, not rebuilt as try/catch")
            self.lines = prefix + self.lines

    def emit_seq(self, i, stop, indent):
        out = []
        while i < stop and i < len(self.ins):
            ins = self.ins[i]
            out.extend(self.label_lines(ins.offset, indent))
            self.sync(i)
            if i in self.is_target and self.try_do_while(i, stop, indent, out):
                i = self.after_loop
                continue
            if (not self.in_try and self.try_catch(i, stop, indent, out)):
                i = self.after_try
                continue
            if ins.name in COND:
                j = next(iter(self.targets.get(i, ())), None) if self.targets.get(i) else None
                if (j is not None and j > i + 1 and indent < self.MAX_DEPTH
                        and self.try_short_circuit(i, j, indent, out)):
                    i = j
                    continue
                if (j is not None and j > i + 1 and indent < self.MAX_DEPTH
                        and self.try_if(i, j, stop, indent, out)):
                    i = self.after_if
                    continue
                cond = self.pop_condition(ins)
                target = (self.offset_of(j) if j is not None
                          else ins.offset + ins.size + ins.operands[0][1])
                out.append(self.ind(indent) + "if (%s) goto L%d;" % (cond.text, target))
                self.use_label(target)
                self.record_branch(target)
                i += 1
                continue
            if ins.name == "jump":
                target = ins.offset + ins.size + ins.operands[0][1]
                j = self.index_of.get(target)
                if (j is not None and indent < self.MAX_DEPTH
                        and self.try_for_in(i, j, indent, out)):
                    i = self.after_loop
                    continue
                if (j is not None and indent < self.MAX_DEPTH
                        and self.try_while(i, j, stop, indent, out)):
                    i = self.after_loop
                    continue
                if target != self.offset_of(stop):
                    out.append(self.ind(indent) + "goto L%d;" % target)
                    self.use_label(target)
                    self.record_branch(target)
                    self.dead = True
                i += 1
                continue
            if ins.name == "lookupswitch":
                out.extend(self.switch(ins, indent))
                i += 1
                continue
            out.extend(self.op(ins, indent))
            i += 1
        return out

    def same_stack(self, base):
        """the symbolic stack equals `base` (same depth and text)"""
        return (len(self.stack) == len(base)
                and all(a.text == b.text for a, b in zip(self.stack, base)))

    NOISE = {"label", "debug", "debugline", "debugfile", "nop"}

    def real_index(self, k):
        """the next instruction that is not a label or debug marker"""
        while k < len(self.ins) and self.ins[k].name in self.NOISE:
            k += 1
        return k if k < len(self.ins) else None

    def local_operand(self, ins):
        """the local index of a getlocal/setlocal, or None"""
        if ins.name in ("getlocal", "setlocal"):
            return ins.operands[0][1]
        if ins.name.startswith(("getlocal_", "setlocal_")):
            return int(ins.name.rsplit("_", 1)[1])
        return None

    def incoming(self, target):
        """the instruction indexes that branch to `target`"""
        return {src for src, targets in self.targets.items() if target in targets}

    def trait_method_name(self, method_index):
        """the trait a method belongs to (a named method), or None for a closure"""
        abc = self.abc
        owners = [t for inst in abc.instances for t in inst.traits]
        owners += [t for cls in abc.classes for t in cls.traits]
        owners += [t for script in abc.scripts for t in script.traits]
        for trait in owners:
            if ((trait.kind in (1, 2, 3) and trait.method == method_index)
                    or (trait.kind == 5 and trait.function == method_index)):
                return self.names.short(trait.name)
        return None

    def next_real(self, k):
        """the next instruction that is not noise or a coercion"""
        while k < len(self.ins) and (self.ins[k].name in self.NOISE
                                    or self.ins[k].name.startswith("coerce")):
            k += 1
        return k if k < len(self.ins) else None

    def stored_name(self, k):
        """the name a value at k is stored into (setproperty/setslot/setlocal)"""
        if k is None:
            return None
        ins = self.ins[k]
        if ins.name in ("setproperty", "initproperty"):
            return self.names.short(ins.operands[0][1])
        if ins.name == "setslot":
            return self.slots.get(ins.operands[0][1])
        if ins.name.startswith("setlocal"):
            return self.local(self.local_operand(ins))
        return None

    def new_function(self, ins, indent):
        """newfunction: a named method reference, or a nested function expression"""
        index = ins.operands[0][1]
        named = self.trait_method_name(index)
        if named:
            self.stack.append(Value(named, P_ATOM, "function"))
            self.handled += 1
            return []
        method = self.abc.methods[index] if 0 <= index < len(self.abc.methods) else None
        body_index = method.body if method is not None else None
        if body_index is None or not (0 <= body_index < len(self.abc.bodies)):
            return self.fallback(ins, indent)
        target = self.stored_name(self.next_real(self.index_of[ins.offset] + 1))
        name = target or "$m%d" % index
        body = self.abc.bodies[body_index]
        slots = dict(self.slots)
        slots.update({t.slot_id: self.names.short(t.name) for t in body.traits
                      if t.kind in (0, 6) and t.slot_id is not None})
        sub = MethodEmitter(self.names, self.abc, body, method,
                            self.nested_locals(method), slots)
        lines, status, _info = sub.run()
        out = [self.ind(indent) + "function %s(%s)%s" %
               (name, self.nested_params(method), self.nested_return(method)),
               self.ind(indent) + "{"]
        out += [self.ind(indent + 1) + line for line in lines]
        out.append(self.ind(indent) + "}")
        if status != "full":
            self.note("nested function %s: %s" % (name, status))
        self.stack.append(Value(name, P_ATOM, "function"))
        self.handled += 1
        return out

    def nested_params(self, method):
        parts = []
        for k in range(method.param_count):
            name = (self.abc.string(method.param_names[k])
                    if k < len(method.param_names) else "") or "arg%d" % (k + 1)
            t = self.names.type(method.param_types[k]) if k < len(method.param_types) else "*"
            parts.append("%s:%s" % (name, t))
        if method.flags & 0x04:
            parts.append("...rest")
        return ", ".join(parts)

    def nested_return(self, method):
        return " : " + self.names.type(method.return_type)

    def nested_locals(self, method):
        out = ["this"]
        for k in range(method.param_count):
            name = (self.abc.string(method.param_names[k])
                    if k < len(method.param_names) else "")
            out.append(name or "arg%d" % (k + 1))
        return out

    def try_catch(self, i, stop, indent, out):
        """try/catch: one exception entry, a jump over the handler, the handler"""
        if len(self.body.exceptions) != 1:
            return False
        entry = self.body.exceptions[0]
        if self.ins[i].offset != entry.from_offset:
            return False
        to_idx = self.index_of.get(entry.to_offset)
        target_idx = self.index_of.get(entry.target_offset)
        if to_idx is None or target_idx is None or not (i < to_idx < target_idx):
            return False
        join = None
        for x in range(to_idx, target_idx):
            if self.ins[x].name == "jump":
                join = self.index_of.get(
                    self.ins[x].offset + self.ins[x].size + self.ins[x].operands[0][1])
                break
        if join is None or join < target_idx or join > stop:
            return False
        p = None
        for x in range(target_idx, min(target_idx + 8, join)):
            if self.ins[x].name == "newcatch":
                p = x
                break
        if p is None:
            return False
        var_local, body_start = None, None
        for x in range(p, join):
            if self.ins[x].name.startswith("setlocal") and var_local is None:
                var_local = self.local_operand(self.ins[x])
            if self.ins[x].name == "setslot":
                body_start = x + 1
                break
        if body_start is None:
            return False
        base = list(self.stack)
        self.in_try = True
        out.append(self.ind(indent) + "try")
        out.append(self.ind(indent) + "{")
        out.extend(self.emit_seq(i, to_idx, indent + 1))
        out.append(self.ind(indent) + "}")
        ctype = self.names.type(entry.type_name) if entry.type_name else "*"
        if entry.var_name:
            cvar = self.names.short(entry.var_name)
        else:
            cvar = self.local(var_local) if var_local is not None else "e"
        out.append(self.ind(indent) + "catch (%s:%s)" % (cvar, ctype))
        out.append(self.ind(indent) + "{")
        saved_catch = self.catch_names
        self.catch_names = {1: cvar}    # the catch scope holds the exception at slot 1
        out.extend(self.emit_seq(body_start, join, indent + 1))
        self.catch_names = saved_catch
        out.append(self.ind(indent) + "}")
        self.in_try = False
        if not self.same_stack(base):
            self.note("catch stack at L%d" % self.offset_of(join))
            self.stack = base
        self.rebuilt_exceptions.add(0)
        self.handled += body_start - target_idx
        self.after_try = join
        return True

    def try_for_in(self, i, j, indent, out):
        """for (x in c) / for each (x in c): jump to hasnext2, iftrue back to the body"""
        k = self.real_index(j)
        if k is None or self.ins[k].name != "hasnext2":
            return False
        obj_local, idx_local = self.ins[k].operands[0][1], self.ins[k].operands[1][1]
        k2 = self.real_index(k + 1)
        if k2 is None or self.ins[k2].name != "iftrue":
            return False
        back = self.ins[k2].offset + self.ins[k2].size + self.ins[k2].operands[0][1]
        body_start = self.index_of.get(back)
        if body_start is None or not (i < body_start < j):
            return False
        if any(self.ins[x].name not in self.NOISE for x in range(i + 1, body_start)):
            return False
        if self.incoming(body_start) - {k2}:
            return False
        p = self.real_index(body_start)
        if p is None or self.local_operand(self.ins[p]) != obj_local:
            return False
        p = self.real_index(p + 1)
        if p is None or self.local_operand(self.ins[p]) != idx_local:
            return False
        p = self.real_index(p + 1)
        if p is None or self.ins[p].name not in ("nextname", "nextvalue"):
            return False
        kind = self.ins[p].name
        p = self.real_index(p + 1)
        type_text = None
        while p is not None and self.ins[p].name.startswith("coerce"):
            if self.ins[p].name == "coerce":
                type_text = self.names.type(self.ins[p].operands[0][1])
            p = self.real_index(p + 1)
        if p is None or self.local_operand(self.ins[p]) is None \
                or not self.ins[p].name.startswith("setlocal"):
            return False
        loop_var = self.local_operand(self.ins[p])
        if any(j in targets for src, targets in self.targets.items()
               if p < src < j):
            return False
        decl = "var %s%s" % (self.local(loop_var), ":" + type_text if type_text else "")
        collection = self.local(obj_local)
        if kind == "nextvalue":
            out.append(self.ind(indent) + "for each (%s in %s)" % (decl, collection))
        else:
            out.append(self.ind(indent) + "for (%s in %s)" % (decl, collection))
        out.append(self.ind(indent) + "{")
        out.extend(self.emit_seq(p + 1, j, indent + 1))
        out.append(self.ind(indent) + "}")
        self.handled += 3           # the jump, hasnext2 and iftrue are the header
        self.after_loop = k2 + 1
        return True

    def find_increment(self, a, b):
        """the start and text of a trailing `local = local + 1;` of [a, b)"""
        if b - 1 < a or not self.ins[b - 1].name.startswith("setlocal"):
            return None
        target = self.local_operand(self.ins[b - 1])
        if target is None:
            return None
        simple = {"getlocal", "getlocal_0", "getlocal_1", "getlocal_2", "getlocal_3",
                  "pushbyte", "converti", "convertu", "increment_i", "increment",
                  "add", "add_i", "setlocal",
                  "setlocal_0", "setlocal_1", "setlocal_2", "setlocal_3"}
        for x in range(max(a, b - 8), b):
            names = [self.ins[y].name for y in range(x, b)]
            if not any(n in ("increment_i", "increment", "add", "add_i") for n in names):
                continue
            if not any(self.ins[y].name.startswith("getlocal")
                       and self.local_operand(self.ins[y]) == target for y in range(x, b)):
                continue
            if any(n not in simple for n in names):
                continue
            if self.depths.get(x) is not None and self.depths[x] != len(self.stack):
                continue
            base = list(self.stack)
            saved_labels = set(self.emitted_labels)
            saved_notes = list(self.notes)
            lines = self.emit_seq(x, b, 0)
            ok = len(lines) == 1 and self.same_stack(base)
            self.stack = base
            self.emitted_labels = saved_labels
            self.notes = saved_notes
            if ok:
                return x, lines[0].strip().rstrip(";")
        return None

    def try_while(self, i, j, stop, indent, out):
        """while: a jump to the condition, body, condition, ifX back to the body"""
        if self.in_loop:
            return False
        body_start = i + 1
        if j <= body_start or j >= stop:
            return False
        c = j
        while c < stop and self.ins[c].name not in COND:
            c += 1
        if c >= stop:
            return False
        shape = self.shape(self.ins[c])
        if shape is None:
            return False
        target = self.ins[c].offset + self.ins[c].size + self.ins[c].operands[0][1]
        if self.index_of.get(target) not in (body_start, self.real_index(body_start)):
            return False
        if not self.range_ok(body_start, j):
            return False
        if any(j in ts for src, ts in self.targets.items() if body_start <= src < j):
            return False      # a continue would jump to a label that is not emitted
        saved = (list(self.stack), set(self.emitted_labels), self.dead)
        base = list(self.stack)
        self.in_loop = True
        try:
            self.dead = False
            lines = self.emit_seq(j, c, indent)     # the condition code
            ok = not lines and len(self.stack) == len(base) + shape[0]
            if ok:
                cond = self.pop_condition(self.ins[c])
                ok = self.same_stack(base)
            if ok:
                self.dead = False
                inc = self.find_increment(body_start, j)
                if inc:
                    start, inc_text = inc
                    body_lines = self.emit_seq(body_start, start, indent + 1)
                    header = "for (; %s; %s)" % (cond.text, inc_text)
                else:
                    body_lines = self.emit_seq(body_start, j, indent + 1)
                    header = "while (%s)" % cond.text
                ok = self.same_stack(base)
        finally:
            self.in_loop = False
        if not ok:
            self.stack, self.emitted_labels, self.dead = saved
            return False
        out.append(self.ind(indent) + header)
        out.append(self.ind(indent) + "{")
        out.extend(body_lines)
        out.append(self.ind(indent) + "}")
        self.handled += 1        # the initial jump
        self.after_loop = c + 1
        return True

    def try_do_while(self, i, stop, indent, out):
        """do { body } while (cond): a conditional branch back to the start"""
        if self.in_loop:
            return False
        c = i
        while c < stop and self.ins[c].name not in COND:
            c += 1
        if c >= stop:
            return False
        target = self.ins[c].offset + self.ins[c].size + self.ins[c].operands[0][1]
        if target != self.ins[i].offset:
            return False
        shape = self.shape(self.ins[c])
        if shape is None or not self.range_ok(i, c):
            return False
        if any(i in ts for src, ts in self.targets.items() if i < src < c):
            return False      # a continue would re-enter the loop head
        saved = (list(self.stack), set(self.emitted_labels), self.dead)
        base = list(self.stack)
        self.in_loop = True
        try:
            self.dead = False
            body_lines = self.emit_seq(i, c, indent + 1)
            ok = len(self.stack) == len(base) + shape[0]
            if ok:
                cond = self.pop_condition(self.ins[c])
                ok = self.same_stack(base)
        finally:
            self.in_loop = False
        if not ok:
            self.stack, self.emitted_labels, self.dead = saved
            return False
        out.append(self.ind(indent) + "do")
        out.append(self.ind(indent) + "{")
        out.extend(body_lines)
        out.append(self.ind(indent) + "}")
        out.append(self.ind(indent) + "while (%s);" % cond.text)
        self.after_loop = c + 1
        return True

    def try_short_circuit(self, i, j, indent, out):
        """a || b / a && b: dup/convertb/ifX L, pop, b, L with a under the copy"""
        name = self.ins[i].name
        if name not in ("iftrue", "iffalse") or len(self.stack) < 2:
            return False
        if i + 1 >= len(self.ins) or self.ins[i + 1].name != "pop":
            return False
        if any((i + 1) in ts or (i + 2) in ts for ts in self.targets.values()):
            return False
        cond, a = self.stack[-1], self.stack[-2]
        if strip_bool(cond).text != strip_bool(a).text:
            return False
        saved = (list(self.stack), set(self.emitted_labels), list(self.notes), self.dead)
        self.stack.pop()
        self.stack.pop()
        base = list(self.stack)
        lines = self.emit_seq(i + 2, j, indent)
        if len(self.stack) != len(base) + 1 or self.notes != saved[2]:
            self.stack, self.emitted_labels, self.notes, self.dead = saved
            return False
        b = self.stack.pop()
        op = "||" if name == "iftrue" else "&&"
        prec = P_OR if op == "||" else P_AND
        self.stack.append(Value("(%s %s %s)" % (a.text, op, b.text), prec))
        out.extend(lines)
        self.handled += 2     # the branch and the pop
        return True

    def try_if(self, i, j, stop, indent, out):
        """structure an if (or if/else) at i with branch target j, if clean"""
        if self.try_ternary(i, j, stop, indent):
            return True
        # plain if: the body falls through to j and leaves the stack as it was
        if self.range_ok(i + 1, j) and self.net_effect(i + 1, j) == 0:
            before = list(self.stack)
            saved_labels = set(self.emitted_labels)
            saved_dead = self.dead
            cond = not_value(self.pop_condition(self.ins[i]))
            base = list(self.stack)
            self.dead = False
            lines = self.emit_seq(i + 1, j, indent + 1)
            if self.same_stack(base):
                out.append(self.ind(indent) + "if (%s) {" % cond.text)
                out.extend(lines)
                out.append(self.ind(indent) + "}")
                self.after_if = j
                self.dead = False
                return True
            self.stack = before
            self.emitted_labels = saved_labels
            self.dead = saved_dead
        # if/else: a jump right before j skips the else to k
        if j > i + 2:
            last = self.ins[j - 1]
            if last.name == "jump":
                k = self.index_of.get(last.offset + last.size + last.operands[0][1])
                if (k is not None and j < k <= stop
                        and self.range_ok(i + 1, j - 1) and self.range_ok(j, k)
                        and self.net_effect(i + 1, j - 1) == 0
                        and self.net_effect(j, k) == 0
                        and self.final_jump_only(i + 1, j - 1, j)):
                    before = list(self.stack)
                    saved_labels = set(self.emitted_labels)
                    saved_dead = self.dead
                    cond = not_value(self.pop_condition(self.ins[i]))
                    base = list(self.stack)
                    self.dead = False
                    lines1 = self.emit_seq(i + 1, j - 1, indent + 1)
                    ok1 = self.same_stack(base)
                    self.stack = list(base)
                    self.dead = False
                    lines2 = self.emit_seq(j, k, indent + 1)
                    ok2 = self.same_stack(base)
                    if ok1 and ok2:
                        out.append(self.ind(indent) + "if (%s) {" % cond.text)
                        out.extend(lines1)
                        out.append(self.ind(indent) + "} else {")
                        out.extend(lines2)
                        out.append(self.ind(indent) + "}")
                        self.after_if = k
                        self.dead = False
                        return True
                    self.stack = before
                    self.emitted_labels = saved_labels
                    self.dead = saved_dead
        return False

    def try_ternary(self, i, j, stop, indent):
        """cond ? a : b: both arms leave the same positive number of values"""
        if j <= i + 2:
            return False
        last = self.ins[j - 1]
        if last.name != "jump":
            return False
        k = self.index_of.get(last.offset + last.size + last.operands[0][1])
        if k is None or k < j or k > stop:
            return False
        if not (self.range_ok(i + 1, j - 1) and self.range_ok(j, k)):
            return False
        if not self.final_jump_only(i + 1, j - 1, j):
            return False
        before = list(self.stack)
        saved_dead = self.dead
        cond = not_value(self.pop_condition(self.ins[i]))
        base = list(self.stack)
        saved_labels = set(self.emitted_labels)
        self.stack = list(base)
        self.dead = False
        lines1 = self.emit_seq(i + 1, j - 1, indent + 1)
        vals1 = self.stack[len(base):]
        ok1 = not lines1 and len(self.stack) == len(base) + len(vals1)
        self.stack = list(base)
        self.dead = False
        lines2 = self.emit_seq(j, k, indent + 1)
        vals2 = self.stack[len(base):]
        ok2 = not lines2 and len(self.stack) == len(base) + len(vals2)
        want = self.depths.get(k)
        if not (ok1 and ok2 and len(vals1) == len(vals2) and 1 <= len(vals1) <= 4
                and (want is None or want == len(base) + len(vals1))):
            self.stack = before
            self.emitted_labels = saved_labels
            self.dead = saved_dead
            return False
        merged = []
        for a, b in zip(vals1, vals2):
            if a.text == b.text:
                merged.append(a)
            else:
                merged.append(Value("(%s ? %s : %s)" % (cond.text, a.text, b.text),
                                    P_ATOM, "value"))
        self.stack = base + merged
        self.after_if = k
        self.dead = False
        return True

    def switch(self, ins, indent):
        offsets = [ins.offset + x for x in
                   [ins.operands[0][1][0]] + list(ins.operands[0][1][1])]
        if any(o not in self.index_of for o in offsets):
            return self.fallback(ins, indent)
        default, targets = ins.operands[0][1]
        index = self.pop(ins)
        out = [self.ind(indent) + "switch (%s) {" % index.text]
        for case, delta in enumerate(targets):
            target = ins.offset + delta
            out.append(self.ind(indent + 1) + "case %d: goto L%d;" % (case, target))
            self.use_label(target)
        target = ins.offset + default
        out.append(self.ind(indent + 1) + "default: goto L%d;" % target)
        self.use_label(target)
        out.append(self.ind(indent) + "}")
        self.handled += 1
        self.dead = True
        return out

    # -- conditions -------------------------------------------------------

    def pop_condition(self, ins):
        name = ins.name
        if name == "iftrue":
            return self.pop(ins)
        if name == "iffalse":
            return not_value(self.pop(ins))
        if name in COND2:
            b = self.pop(ins)
            a = self.pop(ins)
            op, prec = COND2_OPS[name]
            return binary(a, op, b, prec)
        b = self.pop(ins)
        a = self.pop(ins)
        op = {"ifnlt": "<", "ifnle": "<=", "ifngt": ">", "ifnge": ">="}[name]
        return not_value(binary(a, op, b, P_REL))

    # -- one instruction --------------------------------------------------

    def op(self, ins, indent):
        name = ins.name
        if name is None or ins.offset in self.bad_offsets:
            return self.fallback(ins, indent)
        if name == "dxnslate":
            self.pop(ins)
            self.handled += 1
            return []
        if name in SKIP:
            self.handled += 1
            return []
        if name in ("inclocal", "inclocal_i", "declocal", "declocal_i"):
            k = ins.operands[0][1]
            op = "++" if name.startswith("inc") else "--"
            self.handled += 1
            return [self.ind(indent) + "%s%s;" % (self.local(k), op)]
        if name == "pushscope":
            self.pop(ins)
            self.handled += 1
            return []
        if name.startswith("push") and name not in ("pushscope", "pushwith"):
            v = self.push_value(ins)
            if v is None:
                return self.fallback(ins, indent)
            self.stack.append(v)
            self.handled += 1
            return []
        if name in ("getlocal", "setlocal") or name.startswith(("getlocal_", "setlocal_")):
            return self.local_op(ins, indent)
        if name in ("getproperty", "getsuper"):
            return self.get_property(ins)
        if name in ("setproperty", "initproperty", "setsuper"):
            return self.set_property(ins, indent)
        if name == "deleteproperty":
            mn = ins.operands[0][1]
            if self.runtime_name(mn):
                ns, index = self.pop_runtime(mn, ins)
                obj = self.pop(ins)
                target = self.runtime_member(obj, mn, ns, index)
            else:
                obj = self.pop(ins)
                target = (self.named_member(obj, mn).text if self.attribute(mn) else self.member_text(obj, self.names.short(mn)))
            self.stack.append(Value("delete %s" % target, P_UNARY, "delete"))
            self.handled += 1
            return []
        if name in ("callproperty", "callproplex", "callpropvoid"):
            return self.call_property(ins, indent)
        if name in ("constructprop", "construct"):
            return self.construct(ins)
        if name == "constructsuper":
            argc = ins.operands[0][1]
            args = [self.pop(ins) for _ in range(argc)][::-1]
            self.pop(ins)   # this
            self.handled += 1
            return [self.ind(indent) + "super(%s);" % ", ".join(a.text for a in args)]
        if name == "call":
            argc = ins.operands[0][1]
            args = [self.pop(ins) for _ in range(argc)][::-1]
            receiver = self.pop(ins)
            fn = self.pop(ins)
            if fn.kind == "this" and getattr(self, "class_name", None):
                # a static method's `this` is its class: ResourceBundle(x), a conversion (LevelUp ResourceBundle)
                fn = Value(self.class_name.rsplit(".", 1)[-1], P_ATOM, "global")
            if receiver.kind == "scope" or fn.text.endswith(">") and len(args) == 1:
                # (Vector.<int>([0, 0]): a conversion; its receiver, a static's `this`, is not used)
                text = "%s(%s)" % (paren(fn, P_MEMBER), ", ".join(a.text for a in args))
            else:
                text = "%s.call(%s)" % (paren(fn, P_MEMBER),
                                       ", ".join([receiver.text] + [a.text for a in args]))
            self.stack.append(Value(text, P_MEMBER, "call"))
            self.handled += 1
            return []
        if name == "callstatic":
            method, argc = ins.operands[0][1], ins.operands[1][1]
            args = [self.pop(ins) for _ in range(argc)][::-1]
            recv = self.pop(ins)
            fn = self.member_value(recv, self.method_name(method))
            self.stack.append(Value("%s(%s)" % (paren(fn, P_MEMBER),
                                               ", ".join(a.text for a in args)),
                                    P_MEMBER, "call"))
            self.handled += 1
            return []
        if name == "callmethod":
            disp, argc = ins.operands[0][1], ins.operands[1][1]
            args = [self.pop(ins) for _ in range(argc)][::-1]
            recv = self.pop(ins)
            fn = self.member_value(recv, "$disp%d" % disp)
            self.stack.append(Value("%s(%s)" % (paren(fn, P_MEMBER),
                                               ", ".join(a.text for a in args)),
                                    P_MEMBER, "call"))
            self.handled += 1
            return []
        if name in ("callsuper", "callsupervoid"):
            mn, argc = ins.operands[0][1], ins.operands[1][1]
            args = [self.pop(ins) for _ in range(argc)][::-1]
            self.pop(ins)   # this
            text = "super.%s(%s)" % (self.names.short(mn),
                                    ", ".join(a.text for a in args))
            self.handled += 1
            if name == "callsupervoid":
                return [self.ind(indent) + text + ";"]
            self.stack.append(Value(text, P_MEMBER, "call"))
            return []
        if name == "applytype":
            argc = ins.operands[0][1]
            params = [self.pop(ins) for _ in range(argc)][::-1]
            base = self.pop(ins)
            self.stack.append(Value("%s.<%s>" % (base.text,
                                                ", ".join(p.text for p in params)),
                                    P_MEMBER))
            self.handled += 1
            return []
        if name == "newobject":
            count = ins.operands[0][1]
            pairs = []
            for _ in range(count):
                value = self.pop(ins)
                key = self.pop(ins)
                pairs.append((key, value))
            pairs.reverse()
            text = "{%s}" % ", ".join("%s: %s" % (self.object_key(k), v.text)
                                     for k, v in pairs)
            self.stack.append(Value(text, P_ATOM))
            self.handled += 1
            return []
        if name == "newarray":
            count = ins.operands[0][1]
            vals = [self.pop(ins) for _ in range(count)][::-1]
            self.stack.append(Value("[%s]" % ", ".join(v.text for v in vals), P_ATOM))
            self.handled += 1
            return []
        if name == "newclass":
            cls = ins.operands[0][1]
            self.pop(ins)  # base class
            short = self.abc.class_name(cls).split("::")[-1] or "Class%d" % cls
            self.stack.append(Value(short, P_ATOM, "global"))
            self.handled += 1
            return []
        if name == "newfunction":
            return self.new_function(ins, indent)
        if name == "getlex":
            mn = ins.operands[0][1]
            if self.attribute(mn):
                # an attribute of a `with` scope: the item of an E4X filter, `.(@access != "writeonly")`
                self.stack.append(Value("@" + (self.names.short(mn) or "*"), P_ATOM, "member"))
            else:
                self.stack.append(Value(self.names.ref(mn), P_ATOM, "global", raw=mn))
            self.handled += 1
            return []
        if name in ("findpropstrict", "findproperty", "finddef"):
            mn = ins.operands[0][1]
            if name != "finddef":
                ns, index = self.pop_runtime(mn, ins)
                if ns is not None or index is not None:
                    # the scope that has ns::name: written as the scope itself, the name goes on the get or call
                    self.stack.append(Value("this", P_ATOM, "scope", raw=mn))
                    self.handled += 1
                    return []
            short = self.names.short(mn)
            text = short if short in set(self.slots.values()) else self.names.ref(mn)
            self.stack.append(Value(text, P_ATOM, "scope", raw=mn))
            self.handled += 1
            return []
        if name == "getscopeobject":
            index = ins.operands[0][1]
            if self.has_activation and index == 1:
                self.stack.append(Value("activation", P_ATOM, "activation"))
            else:
                self.stack.append(Value("/*scope %d*/" % index, kind="scope"))
            self.handled += 1
            return []
        if name == "newactivation":
            self.has_activation = True
            self.stack.append(Value("activation", P_ATOM, "activation"))
            self.handled += 1
            return []
        if name == "getglobalscope":
            self.stack.append(Value(GLOBAL_SCOPE, kind="scope"))
            self.handled += 1
            return []
        if name in ("getslot", "setslot"):
            return self.slot(ins, indent)
        if name == "hasnext2":
            obj, index = ins.operands[0][1], ins.operands[1][1]
            self.stack.append(Value("hasNext(%s, %s)" % (self.local(obj), self.local(index)),
                                    P_MEMBER, "hasnext", raw=(obj, index)))
            self.handled += 1
            return []
        if name in ("nextname", "nextvalue"):
            index = self.pop(ins)
            obj = self.pop(ins)
            fn = "nextName" if name == "nextname" else "nextValue"
            self.stack.append(Value("%s(%s, %s)" % (fn, obj.text, index.text),
                                    P_MEMBER, "call"))
            self.handled += 1
            return []
        if name == "dup":
            if self.stack:
                self.stack.append(self.stack[-1])
            else:
                self.note("dup on an empty stack at +%d" % ins.offset)
            self.handled += 1
            return []
        if name == "swap":
            if len(self.stack) >= 2:
                self.stack[-1], self.stack[-2] = self.stack[-2], self.stack[-1]
            else:
                self.note("swap on a short stack at +%d" % ins.offset)
            self.handled += 1
            return []
        if name == "pop":
            v = self.pop(ins)
            self.handled += 1
            if v.kind in ("call", "new", "delete") or has_effect(v):
                return [self.ind(indent) + v.text + ";"]
            return []
        if name == "returnvalue":
            v = self.pop(ins)
            self.handled += 1
            self.dead = True
            return [self.ind(indent) + "return %s;" % v.text]
        if name == "returnvoid":
            self.handled += 1
            self.dead = True
            return [self.ind(indent) + "return;"]
        if name == "throw":
            v = self.pop(ins)
            self.handled += 1
            self.dead = True
            return [self.ind(indent) + "throw %s;" % v.text]
        if name in BINARY_OPS:
            b = self.pop(ins)
            a = self.pop(ins)
            op, prec = BINARY_OPS[name]
            self.stack.append(binary(a, op, b, prec))
            self.handled += 1
            return []
        if name in ("negate", "negate_i"):
            v = self.pop(ins)
            r = Value("-" + paren(v, P_UNARY), P_UNARY)
            r.effect = has_effect(v)
            self.stack.append(r)
            self.handled += 1
            return []
        if name == "not":
            v = self.pop(ins)
            r = not_value(v)
            r.effect = has_effect(v)
            self.stack.append(r)
            self.handled += 1
            return []
        if name == "bitnot":
            v = self.pop(ins)
            r = Value("~" + paren(v, P_UNARY), P_UNARY)
            r.effect = has_effect(v)
            self.stack.append(r)
            self.handled += 1
            return []
        if name == "typeof":
            v = self.pop(ins)
            r = Value("typeof " + paren(v, P_UNARY), P_UNARY)
            r.effect = has_effect(v)
            self.stack.append(r)
            self.handled += 1
            return []
        if name in ("increment", "increment_i"):
            v = self.pop(ins)
            self.stack.append(binary(v, "+", Value("1"), P_ADD))
            self.handled += 1
            return []
        if name in ("decrement", "decrement_i"):
            v = self.pop(ins)
            self.stack.append(binary(v, "-", Value("1"), P_ADD))
            self.handled += 1
            return []
        if name in ("convertb", "converti", "convertu", "convertd", "converts", "converto"):
            fn = {"convertb": "Boolean", "converti": "int", "convertu": "uint",
                  "convertd": "Number", "converts": "String", "converto": "Object"}[name]
            v = self.pop(ins)
            if name == "converts" and v.kind == "str":
                self.stack.append(v)
            else:
                self.stack.append(Value("%s(%s)" % (fn, v.text), P_MEMBER))
            self.handled += 1
            return []
        if name in ("coerce_b", "coerce_i", "coerce_u", "coerce_d", "coerce_s"):
            fn = {"coerce_b": "Boolean", "coerce_i": "int", "coerce_u": "uint",
                  "coerce_d": "Number", "coerce_s": "String"}[name]
            v = self.pop(ins)
            if name == "coerce_s" and v.kind not in ("null", "undefined"):
                # what an assignment to a String does: null stays null (String(null) is "null")
                self.stack.append(Value(v.text, v.prec, v.kind, v.raw))
            elif name == "coerce_s" and v.kind in ("null", "undefined"):
                self.stack.append(Value("null", P_ATOM, "null"))
            else:
                self.stack.append(Value("%s(%s)" % (fn, v.text), P_MEMBER))
            self.handled += 1
            return []
        if name in ("coerce", "coerce_a", "coerce_o"):
            if self.stack:
                self.stack[-1] = Value(self.stack[-1].text, self.stack[-1].prec,
                                      self.stack[-1].kind, self.stack[-1].raw)
            else:
                self.note("coerce on an empty stack at +%d" % ins.offset)
            self.handled += 1
            return []
        if name == "astype":
            v = self.pop(ins)
            t = self.names.type(ins.operands[0][1])
            self.stack.append(Value("%s as %s" % (paren(v, P_REL), t), P_REL))
            self.handled += 1
            return []
        if name == "astypelate":
            t = self.pop(ins)
            v = self.pop(ins)
            self.stack.append(Value("%s as %s" % (paren(v, P_REL), paren(t, P_REL)), P_REL))
            self.handled += 1
            return []
        if name == "istype":
            v = self.pop(ins)
            t = self.names.type(ins.operands[0][1])
            self.stack.append(Value("%s is %s" % (paren(v, P_REL), t), P_REL))
            self.handled += 1
            return []
        if name == "istypelate":
            t = self.pop(ins)
            v = self.pop(ins)
            self.stack.append(Value("%s is %s" % (paren(v, P_REL), paren(t, P_REL)), P_REL))
            self.handled += 1
            return []
        return self.fallback(ins, indent)

    def local_op(self, ins, indent):
        name = ins.name
        if name == "getlocal" or name.startswith("getlocal_"):
            k = ins.operands[0][1] if name == "getlocal" else int(name.rsplit("_", 1)[1])
            self.stack.append(Value(self.local(k), P_ATOM, "local", raw=k))
            self.handled += 1
            return []
        k = ins.operands[0][1] if name == "setlocal" else int(name.rsplit("_", 1)[1])
        v = self.pop(ins)
        self.handled += 1
        if v.kind == "function" and v.text == self.local(k):
            return []
        return [self.ind(indent) + "%s = %s;" % (self.local(k), v.text)]

    def get_property(self, ins):
        name = ins.name
        mn = ins.operands[0][1]
        ns, index = self.pop_runtime(mn, ins)
        obj = self.pop(ins)
        if name == "getsuper":
            obj = Value("super", P_ATOM, "member")
        if ns is not None or index is not None:
            self.stack.append(Value(self.runtime_member(obj, mn, ns, index), P_MEMBER, "member"))
        elif name == "getproperty" and obj.kind == "scope" and self.attribute(mn):
            # an attribute of the filter's item: classInfo..accessor.(@access != "writeonly") (Snailiad ObjectUtil)
            self.stack.append(Value("@" + (self.names.short(mn) or "*"), P_ATOM, "member"))
        elif name == "getproperty" and obj.kind == "scope":
            short = self.names.short(mn)
            text = short if short in set(self.slots.values()) else self.names.ref(mn)
            self.stack.append(Value(text, P_ATOM, "global", raw=mn))
        else:
            self.stack.append(self.named_member(obj, mn))
        self.handled += 1
        return []

    def set_property(self, ins, indent):
        name = ins.name
        mn = ins.operands[0][1]
        value = self.pop(ins)          # the value is on top
        ns, index = self.pop_runtime(mn, ins)     # setproperty: obj, [ns], [name], value
        obj = self.pop(ins)
        if name == "setsuper":
            obj = Value("super", P_ATOM, "member")
        if ns is not None or index is not None:
            target = self.runtime_member(obj, mn, ns, index)
        else:
            target = (self.named_member(obj, mn).text if self.attribute(mn) else self.member_text(obj, self.names.short(mn)))
        self.handled += 1
        if value.text == target or (value.kind == "function"
                                    and value.text == target.split(".")[-1]):
            return []
        return [self.ind(indent) + "%s = %s;" % (target, value.text)]

    def call_property(self, ins, indent):
        name = ins.name
        mn, argc = ins.operands[0][1], ins.operands[1][1]
        if self.runtime_name(mn):
            return self.fallback(ins, indent)
        args = [self.pop(ins) for _ in range(argc)][::-1]
        recv = self.pop(ins)
        nm = self.names.short(mn)
        if recv.kind == "scope":
            text = "%s(%s)" % (nm, ", ".join(a.text for a in args))
        else:
            fn = self.member_value(recv, nm)
            text = "%s(%s)" % (paren(fn, P_MEMBER), ", ".join(a.text for a in args))
        self.handled += 1
        if name == "callpropvoid":
            return [self.ind(indent) + text + ";"]
        self.stack.append(Value(text, P_MEMBER, "call"))
        return []

    def construct(self, ins):
        name = ins.name
        argc = ins.operands[-1][1]
        args = [self.pop(ins) for _ in range(argc)][::-1]
        obj = self.pop(ins)
        if name == "constructprop":
            mn = ins.operands[0][1]
            ctor = self.names.ref(mn) if obj.kind == "scope" else self.member_text(obj, self.names.short(mn))
        else:
            # `new (x as Class)()`: without the brackets `new x as Class()` is read as (new x) as Class()
            ctor = obj.text if obj.prec >= P_MEMBER and obj.kind not in ("call", "new") else "(%s)" % obj.text
        self.stack.append(Value("new %s(%s)" % (ctor, ", ".join(a.text for a in args)),
                                P_MEMBER, "new"))
        self.handled += 1
        return []

    def slot(self, ins, indent):
        name = ins.name
        slot = ins.operands[0][1]
        if name == "getslot":
            obj = self.pop(ins)
            if obj.kind == "activation":
                member = self.slots.get(slot)
                if member is None:
                    self.note("activation slot %d has no name at +%d" % (slot, ins.offset))
                    self.stack.append(Value("activation.slot%d" % slot, P_MEMBER, "unknown"))
                else:
                    self.stack.append(Value(member, P_ATOM, "local", raw=slot))
            elif obj.kind == "scope" and slot in self.catch_names:
                self.stack.append(Value(self.catch_names[slot], P_ATOM, "local", raw=slot))
            elif obj.text == GLOBAL_SCOPE and slot in self.global_slots:
                self.stack.append(Value(self.global_slots[slot], P_ATOM, "global"))
            else:
                member = self.slot_name(obj, slot, ins)
                self.stack.append(self.member_value(obj, member))
            self.handled += 1
            return []
        value = self.pop(ins)
        obj = self.pop(ins)
        self.handled += 1
        if obj.text == GLOBAL_SCOPE and slot in self.global_slots:
            return [self.ind(indent) + "%s = %s;" % (self.global_slots[slot], value.text)]
        if obj.kind == "activation":
            member = self.slots.get(slot)
            if member is None:
                self.note("activation slot %d has no name at +%d" % (slot, ins.offset))
                target = "activation.slot%d" % slot
            else:
                target = member
            if value.text == target:
                return []
            return [self.ind(indent) + "%s = %s;" % (target, value.text)]
        member = self.slot_name(obj, slot, ins)
        return [self.ind(indent) + "%s = %s;" % (self.member_text(obj, member), value.text)]

    def slot_name(self, obj, slot, ins):
        named = self.slots if obj.text == "this" else {}
        member = named.get(slot)
        if member is None:
            self.note("slot %d has no name at +%d" % (slot, ins.offset))
            member = "slot%d" % slot
        return member

    def object_key(self, key):
        if key.kind == "str" and isinstance(key.raw, str):
            return key.raw if IDENT.match(key.raw) else quote(key.raw)
        # a number key is converted to a string first: `{String(5): "bg"}` is not AS3, FFDec writes `{"5": "bg"}`
        base = getattr(key, "conv_of", None) or key
        if base.kind == "num" and base.raw is not None:
            return quote(str(base.raw))
        if key.kind == "num":
            return quote(key.text)
        return "(%s)" % key.text  # made at run time (as2c reads it so, T_ComputedKey): Run 3, `{(a ? "x" : "y"): true}`

    def push_value(self, ins):
        name = ins.name
        if name == "pushstring":
            s = self.abc.string(ins.operands[0][1])
            return Value(quote(s), P_ATOM, "str", raw=s)
        if name in ("pushbyte", "pushshort", "pushint"):
            v = ins.operands[0][1]
            if name == "pushint":                  # an index into the int pool, not the value (printed `return 25`)
                v = self.abc.pool.int_at(v)
            elif name == "pushbyte" and v >= 0x80:   # the operand is a signed byte
                v -= 0x100
            elif name == "pushshort":                # a u30 that the AVM2 reads as a signed 16-bit number
                v &= 0xFFFF
                if v >= 0x8000:
                    v -= 0x10000
            return Value(str(v), P_ATOM, "num", raw=v)
        if name == "pushuint":
            return Value(str(self.abc.pool.uint_at(ins.operands[0][1])), P_ATOM, "num")
        if name == "pushdouble":
            return Value(number_text(self.abc.pool.double_at(ins.operands[0][1])),
                         P_ATOM, "num")
        if name == "pushnull":
            return Value("null", P_ATOM, "null")
        if name == "pushundefined":
            return Value("undefined", P_ATOM, "undefined")
        if name == "pushtrue":
            return Value("true", P_ATOM, "bool", raw=True)
        if name == "pushfalse":
            return Value("false", P_ATOM, "bool", raw=False)
        if name == "pushnan":
            return Value("NaN", P_ATOM, "num")
        if name == "pushnamespace":
            uri = self.abc.pool.namespace_text(ins.operands[0][1])
            text = uri if IDENT.match(uri) or re.fullmatch(r"[A-Za-z_$][\w$]*(?:\.[A-Za-z_$][\w$]*)*", uri) else (
                uri.rstrip("/").rsplit("/", 1)[-1] if "/" in uri else uri)
            return Value(text or "ns", P_ATOM, "namespace")
        return None

    def fallback(self, ins, indent):
        self.fallbacks += 1
        shape = self.shape(ins)
        if shape is not None:
            pops, pushes = shape
            for _ in range(pops):
                self.pop(ins)
            for _ in range(pushes):
                self.stack.append(Value("/* %s */" % (ins.name or "?"), kind="unknown"))
        return [self.ind(indent) + "// pcode: " + self.instruction_text(ins)]

    def instruction_text(self, ins):
        if ins.name is None:
            return "%6d  <unknown 0x%02X> %s" % (ins.offset, ins.opcode, ins.raw.hex())
        return abcdump.instruction_line(self.abc, ins).strip()
