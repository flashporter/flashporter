#!/usr/bin/env python3
"""Made-up programs for as3export: does the exported AS3 do what the bytecode does?

    python tools/as3export/programs.py [FIRST LAST]     try the programs FIRST..LAST-1 (needs node; default 0 1000)
    python tools/as3export/programs.py --show N         program N: its code and the exported text

A program is one method, made from its number: ifs, loops, switches, try / catch, `&&` / `||`, `?:`, assignments and
`++` used as values, in the code the Flash compiler writes for them. It calls t, f, g, h and m, which note what they
were called with. The method runs twice: here, instruction by instruction (run_code), and as the text as3export wrote,
in node (the types taken off, that text is JavaScript). Both must make the same calls in the same order and return the
same value. The expected side is the bytecode, read by a small interpreter: no Flash Player is asked.

A method that as3export gives up on ("failed") or writes as a state machine ("partial") is counted, not compared: it
says so in its text. What this looks for is text that reads well and does something else.

The idea came from trying pyflashkit (https://github.com/bitalizer/pyflashkit, MIT) as a second reader of the same
SWFs and its AbcBuilder to make ABC blocks; none of its code is here.
"""
import json
import random
import re
import shutil
import struct
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
for folder in (HERE, HERE.parent / "abcdump", HERE.parent / "avm1"):
    if str(folder) not in sys.path:
        sys.path.insert(0, str(folder))

import export_as3  # noqa: E402
from abcfile import parse  # noqa: E402
from as3names import Names  # noqa: E402
from avm2_ops import OPCODES, disassemble  # noqa: E402

CODE_OF = {name: code for code, (name, _kinds) in OPCODES.items()}
JUMPS = {name for name in CODE_OF if name.startswith("if") or name == "jump"}
NAMES = ("t", "f", "g", "h", "m", "p", "q")     # functions, then two fields of `this`
ARGUMENTS = ((0, 0), (1, 2), (5, 3), (4, 7), (2, 9))
MOST_CALLS, MOST_STEPS = 400, 6000


def u30(n):
    out = bytearray()
    while n > 0x7F:
        out.append(n & 0x7F | 0x80)
        n >>= 7
    out.append(n)
    return bytes(out)


def int32(v):
    v &= 0xFFFFFFFF
    return v - (1 << 32) if v >> 31 else v


class Maker:
    """one program: registers 1, 2 are the parameters, 3..6 the variables, 20.. the compiler's own"""

    def __init__(self, seed, names):
        self.random = random.Random(seed)
        self.names = names          # NAMES -> multiname index
        self.code = []              # (instruction, operands), ("@", label) where a label stands
        self.labels = 0
        self.exceptions = []        # (from, to, target) labels
        self.places = []            # (break, continue or None) of the loops and switches around
        self.next_register = 20
        self.traces = 0

    # ---- writing
    def op(self, name, *operands):
        self.code.append((name, operands))

    def label(self):
        self.labels += 1
        return "L%d" % self.labels

    def at(self, label):
        self.code.append(("@", label))

    def register(self):
        self.next_register += 1
        return self.next_register - 1

    def get(self, r):
        self.op("getlocal_%d" % r) if r < 4 else self.op("getlocal", r)

    def set(self, r):
        self.op("setlocal_%d" % r) if r < 4 else self.op("setlocal", r)

    def number(self, n):
        self.op("pushbyte", n)

    def call(self, name, *arguments, void=False):
        self.op("findpropstrict", self.names[name])
        for argument in arguments:
            argument()
        self.op("callpropvoid" if void else "callproperty", self.names[name], len(arguments))

    def trace(self):
        self.traces += 1
        n = self.traces
        self.call("t", lambda: self.op("pushshort", n), lambda: self.whole(1), void=True)

    def variable(self):
        return self.random.randint(1, 6)

    # ---- values
    def whole(self, deep=0):
        """an int on the stack"""
        rnd = self.random
        k = rnd.random()
        if deep > 2 or k < .25:
            return self.get(self.variable())
        if rnd.random() < .22:
            return self.field(deep)
        if k < .4:
            self.number(rnd.randint(0, 9))
        elif k < .65:
            self.whole(deep + 1)
            self.whole(deep + 1)
            self.op(rnd.choice(("add", "subtract", "multiply", "bitand", "bitor", "bitxor")))
            self.op("converti")
        elif k < .8:
            self.call("f", lambda: self.whole(deep + 1))
            self.op("converti")
        elif k < .88:                           # c ? a : b
            other, end = self.label(), self.label()
            self.test(other, False, deep + 1)
            self.whole(deep + 1)
            self.op("jump", end)
            self.at(other)
            self.whole(deep + 1)
            self.at(end)
        elif k < .94:                           # (x = a)
            r = self.variable()
            self.whole(deep + 1)
            self.op("dup")
            self.set(r)
        else:                                   # x++, ++x
            r = self.variable()
            self.get(r)
            for name in rnd.choice((("dup", "increment_i"), ("increment_i", "dup"))):
                self.op(name)
            self.set(r)

    def field(self, deep):
        """this.p, this.p = a, this.p++ as a value, or the call that sets p and returns q"""
        rnd = self.random
        name = self.names[rnd.choice("pq")]
        k = rnd.random()
        if k < .45:
            self.op("getlocal_0")
            self.op("getproperty", name)
        elif k < .6:
            value = self.register()
            self.op("getlocal_0")
            self.whole(deep + 1)
            self.op("dup")
            self.set(value)
            self.op("setproperty", name)
            self.get(value)
            self.op("kill", value)
        elif k < .8:
            owner, value = self.register(), self.register()
            self.op("getlocal_0")
            self.op("dup")
            self.set(owner)
            self.op("getproperty", name)
            for step in rnd.choice((("dup", "increment_i"), ("increment_i", "dup"))):
                self.op(step)
            self.set(value)
            self.get(owner)
            self.get(value)
            self.op("setproperty", name)
            self.op("kill", value)
            self.op("kill", owner)
        else:
            self.call("m", lambda: self.whole(deep + 1))
            self.op("converti")

    def boolean(self, deep=0):
        rnd = self.random
        k = rnd.random()
        if deep < 3 and k < .4:                 # a && b, a || b
            end = self.label()
            self.boolean(deep + 1)
            self.op("dup")
            self.op(rnd.choice(("iffalse", "iftrue")), end)
            self.op("pop")
            self.boolean(deep + 1)
            self.at(end)
        elif k < .5:
            self.boolean(deep + 1) if deep < 3 else self.op("pushtrue")
            self.op("not")
        elif k < .6:
            self.call("g", lambda: self.whole(2))
            self.op("convertb")
        else:
            self.whole(deep + 1)
            self.whole(deep + 1)
            self.op(rnd.choice(("lessthan", "lessequals", "greaterthan", "greaterequals", "equals", "strictequals")))

    def test(self, label, when, deep=0):
        """jump to the label when the condition is `when`"""
        if self.random.random() < .5:
            self.whole(deep + 1)
            self.whole(deep + 1)
            self.op(self.random.choice(("ifnlt", "ifnle", "ifngt", "ifnge", "ifne", "ifeq", "ifstrictne", "iflt", "ifge",
                                        "ifgt", "ifle", "ifstricteq")), label)
        else:
            self.boolean(deep)
            self.op("iftrue" if when else "iffalse", label)

    # ---- statements: each returns True when nothing after it is reached
    def block(self, deep, count=None):
        return any(self.statement(deep) for _ in range(count or self.random.randint(1, 3)))

    def statement(self, deep):
        rnd = self.random
        k = rnd.random()
        if deep > 3:
            k *= .35
        if k < .2:
            self.trace()
        elif k < .32:
            self.whole()
            self.set(self.variable())
        elif k < .33:
            self.op("inclocal_i", self.variable())
        elif k < .35:
            name = self.names[rnd.choice("pq")]
            self.op("getlocal_0")
            self.whole()
            self.op("setproperty", name)
        elif k < .55:
            self.if_(deep)
        elif k < .72:
            self.loop(deep)
        elif k < .80 and self.places:
            leave, again = rnd.choice(self.places) if rnd.random() < .3 else self.places[-1]
            self.op("jump", leave if again is None or rnd.random() < .5 else again)
            return True
        elif k < .82:
            self.whole()
            self.op("returnvalue")
            return True
        elif k < .93:
            self.switch(deep)
        elif k < .97:
            self.try_(deep)
        else:
            self.trace()
        return False

    def if_(self, deep):
        other = self.label()
        self.test(other, False)
        left = self.block(deep + 1)
        if self.random.random() < .5:
            end = self.label()
            if not left or self.random.random() < .5:
                self.op("jump", end)            # (also after a return: the compiler writes it)
            self.at(other)
            self.block(deep + 1)
            self.at(end)
        else:
            self.at(other)

    def loop(self, deep):
        kind = self.random.choice(("while", "for", "do"))
        top, again, test, end = (self.label() for _ in range(4))
        i = self.register()
        self.number(0)
        self.set(i)
        if kind != "do":
            self.op("jump", test)
        self.at(top)
        self.op("label")
        if kind == "while":
            self.op("inclocal_i", i)
        self.places.append((end, test if kind == "while" else again))
        self.block(deep + 1)
        self.places.pop()
        if kind != "while":
            self.at(again)
            self.op("inclocal_i", i)
        self.at(test)
        self.get(i)
        self.number(self.random.randint(1, 4))
        if kind != "do" and self.random.random() < .4:      # i < n && b
            both = self.label()
            self.op("lessthan")
            self.op("dup")
            self.op("iffalse", both)
            self.op("pop")
            self.boolean(2)
            self.at(both)
            self.op("iftrue", top)
        else:
            self.op("iflt", top)
        self.at(end)

    def switch(self, deep):
        rnd = self.random
        cases = [self.label() for _ in range(rnd.randint(2, 4))]
        default, choose, chosen, end = (self.label() for _ in range(4))
        subject = self.register()
        self.whole()
        self.set(subject)
        self.op("jump", choose)
        self.places.append((end, next((again for _leave, again in self.places[::-1] if again), None)))
        for label in cases + [default] if rnd.random() < .7 else [default] + cases:
            self.at(label)
            self.op("label")
            if not self.block(deep + 1) and rnd.random() < .7:
                self.op("jump", end)            # else it falls into the next case
        self.op("jump", end)
        self.places.pop()
        self.at(choose)
        for k in range(len(cases)):
            other = self.label()
            self.number(k * 2)
            self.get(subject)
            self.op("ifstrictne", other)
            self.number(k)
            self.op("jump", chosen)
            self.at(other)
        self.number(len(cases))
        self.at(chosen)
        self.op("kill", subject)
        self.op("lookupswitch", default, *cases, default)
        self.at(end)

    def try_(self, deep):
        start, stop, handler, end = (self.label() for _ in range(4))
        self.at(start)
        self.call("h", lambda: self.whole(1), void=True)    # throws when its argument is odd
        self.block(deep + 1)
        self.at(stop)
        self.op("jump", end)
        self.at(handler)
        scope = self.register()
        self.exceptions.append((start, stop, handler))
        for name in ("getlocal_0", "pushscope"):
            self.op(name)
        self.op("newcatch", len(self.exceptions) - 1)
        self.op("dup")
        self.set(scope)
        for name in ("dup", "pushscope", "swap"):
            self.op(name)
        self.op("setslot", 1)
        self.trace()
        self.op("popscope")
        self.op("kill", scope)
        self.at(end)

    def method(self):
        self.op("getlocal_0")
        self.op("pushscope")
        for r in (3, 4, 5, 6):
            self.number(self.random.randint(0, 9))
            self.set(r)
        self.block(1, self.random.randint(1, 3))
        self.call("t", lambda: self.op("pushshort", 9999), lambda: self.get(3), void=True)
        self.get(4)
        self.op("returnvalue")
        return self.assembled()

    def assembled(self):
        """-> (code, [(from, to, target)] offsets)"""
        def size(name, operands):
            if name == "lookupswitch":
                return 1 + 3 * len(operands) + len(u30(len(operands) - 2))
            if name in JUMPS:
                return 4
            return 2 if name == "pushbyte" else 1 + sum(len(u30(x)) for x in operands)

        def s24(v):
            return struct.pack("<i", v)[:3]
        where, p = {}, 0
        for name, operands in self.code:
            if name == "@":
                where[operands] = p
            else:
                p += size(name, operands)
        out = bytearray()
        for name, operands in self.code:
            if name == "@":
                continue
            here = len(out)
            out.append(CODE_OF[name])
            if name == "lookupswitch":
                default, *cases = operands
                out += s24(where[default] - here) + u30(len(cases) - 1) + b"".join(s24(where[c] - here) for c in cases)
            elif name in JUMPS:
                out += s24(where[operands[0]] - here - 4)
            elif name == "pushbyte":
                out.append(operands[0])
            else:
                out += b"".join(u30(x) for x in operands)
        return bytes(out), [tuple(where[x] for x in e) for e in self.exceptions]


class Endless(Exception):
    """too long, or a number that JavaScript and AS3 would keep differently: not compared"""


class Thrown(Exception):
    pass


ARITHMETIC = {
    "add": lambda a, b: a + b, "subtract": lambda a, b: a - b, "multiply": lambda a, b: a * b,
    "bitand": lambda a, b: int32(a) & int32(b), "bitor": lambda a, b: int32(a) | int32(b),
    "bitxor": lambda a, b: int32(a) ^ int32(b),
}
COMPARISONS = {
    "lt": lambda a, b: a < b, "le": lambda a, b: a <= b, "gt": lambda a, b: a > b, "ge": lambda a, b: a >= b,
    "eq": lambda a, b: a == b, "ne": lambda a, b: a != b, "stricteq": lambda a, b: a == b, "strictne": lambda a, b: a != b,
    "nlt": lambda a, b: not a < b, "nle": lambda a, b: not a <= b, "ngt": lambda a, b: not a > b,
    "nge": lambda a, b: not a >= b,
    "lessthan": lambda a, b: a < b, "lessequals": lambda a, b: a <= b, "greaterthan": lambda a, b: a > b,
    "greaterequals": lambda a, b: a >= b, "equals": lambda a, b: a == b, "strictequals": lambda a, b: a == b,
}


def run_code(code, exceptions, arguments, name_of):
    """the program, one instruction after another -> [calls, returned value or "THROWN"]"""
    instructions, errors = disassemble(code)
    if errors:
        raise ValueError(errors)
    index = {i.offset: k for k, i in enumerate(instructions)}
    registers = [None, *arguments] + [None] * 200
    fields = {"p": 1, "q": 2}
    stack, calls, pc = [], [], 0
    for _ in range(MOST_STEPS):
        ins = instructions[pc]
        pc += 1
        name = ins.name
        operand = ins.operands[0][1] if ins.operands else None
        if name.startswith("getlocal"):
            stack.append(registers[operand if operand is not None else int(name[-1])])
        elif name.startswith("setlocal"):
            registers[operand if operand is not None else int(name[-1])] = stack.pop()
        elif name in ("pushbyte", "pushshort"):
            stack.append(operand)
        elif name == "pushtrue":
            stack.append(True)
        elif name in ARITHMETIC:
            b, a = int(stack.pop()), int(stack.pop())
            stack.append(ARITHMETIC[name](a, b))
        elif name == "converti":
            if int32(stack[-1]) != stack[-1]:
                raise Endless
        elif name == "convertb":
            stack.append(bool(stack.pop()))
        elif name == "not":
            stack.append(not stack.pop())
        elif name == "dup":
            stack.append(stack[-1])
        elif name in ("pop", "pushscope"):
            stack.pop()
        elif name == "swap":
            stack[-1], stack[-2] = stack[-2], stack[-1]
        elif name == "increment_i":
            stack.append(int32(stack.pop() + 1))
        elif name == "inclocal_i":
            registers[operand] = int32(registers[operand] + 1)
        elif name == "jump":
            pc = index[ins.offset + 4 + operand]
        elif name in ("iftrue", "iffalse"):
            if bool(stack.pop()) == (name == "iftrue"):
                pc = index[ins.offset + 4 + operand]
        elif name.startswith("if"):
            b, a = stack.pop(), stack.pop()
            if COMPARISONS[name[2:]](a, b):
                pc = index[ins.offset + 4 + operand]
        elif name in COMPARISONS:
            b, a = stack.pop(), stack.pop()
            stack.append(COMPARISONS[name](a, b))
        elif name == "lookupswitch":
            default, cases = operand
            k = stack.pop()
            pc = index[ins.offset + (cases[k] if 0 <= k < len(cases) else default)]
        elif name in ("findpropstrict", "newcatch"):
            stack.append(name)
        elif name == "getproperty":
            stack[-1] = fields[name_of[operand]]
        elif name == "setproperty":
            fields[name_of[operand]] = stack.pop()
            stack.pop()
        elif name == "setslot":
            del stack[-2:]
        elif name in ("callproperty", "callpropvoid"):
            count = ins.operands[1][1]
            given = stack[-count:]
            del stack[-count - 1:]
            called = name_of[operand]
            calls.append([called, *given])
            if len(calls) > MOST_CALLS:
                raise Endless
            if called == "h" and given[0] & 1:
                target = next((e[2] for e in exceptions if e[0] <= ins.offset < e[1]), None)
                if target is None:
                    return [calls, "THROWN"]
                stack, pc = ["the error"], index[target]
                continue
            if called == "m":
                fields["p"] = given[0] & 31
            if name == "callproperty":
                stack.append({"f": given[0] * 3 & 15, "g": bool(given[0] & 1), "m": fields["q"]}[called])
        elif name == "returnvalue":
            return [calls, stack.pop()]
        elif name not in ("label", "kill", "popscope"):
            raise ValueError(name)
    raise Endless


# the text side: t, f, g, h, m as above; one line of JSON in ([source, [arguments, ...]], ...), one out
RUNNER = """
const vm = require('vm');
class Endless extends Error {}
let calls = [];
function note(...a) { calls.push(a); if (calls.length > %d) { throw new Endless(); } }
const self = {
    t(a, b) { note('t', a, b); }, f(a) { note('f', a); return a * 3 & 15; }, g(a) { note('g', a); return !!(a & 1); },
    h(a) { note('h', a); if (a & 1) { throw 1; } }, m(a) { note('m', a); self.p = a & 31; return self.q; }
};
const out = [];
for (const [source, argumentLists] of JSON.parse(require('fs').readFileSync(0, 'utf8'))) {
    let run;
    try {
        run = new Function('int', 't', 'f', 'g', 'h', 'm', 'return (' + source + ')')(
            x => x | 0, self.t, self.f, self.g, self.h, self.m);
    } catch (e) { out.push('does not parse: ' + e); continue; }
    out.push(argumentLists.map(a => {
        calls = []; self.p = 1; self.q = 2;
        let value;
        try {
            value = vm.runInNewContext('run.apply(self, a)', {run, self, a}, {timeout: 1000});
        } catch (e) { value = e === 1 ? 'THROWN' : e instanceof Endless ? 'does not end' : 'error: ' + e; }
        return [calls, value];
    }));
}
console.log(JSON.stringify(out));
""" % MOST_CALLS


def javascript(lines):
    """the exported method as a JavaScript function: its types taken off"""
    text = "\n".join(lines)
    text = re.sub(r"^\s*function run\(([^)]*)\)[^{]*", lambda m: "function(%s)" % re.sub(r":[\w*]+", "", m.group(1)), text)
    text = re.sub(r"\bcatch \((\w+):[^)]*\)", r"catch (\1)", text)
    return re.sub(r"\bvar (\w+):[\w*]+", r"var \1", text)


def make(seed, builder):
    """program `seed` in an ABC of this AbcBuilder (test_export_as3.py) -> (abc, method, code, exceptions, name_of)"""
    names = {n: builder.qname(0, builder.string(n)) for n in NAMES}
    whole = builder.qname(0, builder.string("int"))
    test = builder.qname(0, builder.string("Test"))
    maker = Maker(seed, names)
    code, exceptions = maker.method()
    method = builder.method(params=(whole, whole), ret=whole)
    builder.body(method, code, max_stack=40, locals_=maker.next_register, exceptions=[(*e, 0, 0) for e in exceptions])
    builder.instance(test, init=method)
    builder.klass(init=method)
    builder.script(init=method)
    abc = parse(builder.build())
    if abc.errors:
        raise ValueError(abc.errors)
    return abc, abc.methods[method], code, exceptions, {k: n for n, k in names.items()}


def export(abc, method):
    return export_as3.emit_method(abc, Names(abc), method, "function run", {}, 0, indent=0)


def try_programs(first, last, builder_class):
    """-> (how many came out "full", "partial", "failed", [(program, arguments, what is different)])"""
    counts, asked, expected = {"full": 0, "partial": 0, "failed": 0}, [], []
    for seed in range(first, last):
        abc, method, code, exceptions, name_of = make(seed, builder_class())
        lines, status = export(abc, method)
        counts[status] += 1
        if status != "full":
            continue
        runs = []
        for arguments in ARGUMENTS:
            try:
                runs.append((arguments, run_code(code, exceptions, arguments, name_of)))
            except Endless:
                pass
        asked.append((javascript(lines), [a for a, _ in runs]))
        expected.append((seed, runs))
    result = subprocess.run([shutil.which("node"), "-e", RUNNER], input=json.dumps(asked), capture_output=True, text=True,
                            encoding="utf-8")
    if result.returncode:
        raise RuntimeError(result.stderr)
    wrong = []
    for (seed, runs), got in zip(expected, json.loads(result.stdout)):
        if isinstance(got, str):
            wrong.append((seed, None, got))
            continue
        for (arguments, want), have in zip(runs, got):
            if have != want:
                n = next((k for k, (a, b) in enumerate(zip(have[0], want[0])) if a != b), min(len(have[0]), len(want[0])))
                wrong.append((seed, arguments, "call %d: the text %s, the code %s; returned %s, %s" % (
                    n, have[0][n:n + 1], want[0][n:n + 1], have[1], want[1])))
                break
    return counts, wrong


def main(argv):
    from test_export_as3 import AbcBuilder
    if argv[:1] == ["--show"]:
        abc, method, code, exceptions, _names = make(int(argv[1]), AbcBuilder())
        import abcdump
        for ins in disassemble(code)[0]:
            print(abcdump.instruction_line(abc, ins))
        print("try ranges: %s" % (exceptions,))
        print("\n".join(export(abc, method)[0]))
        return 0
    if shutil.which("node") is None:
        print("needs node on PATH")
        return 2
    first, last = (int(argv[0]), int(argv[1])) if len(argv) == 2 else (0, 1000)
    counts, wrong = try_programs(first, last, AbcBuilder)
    for seed, arguments, what in wrong:
        print("program %d %s: %s" % (seed, arguments, what))
    print("%d programs: %d full, %d partial, %d failed; %d of the full ones do something else" % (
        last - first, counts["full"], counts["partial"], counts["failed"], len(wrong)))
    return 1 if wrong else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
