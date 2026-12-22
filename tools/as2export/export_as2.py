#!/usr/bin/env python3
"""AS2 source text out of a SWF's AVM1 action blocks (readable pseudo-AS2, not
a full decompiler).

    python tools/as2export/export_as2.py INPUT.swf OUTDIR [--id N] [--frame N]

Every DoAction / DoInitAction / button / clip action block of the movie is
decoded with tools/avm1/bytecode.py and written as one .as file named after its
place (root_frame3.as, sprite12_frame1.as, ...). The emitter follows the AVM1
stack symbolically and writes the common actions as statements; unknown ones
become comments. Function, with, try and simple if bodies are indented; other
control flow stays flat, with labels and goto.

--id N keeps only the blocks of character N (0 is the root; a DoInitAction
counts for the character it initializes). --frame N keeps only blocks of that
frame. Both are applied before the blocks are decoded.
"""
import argparse
import math
import re
import sys
from bisect import bisect_left
from dataclasses import dataclass, field
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "avm1"))

from bytecode import decode_block  # noqa: E402
from swf import read  # noqa: E402

IDENT = re.compile(r"^[A-Za-z_$][A-Za-z0-9_$]*$")
PATH = re.compile(r"^[A-Za-z_$][A-Za-z0-9_$]*(?:\.[A-Za-z_$][A-Za-z0-9_$]*)*$")

# expression precedence, high binds tighter
P_ATOM = 100
P_MEMBER = 90
P_UNARY = 80
P_MUL = 70
P_ADD = 60
P_REL = 50
P_EQ = 40
P_AND = 30
P_OR = 20

# the AVM1 property index of GetProperty / SetProperty
PROPERTIES = [
    "_x", "_y", "_xscale", "_yscale", "_currentframe", "_totalframes", "_alpha", "_visible",
    "_width", "_height", "_rotation", "_target", "_framesloaded", "_name", "_droptarget", "_url",
    "_highquality", "_focusrect", "_soundbuftime", "_quality", "_xmouse", "_ymouse",
]

BINARY = {
    0x0A: ("+", P_ADD), 0x0B: ("-", P_ADD), 0x0C: ("*", P_MUL), 0x0D: ("/", P_MUL),
    0x0E: ("==", P_EQ), 0x0F: ("<", P_REL), 0x10: ("&&", P_AND), 0x11: ("||", P_OR),
    0x13: ("==", P_EQ), 0x21: ("+", P_ADD), 0x29: ("<", P_REL), 0x3F: ("%", P_MUL),
    0x47: ("+", P_ADD), 0x48: ("<", P_REL), 0x49: ("==", P_EQ), 0x54: ("instanceof", P_REL),
    0x60: ("&", P_ADD), 0x61: ("|", P_ADD), 0x62: ("^", P_ADD), 0x63: ("<<", P_MUL),
    0x64: (">>", P_MUL), 0x65: (">>>", P_MUL), 0x66: ("===", P_EQ), 0x67: (">", P_REL),
    0x68: (">", P_REL),
}


# ---- values and expressions ----------------------------------------------

@dataclass
class Value:
    """one symbolic stack value. kind: value, str, num, var, member, call, new,
    function. raw keeps the Python value when the text is only a rendering."""
    text: str
    prec: int = P_ATOM
    kind: str = "value"
    raw: object = None
    params: str = ""
    body: list = None


def quote(s):
    out = ['"']
    for ch in s:
        if ch == "\\":
            out.append("\\\\")
        elif ch == '"':
            out.append('\\"')
        elif ch == "\n":
            out.append("\\n")
        elif ch == "\r":
            out.append("\\r")
        elif ch == "\t":
            out.append("\\t")
        elif ord(ch) < 32:
            out.append("\\x%02x" % ord(ch))
        elif ch in "\u2028\u2029":  # line terminators in ECMAScript: a raw one ends the literal
            out.append("\\u%04x" % ord(ch))
        else:
            out.append(ch)
    out.append('"')
    return "".join(out)


def num(v):
    if isinstance(v, float):
        if v != v:
            return "NaN"
        if v == float("inf"):
            return "Infinity"
        if v == float("-inf"):
            return "-Infinity"
        if v == 0 and math.copysign(1.0, v) < 0:
            return "-0.0"  # str(int(-0.0)) would lose the sign: 1 / -0 is -Infinity
        if v.is_integer() and abs(v) < 1e16:
            return str(int(v))
    return repr(v)


def paren(v, prec):
    return "(%s)" % v.text if v.prec < prec else v.text


def negate(v):
    """the AS2 condition of an If: the bytecode holds !condition (it jumps when true)"""
    if v.prec == P_UNARY and v.text.startswith("!"):
        return v.text[1:]
    return "!" + paren(v, P_UNARY)


def binary(a, op, b, prec):
    return Value("%s %s %s" % (paren(a, prec), op, paren(b, prec + 1)), prec)


def member_of(obj, name):
    if IDENT.match(name):
        return Value("%s.%s" % (paren(obj, P_MEMBER), name), P_MEMBER, "member")
    return Value("%s[%s]" % (paren(obj, P_MEMBER), quote(name)), P_MEMBER, "member")


def call_value(fn, args):
    return Value("%s(%s)" % (paren(fn, P_MEMBER), ", ".join(a.text for a in args)),
                 P_MEMBER, "call")


def new_value(ctor, args):
    return Value("new %s(%s)" % (paren(ctor, P_MEMBER), ", ".join(a.text for a in args)),
                 P_MEMBER, "new")


def var_ref(name):
    if PATH.match(name):
        return Value(name, P_ATOM, "var", raw=name)
    return Value("this[%s]" % quote(name), P_MEMBER, "member", raw=name)


# ---- places and file names ----------------------------------------------

RE_BUTTON = re.compile(r"^button (\d+)$")
RE_TIMELINE = re.compile(r"^(root|sprite (\d+)) frame (\d+) DoAction$")
RE_INIT = re.compile(r"^(root|sprite (\d+)) DoInitAction of (\d+)$")
RE_CLIP = re.compile(r"^(root|sprite (\d+)) frame (\d+) depth (\d+)(?: (.+?))? clip event (0x[0-9A-Fa-f]+)$")


@dataclass
class Place:
    text: str
    kind: str = "other"     # root, sprite, init, button, other
    id: int = 0            # 0 for the root
    frame: int = None
    depth: int = None
    name: str = None
    event: int = None
    init: int = None


def parse_place(text):
    m = RE_BUTTON.match(text)
    if m:
        return Place(text, "button", int(m.group(1)))
    m = RE_TIMELINE.match(text)
    if m:
        sid = int(m.group(2)) if m.group(2) else 0
        return Place(text, "root" if sid == 0 else "sprite", sid, frame=int(m.group(3)))
    m = RE_INIT.match(text)
    if m:
        return Place(text, "init", int(m.group(3)), init=int(m.group(3)))
    m = RE_CLIP.match(text)
    if m:
        sid = int(m.group(2)) if m.group(2) else 0
        return Place(text, "root" if sid == 0 else "sprite", sid, frame=int(m.group(3)),
                     depth=int(m.group(4)), name=m.group(5), event=int(m.group(6), 16))
    return Place(text)


def slug(place):
    """a file name for a place: root frame 3 DoAction -> root_frame3"""
    s = place.lower()
    s = re.sub(r"\bdoaction\b", " ", s)
    s = s.replace("doinitaction of", " init ")
    s = re.sub(r"\bclip event\b", " clip ", s)
    s = re.sub(r"([a-z0-9])\s+(\d)", r"\1\2", s)  # frame 3 -> frame3, sprite 12 -> sprite12
    s = re.sub(r"[^a-z0-9]+", "_", s).strip("_")
    return s or "block"


# ---- the emitter ---------------------------------------------------------

def while_loops(lines):
    """`L: if (c) { ...; goto L; }`, with no other goto to L, is `while (c) { ... }`"""
    lines = list(lines)
    i = 0
    while i + 1 < len(lines):
        label = lines[i].strip()
        head = lines[i + 1]
        if label.endswith(":") and head.strip().startswith("if (") and head.endswith("{"):
            pad = head[:len(head) - len(head.lstrip())]
            end = next((k for k in range(i + 2, len(lines)) if lines[k].startswith(pad + "}")), None)
            jump = "goto %s;" % label[:-1]
            if end is not None and lines[end] == pad + "}" and lines[end - 1].strip() == jump and \
                    sum(jump in line for line in lines) == 1:
                lines[i + 1] = pad + "while" + head.strip()[2:]
                del lines[end - 1], lines[i]
                continue
        i += 1
    return lines


class Emitter:
    """one action block, walked with a symbolic stack. run() returns the lines."""

    MAX_DEPTH = 60

    def __init__(self, actions):
        self.actions = list(actions)
        self.offsets = [a.offset for a in self.actions]
        self.used = {}          # label name -> target offset, kept over both passes
        self.emitted = set()
        self.pass_labels = False

    # -- setup / nested bodies

    def _walk(self):
        self.stack, self.pool, self.regs = [], [], {}
        self.scope = 0
        self.scope_counter = 0
        self.temps = 0
        self.lines, _, _ = self.emit_seq(0, len(self.actions), 0)
        for v in reversed(self.stack):
            if v.kind in ("call", "new"):
                self.lines.append(v.text + ";")
            elif v.kind == "function":
                self.lines.extend(self.function_expr(v, 0))

    def run(self):
        self._walk()
        self.pass_labels = True
        self.emitted = set()
        self._walk()
        for name in self.used:
            if name not in self.emitted:
                self.emitted.add(name)
                self.lines.append(name + ":")
        self.lines = while_loops(self.lines)
        return self.lines

    def body_lines(self, actions, regs=None):
        """a nested body (function, with, try) at relative indent 0"""
        saved = (self.stack, self.regs, self.pool, self.scope, self.actions, self.offsets)
        self.scope_counter += 1
        self.scope = self.scope_counter
        self.stack, self.regs, self.pool = [], dict(regs or {}), self.pool
        self.actions, self.offsets = list(actions), [a.offset for a in actions]
        lines, _, _ = self.emit_seq(0, len(actions), 0)
        self.stack, self.regs, self.pool, self.scope, self.actions, self.offsets = saved
        return lines

    # -- small helpers

    def ind(self, indent):
        return "    " * indent

    def indent_lines(self, lines, indent):
        return [self.ind(indent) + line if line else "" for line in lines]

    def index_at(self, target):
        return bisect_left(self.offsets, target)

    def offset_of(self, stop):
        if stop < len(self.actions):
            return self.actions[stop].offset
        return self.actions[-1].end if self.actions else 0

    def label_name(self, target):
        return "L%d" % target if self.scope == 0 else "L%d_%d" % (self.scope, target)

    def label(self, target):
        name = self.label_name(target)
        self.used[name] = target
        return name

    def label_line(self, offset, indent):
        if not self.pass_labels:
            return []
        name = self.label_name(offset)
        if name in self.used and name not in self.emitted:
            self.emitted.add(name)
            return [self.ind(max(indent - 1, 0)) + name + ":"]
        return []

    def pop(self):
        return self.stack.pop() if self.stack else Value("/*stack empty*/", kind="unknown")

    def count(self):
        v = self.pop()
        try:
            n = int(v.raw) if isinstance(v.raw, (int, float)) else int(v.text)
        except (TypeError, ValueError):
            n = 0
        return max(0, min(n, 64))

    def args(self, n):
        return [self.pop() for _ in range(n)]

    def name_of(self, v):
        return v.raw if isinstance(v.raw, str) else v.text

    def member_value(self, obj, name):
        if name.kind == "str":
            return member_of(obj, name.raw)
        return Value("%s[%s]" % (paren(obj, P_MEMBER), name.text), P_MEMBER, "member")

    def variable_value(self, name):
        if name.kind == "str":
            return var_ref(name.raw)
        return Value("this[%s]" % name.text, P_MEMBER, "member")

    def target_of(self, name):
        if name.kind == "str" and PATH.match(name.raw):
            return name.raw
        if name.kind == "str":
            return "this[%s]" % quote(name.raw)
        return "this[%s]" % name.text

    def assign(self, target, value, indent):
        if value.kind == "function":
            lines = [self.ind(indent) + "%s = function(%s) {" % (target, value.params)]
            lines += self.indent_lines(value.body, indent + 1)
            lines.append(self.ind(indent) + "};")
            return lines
        return [self.ind(indent) + "%s = %s;" % (target, value.text)]

    def function_expr(self, v, indent):
        lines = [self.ind(indent) + "function(%s) {" % v.params]
        lines += self.indent_lines(v.body or [], indent + 1)
        lines.append(self.ind(indent) + "}")
        return lines

    # -- control flow: simple if/else nesting, goto for the rest

    def emit_seq(self, i, stop, indent):
        out = []
        while i < stop and i < len(self.actions):
            a = self.actions[i]
            out.extend(self.label_line(a.offset, indent))
            if a.code == 0x9D and "offset" in a.parsed:  # If
                target = a.end + a.parsed["offset"]
                j = self.index_at(target)
                if target > a.end and j > i + 1 and indent < self.MAX_DEPTH:
                    cond = negate(self.pop())
                    inner, nxt, pending = self.emit_seq(i + 1, j, indent + 1)
                    out.append(self.ind(indent) + "if (%s) {" % cond)
                    out.extend(inner)
                    if pending is not None:
                        else_target = pending.end + pending.parsed.get("offset", 0)
                        k = self.index_at(else_target)
                        other, nxt2, _ = self.emit_seq(nxt + 1, k, indent + 1)
                        out.append(self.ind(indent) + "} else {")
                        out.extend(other)
                        out.append(self.ind(indent) + "}")
                        i = nxt2
                    else:
                        out.append(self.ind(indent) + "}")
                        i = nxt
                    continue
                cond = self.pop().text
                out.append(self.ind(indent) + "if (%s) goto %s;" % (cond, self.label(target)))
                i += 1
                continue
            if a.code == 0x99 and "offset" in a.parsed:  # Jump
                target = a.end + a.parsed["offset"]
                stop_at = self.offset_of(stop)
                if i + 1 == stop and target > stop_at:
                    return out, i, a
                if target != stop_at and target != a.end:
                    out.append(self.ind(indent) + "goto %s;" % self.label(target))
                i += 1
                continue
            if a.code == 0x8B:  # SetTarget: wraps the actions up to the next one
                target = a.parsed.get("target", "")
                k = i + 1
                while k < stop and self.actions[k].code != 0x8B:
                    k += 1
                inner, _, _ = self.emit_seq(i + 1, k, indent + 1 if target else indent)
                if target:
                    out.append(self.ind(indent) + "tellTarget(%s) {" % quote(target))
                    out.extend(inner)
                    out.append(self.ind(indent) + "}")
                else:
                    out.extend(inner)
                i = k
                continue
            out.extend(self.action(a, indent))
            i += 1
        return out, i, None

    # -- one action

    def action(self, a, indent):
        p, code, out = a.parsed, a.code, []
        ind = self.ind

        if code == 0x96:  # Push
            for kind, v in p.get("values", []):
                self.stack.append(self.push_value(kind, v))
        elif code == 0x17:  # Pop
            v = self.pop()
            if v.kind in ("call", "new"):
                out.append(ind(indent) + v.text + ";")
            elif v.kind == "function":
                out.extend(self.function_expr(v, indent))
        elif code == 0x4C:  # PushDuplicate
            if self.stack:
                if self.stack[-1].kind in ("call", "new", "function"):  # made once, used twice: it gets a name
                    self.temps += 1
                    v = Value("t%d" % self.temps, P_ATOM, "var")
                    out.extend(self.assign(v.text, self.pop(), indent))
                    self.stack.append(v)
                self.stack.append(self.stack[-1])
        elif code == 0x4D:  # StackSwap
            if len(self.stack) >= 2:
                self.stack[-1], self.stack[-2] = self.stack[-2], self.stack[-1]
        elif code == 0x87:  # StoreRegister
            # the value stays on the stack (a pop here lost every class constructor and every loop's counting)
            reg = p.get("register", 0)
            name = self.regs.get(reg, Value("r%d" % reg, P_ATOM, "var"))
            value = self.pop()
            if value.text != name.text or value.kind == "function":
                out.extend(self.assign(name.text, value, indent))
            self.stack.append(name)
        elif code == 0x1C:  # GetVariable
            self.stack.append(self.variable_value(self.pop()))
        elif code == 0x1D:  # SetVariable
            value, name = self.pop(), self.pop()
            out.extend(self.assign(self.target_of(name), value, indent))
        elif code == 0x3C:  # DefineLocal
            value, name = self.pop(), self.pop()
            nm = self.name_of(name)
            if IDENT.match(nm):
                out.extend(self.assign("var " + nm, value, indent))
            else:
                out.extend(self.assign(self.target_of(name), value, indent))
        elif code == 0x41:  # DefineLocal2
            out.append(ind(indent) + "var %s;" % self.name_of(self.pop()))
        elif code in BINARY:
            op, prec = BINARY[code]
            b, a_ = self.pop(), self.pop()
            self.stack.append(binary(a_, op, b, prec))
        elif code == 0x12:  # Not
            self.stack.append(Value("!" + paren(self.pop(), P_UNARY), P_UNARY))
        elif code == 0x50:  # Increment
            self.stack.append(binary(self.pop(), "+", Value("1"), P_ADD))
        elif code == 0x51:  # Decrement
            self.stack.append(binary(self.pop(), "-", Value("1"), P_ADD))
        elif code == 0x4A:  # ToNumber
            self.stack.append(Value("Number(%s)" % self.pop().text, P_MEMBER))
        elif code == 0x4B:  # ToString
            self.stack.append(Value("String(%s)" % self.pop().text, P_MEMBER))
        elif code == 0x44:  # TypeOf
            self.stack.append(Value("typeof " + paren(self.pop(), P_UNARY), P_UNARY))
        elif code == 0x45:  # TargetPath
            self.stack.append(Value("targetPath(%s)" % self.pop().text, P_MEMBER))
        elif code == 0x14:  # StringLength
            self.stack.append(Value("%s.length" % paren(self.pop(), P_MEMBER), P_MEMBER))
        elif code == 0x31:  # MBStringLength
            self.stack.append(Value("mbLength(%s)" % self.pop().text, P_MEMBER))
        elif code == 0x32:  # CharToAscii
            self.stack.append(Value("ord(%s)" % self.pop().text, P_MEMBER))
        elif code == 0x33:  # AsciiToChar
            self.stack.append(Value("chr(%s)" % self.pop().text, P_MEMBER))
        elif code == 0x36:  # MBCharToAscii
            self.stack.append(Value("mbOrd(%s)" % self.pop().text, P_MEMBER))
        elif code == 0x37:  # MBAsciiToChar
            self.stack.append(Value("mbChr(%s)" % self.pop().text, P_MEMBER))
        elif code == 0x18:  # ToInteger
            self.stack.append(Value("int(%s)" % self.pop().text, P_MEMBER))
        elif code == 0x30:  # RandomNumber
            self.stack.append(Value("random(%s)" % self.pop().text, P_MEMBER))
        elif code == 0x34:  # GetTime
            self.stack.append(Value("getTimer()", P_MEMBER))
        elif code == 0x15:  # StringExtract
            count, index, s = self.pop(), self.pop(), self.pop()
            self.stack.append(Value("substr(%s, %s, %s)" % (s.text, index.text, count.text), P_MEMBER))
        elif code == 0x35:  # MBStringExtract
            count, index, s = self.pop(), self.pop(), self.pop()
            self.stack.append(Value("mbSubstr(%s, %s, %s)" % (s.text, index.text, count.text), P_MEMBER))
        elif code == 0x4E:  # GetMember
            name, obj = self.pop(), self.pop()
            self.stack.append(self.member_value(obj, name))
        elif code == 0x4F:  # SetMember
            value, name, obj = self.pop(), self.pop(), self.pop()
            out.extend(self.assign(self.member_value(obj, name).text, value, indent))
        elif code == 0x3D:  # CallFunction
            name = self.pop()
            args = self.args(self.count())
            fn = Value(self.name_of(name), P_ATOM) if name.kind in ("str", "var") else name
            self.stack.append(call_value(fn, args))
        elif code == 0x52:  # CallMethod
            name, obj = self.pop(), self.pop()
            args = self.args(self.count())
            own = name.kind in ("undefined", "null") or name.raw == ""  # super(...): the object itself is called
            self.stack.append(call_value(obj if own else self.member_value(obj, name), args))
        elif code == 0x40:  # NewObject
            name = self.pop()
            args = self.args(self.count())
            self.stack.append(new_value(Value(self.name_of(name), P_ATOM), args))
        elif code == 0x53:  # NewMethod
            name, obj = self.pop(), self.pop()
            args = self.args(self.count())
            self.stack.append(new_value(self.member_value(obj, name), args))
        elif code == 0x42:  # InitArray
            n = self.count()
            vals = [self.pop() for _ in range(n)]
            self.stack.append(Value("[%s]" % ", ".join(v.text for v in vals), P_ATOM))
        elif code == 0x43:  # InitObject
            n = self.count()
            pairs = []
            for _ in range(n):
                value, key = self.pop(), self.pop()
                pairs.append((key, value))
            pairs.reverse()
            pairs = [("%s: %s" % (self.literal_name(k), v.text)) for k, v in pairs]
            self.stack.append(Value("{%s}" % ", ".join(pairs), P_ATOM))
        elif code == 0x22:  # GetProperty: target, index (index on top)
            prop, target = self.pop(), self.pop()
            self.stack.append(self.property_value(target, prop))
        elif code == 0x23:  # SetProperty: target, index, value
            value, prop, target = self.pop(), self.pop(), self.pop()
            if isinstance(prop.raw, int) and 0 <= prop.raw < len(PROPERTIES):
                out.append(ind(indent) + "%s.%s = %s;" % (target.text, PROPERTIES[prop.raw], value.text))
            else:
                out.append(ind(indent) + "setProperty(%s, %s, %s);" % (target.text, prop.text, value.text))
        elif code == 0x24:  # CloneSprite
            depth, target, source = self.pop(), self.pop(), self.pop()
            out.append(ind(indent) + "duplicateMovieClip(%s, %s, %s);" % (source.text, target.text, depth.text))
        elif code == 0x25:  # RemoveSprite
            out.append(ind(indent) + "removeMovieClip(%s);" % self.pop().text)
        elif code == 0x26:  # Trace
            out.append(ind(indent) + "trace(%s);" % self.pop().text)
        elif code == 0x27:  # StartDrag
            out.append(ind(indent) + "startDrag(%s);" % self.pop().text)
        elif code == 0x28:  # EndDrag
            out.append(ind(indent) + "stopDrag();")
        elif code == 0x2A:  # Throw
            out.append(ind(indent) + "throw %s;" % self.pop().text)
        elif code == 0x2B:  # CastOp
            b, a_ = self.pop(), self.pop()
            self.stack.append(Value("cast(%s, %s)" % (a_.text, b.text), P_MEMBER))
        elif code == 0x2C:  # ImplementsOp
            out.append(ind(indent) + "// implements")
        elif code == 0x3A:  # Delete
            name, obj = self.pop(), self.pop()
            out.append(ind(indent) + "delete %s;" % self.member_value(obj, name).text)
        elif code == 0x3B:  # Delete2
            out.append(ind(indent) + "delete %s;" % self.variable_value(self.pop()).text)
        elif code == 0x3E:  # Return
            out.append(ind(indent) + ("return %s;" % self.pop().text if self.stack else "return;"))
        elif code in (0x46, 0x55):  # Enumerate / Enumerate2
            obj = self.pop()
            out.append(ind(indent) + "// enumerate %s" % obj.text)
            self.stack.append(Value("null", P_ATOM, "null"))
        elif code == 0x69:  # Extends
            sup, sub = self.pop(), self.pop()
            out.append(ind(indent) + "// extends %s <- %s" % (sub.text, sup.text))
        elif code == 0x81:  # GotoFrame
            out.append(ind(indent) + "gotoAndStop(%d);" % (p.get("frame", 0) + 1))
        elif code == 0x8C:  # GotoLabel
            out.append(ind(indent) + "gotoAndStop(%s);" % quote(p.get("label", "")))
        elif code == 0x9F:  # GotoFrame2
            play = "gotoAndPlay" if p.get("setPlaying") else "gotoAndStop"
            if p.get("frame") is None:
                out.append(ind(indent) + "%s(%s);" % (play, self.pop().text))
            else:
                out.append(ind(indent) + "%s(%d);" % (play, p["frame"] + 1))
        elif code == 0x83:  # GetURL
            args = [quote(p.get("url", ""))]
            if p.get("target"):
                args.append(quote(p["target"]))
            out.append(ind(indent) + "getURL(%s);" % ", ".join(args))
        elif code == 0x9A:  # GetURL2
            target, url = self.pop(), self.pop()
            method = {1: "GET", 2: "POST"}.get(p.get("flags", 0) & 3)
            args = [url.text, target.text] + ([quote(method)] if method else [])
            out.append(ind(indent) + "getURL(%s);" % ", ".join(args))
        elif code == 0x06:  # Play
            out.append(ind(indent) + "play();")
        elif code == 0x07:  # Stop
            out.append(ind(indent) + "stop();")
        elif code == 0x04:  # NextFrame
            out.append(ind(indent) + "nextFrame();")
        elif code == 0x05:  # PreviousFrame
            out.append(ind(indent) + "prevFrame();")
        elif code == 0x09:  # StopSounds
            out.append(ind(indent) + "stopAllSounds();")
        elif code == 0x08:  # ToggleQuality
            out.append(ind(indent) + "// toggle quality")
        elif code == 0x20:  # SetTarget2
            out.append(ind(indent) + "// setTarget2 %s" % self.pop().text)
        elif code == 0x8A:  # WaitForFrame
            out.append(ind(indent) + "// waitForFrame(%s) skip %s" % (p.get("frame"), p.get("skip")))
        elif code == 0x8D:  # WaitForFrame2
            out.append(ind(indent) + "// waitForFrame2 skip %s" % p.get("skip"))
        elif code == 0x9E:  # Call
            out.append(ind(indent) + "// call frame %s" % self.pop().text)
        elif code == 0x88:  # ConstantPool
            self.pool = list(p.get("strings", []))
        elif code == 0x94:  # With
            obj = self.pop()
            out.append(ind(indent) + "with (%s) {" % obj.text)
            out.extend(self.indent_lines(self.body_lines(p.get("actions", [])), indent + 1))
            out.append(ind(indent) + "}")
        elif code == 0x8F:  # Try
            out.extend(self.try_lines(p, indent))
        elif code in (0x9B, 0x8E):  # DefineFunction / DefineFunction2
            self.define_function(a, indent, out)
        elif code == 0x00:  # End
            pass
        else:
            out.append(ind(indent) + "// action %s%s" % (a.name, self.operands(a)))
        return out

    # -- values

    def push_value(self, kind, v):
        if kind == "str":
            return Value(quote(v), P_ATOM, "str", raw=v)
        if kind in ("float", "double", "int"):
            return Value(num(v), P_ATOM, "num", raw=v)
        if kind == "bool":
            return Value("true" if v else "false", P_ATOM, "bool", raw=v)
        if kind == "null":
            return Value("null", P_ATOM, "null")
        if kind == "undefined":
            return Value("undefined", P_ATOM, "undefined")
        if kind == "register":
            return self.regs.get(v, Value("r%d" % v, P_ATOM, "var"))
        if kind == "constant":
            if isinstance(v, int) and 0 <= v < len(self.pool):
                s = self.pool[v]
                return Value(quote(s), P_ATOM, "str", raw=s)
            return Value("/*constant %s*/" % v, P_ATOM, "unknown")
        return Value("/*push %s*/" % kind, P_ATOM, "unknown")

    def literal_name(self, v):
        if v.kind == "str":
            return v.raw if IDENT.match(v.raw) else quote(v.raw)
        return v.text

    def property_value(self, target, prop):
        if isinstance(prop.raw, int) and 0 <= prop.raw < len(PROPERTIES):
            return member_of(target, PROPERTIES[prop.raw])
        return Value("getProperty(%s, %s)" % (target.text, prop.text), P_MEMBER)

    def try_lines(self, p, indent):
        out = [self.ind(indent) + "try {"]
        out.extend(self.indent_lines(self.body_lines(p.get("try", [])), indent + 1))
        catch, cv = p.get("catch", []), p.get("catchVar")
        if catch:
            cname = ("r%d" % cv) if isinstance(cv, int) else (cv or "e")
            out.append(self.ind(indent) + "} catch (%s) {" % cname)
            out.extend(self.indent_lines(self.body_lines(catch), indent + 1))
        fin = p.get("finally", [])
        if fin:
            out.append(self.ind(indent) + "} finally {")
            out.extend(self.indent_lines(self.body_lines(fin), indent + 1))
        out.append(self.ind(indent) + "}")
        return out

    def define_function(self, a, indent, out):
        p = a.parsed
        name = p.get("name", "")
        regs = {}
        if a.code == 0x9B:
            params = list(p.get("params", []))
        else:
            params = []
            first = 1
            for bit, pname in ((1, "this"), (4, "arguments"), (16, "super"), (64, "_root"), (128, "_parent"), (256, "_global")):
                if p.get("flags", 0) & bit:  # registers the player fills before the first action
                    regs[first] = Value(pname, P_ATOM, "var")
                    first += 1
            for reg, pname in p.get("params", []):
                params.append(pname)
                if reg:
                    regs[reg] = Value(pname, P_ATOM, "var", raw=pname)
        body = self.body_lines(p.get("actions", []), regs)
        if name:
            out.append(self.ind(indent) + "function %s(%s) {" % (name, ", ".join(params)))
            out.extend(self.indent_lines(body, indent + 1))
            out.append(self.ind(indent) + "}")
        else:
            self.stack.append(Value("", P_ATOM, "function", params=", ".join(params), body=body))

    def operands(self, a):
        p = a.parsed
        parts = []
        if "values" in p:
            vals = [self.push_value(k, v).text for k, v in p["values"][:8]]
            if len(p["values"]) > 8:
                vals.append("...")
            parts.append(", ".join(vals))
        if "strings" in p:
            s = [quote(x) for x in p["strings"][:8]]
            if len(p["strings"]) > 8:
                s.append("...")
            parts.append(", ".join(s))
        if "offset" in p:
            parts.append("-> %+d" % p["offset"])
        if "frame" in p:
            parts.append("frame %s" % p["frame"])
        if "skip" in p:
            parts.append("skip %d" % p["skip"])
        if "register" in p:
            parts.append("r%d" % p["register"])
        if "url" in p:
            parts.append(quote(p["url"]))
        if "target" in p:
            parts.append(quote(p["target"]))
        if "label" in p:
            parts.append(quote(p["label"]))
        if "flags" in p:
            parts.append("flags 0x%X" % p["flags"])
        if "setPlaying" in p:
            parts.append("setPlaying %s" % p["setPlaying"])
        if "name" in p:
            parts.append("name %s" % quote(p["name"]))
        if "params" in p:
            parts.append("params %d" % len(p["params"]))
        if not parts and a.data:
            parts.append(a.data[:16].hex())
        return (" " + " ".join(parts)) if parts else ""


# ---- exporting -----------------------------------------------------------

@dataclass
class Summary:
    blocks: int = 0
    files: int = 0
    errors: int = 0
    messages: list = field(default_factory=list)  # (place, why)


def export_block(place, data, swf_name="movie.swf"):
    """-> (text of one .as file, errors). A bad action is reported, not raised."""
    actions, errors = decode_block(data)
    lines = ["// %s: %s" % (swf_name, place),
             "// AVM1 action block, %d bytes. Readable pseudo-AS2 from tools/as2export (not a decompiler)."
             % len(data), ""]
    try:
        lines.extend(Emitter(actions).run())
    except Exception as e:  # noqa: BLE001 - one bad block must not stop the export
        why = "%s: %s" % (type(e).__name__, e)
        errors = list(errors) + [(0, "emitter failed: " + why)]
        lines.append("// ERROR: emitter failed: " + why)
    for at, why in errors:
        lines.append("// ERROR +%d: %s" % (at, why))
    return "\n".join(lines) + "\n", errors


def export_movie(movie, outdir, only_id=None, only_frame=None, swf_name=None):
    """write one .as per action block of movie -> Summary"""
    outdir = Path(outdir)
    outdir.mkdir(parents=True, exist_ok=True)
    name = swf_name or Path(movie.path).name
    summary = Summary()
    for where, why in movie.errors:
        summary.errors += 1
        summary.messages.append((where, why))
    used = set()
    for place, data in movie.action_blocks:
        info = parse_place(place)
        if only_id is not None and info.id != only_id:
            continue
        if only_frame is not None and info.frame != only_frame:
            continue
        summary.blocks += 1
        try:
            text, errors = export_block(place, data, name)
        except Exception as e:  # noqa: BLE001 - keep the rest of the movie
            summary.errors += 1
            summary.messages.append((place, "%s: %s" % (type(e).__name__, e)))
            continue
        summary.errors += len(errors)
        for at, why in errors:
            summary.messages.append(("%s +%d" % (place, at), why))
        base = slug(place)
        fname, n = base, 1
        while fname in used:
            n += 1
            fname = "%s_%d" % (base, n)
        used.add(fname)
        (outdir / (fname + ".as")).write_text(text, encoding="utf-8")
        summary.files += 1
    return summary


def main(argv):
    ap = argparse.ArgumentParser(prog="export_as2.py",
                                 description="Export a SWF's AVM1 action blocks as readable AS2 text.")
    ap.add_argument("input", help="the SWF")
    ap.add_argument("outdir", help="where the .as files go")
    ap.add_argument("--id", type=int, dest="only_id", help="only this character id (0 = root)")
    ap.add_argument("--frame", type=int, dest="only_frame", help="only this frame")
    args = ap.parse_args(argv)
    try:
        movie = read(args.input)
    except (OSError, ValueError) as e:
        print("error: %s" % e, file=sys.stderr)
        return 2
    s = export_movie(movie, args.outdir, args.only_id, args.only_frame)
    print("%s: %d blocks, %d files, %d errors -> %s" %
          (Path(args.input).name, s.blocks, s.files, s.errors, args.outdir))
    for where, why in s.messages[:10]:
        print("  ERROR %s: %s" % (where, why))
    if len(s.messages) > 10:
        print("  ... %d more errors" % (len(s.messages) - 10))
    return 0 if s.errors == 0 else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
