"""A method body as structured AS3 that compiles and translates (2026-12-10).

    from body import Body
    lines, status, info = Body(names, abc, body, method, local_names, slots, types).run()

decompile.MethodEmitter walks the instructions in order and keeps labels and `goto` where a pattern does not fit,
which is readable but is not AS3. This module rebuilds the control flow instead:

1. basic blocks (a leader at every branch target, after every branch, return or throw, and at every exception
   range bound), their successors, and an exception handler as a block entered with the exception on the stack;
2. every block run with a symbolic stack (MethodEmitter.op for one instruction), in reverse post-order, so a block
   starts with the values its predecessors leave. Where two paths leave different values (a ternary, `a && b` or
   `a || b` as a value, the index of a compiled switch) the region between is folded into one `?:` expression;
   where it cannot be, the values go through temporaries. A value with side effects (a call, `new`, an assignment)
   is never moved across a statement or evaluated twice: it is kept in a temporary first;
3. conditions of blocks that only test are merged into `&&` / `||`;
4. loops are found from the dominator tree (natural loops), then the blocks are written as `while`, `do ... while`,
   `if` / `else`, `switch`, `try` / `catch`, `for each` / `for in`, with `break` / `continue` (labelled when they leave
   an outer loop). The join of an `if` is its immediate post-dominator in its loop's region;
5. a body whose flow cannot be written that way (an irreducible loop, a block reached twice) becomes a state machine
   (`while (true) switch (_pc_)`): valid AS3 that does what the bytecode does, never a `goto`;
6. the locals are declared at the top with the type their stores show (a coerce/convert before the store, a literal,
   `new X`, a member of a known class), named like FFDec names them (`_loc3_`) unless the body has debug names.

status: "full" (structured), "partial" (a state machine, or an instruction kept as a `// pcode:` comment), "failed".
"""
import re
from dataclasses import dataclass, field

import opaque

from decompile import (COND, COND2_OPS, P_ADD, P_AND, P_ATOM, P_EQ, P_MEMBER, P_OR, P_REL, P_UNARY, SKIP,
                       MethodEmitter, Value, binary, debug_names, has_effect, paren, stack_shape)
from as3names import is_name
from avm2_ops import disassemble


def param_names_of(abc, method):
    """the parameter names a (nested) function's body uses: a valid unique method_info name, else the debug
    opcode's name for the register (Doodle God's closure in Document: method_info says indexOf, indexOf; the
    debug opcodes say i and s), else paramN"""
    raw = []
    for k in range(method.param_count):
        name = abc.string(method.param_names[k]) if k < len(method.param_names) else ""
        raw.append(name if is_name(name) else "")
    debug = {}
    if method.body is not None and 0 <= method.body < len(abc.bodies):
        body = abc.bodies[method.body]
        ins, _errs = disassemble(body.code)
        debug = debug_names(abc, ins, body.local_count)
    out = []
    used = set()
    for k in range(method.param_count):
        name = raw[k]
        if not name or raw.count(name) > 1 or name.startswith(("arg", "local")):
            dbg = debug.get(k + 1)
            if dbg and is_name(dbg) and dbg not in used:
                name = dbg
            elif not name or raw.count(name) > 1:
                name = "param%d" % (k + 1)
        while name in used:
            name += "_"
        used.add(name)
        out.append(name)
    return out

P_COND = 15
P_ASSIGN = 10

NOISE = {"label", "debug", "debugline", "debugfile", "nop", "bkpt", "bkptline", "timestamp", "kill"}
def stores_meet(first, second):
    """does one of two expressions set a variable that the other one reads (their order matters then)"""
    def sets(text):
        return {n for m in re.finditer(r"([A-Za-z_$][\w$]*)(?: [-+*/%&|^<>]*= |\+\+|--)|(?:\+\+|--)([A-Za-z_$][\w$]*)", text) for n in m.groups() if n}

    def reads(text):
        return set(re.findall(r"[A-Za-z_$][\w$]*", text))
    return bool(sets(first) & reads(second) or sets(second) & reads(first))


STORES = ("setlocal", "setlocal_0", "setlocal_1", "setlocal_2", "setlocal_3", "setproperty", "initproperty",
          "setslot", "setsuper", "setglobalslot")
# values whose text can be repeated and kept across a statement: no side effect, not changed by one
CONSTANT_KINDS = {"num", "str", "bool", "null", "undefined", "temp", "scope", "global", "function", "activation",
                  "catchscope", "this"}
# a duplicate (dup) of these is evaluated twice in the text: only for values without side effects
DUP_SAFE_KINDS = CONSTANT_KINDS | {"local", "member", "value", "inc", "merge"}
INT_OPS = {"add_i", "subtract_i", "multiply_i", "bitand", "bitor", "bitxor", "lshift", "rshift", "negate_i",
           "increment_i", "decrement_i", "bitnot"}
NUMBER_OPS = {"subtract", "multiply", "divide", "modulo", "negate", "increment", "decrement"}
BOOL_OPS = {"equals", "strictequals", "lessthan", "lessequals", "greaterthan", "greaterequals", "instanceof", "in",
            "not", "istype", "istypelate"}
CONVERT_TYPES = {"convertb": "Boolean", "converti": "int", "convertu": "uint", "convertd": "Number",
                 "converts": "String", "coerce_b": "Boolean", "coerce_i": "int", "coerce_u": "uint",
                 "coerce_d": "Number", "coerce_s": "String"}
NUMERIC = {"int", "uint", "Number"}
# the domain memory operators, as ASC 2.0's source has them: calls of the functions of avm2.intrinsics.memory
MEMORY_OPS = {"li8": "int", "li16": "int", "li32": "int", "lf32": "Number", "lf64": "Number",
              "sxi1": "int", "sxi8": "int", "sxi16": "int", "si8": None, "si16": None, "si32": None,
              "sf32": None, "sf64": None}


class SpillFirst(Exception):
    """what lies on the stack under the test that ends `block` has to be stored before the test (Body.entry_for)"""

    def __init__(self, block):
        super().__init__(block)
        self.block = block


class Unstructured(Exception):
    """the flow does not fit the structured statements: the body becomes a state machine"""


EQ_FLIP = {"==": "!=", "!=": "==", "===": "!==", "!==": "==="}


def clone(v):
    c = Value(v.text, v.prec, v.kind, v.raw)
    c.__dict__.update({k: x for k, x in v.__dict__.items() if k not in ("text", "prec", "kind", "raw", "base",
                                                                       "negated")})
    return c


def negate(v):
    """!v, exactly: a negation of a negation is the value again; == / === flip (also right for NaN), but < <= > >=
    do not (!(a < b) is not a >= b when one is NaN), and nothing inside && / || is touched
    (decompile.not_value flipped the one comparison of `a >= 0 && b`)"""
    orig = getattr(v, "neg_of", None)
    if orig is not None:
        return orig
    cmp = getattr(v, "cmp", None)
    if cmp is not None and cmp[0] in EQ_FLIP:
        op, a, b = cmp
        r = binary(a, EQ_FLIP[op], b, P_EQ)
        r.cmp = (EQ_FLIP[op], a, b)
        r.neg_of = v
        return r
    r = Value("!" + paren(v, P_UNARY), P_UNARY, "value")
    r.neg_of = v
    return r


def vtype(v):
    return getattr(v, "vtype", None)


def typed(v, t):
    v.vtype = t
    return v


@dataclass
class Block:
    id: int
    start: int                 # first instruction index
    end: int                   # one past the last
    succ: list = field(default_factory=list)
    preds: list = field(default_factory=list)
    term: str = "fall"         # fall, jump, cond, switch, return, throw
    targets: list = field(default_factory=list)    # cond: [true, false]; jump/fall: [t]; switch: [default, cases...]
    stmts: list = field(default_factory=list)
    cond: Value = None
    switch_index: Value = None
    end_text: str = None       # the return/throw statement
    exit_stack: list = None
    entry_stack: list = None
    scopes: list = None        # the scope stack at the end
    entry_scopes: list = None
    dead: bool = False
    handler: object = None     # the exception entry this block is the handler of
    test_known: bool = False   # its test always goes one way (opaque.py): only the value is taken off the stack


# -- statement nodes ---------------------------------------------------------

@dataclass
class S:
    """one statement; meta: ("assign", target, Value) for the for-in rebuild"""
    text: str
    terminal: bool = False
    meta: tuple = None


@dataclass
class If:
    cond: Value
    then: list
    other: list


@dataclass
class Loop:
    kind: str                  # while, dowhile
    cond: Value
    body: list
    label: list                # [name or None], filled when a labelled break/continue needs it
    header: int = -1
    each: tuple = None         # for-in: ("each" or "in", variable text, collection text)


@dataclass
class Switch:
    subject: Value
    cases: list                # [(case texts, or None for default), body]
    label: list


@dataclass
class Try:
    body: list
    catches: list              # [(variable, type, body)]


@dataclass
class Jump:
    kind: str                  # break, continue
    frame: object = None       # the Loop/Switch label holder
    labelled: bool = False


class Exec(MethodEmitter):
    """MethodEmitter's one-instruction translation (op), driven block by block"""

    def __init__(self, owner, names, abc, body, method, local_names, slots):
        super().__init__(names, abc, body, method, local_names, slots)
        self.owner = owner
        self.notes = []
        self.handled = 0
        self.fallbacks = 0
        self.dead = False
        self.has_activation = False
        self.stack = []

    def new_function(self, ins, indent):
        """a nested function as a function expression, its body rebuilt by Body too"""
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
        body = self.abc.bodies[body_index]
        slots = dict(self.slots)
        slots.update({t.slot_id: self.names.short(t.name) for t in body.traits
                      if t.kind in (0, 6) and t.slot_id is not None})
        sub = Body(self.names, self.abc, body, method, self.nested_locals(method), slots, self.owner.types,
                   self.owner.class_name, nested=True)
        sub.exec.global_slots = self.global_slots  # (rMochi: `/*global scope*/.slot1._disableAll` in a function given as a value did not parse)
        lines, status, _info = sub.run()
        params = self.owner.signature(method)
        text = "\n".join(["function(%s)%s" % (params, self.nested_return(method)), "{"]
                         + ["    " + line if line else "" for line in lines] + ["}"])
        if status != "full":
            self.note("nested function: %s" % status)
        self.owner.sub_status.append(status)
        self.stack.append(Value(text, P_ATOM, "function"))
        self.handled += 1
        return []

    def nested_locals(self, method):
        out = ["this"]
        out += param_names_of(self.abc, method)
        if method.flags & 0x04:
            out.append("rest")
        elif method.flags & 0x01:
            out.append("arguments")
        return out

    def local(self, index):
        """a register: its debug or parameter name, else _locN_ as FFDec names it"""
        if 0 <= index < len(self.local_names) and self.local_names[index]:
            return self.local_names[index]
        m = self.method
        if m is not None and index == m.param_count + 1:
            # the register after the parameters: `...rest` (NEED_REST, the name param_list writes) or `arguments`
            if m.flags & 0x04:
                return "rest"
            if m.flags & 0x01:
                return "arguments"
        return "_loc%d_" % index

    def call_property(self, ins, indent):
        """a call with a name computed at run time: obj[name](args)"""
        mn, argc = ins.operands[0][1], ins.operands[1][1]
        if not self.runtime_name(mn):
            return super().call_property(ins, indent)
        args = [self.pop(ins) for _ in range(argc)][::-1]
        ns, index = self.pop_runtime(mn, ins)
        recv = self.pop(ins)
        text = "%s(%s)" % (self.runtime_member(recv, mn, ns, index), ", ".join(a.text for a in args))
        self.handled += 1
        if ins.name == "callpropvoid":
            return [text + ";"]
        self.stack.append(Value(text, P_MEMBER, "call"))
        return []


class Body:
    def __init__(self, names, abc, body, method, local_names, slots=None, types=None, class_name=None,
                 nested=False):
        self.args = (names, abc, body, method, local_names, slots, types, class_name, nested)
        self.names = names
        self.abc = abc
        self.body = body
        self.method = method
        self.slots = dict(slots or {})
        self.types = types           # TypeTable of the whole SWF (member types), or None
        self.class_name = class_name
        self.nested = nested
        self.sub_status = []
        self.temps = {}              # name -> type text
        self.opaque = None           # the scrambler's false branches (opaque.py)
        self.literals = False        # the second reading: tests on a pushed true or false are jumps too
        self.spill_ends = set()      # blocks whose test comes after what lies under it on the stack is stored
        self.near_joins = False      # the later tries of structured(): see near_join()
        self.copies_left = 0         # and the statements it may write a second time
        self.catch_joins = False     # and region_succ()
        self.local_types = {}        # register -> set of (type, strong)
        self.aliases = {}            # register -> Value (activation / catch scope kept in a register)
        self.plain = set()           # registers that also hold a plain value: declared even when an alias is left
        self.alias_at = {}           # register -> the block that set its alias
        self.current = 0             # the block being run
        self.now = {}                # register -> the type of what it holds at the instruction being read
        self.exit_types = {}         # block -> `now` at its end
        self.before = {}             # exit_types of the reading before this one
        self.before_done = False     # ... which found the same as the one before it
        self.known = {}              # register -> its type, from the reading before this one (typed_again)
        self.index_value = None
        self._scope_names = None
        self.exec = Exec(self, names, abc, body, method, local_names, self.slots)
        self.exec.class_name = class_name
        self.ins = self.exec.ins
        self.index_of = self.exec.index_of
        self.param_count = method.param_count
        self.first_local = method.param_count + 1 + (1 if method.flags & 0x05 else 0)

    # ---------------------------------------------------------------- names
    def local(self, k):
        return self.exec.local(k)

    def signature(self, method):
        parts = []
        first_opt = method.param_count - len(method.optional)
        pnames = param_names_of(self.abc, method)
        for k in range(method.param_count):
            name = pnames[k]
            t = self.names.type(method.param_types[k]) if k < len(method.param_types) else "*"
            part = "%s:%s" % (name, t)
            if k >= first_opt and method.optional:
                vi, vk = method.optional[k - first_opt]
                part += " = " + self.abc.value_text(vi, vk)
            parts.append(part)
        if method.flags & 0x04:
            parts.append("...rest")
        return ", ".join(parts)

    def own_header(self, n):
        return any(f["kind"] == "loop" and f["header"] == n for f in self.frames)

    def new_temp(self, prefix, t):
        name = "_%s%d_" % (prefix, len(self.temps) + 1)
        self.temps[name] = t if t else "*"
        return name

    def loop_steps(self, lines):
        """the for-in steps that stayed outside a `for (.. in ..)` (a state machine): calls of avm2.intrinsics.loops, a
        package of as2c's library"""
        if not any(i.name in ("hasnext2", "nextname", "nextvalue") for i in self.ins):  # (Haxe: next() and hasNext() of an iterator, Run 3)
            return lines
        text = "\n".join(lines)
        for pattern, new in (
                (r"(?<![\w$.])hasNext\(([\w$]+), ([\w$]+)\)", r"((\2 = nextIndex(\1, \2)) != 0)"),
                (r"(?<![\w$.])nextName(?=\([\w$]+, [\w$]+\))", "nameAt"),
                (r"(?<![\w$.])nextValue(?=\([\w$]+, [\w$]+\))", "valueAt")):
            text, n = re.subn(pattern, new, text)
            if n:
                self.names.references.add("avm2.intrinsics.loops." + re.search(r"nextIndex|nameAt|valueAt", new).group(0))
        return text.split("\n") if lines else lines

    # ---------------------------------------------------------------- run
    def run(self):
        info = {"instructions": len(self.ins)}
        if self.exec.errors:
            return self.failed("the code could not be read: %s" % self.exec.errors[0][1])
        if self.types is not None and not self.nested and not self.known_done:
            self.known = self.registers_known()
            self.known_done = True
        try:
            self.build_blocks()
            self.run_blocks()
            self.merge_conditions()
            try:
                self.find_loops()
                tree = self.structured()
                status = "full"
            except Unstructured as e:
                again = self.read_again()
                if again is not None:
                    return again
                tree = self.close_withs(self.state_machine(str(e)), across=False)
                status = "partial"
        except SpillFirst as e:
            other = self.another()
            other.literals = self.literals
            other.spill_ends.add(e.block)
            return self.taken_from(other, other.run())
        except Unstructured as e:
            return self.failed(str(e))
        tree = self.fold_filters(tree)
        if self.fields is not None:
            tree = self.take_field_inits(tree)
        self.drop_conversions(tree)
        body_lines = self.loop_steps(self.print_tree(tree, 0))
        lines = self.declarations(body_lines) + body_lines
        if self.exec.fallbacks or any(s != "full" for s in self.sub_status):
            status = "partial"
        info.update({"fallbacks": self.exec.fallbacks, "notes": len(self.exec.notes)})
        self.tree = tree
        return lines, status, info

    known_done = False

    def registers_known(self):
        """the types of the registers, from readings of the body whose text is thrown away: `b = a; c = b.x` needs b's type
        for c's, which only the whole body shows"""
        known, before = {}, {}
        for _ in range(8):
            other = self.another()
            other.known, other.known_done, other.before = known, True, before
            try:
                other.build_blocks()
                other.run_blocks()
            except (Unstructured, SpillFirst):
                break
            found = {}
            for r in other.local_types:
                t = other.local_type(r) if r >= self.first_local else "*"
                if t not in ("*", "null", "Class"):
                    found[r] = t
            if found == known and other.exit_types == before:
                self.before = before
                break
            known, before = found, other.exit_types
        self.before_done = True
        return known

    def another(self):
        """a Body of the same method, set up as this one"""
        *args, nested = self.args
        other = Body(*args, nested=nested)
        for name in ("static_this", "global_slots"):
            if hasattr(self.exec, name):
                setattr(other.exec, name, getattr(self.exec, name))
        for name in ("field_mode", "fields"):
            if name in self.__dict__:
                setattr(other, name, getattr(self, name))
        other.spill_ends = set(self.spill_ends)
        return other

    def fold_filters(self, seq):
        """an E4X filter `r = x.(cond)` compiles to a loop: t = x; r = new XMLList(""); while (hasNext(t, i))
        { v = nextValue(t, i); with (v) if (cond) r[i] = v; }  -> written as the filter again, as FFDec does"""
        out = []
        k = 0
        while k < len(seq):
            node = seq[k]
            for name in ("then", "other", "body"):
                if isinstance(getattr(node, name, None), list):
                    setattr(node, name, self.fold_filters(getattr(node, name)))
            if isinstance(node, Switch):
                node.cases = [(c, self.fold_filters(b)) for c, b in node.cases]
            if isinstance(node, Try):
                node.catches = [(v, t, self.fold_filters(b)) for v, t, b in node.catches]
            folded = self.filter_at(seq, k)
            if folded is not None:
                out.append(folded)
                k += 3
                continue
            # a spill between the two set-up lines (`r1 = a.(c1) + b.(c2)`: the first result is kept in a _tmp_
            # before the second filter reuses its register, Snailiad BindabilityInfo)
            if k + 3 < len(seq) and isinstance(seq[k + 1], S) and re.fullmatch(r"_tmp\d+_ = \w+;", seq[k + 1].text):
                folded = self.filter_at([seq[k], seq[k + 2], seq[k + 3]], 0)
                if folded is not None:
                    out.extend([seq[k + 1], folded])
                    k += 4
                    continue
            once = self.loop_once(node)
            if once is not None:
                out.extend(once)
                k += 1
                continue
            out.append(node)
            k += 1
        return out

    def loop_once(self, node):
        """for (k in o) { ...; return x; }: the body never goes round, so there is no back edge and it was read as
        if (hasNext(o, i)) { k = nextName(o, i); ...; return x; } -> the for-in loop again, then the other arm"""
        if not isinstance(node, If):
            return None
        cond, body, rest = node.cond, node.then, node.other
        if getattr(cond, "kind", None) != "hasnext":
            neg = getattr(cond, "neg_of", None)
            if getattr(neg, "kind", None) != "hasnext":
                return None
            cond, body, rest = neg, node.other, node.then
        if not body or self.has_jump(body):
            return None
        body = list(body)
        if not (isinstance(body[-1], S) and body[-1].terminal):
            # the body goes on after the if: `for (k in o) { ...; break; }` (Snailiad EmbeddedFontRegistry), which
            # FFDec writes without its break
            if rest:
                return None
            body.append(S("break;", terminal=True))
        loop = self.for_in(Loop("while", cond, body, [None]))
        if loop.each is None:
            return None
        return [loop] + list(rest)

    def has_jump(self, seq):
        for node in seq:
            if isinstance(node, Jump):
                return True
            for name in ("then", "other", "body"):
                if isinstance(getattr(node, name, None), list) and self.has_jump(getattr(node, name)):
                    return True
            if isinstance(node, Switch) and any(self.has_jump(b) for _c, b in node.cases):
                return True
            if isinstance(node, Try) and (self.has_jump(node.body) or any(self.has_jump(b) for _v, _t, b in
                                                                          node.catches)):
                return True
        return False

    def filter_at(self, seq, k):
        if k + 2 >= len(seq):
            return None
        a, b, loop = seq[k], seq[k + 1], seq[k + 2]
        if not (isinstance(a, S) and a.meta and a.meta[0] == "assign" and isinstance(b, S) and b.meta
                and b.meta[0] == "assign" and b.meta[2].text in ('new XMLList("")', "new XMLList()")
                and isinstance(loop, Loop) and loop.kind == "while"
                and getattr(loop.cond, "kind", None) == "hasnext" and len(loop.body) >= 1):
            return None
        o, i = loop.cond.raw
        coll, index, result = self.local(o), self.local(i), b.meta[1]
        if a.meta[1] != coll:
            return None
        names = []
        each = loop.each is not None
        if each:
            # already a for-each (Blocks Cometh JSONEncoder): for each (v in t) { [w = v; ...] if (cond) r[n] = v; }
            if loop.each[0] != "each" or loop.each[2] != coll:
                return None
            names.append(loop.each[1])
            index = r"\w+"
        elif len(loop.body) < 2:
            return None
        # v = nextValue(t, i); [w = v; ...] if (cond) r[i] = v;   (or one line: w = v = nextValue(t, i))
        test = loop.body[-1]
        for k, st in enumerate(loop.body[:-1]):
            if not isinstance(st, S):
                return None
            if k == 0 and not each:
                m = re.fullmatch(r"((?:\w+ = )+)nextValue\(%s, %s\);" % (re.escape(coll), re.escape(index)), st.text)
                if m is None:
                    return None
                names += re.findall(r"(\w+) = ", m.group(1))
            else:
                m = re.fullmatch(r"(\w+) = (\w+);", st.text)
                if m is None or m.group(2) not in names:
                    return None
                names.append(m.group(1))
        if not isinstance(test, If) or test.other or len(test.then) != 1:
            return None
        if not isinstance(test.then[0], S) or not re.fullmatch(
                r"%s\[%s\] = (%s);" % (re.escape(result), index if each else re.escape(index),
                                        "|".join(map(re.escape, names))),
                test.then[0].text):
            return None
        value = a.meta[2]
        text = "%s.(%s)" % (paren(value, P_MEMBER), test.cond.text)
        v = typed(Value(text, P_MEMBER, "value"), "XMLList")
        return S("%s = %s;" % (result, text), False, ("assign", result, v))

    # a constructor's field initialisers (before super()) and the leading static field assignments of a class
    # initialiser go back onto the fields' declarations, as the source and FFDec have them
    fields = None          # set of field names, or None
    field_mode = None      # "ctor" or "cinit"

    def take_field_inits(self, tree):
        """what the constructor sets first, up to the first statement that stays in it. What reads one of its own names (a
        parameter, a variable a function in it uses) stays: a field's initialiser does not see them"""
        self.field_inits = {}
        own = set(self.args[4][1:]) | {self.names.short(t.name) for t in self.body.traits} | {"arguments"}
        out = []
        moving = True
        for k, node in enumerate(tree):
            if moving and isinstance(node, S) and self.field_mode == "ctor" and node.text.startswith("super("):
                moving = False
            if moving and isinstance(node, S) and node.meta and node.meta[0] == "assign":
                target = node.meta[1]
                if target.startswith("this."):
                    target = target[5:]
                value = node.meta[2].text
                # a function expression (several lines) stays in the constructor: it is indented as a statement
                if target in self.fields and target not in self.field_inits and "\n" not in value and not any(
                        x in value for x in ("_loc", "_tmp", "_stack", "param", "activation")) and not own.intersection(
                        re.findall(r"(?<![\w$.])[\w$]+", value)):
                    self.field_inits[target] = value
                    continue
                # (a variable set to a parameter or a constant, as a compiler does with the parameters a function uses: nothing
                # the fields could see)
                if self.field_mode == "ctor" and target not in self.fields and re.fullmatch(r"[\w$]+", value):
                    out.append(node)
                    continue
            moving = False
            out.append(node)
        return out


    def read_again(self):
        """run()'s result with the tests on a pushed true or false read as jumps, or None when there are none or it
        does not help"""
        if self.literals or not self.find_opaque(True):
            return None
        other = self.another()
        other.literals = True
        result = other.run()
        return self.taken_from(other, result) if result[1] == "full" else None

    def taken_from(self, other, result):
        """another reading of the body in place of this one"""
        self.tree, self.exec = getattr(other, "tree", None), other.exec
        self.field_inits = getattr(other, "field_inits", {})
        return result

    def structured(self):
        """structure(), and when a block comes out twice: again with nearer joins, then with small blocks written twice,
        then with the way through a try's catch counted when a join is looked for"""
        first = None
        for self.near_joins, self.copies_left, self.catch_joins in (
                (False, 0, False), (True, 0, False), (False, 16, False), (True, 16, False),
                (False, 0, True), (True, 0, True), (False, 16, True), (True, 16, True)):
            self.ipdoms = {}
            try:
                return self.structure()
            except Unstructured as e:
                first = first or e
        raise first

    def close_withs(self, seq, across=True):
        """the `}` of a `with (o) {` whose body always returns: no popscope of it is reached. across: a `with` may go on
        into the branches under it (not from one case of the state machine to another)"""
        opened, out = 0, []
        for k, node in enumerate(seq):
            if isinstance(node, S):
                if node.text.startswith("with (") and node.text.endswith(") {"):
                    opened += 1
                elif node.text == "}":
                    if opened == 0:
                        # `with (o) { if (a) break; ... }`: the scope is taken off before the jump, which leaves it anyway
                        rest = seq[k + 1:]
                        if across and len(rest) == 1 and (isinstance(rest[0], Jump) or getattr(rest[0], "text", "") == "return;"):
                            continue
                        raise Unstructured("a with that ends inside a branch")
                    opened -= 1
            out.append(node)
            for name in ("then", "other", "body"):
                if isinstance(getattr(node, name, None), list):
                    setattr(node, name, self.close_withs(getattr(node, name), across))
            if isinstance(node, Switch):
                node.cases = [(c, self.close_withs(b, across)) for c, b in node.cases]
            if isinstance(node, Try):
                node.catches = [(v, t, self.close_withs(b, across)) for v, t, b in node.catches]
        if opened and not across:
            raise Unstructured("a with over several states")
        return out + [S("}") for _ in range(opened)]

    def failed(self, why):
        return ["// ERROR: " + why], "failed", {"instructions": len(self.ins)}

    # ---------------------------------------------------------------- blocks
    def branch_target(self, ins):
        return ins.offset + ins.size + ins.operands[0][1]

    def bad_branch(self, i):
        """why the branch i points at no instruction, or None"""
        if i.name in COND or i.name == "jump":
            if self.branch_target(i) not in self.index_of:
                return "a branch to +%d, not an instruction" % self.branch_target(i)
        elif i.name == "lookupswitch":
            default, cases = i.operands[0][1]
            for delta in [default] + list(cases):
                if i.offset + delta not in self.index_of:
                    return "a switch case at +%d, not an instruction" % (i.offset + delta)
        return None

    def find_opaque(self, literals=False):
        """the scrambler's registers and branches (opaque.py), or None"""
        def targets_of(k):
            i = self.ins[k]
            if i.name == "lookupswitch":
                default, cases = i.operands[0][1]
                offsets = [i.offset + d for d in [default] + list(cases)]
            else:
                offsets = [self.branch_target(i)]
            out = [self.index_of.get(o) for o in offsets]
            return [] if None in out else out
        handlers = []
        for e in self.body.exceptions:
            first, target = self.index_of.get(e.from_offset), self.index_of.get(e.target_offset)
            if first is None or target is None:
                return None
            handlers.append((first, self.index_of.get(e.to_offset, len(self.ins)), target))
        return opaque.find(self.ins, self.exec.shape, targets_of, handlers, self.first_local, literals)

    def build_blocks(self):
        ins = self.ins
        if not ins:
            raise Unstructured("an empty body")
        self.opaque = self.find_opaque(self.literals)
        leaders = {0}
        for e in self.body.exceptions:
            for off in (e.from_offset, e.to_offset, e.target_offset):
                if off in self.index_of:
                    leaders.add(self.index_of[off])
        for k, i in enumerate(ins):
            n = i.name
            if n in COND or n == "jump":
                t = self.index_of.get(self.branch_target(i))
                if t is not None:     # a bad target is an error only where the code is reached (checked below)
                    leaders.add(t)
                leaders.add(k + 1)
            elif n == "lookupswitch":
                default, cases = i.operands[0][1]
                for delta in [default] + list(cases):
                    t = self.index_of.get(i.offset + delta)
                    if t is not None:
                        leaders.add(t)
                leaders.add(k + 1)
            elif n in ("returnvalue", "returnvoid", "throw"):
                leaders.add(k + 1)
        starts = sorted(x for x in leaders if x < len(ins))
        self.blocks = []
        self.block_at = {}
        for b, s in enumerate(starts):
            e = starts[b + 1] if b + 1 < len(starts) else len(ins)
            self.blocks.append(Block(b, s, e))
            self.block_at[s] = b
        for blk in self.blocks:
            last = ins[blk.end - 1]
            n = last.name
            bad = self.bad_branch(last)
            if bad is not None:
                # compilers and obfuscators leave dead code (a jump after a return) whose branch points nowhere
                blk.term, blk.targets, blk.bad = "bad", [], bad
            elif self.opaque is not None and blk.end - 1 in self.opaque.taken:
                blk.term, blk.test_known = "jump", True
                blk.targets = [self.block_at[self.index_of[self.branch_target(last)]]
                               if self.opaque.taken[blk.end - 1] else self.next_block(blk)]
            elif n in COND:
                blk.term = "cond"
                blk.targets = [self.block_at[self.index_of[self.branch_target(last)]], self.next_block(blk)]
            elif n == "jump":
                blk.term = "jump"
                blk.targets = [self.block_at[self.index_of[self.branch_target(last)]]]
            elif n == "lookupswitch":
                blk.term = "switch"
                default, cases = last.operands[0][1]
                blk.targets = [self.block_at[self.index_of[last.offset + d]] for d in [default] + list(cases)]
            elif n in ("returnvalue", "returnvoid"):
                blk.term = "return"
            elif n == "throw":
                blk.term = "throw"
            else:
                blk.term = "fall"
                blk.targets = [self.next_block(blk)]
            if None in blk.targets:
                # an error only where the code is reached: the compiler writes `popscope; kill` after a `with` whose
                # body returns, and leaves out the dead return behind it
                blk.bad = "the code runs off its end" if blk.term == "fall" else "a branch past the end"
                blk.term, blk.targets = "bad", []
        # exception handlers: entered from every block of the try range (pseudo edges)
        self.handlers = []
        for k, e in enumerate(self.body.exceptions):
            h = self.block_at.get(self.index_of.get(e.target_offset))
            if h is None:
                raise Unstructured("an exception handler that is not a block")
            rng = [b.id for b in self.blocks if e.from_offset <= ins[b.start].offset < e.to_offset]
            self.handlers.append((k, e, h, rng))
            self.blocks[h].handler = (k, e)
        for blk in self.blocks:
            blk.succ = list(dict.fromkeys(blk.targets))
        self.pseudo = {}
        for k, e, h, rng in self.handlers:
            if rng:
                self.pseudo.setdefault(rng[0], []).append(h)
        # reachability (pseudo edges included), then predecessors of the reachable blocks
        seen, work = set(), [0]
        while work:
            b = work.pop()
            if b in seen:
                continue
            seen.add(b)
            work.extend(self.blocks[b].succ)
            work.extend(self.pseudo.get(b, []))
        for blk in self.blocks:
            blk.dead = blk.id not in seen
            if not blk.dead and blk.term == "bad":
                raise Unstructured(blk.bad)
        for blk in self.blocks:
            if blk.dead:
                continue
            for s in blk.succ:
                self.blocks[s].preds.append(blk.id)

    def next_block(self, blk):
        return blk.id + 1 if blk.id + 1 < len(self.blocks) else None

    def all_succ(self, b):
        return self.blocks[b].succ + self.pseudo.get(b, [])

    def live(self):
        return [b for b in self.blocks if not b.dead]

    def rpo(self):
        order, seen = [], set()

        def visit(b):
            stack = [(b, iter(self.all_succ(b)))]
            seen.add(b)
            while stack:
                node, it = stack[-1]
                nxt = next((s for s in it if s not in seen and not self.blocks[s].dead), None)
                if nxt is None:
                    order.append(node)
                    stack.pop()
                else:
                    seen.add(nxt)
                    stack.append((nxt, iter(self.all_succ(nxt))))
        visit(0)
        order.reverse()
        return order

    def dominators(self, order):
        """immediate dominators (Cooper, Harvey, Kennedy) over the edges with the handlers' pseudo edges"""
        pos = {b: k for k, b in enumerate(order)}
        preds = {b: [] for b in order}
        for b in order:
            for s in self.all_succ(b):
                if s in preds:
                    preds[s].append(b)
        idom = {order[0]: order[0]}

        def intersect(a, b):
            while a != b:
                while pos[a] > pos[b]:
                    a = idom[a]
                while pos[b] > pos[a]:
                    b = idom[b]
            return a
        changed = True
        while changed:
            changed = False
            for b in order[1:]:
                done = [p for p in preds[b] if p in idom]
                if not done:
                    continue
                new = done[0]
                for p in done[1:]:
                    new = intersect(p, new)
                if idom.get(b) != new:
                    idom[b] = new
                    changed = True
        return idom, preds, pos

    def dominates(self, a, b):
        while True:
            if a == b:
                return True
            nb = self.idom.get(b)
            if nb is None or nb == b:
                return False
            b = nb

    # ---------------------------------------------------------------- symbolic run
    def run_blocks(self):
        order = self.rpo()
        self.idom, self.all_preds, self.pos = self.dominators(order)
        self.exit_to = {}     # (from, to) -> stack
        for b in order:
            blk = self.blocks[b]
            self.current = b
            if blk.dead:
                continue
            if b == 0:
                entry, scopes = [], []
            elif blk.handler is not None:
                k, e = blk.handler
                var = self.names.short(e.var_name) if e.var_name else "e"
                entry = [typed(Value(var, P_ATOM, "local"), self.names.type(e.type_name) if e.type_name else "*")]
                scopes = []
                blk.catch_var = var
            else:
                entry, scopes = self.entry_for(blk)
            blk.entry_stack = list(entry)
            blk.entry_scopes = list(scopes)
            self.run_block(blk, entry, scopes)

    def types_at(self, blk):
        """register -> the type of what it holds where the block starts, when all the paths there agree"""
        if blk.id == 0 or blk.handler is not None:
            return {}
        out = None
        for p in blk.preds:
            types = self.exit_types.get(p)
            if types is None:             # a jump back: what the reading before this one found
                types = self.before.get(p)
            if types is None:
                if self.before_done:
                    return {}
                continue
            if out is None:
                out = dict(types)
                continue
            for r in list(out):
                a, b = out[r], types.get(r)
                if a != b:
                    pair = {a, b} - {"null"}
                    t = pair.pop() if len(pair) == 1 else None
                    if t is None or t in NUMERIC or t == "Boolean":
                        del out[r]
                    else:
                        out[r] = t
        return out or {}

    def entry_for(self, blk):
        preds = [p for p in blk.preds if (p, blk.id) in self.exit_to]
        if not preds:
            return [], []
        stacks = [self.exit_to[(p, blk.id)] for p in preds]
        scopes = self.blocks[preds[0]].scopes or []
        depth = len(stacks[0])
        if any(len(s) != depth for s in stacks):
            raise Unstructured("stack depths differ at block %d" % blk.id)
        if all(all(a is b for a, b in zip(s, stacks[0])) for s in stacks[1:]):
            return stacks[0], scopes
        folded = self.fold(blk, preds)
        if folded is not None:
            return folded, scopes
        # the paths are written as statements: a call or a store under the test of `f(i++, i < n ? a : b)` would then come
        # after the test
        d = preds[0]
        for p in preds[1:]:
            d = self.common_dominator(d, p)
        if d is not None and self.blocks[d].term == "cond" and d not in self.spill_ends:
            tested = getattr(self.blocks[d].cond, "base", None)
            for v in self.blocks[d].exit_stack or []:
                if v.kind not in CONSTANT_KINDS and v.kind != "local" and not self.tested_value(tested, v):
                    raise SpillFirst(d)
        # through temporaries: every predecessor stores its values before it leaves
        out = []
        for i in range(depth):
            vals = [s[i] for s in stacks]
            if all(v is vals[0] for v in vals):
                out.append(vals[0])
                continue
            t = next((vtype(v) for v in vals if vtype(v)), None)
            name = self.new_temp("stack", t if all(vtype(v) == t for v in vals) else None)
            for p, v in zip(preds, vals):
                self.blocks[p].stmts.append(S("%s = %s;" % (name, v.text)))
                self.test_temp(self.blocks[p], v, name)
            out.append(typed(Value(name, P_ATOM, "temp"), self.temps[name]))
        return out, scopes

    def tested_value(self, base, v):
        """is v what the test reads, before `convertb`?"""
        while base is not None and base is not v:
            base = getattr(base, "conv_of", None)
        return base is not None

    def test_temp(self, blk, v, name):
        """`dup; iffalse`: the value the block tests is the one it has just stored in a temporary: test that, so that a
        call runs once (`if (next() && (x = read()) != null)`)"""
        base = getattr(blk.cond, "base", None) if blk.term == "cond" else None
        if not self.tested_value(base, v) or v.kind == "local" or v.kind in CONSTANT_KINDS:
            return
        t = typed(Value(name, P_ATOM, "temp"), self.temps[name])
        c = clone(negate(t) if blk.cond.negated else t)
        c.base, c.negated = t, blk.cond.negated
        blk.cond = c

    def fold(self, j, preds):
        """the values two paths leave at j, as one ?: expression (ternary, a && b, a || b, a switch index)"""
        d = preds[0]
        for p in preds[1:]:
            d = self.common_dominator(d, p)
        if d is None or self.blocks[d].term != "cond" or self.blocks[d].dead:
            return None
        region, work = set(), list(self.blocks[d].succ)
        while work:
            x = work.pop()
            if x == j.id or x in region:
                continue
            bx = self.blocks[x]
            if bx.dead or x == d or bx.stmts or bx.term not in ("cond", "jump", "fall") or bx.handler is not None:
                return None
            if (bx.id, j.id) not in self.exit_to and j.id in bx.succ:
                return None
            region.add(x)
            work.extend(bx.succ)
        for x in region:
            for p in self.blocks[x].preds:
                if p != d and p not in region:
                    return None
        if any(p != d and p not in region for p in j.preds if not self.blocks[p].dead):
            return None
        if not all((p, j.id) in self.exit_to for p in [d] + list(region) if j.id in self.blocks[p].succ):
            return None
        base = self.exit_to[(preds[0], j.id)]
        out = []
        for i in range(len(base)):
            vals = [self.exit_to[(p, j.id)][i] for p in preds]
            if all(v is vals[0] for v in vals):
                out.append(vals[0])
            else:
                out.append(self.ternary_of(d, j.id, i, region))
        # the region is now one jump from d to j
        bd = self.blocks[d]
        for x in region:
            self.blocks[x].dead = True
        bd.term, bd.targets, bd.succ, bd.cond = "jump", [j.id], [j.id], None
        j.preds = [d] + [p for p in j.preds if p != d and p not in region]
        self.exit_to[(d, j.id)] = out
        return out

    def common_dominator(self, a, b):
        seen = set()
        x = a
        while True:
            seen.add(x)
            nx = self.idom.get(x)
            if nx is None or nx == x:
                break
            x = nx
        x = b
        while x not in seen:
            nx = self.idom.get(x)
            if nx is None or nx == x:
                return None
            x = nx
        return x

    def ternary_of(self, node, j, i, region):
        blk = self.blocks[node]

        def along(src, dst):
            if dst == j:
                return self.exit_to[(src, j)][i]
            return self.ternary_of(dst, j, i, region)
        if blk.term in ("jump", "fall"):
            return along(node, blk.targets[0])
        a = along(node, blk.targets[0])
        b = along(node, blk.targets[1])
        return self.make_ternary(blk.cond, a, b)

    def make_ternary(self, cond, a, b):
        base = getattr(cond, "base", None)
        neg = getattr(cond, "negated", False)
        if base is not None and a is not base and a is getattr(base, "conv_of", None):
            base = a       # dup; convertb; iftrue: the test is Boolean(a), the value kept is a itself
        if base is not None:
            if not neg and a is base:
                v = Value("%s || %s" % (paren(a, P_OR), paren(b, P_OR + 1)), P_OR, "value")
                return typed(v, vtype(a) if vtype(a) == vtype(b) else None)
            if neg and a is base:
                v = Value("%s && %s" % (paren(a, P_AND), paren(b, P_AND + 1)), P_AND, "value")
                return typed(v, vtype(a) if vtype(a) == vtype(b) else None)
        if getattr(cond, "neg_of", None) is not None:
            # `c ? x : y` compiles to `iffalse c -> y`: the test read is !c, the source wrote c with x first
            cond, a, b = cond.neg_of, b, a
        v = Value("%s ? %s : %s" % (paren(cond, P_COND + 1), paren(a, P_COND + 1), paren(b, P_COND)), P_COND, "value")
        v.raw = ("ternary", cond, a, b)
        return typed(v, vtype(a) if vtype(a) == vtype(b) else None)

    # one block
    def run_block(self, blk, entry, scopes):
        ex = self.exec
        ex.stack = list(entry)
        self.scopes = list(scopes)
        self.now = self.types_at(blk)
        blk.stmts = []
        end = blk.end - (0 if blk.term == "fall" else 1)
        k = blk.start
        while k < end:
            self.step(blk, k)
            k += 1
        last = self.ins[blk.end - 1]
        if blk.test_known:
            ex.pop(last)
        elif blk.term == "cond":
            if blk.id in self.spill_ends:
                self.spill(blk, len(ex.stack) - (1 if last.name in ("iftrue", "iffalse") else 2), writes="*")
            blk.cond = self.condition(last)
        elif blk.term == "switch":
            blk.switch_index = ex.pop(last)
        elif blk.term == "return":
            v = ex.pop(last) if last.name == "returnvalue" else None
            # a call whose value the code left on the stack (Starling.requestContext3D: `call; returnvoid`)
            for i, left in enumerate(ex.stack):
                if not any(left is o for o in ex.stack[:i]):
                    self.discard(blk, left)
            if v is not None:
                blk.end_text = "return %s;" % v.text
            else:
                blk.end_text = "return;"
        elif blk.term == "throw":
            blk.end_text = "throw %s;" % ex.pop(last).text
        self.exit_types[blk.id] = self.now
        blk.exit_stack = list(ex.stack)
        blk.scopes = list(self.scopes)
        for t in blk.targets:
            self.exit_to[(blk.id, t)] = list(ex.stack)

    def discard(self, blk, v):
        """a value taken off the stack and not used: a statement when making it does something"""
        # a copy left by `dup` for a short-circuit condition: the condition (`iftrue`/`iffalse`) already
        # wrote the expression, so discarding the other copy must not write it again (Doodle God
        # JSONEncoder: an E4X filter's `name() == "variable" || name() == "accessor"` was a statement too,
        # which kept fold_filters from folding the filter)
        if getattr(v, "used_as_cond", False):
            return
        if v.kind in ("call", "new", "delete", "assign", "member", "function") or getattr(v, "effect", False):
            self.emit(blk, v.text + ";")

    def condition(self, ins):
        ex = self.exec
        name = ins.name
        if name == "iftrue" or name == "iffalse":
            v = ex.pop(ins)
            v.used_as_cond = True
            kept = getattr(v, "conv_of", None)
            while kept is not None:     # `convertb; dup; convertb; iftrue`: the copy kept is the value before the second one
                kept.used_as_cond = True
                kept = getattr(kept, "conv_of", None)
            c = clone(v if name == "iftrue" else negate(v))
            c.base = v
            c.negated = name == "iffalse"
            return c
        b = ex.pop(ins)
        a = ex.pop(ins)
        if name in COND2_OPS:
            op, prec = COND2_OPS[name]
            c = binary(a, op, b, prec)
            c.cmp = (op, a, b)
            return c
        op = {"ifnlt": "<", "ifnle": "<=", "ifngt": ">", "ifnge": ">="}[name]
        return negate(binary(a, op, b, P_REL))

    def emit(self, blk, text, meta=None):
        lines = [text] if isinstance(text, str) else text
        if meta and meta[0] == "assign" and len(lines) == 1:
            lines = [self.compound(lines[0], meta[1], meta[2])]
        for line in lines:
            blk.stmts.append(S(line, meta=meta))

    COMPOUND_OPS = ("+", "-", "*", "/", "%", "&", "|", "^", "<<", ">>", ">>>")

    def compound(self, line, target, v):
        """`x = x + y;` -> `x += y;`, as FFDec writes it (the generated C then matches what a game's port/ override
        was made from: Robot Wants Kitty FlxTilemap_render, `_p.x += ...`)"""
        parts = getattr(v, "bin", None)
        if parts is None or line != "%s = %s;" % (target, v.text):
            return line
        a, op, b = parts
        if op not in self.COMPOUND_OPS or a.text != target:
            return line
        return "%s %s= %s;" % (target, op, b.text)

    def spill(self, blk, keep, writes=None):
        """values left under a statement: a value with side effects, or one the statement may change, is stored
        in a temporary first, so it is evaluated once and before the statement"""
        stack = self.exec.stack
        for i in range(min(keep, len(stack))):
            v = stack[i]
            if v.kind in CONSTANT_KINDS:
                continue
            if v.kind == "local" and (writes is None or v.raw != writes) and writes != "*":
                if writes is not None:
                    continue
            name = self.new_temp("tmp", vtype(v))
            self.emit(blk, "%s = %s;" % (name, v.text))
            t = typed(Value(name, P_ATOM, "temp"), vtype(v))
            for k2 in range(len(stack)):
                if stack[k2] is v:
                    stack[k2] = t

    def next_real(self, k):
        k += 1
        while k < len(self.ins) and (self.ins[k].name in NOISE or self.ins[k].name in ("coerce", "coerce_a")):
            k += 1
        return self.ins[k] if k < len(self.ins) else None

    def filter_scope(self, k):
        """is the pushwith at k an E4X filter's? The node nextvalue gave is stored and taken at once"""
        j, read_back = k - 1, False
        while j >= 0:
            name = self.ins[j].name or ""
            if name.startswith("getlocal") and self.local_index(self.ins[j]) is not None \
                    and self.local_index(self.ins[j]) == self.local_index(self.ins[j - 1]) \
                    and (self.ins[j - 1].name or "").startswith("setlocal"):
                read_back = True
            elif name != "dup" and not name.startswith("setlocal"):
                break
            j -= 1
        if j < 1 or self.ins[j].name not in ("nextvalue", "nextname"):
            return False
        if not read_back:
            return True
        # stored and read back (AGI.swf): a source's `for each (v in o) with (v) {...}` starts so too, but only a
        # filter ends in `r[i] = v`, i the register the loop counts with
        end = next((n for n in range(k + 1, len(self.ins)) if self.ins[n].name == "popscope"), 0)
        return end - 3 > k and self.ins[end - 1].name == "setproperty" \
            and self.local_index(self.ins[j - 1]) is not None \
            and (self.ins[end - 3].name or "").startswith("getlocal") \
            and self.local_index(self.ins[end - 3]) == self.local_index(self.ins[j - 1])

    def local_index(self, ins):
        n = ins.name
        if n in ("getlocal", "setlocal", "kill", "inclocal", "declocal", "inclocal_i", "declocal_i"):
            return ins.operands[0][1]
        if n.startswith(("getlocal_", "setlocal_")):
            return int(n.rsplit("_", 1)[1])
        return None

    def evidence(self, k, v, strong):
        t = vtype(v)
        if t:
            self.local_types.setdefault(k, set()).add((t, strong))
        elif v.kind == "local" and isinstance(v.raw, int):
            self.local_types.setdefault(k, set()).add((("copy", v.raw), strong))   # that register's type (local_type)
        else:
            self.local_types.setdefault(k, set()).add(("?", False))

    def as_its_class(self, stack, depth):
        """a register the compiler used for an object and later for a number is declared `*`: the object whose member is
        read, called or set is then written as its class, `MemoryBlock(_loc8_).mHead` (a private member has no name to
        look up at run time: Samorost 1 Memory.free)"""
        v = stack[-depth] if 0 < depth <= len(stack) else None
        if v is None or not self.known_done or not self.types.is_class(vtype(v)):
            return
        if v.kind == "assign":             # (_loc8_ = block).mHead
            m = re.match(r"(\w+) = ", v.text)
            r = next((r for r in self.now if m and self.local(r) == m.group(1)), None)
        else:
            r = v.raw if v.kind == "local" else None
        if r is None or r in self.known or r < self.first_local:
            return
        stack[-depth] = typed(Value("%s(%s)" % (vtype(v), v.text), P_MEMBER, "value"), vtype(v))

    def step(self, blk, k):
        ex = self.exec
        ins = self.ins[k]
        name = ins.name
        if name is None:
            self.emit(blk, ex.fallback(ins, 0))
            return
        stack = ex.stack
        if name == "dxnslate":
            ex.pop(ins)
            return
        if name == "popscope":
            if self.scopes:
                s = self.scopes.pop()
                if getattr(s, "with_open", False):
                    self.emit(blk, "}")
            return
        if name in SKIP or name in NOISE:
            return
        if name == "pushscope" or name == "pushwith":
            v = ex.pop(ins)
            if v.kind in ("assign", "call", "new"):
                # `x = nextValue(o, i)` kept as a value and taken as the `with` object (an E4X filter): the
                # assignment is a statement of its own (it was lost), the scope is the value it stored
                self.emit(blk, v.text + ";", ("assign", v.text.split(" = ", 1)[0], v) if v.kind == "assign" else None)
                if v.kind == "assign":
                    v = Value(v.text.split(" = ", 1)[0], P_ATOM, "local")
            if name == "pushwith":
                # a source `with (o) { ... }` (Death vs Monstars' tenant fields): emit its block. Two compiler
                # shapes use a with scope without a with statement: a named function expression's scope object
                # (`newobject { }`, emitted as function name(...) by the setproperty step) and an E4X filter loop
                # (`nextvalue` / `nextname` then `pushwith`, folded to x.(cond) by fold_filters)
                silent = v.text == "{}"
                if not silent:
                    silent = self.filter_scope(k)
                if not silent:
                    v.with_open = True
                    self.emit(blk, "with (%s) {" % v.text)
            self.scopes.append(v)
            return
        if name == "getscopeobject":
            i = ins.operands[0][1]
            if 0 <= i < len(self.scopes):
                s = self.scopes[i]
                stack.append(s if s.kind in ("activation", "catchscope") else Value(s.text, s.prec, "scope", s.raw))
            else:
                stack.append(Value("this", P_ATOM, "scope"))
            return
        if name == "newactivation":
            ex.has_activation = True
            stack.append(Value("activation", P_ATOM, "activation"))
            return
        if name == "newcatch":
            stack.append(Value("catchscope", P_ATOM, "catchscope", raw=ins.operands[0][1]))
            return
        if name == "swap" and len(stack) >= 2 and stores_meet(stack[-2].text, stack[-1].text):
            # `v; getlocal r; swap; setproperty` is written `r.x = v`, r first: a v that sets r on its way is stored
            # before (`_loc10_.previous = (_loc10_ = touch).x == ...`: a null receiver, Samorost 1 TouchProcessor)
            top = stack.pop()
            self.spill_top(blk)
            stack.append(top)
        if name == "dup":
            if not stack:
                raise Unstructured("dup on an empty stack")
            top = stack[-1]
            nxt = self.next_real(k)
            if top.kind not in DUP_SAFE_KINDS and not (nxt is not None and nxt.name in STORES):
                self.spill_top(blk)
            stack.append(stack[-1])
            return
        if name in ("getlocal", "getlocal_0", "getlocal_1", "getlocal_2", "getlocal_3"):
            r = self.local_index(ins)
            if self.opaque is not None and r in self.opaque.registers:
                stack.append(typed(Value("true" if self.opaque.registers[r] else "false", P_ATOM, "bool"), "Boolean"))
                return
            # an alias holds only where the block that set it leads: the catch scope's register can be a loop's
            # index in code the catch does not reach (Snailiad ObjectUtil: nextValue(_loc4_, catchscope))
            if r in self.aliases and self.dominates(self.alias_at.get(r, 0), self.current):
                stack.append(self.aliases[r])
                return
            v = Value(self.local(r), P_ATOM, "this" if r == 0 else "local", raw=r)
            if r == 0 and getattr(self.exec, "static_this", False):
                typed(v, "Class")   # static code: register 0 is the class (export_as3.emit_method)
                v.class_text = self.class_name
            elif r == 0 and self.class_name:
                typed(v, self.class_name)
            elif 1 <= r <= self.param_count and r - 1 < len(self.method.param_types):
                typed(v, self.names.type(self.method.param_types[r - 1]))
            elif r in self.known:
                typed(v, self.known[r])
            elif self.now.get(r) not in (None, "null"):
                typed(v, self.now[r])
            stack.append(v)
            return
        if name in ("setlocal", "setlocal_0", "setlocal_1", "setlocal_2", "setlocal_3"):
            r = self.local_index(ins)
            if self.opaque is not None and r in self.opaque.registers:
                ex.pop(ins)   # the scrambler's own true or false
                return
            v = stack[-1] if stack else None
            # a scope object kept in a register (`counter++` on a static: findpropstrict counter; dup; setlocal 5;
            # ...; getlocal 5; setproperty counter) has no text of its own: it was written `(_loc5_ = counter).counter`,
            # and as2c read the int's `counter` (Canabalt NameUtil.createUniqueName at run time)
            if v is not None and v.kind in ("activation", "catchscope", "scope"):
                ex.pop(ins)
                self.aliases[r] = v
                self.alias_at[r] = self.current
                return
            # the compiler reuses registers: the catch scope's register can be a loop counter later
            # (Fear Less! SaveFile: nextName(o, catchscope), and the register was never declared)
            self.aliases.pop(r, None)
            self.plain.add(r)
            self.store_local(blk, ins, r)
            return
        if name in ("inclocal", "inclocal_i", "declocal", "declocal_i"):
            r = self.local_index(ins)
            self.aliases.pop(r, None)
            self.plain.add(r)
            self.spill(blk, len(stack), writes=r)
            op = "++" if name.startswith("inc") else "--"
            self.now.pop(r, None)
            self.emit(blk, "%s%s;" % (self.local(r), op))
            self.local_types.setdefault(r, set()).add(("int" if name.endswith("_i") else "Number", False))
            return
        if name in ("increment", "increment_i", "decrement", "decrement_i"):
            v = ex.pop(ins)
            op = "+" if name.startswith("inc") else "-"
            r = binary(v, op, Value("1"), P_ADD)
            r.kind = "inc"
            r.raw = (v, op)
            stack.append(typed(r, "int" if name.endswith("_i") else "Number"))
            return
        if name in CONVERT_TYPES:
            v = ex.pop(ins)
            t = CONVERT_TYPES[name]
            if name == "converts":
                if vtype(v) == t or v.kind == "str":
                    r = Value(v.text, v.prec, v.kind, v.raw)
                else:
                    r = Value("String(%s)" % v.text, P_MEMBER, "value", v.raw)
            elif name == "coerce_s" and v.kind in ("null", "undefined"):
                r = Value("null", P_ATOM, "null")
            elif vtype(v) == t or (t == "String" and v.kind == "str") or v.kind == "null" and t == "String" or \
                    name == "coerce_s" and vtype(v) not in NUMERIC | {"Boolean"}:
                # coerce_s is what an assignment to a String does (null stays null); String(null) is "null"
                r = Value(v.text, v.prec, v.kind, v.raw)
            else:
                r = Value("%s(%s)" % (t, v.text), P_MEMBER, v.kind if v.kind == "inc" else "value", v.raw)
            if hasattr(v, "base"):
                r.base = v.base
            if has_effect(v):
                r.effect = True
            r.conv_of = v      # `dup; convertb; iftrue` is a || b: make_ternary compares the kept value with this
            stack.append(typed(r, t))
            r.strong = True
            return
        if name in ("coerce", "coerce_a", "coerce_o", "astype"):
            if name == "astype":
                v = ex.pop(ins)
                t = self.names.type(ins.operands[0][1])
                r = Value("%s as %s" % (paren(v, P_REL), t), P_REL, "value")
                stack.append(typed(r, t))
                return
            v = ex.pop(ins)
            r = Value(v.text, v.prec, v.kind, v.raw)
            for a in ("base", "negated", "cmp"):
                if hasattr(v, a):
                    setattr(r, a, getattr(v, a))
            t = "*" if name == "coerce_a" else ("Object" if name == "coerce_o" else self.names.type(ins.operands[0][1]))
            typed(r, t)
            r.strong = name == "coerce"
            # keep the identity of a duplicated value (an assignment used as a value)
            if stack and stack[-1] is v:
                stack.append(r)
                r.same = v
            else:
                stack.append(r)
            return
        if name == "getslot":
            obj = stack[-1] if stack else None
            if obj is not None and obj.kind == "catchscope":
                ex.pop(ins)
                stack.append(Value(self.catch_var(blk), P_ATOM, "local"))
                return
        if name == "setslot":
            obj = stack[-2] if len(stack) >= 2 else None
            if obj is not None and obj.kind == "catchscope":
                ex.pop(ins)
                ex.pop(ins)
                return
        if name in ("setproperty", "initproperty", "setslot", "setsuper", "setglobalslot"):
            # a named function expression: Flex wraps `function oMouseClick(...) { ... oMouseClick ... }` in
            # newobject; pushwith; newfunction; dup; getscopeobject; swap; setproperty oMouseClick; popscope
            # (Doodle God ModalManager.showDialog). The with object holds only the function's own name: write
            # the named function expression, whose name as2c binds inside the function (parse.py SelfFunction)
            if name in ("setproperty", "initproperty") and len(stack) >= 3:
                obj, v = stack[-2], stack[-1]
                if obj.kind == "scope" and v.kind == "function" and isinstance(v.text, str) \
                        and v.text.startswith("function(") and any(x is v for x in stack[:-2]):
                    fn_name = self.names.short(ins.operands[0][1])
                    if is_name(fn_name):
                        v.text = "function %s(" % fn_name + v.text[len("function("):]
                        stack.pop()
                        stack.pop()
                        return
            self.store_other(blk, ins)
            return
        if name == "not":
            stack.append(typed(negate(ex.pop(ins)), "Boolean"))
            return
        if name == "pop":
            self.discard(blk, ex.pop(ins))
            return
        if self.xml_step(ins, stack):
            return
        if name in MEMORY_OPS and len(stack) >= ex.shape(ins)[0]:
            self.names.references.add("avm2.intrinsics.memory." + name)
            if MEMORY_OPS[name] is None:
                self.spill(blk, len(stack) - 2, writes="*")   # what was read before is read before
                addr, v = ex.pop(ins), ex.pop(ins)
                self.emit(blk, "%s(%s, %s);" % (name, v.text, addr.text))
            else:
                v = ex.pop(ins)
                stack.append(typed(Value("%s(%s)" % (name, v.text), P_MEMBER, "call"), MEMORY_OPS[name]))
            return
        if name in ("equals", "strictequals") and len(stack) >= 2:
            # a == b as a value: kept as a comparison, so that negate() writes a != b, not !(a == b)
            b, a = stack.pop(), stack.pop()
            op = "==" if name == "equals" else "==="
            r = typed(binary(a, op, b, P_EQ), "Boolean")
            r.cmp = (op, a, b)
            stack.append(r)
            return
        shape = ex.shape(ins)
        if name in ("callpropvoid", "callsupervoid", "constructsuper") and shape is not None:
            self.spill(blk, len(stack) - shape[0], writes="*")
        if name in ("constructprop", "construct", "callproperty", "callproplex", "callmethod", "callstatic",
                    "callsuper", "call", "getproperty", "getlex", "findpropstrict", "newarray", "newobject",
                    "getsuper") or name.startswith("push") or name in INT_OPS or name in NUMBER_OPS \
                or name in BOOL_OPS or name in ("add", "urshift", "typeof"):
            recv = None
            self.index_value = stack[-1] if stack else None      # of getproperty: the index, for a name made at run time
            if name in ("getproperty", "callproperty", "callproplex", "callpropvoid") and shape is not None:
                depth = shape[0] - (1 if name == "getproperty" else 0)
                recv = stack[-shape[0]] if len(stack) >= shape[0] and shape[0] else None
                self.as_its_class(stack, shape[0])
            before = len(stack)
            lines = ex.op(ins, 0)
            self.emit(blk, lines)
            if len(stack) == before - (shape[0] if shape else 0) + 1 and stack:
                self.type_result(ins, stack[-1], recv, name)
            return
        lines = ex.op(ins, 0)
        self.emit(blk, lines)

    def xml_step(self, ins, stack):
        """an E4X literal <a b="{x}">{y}</a> compiles to string adds with escxelem / escxattr around the {...}
        values and `new XML(...)`: rebuilt as the literal, as the source and FFDec have it (as2c reads it and
        escapes the values; the escape instructions were kept as `// pcode:` lines before)"""
        name = ins.name
        if name == "getdescendants" and stack:
            mn = ins.operands[0][1]
            v = stack.pop()
            short = self.exec.attribute(mn) + (self.names.short(mn) or "*")
            stack.append(typed(Value("%s..%s" % (paren(v, P_MEMBER), short), P_MEMBER, "member"), "XMLList"))
            return True
        if name == "checkfilter":
            return True           # only a TypeError when the value is not XML / XMLList: the filter below uses it
        if name in ("escxelem", "escxattr"):
            if not stack:
                return False
            v = stack.pop()
            r = typed(Value(v.text, v.prec, v.kind if v.kind in CONSTANT_KINDS else "value", v.raw), "String")
            r.xml_parts = [("e", v)]
            stack.append(r)
            return True

        def parts(v):
            if getattr(v, "xml_parts", None) is not None:
                return v.xml_parts
            if v.kind == "str" and isinstance(v.raw, str):
                return [("s", v.raw)]
            return None
        if name == "add" and len(stack) >= 2:
            a, b = stack[-2], stack[-1]
            pa, pb = parts(a), parts(b)
            if pa is None or pb is None or (getattr(a, "xml_parts", None) is None
                                            and getattr(b, "xml_parts", None) is None
                                            and not (pa[0][1].startswith("<") or pb[-1][1].endswith(">"))):
                return False
            stack[-2:] = []
            r = typed(binary(a, "+", b, P_ADD), "String")
            r.xml_parts = pa + pb
            stack.append(r)
            return True
        if (name == "constructprop" and ins.operands[1][1] == 1 or name == "construct" and ins.operands[0][1] == 1) \
                and len(stack) >= 2:
            cls = self.names.short(ins.operands[0][1]) if name == "constructprop" else stack[-2].text
            if cls not in ("XML", "XMLList"):
                return False
            p = getattr(stack[-1], "xml_parts", None)
            if not p or not any(k == "e" for k, _ in p) or p[0][0] != "s" or not p[0][1].startswith("<"):
                return False
            text = "".join(x if k == "s" else "{%s}" % x.text for k, x in p)
            n_values = sum(1 for k, _ in p if k == "e")
            if "\n" in text or text.count("{") != n_values or text.count("}") != n_values:
                return False
            stack.pop()
            stack.pop()           # the XML class (findpropstrict / getlex)
            if cls == "XMLList":
                text = "<>%s</>" % text
            stack.append(typed(Value(text, P_ATOM, "new"), "XML"))
            return True
        return False

    def spill_top(self, blk):
        stack = self.exec.stack
        v = stack[-1]
        name = self.new_temp("tmp", vtype(v))
        self.emit(blk, "%s = %s;" % (name, v.text))
        t = typed(Value(name, P_ATOM, "temp"), vtype(v))
        for k2 in range(len(stack)):
            if stack[k2] is v:
                stack[k2] = t

    def catch_var(self, blk):
        for k, e, h, rng in self.handlers:
            if h == blk.id or self.dominates(h, blk.id):
                return self.names.short(e.var_name) if e.var_name else "e"
        return "e"

    def same_object(self, a, b):
        while a is not None and a is not b:
            a = getattr(a, "same", None)
        return a is b

    def store_local(self, blk, ins, r):
        ex = self.exec
        stack = ex.stack
        v = ex.pop(ins)
        strong = getattr(v, "strong", False)
        self.evidence(r, v, strong)
        self.now[r] = vtype(v) or ("null" if v.kind == "null" else None)
        name = self.local(r)
        # i++ / i-- as a value: getlocal i; dup; increment; setlocal i
        if v.kind == "inc" and isinstance(v.raw, tuple) and stack:
            base, op = v.raw
            if base.kind == "local" and base.raw == r and stack[-1] is base:
                stack[-1] = typed(Value("%s%s%s" % (name, op, op), P_UNARY, "assign"), vtype(v))
                return
        # an assignment used as a value: v; dup; setlocal r
        if stack and (stack[-1] is v or self.same_object(v, stack[-1]) or self.same_object(stack[-1], v)):
            if v.kind == "inc" and isinstance(v.raw, tuple) and v.raw[0].kind == "local" and v.raw[0].raw == r:
                stack[-1] = typed(Value("%s%s%s" % (v.raw[1], v.raw[1], name), P_UNARY, "assign"), vtype(v))
                return
            def copy(x):
                return x is v or self.same_object(x, v) or self.same_object(v, x)
            below = stack[:-1]
            copies = any(copy(x) for x in below)
            loop_var = v.text.startswith(("nextName(", "nextValue("))
            if (blk.term != "cond" or copies or loop_var) \
                    and all(x.kind in CONSTANT_KINDS or copy(x) for x in below):
                # nothing below runs before it: a statement of its own, then the local, as the source wrote it
                # (`_loc6_ = sounds[i]; _loc6_.load()` was `(_loc6_ = sounds[i]).load()`); a test keeps it inside,
                # unless `dup` left more copies of it (GTween.staticTick printed `_loc4_ = nextName(...)` twice: the
                # call twice) or it is a for-in's variable
                self.emit(blk, "%s = %s;" % (name, v.text), ("assign", name, v))
                local = typed(Value(name, P_ATOM, "local", raw=r), vtype(v))
                for k in range(len(stack)):
                    if copy(stack[k]):
                        stack[k] = local
                return
            stack[-1] = typed(Value("%s = %s" % (name, v.text), P_ASSIGN, "assign"), vtype(v))
            return
        self.spill(blk, len(stack), writes=r)
        if v.kind == "inc" and isinstance(v.raw, tuple) and v.raw[0].kind == "local" and v.raw[0].raw == r:
            self.emit(blk, "%s%s%s;" % (name, v.raw[1], v.raw[1]), ("assign", name, v))
            return
        self.emit(blk, "%s = %s;" % (name, v.text), ("assign", name, v))

    def store_other(self, blk, ins):
        """setproperty / initproperty / setslot / setsuper: an assignment used as a value when the value stays"""
        ex = self.exec
        stack = ex.stack
        shape = ex.shape(ins)
        pops = shape[0] if shape else 2
        if len(stack) < pops:
            raise Unstructured("a store on a short stack at +%d" % ins.offset)
        v = stack[-1]
        if ins.name in ("setproperty", "initproperty"):
            self.as_its_class(stack, pops)
        rest = stack[:-pops]
        if rest and (rest[-1] is v or self.same_object(rest[-1], v) or self.same_object(v, rest[-1])):
            lines = ex.op(ins, 0)
            if len(lines) == 1 and lines[0].endswith(";"):
                text = lines[0][:-1]
                stack[-1] = typed(Value(text, P_ASSIGN, "assign"), vtype(v))
                return
            if not lines:
                return
            raise Unstructured("an assignment used as a value at +%d" % ins.offset)
        self.spill(blk, len(stack) - pops, writes="*")
        if ins.name in ("setproperty", "initproperty") and ins.operands:
            # a variable read by its bare name ("global": not spilled as a constant) that this store changes: its old
            # value first (`return s + counter++;` on a static: Canabalt NameUtil.createUniqueName)
            short = self.names.short(ins.operands[0][1])
            for i in range(len(stack) - pops):
                old = stack[i]
                if old.kind == "global" and short and old.text in (short, self.names.ref(ins.operands[0][1])):
                    name = self.new_temp("tmp", vtype(old))
                    self.emit(blk, "%s = %s;" % (name, old.text))
                    t = typed(Value(name, P_ATOM, "temp"), vtype(old))
                    for k2 in range(len(stack)):
                        if stack[k2] is old:
                            stack[k2] = t
        lines = ex.op(ins, 0)
        if len(lines) == 1 and " = " in lines[0]:
            target = lines[0].split(" = ", 1)[0]
            self.emit(blk, lines, ("assign", target, v))
        else:
            self.emit(blk, lines)

    def type_result(self, ins, v, recv, name):
        if vtype(v):
            return
        t = None
        if name in INT_OPS:
            t = "int"
        elif name == "urshift":
            t = "uint"
        elif name in NUMBER_OPS:
            t = "Number"
        elif name in BOOL_OPS:
            t = "Boolean"
        elif name == "typeof":
            t = "String"
        elif name == "pushstring":
            t = "String"
        elif name in ("pushbyte", "pushshort", "pushint"):
            t = "int"
        elif name == "pushuint":
            t = "uint"
        elif name in ("pushdouble", "pushnan"):
            t = "Number"
        elif name in ("pushtrue", "pushfalse"):
            t = "Boolean"
        elif name == "newarray":
            t = "Array"
        elif name == "newobject":
            t = "Object"
        elif name == "add":
            t = None
        elif name in ("constructprop",):
            t = self.names.ref(ins.operands[0][1], record=False)
        elif name in ("getproperty", "callproperty", "callproplex", "getlex") and self.types is not None:
            t = self.member_type(ins.operands[0][1], v, recv, name)
        if t:
            typed(v, t)

    def member_type(self, mn, v, recv, name):
        """the type of a member of a class of this SWF (membertypes.py), None: not known"""
        call = name in ("callproperty", "callproplex")
        rt = vtype(recv) if recv is not None else None
        if self.exec.runtime_name(mn):
            # an element of a Vector (the only name without a namespace that a Vector takes)
            if rt and ".<" in rt and rt.endswith(">") and not call and rt.split(".<")[0].endswith("Vector") \
                    and vtype(self.index_value) in NUMERIC:
                return rt.split(".<", 1)[1][:-1]
            return None
        found = None
        if name == "getlex" or recv is not None and recv.kind == "scope":
            text = self.names.ref(mn, record=False)
            if self.types.is_class(text):
                if call:
                    return text            # a conversion: Texture(o)
                v.class_text = text
                return "Class"
            if call and text in ("int", "uint", "Number", "String", "Boolean"):
                return text
            # a name of the function's own, or of a `with`, hides the class's
            if self.class_name and self.names.short(mn) not in self.scope_names():
                found = (None if getattr(self.exec, "static_this", False) or self.nested else
                         self.types.member(self.class_name, mn, call)) or \
                    self.types.member(self.class_name, mn, call, True, lexical=True)
        elif rt == "Class":
            of = getattr(recv, "class_text", None)
            found = self.types.member(of, mn, call, True) if of else None
        elif rt:
            found = self.types.member(rt, mn, call)
        if found is None:
            return None
        return self.names.type(found[1])       # (the text with its import)

    def scope_names(self):
        if self._scope_names is None:
            # (slots of a method are its class's fields; a nested function's are the outer function's variables too)
            names = {self.names.short(t.name) for t in self.body.traits} | \
                (set(self.slots.values()) if self.nested else set())
            if any(i.name in ("pushwith", "newcatch") for i in self.ins):
                names |= {self.names.short(i.operands[0][1]) for i in self.ins
                          if i.name in ("getlex", "findpropstrict", "findproperty") and i.operands}
            self._scope_names = names
        return self._scope_names

    # ---------------------------------------------------------------- && / || conditions
    def merge_conditions(self):
        changed = True
        while changed:
            changed = False
            for a in self.live():
                if a.term != "cond":
                    continue
                for side in (0, 1):
                    b = self.blocks[a.targets[side]]
                    if b.id == a.id or b.id == 0 or b.dead or b.term != "cond" or b.stmts or b.handler is not None:
                        continue
                    if b.entry_stack is None or b.exit_stack is None:
                        continue
                    if b.preds != [a.id] or len(b.entry_stack or []) != len(b.exit_stack or []):
                        continue
                    if any(x is not y for x, y in zip(b.entry_stack, b.exit_stack)):
                        continue
                    if b.id in self.pseudo or self.in_try_ranges(a.id) != self.in_try_ranges(b.id):
                        continue
                    other = a.targets[1 - side]
                    bt, bf = b.targets
                    if other not in (bt, bf) or bt == bf:
                        continue
                    ca = a.cond if side == 0 else negate(a.cond)    # a goes to b when ca
                    cb = b.cond if other == bf else negate(b.cond)   # b goes to its non-shared target when cb
                    target = bt if other == bf else bf
                    # to `target` when ca && cb, else to `other`
                    cond = Value("%s && %s" % (paren(ca, P_AND), paren(cb, P_AND + 1)), P_AND, "value")
                    a.cond = cond
                    a.targets = [target, other]
                    a.succ = list(dict.fromkeys(a.targets))
                    b.dead = True
                    for t in b.succ:
                        tb = self.blocks[t]
                        tb.preds = [p for p in tb.preds if p != b.id]
                        if a.id not in tb.preds:
                            tb.preds.append(a.id)
                    changed = True
                    break

    def in_try_ranges(self, b):
        return tuple(k for k, e, h, rng in self.handlers if b in rng)

    # ---------------------------------------------------------------- loops
    def find_loops(self):
        order = self.rpo()
        self.idom, self.all_preds, self.pos = self.dominators(order)
        self.order = order
        # retreating edges must be back edges (target dominates source), or the flow is irreducible
        self.loops = {}
        onstack, seen = set(), set()

        def dfs(b):
            stack = [(b, iter(self.all_succ(b)))]
            seen.add(b)
            onstack.add(b)
            while stack:
                node, it = stack[-1]
                nxt = None
                for s in it:
                    if self.blocks[s].dead:
                        continue
                    if s in onstack:
                        if not self.dominates(s, node):
                            raise Unstructured("an irreducible loop at block %d" % s)
                        self.loops.setdefault(s, set()).add(node)
                    elif s not in seen:
                        nxt = s
                        break
                if nxt is None:
                    onstack.discard(node)
                    stack.pop()
                else:
                    seen.add(nxt)
                    onstack.add(nxt)
                    stack.append((nxt, iter(self.all_succ(nxt))))
        dfs(0)
        # natural loop bodies
        self.body_of = {}
        for h, latches in self.loops.items():
            body = {h}
            work = [x for x in latches if x != h]
            body.update(work)
            while work:
                x = work.pop()
                for p in self.all_preds.get(x, []):
                    if p not in body:
                        body.add(p)
                        work.append(p)
            self.body_of[h] = body
        # innermost loop of each block
        self.loop_of = {}
        for h in sorted(self.body_of, key=lambda h: len(self.body_of[h])):
            for b in self.body_of[h]:
                self.loop_of.setdefault(b, h)
        self.parent_loop = {}
        for h in self.body_of:
            outer = [g for g in self.body_of if g != h and h in self.body_of[g]]
            self.parent_loop[h] = min(outer, key=lambda g: len(self.body_of[g])) if outer else None
        self.follow = {h: self.loop_follow(h) for h in self.body_of}
        self.ipdoms = {}

    def loop_follow(self, h):
        body = self.body_of[h]

        def through(x):
            # a `break` is often an empty block that only jumps on: the loop goes on where that jump goes
            # (NameUtil.displayObjectToString: the follow was the break block, the real end was reached twice)
            # never out of the loop's try: the jump that leaves the try is where the loop ends (the try's own end
            # is written by the try)
            seen = set()
            tries = self.in_try_ranges(h)
            while x not in body and x not in seen and self.blocks[x].term == "jump" and not self.blocks[x].stmts \
                    and self.blocks[x].handler is None and all(p in body or p in seen for p in self.blocks[x].preds) \
                    and self.in_try_ranges(self.blocks[x].targets[0]) == tries:
                seen.add(x)
                x = self.blocks[x].targets[0]
            return x if x not in body else None
        exits = []
        for b in body:
            for s in self.all_succ(b):
                s = through(s) if s not in body else s
                if s is not None and s not in body and s not in exits:
                    exits.append(s)
        if not exits:
            return None
        if len(exits) == 1:
            return exits[0]
        # the exit the other exits go on to: a `break` arm with statements (`b.shoot(); break;`) ends by jumping
        # to where the loop ends anyway (RWK Drip.update: the break arm was taken as the follow)
        reached = {x: sum(1 for y in exits if y != x and self.reaches(y, x, body)) for x in exits}
        best = max(reached.values())
        if best > 0 and list(reached.values()).count(best) == 1:
            return max(exits, key=lambda x: reached[x])
        # the exits that end the method (return/throw, reaching no other exit) are written where they leave
        def terminal(x):
            seen, work = set(), [x]
            while work:
                y = work.pop()
                if y in seen:
                    continue
                seen.add(y)
                if y in body:
                    return False
                if y != x and y in exits:
                    return False
                work.extend(self.all_succ(y))
            return True
        open_ = [x for x in exits if not terminal(x)]
        if len(open_) == 1:
            return open_[0]
        if not open_:
            last = max(self.blocks[b].start for b in body)
            after = [x for x in exits if self.blocks[x].start > last]
            return min(after, key=lambda x: self.blocks[x].start) if after else min(exits, key=lambda x: self.blocks[x].start)
        # several exits that go on: the one the others reach
        for x in open_:
            if all(x == y or self.reaches(y, x, body) for y in open_):
                return x
        # each exit is written inside the loop, where it leaves, and ends in a jump of its own: `continue` of the
        # enclosing loop from two places (Relic of War TG_State, the walk of the squares)
        return None

    def reaches(self, a, b, avoid):
        seen, work = set(), [a]
        while work:
            y = work.pop()
            if y == b:
                return True
            if y in seen or y in avoid:
                continue
            seen.add(y)
            work.extend(self.all_succ(y))
        return False

    def region_ipdom(self, n):
        """the immediate post-dominator of n among the blocks of its loop (edges back to the header and out of the
        loop removed, inner loops as one node that goes to their follow)"""
        h = self.loop_of.get(n)
        if h is not None and n == h and not self.own_header(n):
            h = self.parent_loop.get(h)
        key = h
        if key not in self.ipdoms:
            self.ipdoms[key] = self.compute_ipdom(h)
        return self.ipdoms[key].get(n)

    def region_nodes(self, h):
        if h is None:
            nodes = [b.id for b in self.live() if b.id not in self.loop_of
                     or self.loop_of[b.id] == b.id and self.parent_loop.get(b.id) is None]
            # top-level loop headers stand for their loops
            return set(nodes)
        out = set()
        for b in self.body_of[h]:
            inner = self.loop_of.get(b)
            if inner == h or b == h:
                out.add(b)
            elif inner is not None and inner == b and self.parent_loop.get(b) == h:
                out.add(b)
        return out

    def region_succ(self, h, b, nodes):
        if b != h and b in self.body_of and b in nodes:
            f = self.follow[b]
            return [f] if f in nodes and f != h else []
        out = []
        # not the handlers' pseudo edges: a try is written as one node. But when the try's body always returns, only its
        # catch goes on (`if (a) { try { return f(); } catch (e) { log(e); } } rest;`): catch_joins, a later attempt
        for s in self.all_succ(b) if self.catch_joins else self.blocks[b].succ:
            if s == h or s not in nodes:
                continue
            out.append(s)
        return out

    def compute_ipdom(self, h):
        nodes = self.region_nodes(h)
        succ = {b: self.region_succ(h, b, nodes) for b in nodes}
        exit_ = -1
        rsucc = {b: (succ[b] or [exit_]) for b in nodes}
        # post-dominators: dominators of the reversed graph from the exit
        preds_rev = {b: [] for b in nodes}
        preds_rev[exit_] = []
        rev_succ = {exit_: []}
        for b, ss in rsucc.items():
            for s in ss:
                rev_succ.setdefault(s, []).append(b)
        order, seen = [], set()

        def visit(x):
            stack = [(x, iter(rev_succ.get(x, [])))]
            seen.add(x)
            while stack:
                node, it = stack[-1]
                nxt = next((y for y in it if y not in seen), None)
                if nxt is None:
                    order.append(node)
                    stack.pop()
                else:
                    seen.add(nxt)
                    stack.append((nxt, iter(rev_succ.get(nxt, []))))
        visit(exit_)
        order.reverse()
        pos = {x: k for k, x in enumerate(order)}
        ipd = {exit_: exit_}

        def intersect(a, b):
            while a != b:
                while pos[a] > pos[b]:
                    a = ipd[a]
                while pos[b] > pos[a]:
                    b = ipd[b]
            return a
        changed = True
        while changed:
            changed = False
            for x in order[1:]:
                done = [s for s in rsucc.get(x, []) if s in ipd]
                if not done:
                    continue
                new = done[0]
                for s in done[1:]:
                    new = intersect(s, new)
                if ipd.get(x) != new:
                    ipd[x] = new
                    changed = True
        return {x: (None if v == exit_ else v) for x, v in ipd.items() if x != exit_}

    # ---------------------------------------------------------------- structure
    def structure(self):
        self.emitted = set()
        self.frames = []
        self.try_done = set()
        tree = self.seq(0, None, first=True)
        return self.close_withs(self.drop_last_return(tree))

    def drop_last_return(self, seq, arm=False):
        """the end of the method returns anyway: a last `return;`, also at the end of the arms of a last if / try
        (not of a loop or a switch: there it leaves more than the arm). An arm that is only `return;` stays:
        `if (c) { return; }` is the early return the source wrote"""
        if not seq:
            return seq
        last = seq[-1]
        if isinstance(last, S) and last.text == "return;":
            return seq if arm and len(seq) == 1 else seq[:-1]
        if isinstance(last, If):
            # with an else part the then arm keeps its return: it is printed as an early return, the else part after
            # the if (as FFDec writes it)
            if not last.other:
                last.then = self.drop_last_return(last.then, True)
            last.other = self.drop_last_return(last.other, True)
        elif isinstance(last, Try):
            last.body = self.drop_last_return(last.body, True)
            last.catches = [(v, t, self.drop_last_return(b, True)) for v, t, b in last.catches]
        return seq

    def jump_places(self):
        """where a `break` or `continue` of the enclosing loops and switches goes; a loop without a place to continue at
        (emit_loop) has its header here, so that nothing is looked for by going round it"""
        places = {f["follow"] for f in self.frames if f["kind"] in ("loop", "switch")}
        for f in self.frames:
            if f["kind"] == "loop":
                places.add(f["header"] if f["continue"] is None else f["continue"])
        return places

    def jump_for(self, n):
        loops = [f for f in self.frames if f["kind"] == "loop"]
        breakable = [f for f in self.frames if f["kind"] in ("loop", "switch")]
        # an empty block that only jumps on: a break may go through it to the follow (Snailiad
        # CSSSelector.matchesStyleClient: the break and the loop's end both jump to a `jump` block before the return)
        through = n
        seen = set()
        while through is not None and through not in seen and through not in self.body_of:
            seen.add(through)
            blk = self.blocks[through]
            if blk.stmts or blk.term != "jump" or blk.handler is not None or self.try_at(through) is not None:
                break
            through = blk.targets[0]
        for f in reversed(self.frames):
            if f["kind"] == "loop" and n == f["continue"]:
                inner = loops[-1] is f
                return Jump("continue", f["label"], not inner)
            if f["kind"] in ("loop", "switch") and n is not None and f["follow"] in (n, through):
                inner = breakable[-1] is f
                return Jump("break", f["label"], not inner)
        return None

    def seq(self, n, stop, first=False):
        out = []
        while n is not None:
            if n == stop and not first:
                break
            if not first:
                j = self.jump_for(n)
                if j is not None:
                    if j.labelled:
                        j.frame[0] = j.frame[0] or "loop%d" % n
                    out.append(j)
                    return out
            first = False
            blk = self.blocks[n]
            tr = self.try_at(n)
            if tr is not None:
                node, n = self.emit_try(tr, stop)
                out.append(node)
                continue
            if n in self.body_of and not any(f["kind"] == "loop" and f["header"] == n for f in self.frames):
                node, n = self.emit_loop(n)
                out.append(node)
                continue
            if n in self.emitted:
                # `if (a) { ...; if (b) { x; } else { y; } } else { y; }`: the compiler kept one y; it is written twice,
                # as the source had it (Doodle God StringUtil.replace)
                cost = len(blk.stmts) + 1
                # (not the code of a try: the copy would stand outside it, its errors not caught)
                open_tries = {k for f in self.frames if f["kind"] == "try" for k in f["tries"]}
                if blk.term not in ("jump", "fall", "return", "throw") or cost > min(6, self.copies_left) \
                        or not open_tries.issuperset(self.in_try_ranges(n)):
                    raise Unstructured("block %d reached twice" % n)
                self.copies_left -= cost
            self.emitted.add(n)
            out.extend(blk.stmts)
            if blk.term in ("return", "throw"):
                if blk.end_text:
                    out.append(S(blk.end_text, terminal=True))
                else:
                    out.append(S("return;", terminal=True))
                return out
            if blk.term in ("jump", "fall"):
                n = blk.targets[0]
                continue
            if blk.term == "cond":
                join = self.region_ipdom(n)
                if join is None:
                    # an arm that returns early: no block post-dominates the test, the join is the first block both
                    # arms reach; when one arm only ends (return, break), the other goes on to the enclosing join
                    join = self.common_reach(n, blk.targets)
                    # the place both reach is where a break goes: the arm that does not break ends at the enclosing
                    # join (LevelUp GathPlayer.update: `if (a) break; ...` inside a switch case, block reached twice)
                    exits = self.jump_places()
                    if join is not None and stop is not None and join != stop and join in exits:
                        join = stop
                if join is None:
                    join = stop
                if self.near_joins:
                    join = self.near_join(n, blk.targets, join, stop)
                t, f = blk.targets
                # the compiler puts the `then` arm right after the test and jumps over it when the test fails: the
                # arm that comes first in the code is written first, as the source had it (the texts keep their order)
                if self.blocks[f].start <= self.blocks[t].start:
                    then = self.seq_arm(f, join)
                    other = self.seq_arm(t, join)
                    out.append(If(negate(blk.cond), then, other))
                else:
                    then = self.seq_arm(t, join)
                    other = self.seq_arm(f, join)
                    out.append(If(blk.cond, then, other))
                n = join
                continue
            if blk.term == "switch":
                node, n = self.emit_switch(n, stop)
                out.append(node)
                continue
            raise Unstructured("block %d ends in %s" % (n, blk.term))
        return out

    def near_join(self, n, targets, join, stop):
        """the join of a test whose paths meet before the place all of them reach: a `continue` or `break` inside one
        arm makes the loop's own test the common end, and the block both arms still run came out twice (Doodle God
        StringUtil.replace: `if (a) { ...; if (found) { ...; continue; } } rest;`)"""
        exits = self.jump_places()
        if join is not None and stop is not None and join != stop and self.reaches(stop, join, exits) \
                and any(self.reaches(t, stop, exits) for t in targets):
            # the join lies behind the enclosing one: that block came out in the arm and again after it (b2World:
            # `for (...; c = c.m_next) { if (a) {...} else { ...; if (b) continue; ... } rest; }`)
            return stop
        near = self.common_reach(n, targets)
        if near is None or near in exits or near in self.emitted or not self.dominates(n, near):
            return join
        return near

    def seq_arm(self, n, join):
        if n == join:
            return []
        return self.seq(n, join)

    def most_reached(self, n, targets):
        """the first block (reverse post-order) that the most of the distinct targets reach (at least two), or None"""
        h = self.loop_of.get(n)
        if h is not None and n == h and not self.own_header(n):
            h = self.parent_loop.get(h)
        nodes = self.region_nodes(h)
        count = {}
        for t in dict.fromkeys(targets):
            seen, work = set(), [t]
            while work:
                x = work.pop()
                if x in seen or x not in nodes:
                    continue
                seen.add(x)
                work.extend(self.region_succ(h, x, nodes))
            for x in seen:
                count[x] = count.get(x, 0) + 1
        count.pop(n, None)
        best = max(count.values(), default=0)
        if best < 2:
            return None
        return min((x for x in count if count[x] == best), key=lambda x: self.pos.get(x, 1 << 30))

    def common_reach(self, n, targets):
        """the first block (in reverse post-order) that every target reaches inside n's region, or None"""
        h = self.loop_of.get(n)
        if h is not None and n == h and not self.own_header(n):
            h = self.parent_loop.get(h)
        nodes = self.region_nodes(h)
        sets = []
        for t in dict.fromkeys(targets):
            seen, work = set(), [t]
            while work:
                x = work.pop()
                if x in seen or x not in nodes:
                    continue
                seen.add(x)
                work.extend(self.region_succ(h, x, nodes))
            sets.append(seen)
        common = set.intersection(*sets) if sets else set()
        common.discard(n)
        if not common:
            return None
        return min(common, key=lambda x: self.pos.get(x, 1 << 30))

    def try_at(self, n):
        group = [(k, e, h, rng) for k, e, h, rng in self.handlers if rng and rng[0] == n and k not in self.try_done]
        if not group:
            return None
        # the widest range first: an inner try starts at the same block
        width = max(len(g[3]) for g in group)
        return [g for g in group if len(g[3]) == width]

    def emit_try(self, group, stop=None):
        k0, e0, h0, rng = group[0]
        for k, e, h, r in group:
            self.try_done.add(k)
        inside = set(rng)
        handlers = {g[2] for g in group}
        # where the try goes on: the block both the range and the handlers go to (not a break or continue)
        jumps = self.jump_places()
        hregion = {b.id for b in self.live() if any(self.dominates(h, b.id) for h in handlers)}
        if stop in hregion and stop not in handlers:
            # a try whose body always leaves (`do { try { ...; break; } catch ...; i++; } while (i < n)`): only the catch
            # reaches what follows, which is still what follows
            hregion = {b for b in hregion if not self.dominates(stop, b)}
        cands = []
        for b in list(inside) + list(hregion):
            if self.blocks[b].dead:
                # unreachable code inside the range is not a way out (Blocks Cometh API.loadLocal: every path
                # returns, and a dead block's next block was taken for the try's end)
                continue
            area = inside if b in inside else hregion
            for s in self.blocks[b].succ:
                if s not in area and s not in handlers and s not in jumps and s not in cands \
                        and not (b in hregion and s in inside):
                    cands.append(s)
        after = None
        for c in sorted(cands, key=lambda x: self.blocks[x].start):
            # not around an enclosing loop: through its header every block reaches every other (Snailiad
            # ObjectUtil.getClassInfo picked the try's jump block, and the catch then took the real join)
            if all(c == o or self.reaches(o, c, jumps) for o in cands):
                after = c
                break
        if cands and after is None:
            raise Unstructured("a try with several exits at block %d" % rng[0])
        frame = {"kind": "try", "follow": after, "tries": {g[0] for g in group}}
        self.frames.append(frame)
        body = self.seq(rng[0], after, first=True)
        frame["tries"] = set()      # the catch blocks are not under their own try
        catches = []
        for k, e, h, r in group:
            var = self.names.short(e.var_name) if e.var_name else "e"
            t = self.names.type(e.type_name) if e.type_name else "*"
            catches.append((var, t, self.seq(h, after, first=True)))
        self.frames.pop()
        return Try(body, catches), after

    def emit_loop(self, h):
        body = self.body_of[h]
        follow = self.follow[h]
        label = [None]
        blk = self.blocks[h]
        latches = [x for x in self.loops[h]]
        # while (c) { ... }: the header only tests, one side stays in the loop, the other leaves
        if blk.term == "cond" and not blk.stmts and self.try_at(h) is None:
            t, f = blk.targets
            stay = None
            if t in body and f not in body:
                stay, cond = t, blk.cond
            elif f in body and t not in body:
                stay, cond = f, negate(blk.cond)
            if stay is not None and (t == follow or f == follow):
                self.emitted.add(h)
                frame = {"kind": "loop", "header": h, "continue": h, "follow": follow, "label": label}
                self.frames.append(frame)
                inner = self.seq(stay, None) if stay != h else []
                self.frames.pop()
                return self.for_in(Loop("while", cond, self.trim(inner), label, h)), follow
        # do { ... } while (c): one latch that tests, back to the header or out
        if len(latches) == 1:
            l = latches[0]
            lb = self.blocks[l]
            if lb.term == "cond" and set(lb.targets) == {h, follow} and follow is not None and h != follow \
                    and self.try_at(h) is None:
                cond = lb.cond if lb.targets[0] == h else negate(lb.cond)
                # statements before the test (`do { try {...} catch ...; i++; } while (i < n)`) are the body's end:
                # `continue` would go past them
                frame = {"kind": "loop", "header": h, "continue": l if not lb.stmts else None, "follow": follow,
                         "label": label}
                self.frames.append(frame)
                if l == h:
                    self.emitted.add(h)
                    inner = list(blk.stmts)
                else:
                    inner = self.seq(h, l, first=True)
                    if l in self.emitted:
                        raise Unstructured("a loop condition reached twice")
                    self.emitted.add(l)
                    inner += lb.stmts
                self.frames.pop()
                return Loop("dowhile", cond, inner, label, h), follow
        frame = {"kind": "loop", "header": h, "continue": h, "follow": follow, "label": label}
        self.frames.append(frame)
        inner = self.trim(self.seq(h, None, first=True))
        self.frames.pop()
        # while (true) { if (!hasNext(o, i)) { break; } ... }: a for-in whose loop is entered from two places (a
        # switch case falling into the next: LevelUp GathEventManager), the test written first in the body
        first = inner[0] if inner else None

        def own_break(arm):
            return len(arm) == 1 and isinstance(arm[0], Jump) and arm[0].kind == "break" \
                and arm[0].frame is label and not arm[0].labelled
        test = None
        if isinstance(first, If):
            if not first.then and own_break(first.other) and first.cond.kind == "hasnext":
                test = first.cond                                   # if (hasNext(o, i)) {} else { break; }
            elif not first.other and own_break(first.then) and getattr(first.cond, "neg_of", None) is not None \
                    and first.cond.neg_of.kind == "hasnext":
                test = first.cond.neg_of                            # if (!hasNext(o, i)) { break; }
        if test is not None:
            loop = self.for_in(Loop("while", test, inner[1:], label, h))
            if loop.each is not None:
                return loop, follow
        return Loop("while", Value("true"), inner, label, h), follow

    def trim(self, body):
        """a continue at the end of a loop body is where it goes anyway"""
        if body and isinstance(body[-1], Jump) and body[-1].kind == "continue" and not body[-1].labelled:
            return body[:-1]
        if body and isinstance(body[-1], If):
            last = body[-1]
            last.then = self.trim(last.then)
            last.other = self.trim(last.other)
        return body

    def for_in(self, loop):
        """while (hasNext(o, i)) { x = nextValue(o, i); ... } -> for each (x in collection)"""
        c = loop.cond
        if c.kind != "hasnext" or not loop.body:
            return loop
        first = loop.body[0]
        o, i = c.raw
        if isinstance(first, If):
            # the variable set inside the first test: if ((x = nextValue(o, i)).gc) continue;  (TweenLite)
            for fn, kind in (("nextValue", "each"), ("nextName", "in")):
                pat = r"\((\w+) = (?:[\w.]+\()?%s\)?\)" % re.escape("%s(%s, %s)" % (fn, self.local(o), self.local(i)))
                m = re.search(pat, first.cond.text)
                if m and first.cond.text.count(m.group(0)) == 1:
                    def renamed(v):
                        r = clone(v)
                        r.text = v.text.replace(m.group(0), m.group(1))
                        if getattr(v, "neg_of", None) is not None:
                            r.neg_of = renamed(v.neg_of)
                        return r
                    cond = renamed(first.cond)
                    loop.each = (kind, m.group(1), self.local(o), self.local(i))
                    loop.body = [If(cond, first.then, first.other)] + loop.body[1:]
                    return loop
            return loop
        if isinstance(first, S) and not (first.meta and first.meta[0] == "assign" and re.match(
                r"(?:[\w.]+\()?next(?:Name|Value)\(", first.meta[2].text)):
            # the name used where it is read, not kept in a variable: FFDec makes the index register the loop's
            # variable (LevelUp Boot: `for (_loc7_ in _loc8_) { _loc6_.push(_loc7_); }`)
            rest = "\n".join(self.print_tree(loop.body[1:], 0))
            for fn, kind in (("nextValue", "each"), ("nextName", "in")):
                call = "%s(%s, %s)" % (fn, self.local(o), self.local(i))
                if first.text.count(call) == 1 and call not in rest and "hasNext(" not in first.text:
                    loop.each = (kind, self.local(i), self.local(o), self.local(i))
                    loop.body = [S(first.text.replace(call, self.local(i)), first.terminal)] + loop.body[1:]
                    return loop
        if not isinstance(first, S) or not first.meta or first.meta[0] != "assign":
            return loop
        src = first.meta[2].text
        each = None
        for fn, kind in (("nextValue", "each"), ("nextName", "in")):
            # the value may be converted to the loop variable's type: String(nextName(o, i)), x as T
            call = re.escape("%s(%s, %s)" % (fn, self.local(o), self.local(i)))
            if re.fullmatch(r"(?:[\w.]+\()?%s\)?(?: as [\w.<>*]+)?" % call, src) and src.count("(") == src.count(")"):
                each = kind
        if each is None:
            return loop
        loop.each = (each, first.meta[1], self.local(o), self.local(i))
        loop.body = loop.body[1:]
        return loop

    def emit_switch(self, n, stop=None):
        blk = self.blocks[n]
        self.emitted.add(n)
        join = self.region_ipdom(n)
        if join is None:
            # cases that return: no block post-dominates the switch. Its end is the first block most cases reach
            # (FlxGame.onKeyUp: three cases return, the default ran on into the code after the enclosing if)
            join = self.most_reached(n, blk.targets)
        if join is None:
            join = stop
        label = [None]
        frame = {"kind": "switch", "follow": join, "label": label}
        index = blk.switch_index
        subject, values = self.switch_values(index, len(blk.targets) - 1)
        default, cases = blk.targets[0], blk.targets[1:]
        by_block = {}
        for k, t in enumerate(cases):
            by_block.setdefault(t, []).append(k)
        if default not in by_block:
            by_block.setdefault(default, [])
        order = sorted(by_block, key=lambda b: self.blocks[b].start)
        self.frames.append(frame)
        out_cases = []
        for pos, b in enumerate(order):
            texts = []
            for k in by_block[b]:
                if values is not None and k in values:
                    texts.append(values[k])
                elif values is None:
                    texts.append(str(k))
            if b == default:
                texts.append(None)
            if not texts:
                continue
            nxt = order[pos + 1] if pos + 1 < len(order) else None
            if b == join:
                body = [Jump("break", label, False)]
            elif b in self.emitted:
                # written inside the case that falls into it: only a block that just leaves the switch may be
                out = self.jump_for(b)
                if out is None or out.frame is not label:
                    raise Unstructured("switch case at block %d reached twice" % b)
                body = [out]
            else:
                body = self.seq(b, nxt, first=True)
            out_cases.append((texts, body))
        self.frames.pop()
        return Switch(subject if subject is not None else index, out_cases, label), join

    def switch_values(self, index, count):
        """a compiled switch: its index is `v0 === s ? 0 : v1 === s ? 1 : ... default`: -> (s, {k: v_k text})"""
        values, subject = {}, None
        v = index
        while getattr(v, "raw", None) and isinstance(v.raw, tuple) and v.raw[0] == "ternary":
            _t, cond, a, b = v.raw
            cmp = getattr(cond, "cmp", None)
            if cmp is None:
                return None, None
            op, left, right = cmp
            if op == "===":
                hit, rest = a, b
            elif op == "!==":
                hit, rest = b, a
            else:
                return None, None
            if hit.kind != "num":
                return None, None
            if subject is None:
                subject = right
            if right.text == subject.text:
                values[int(hit.raw)] = left.text
            elif left.text == subject.text:
                values[int(hit.raw)] = right.text
            else:
                return None, None
            v = rest
        if subject is None or v.kind != "num":
            return None, None
        return subject, values

    # ---------------------------------------------------------------- state machine (the fallback)
    def state_machine(self, why):
        if self.body.exceptions:
            raise Unstructured("%s, and the body has exception handlers" % why)
        cases = []
        for blk in sorted(self.live(), key=lambda b: b.start):
            body = list(blk.stmts)
            if blk.term in ("return", "throw"):
                body.append(S(blk.end_text or "return;", terminal=True))
            elif blk.term in ("jump", "fall"):
                body += [S("_pc_ = %d;" % blk.targets[0]), S("continue;", terminal=True)]
            elif blk.term == "cond":
                t, f = blk.targets
                body.append(If(blk.cond, [S("_pc_ = %d;" % t)], [S("_pc_ = %d;" % f)]))
                body.append(S("continue;", terminal=True))
            elif blk.term == "switch":
                sw = []
                for k, t in enumerate(blk.targets[1:]):
                    sw.append(([str(k)], [S("_pc_ = %d;" % t), S("break;", terminal=True)]))
                sw.append(([None], [S("_pc_ = %d;" % blk.targets[0]), S("break;", terminal=True)]))
                body.append(Switch(blk.switch_index, sw, [None]))
                body.append(S("continue;", terminal=True))
            cases.append(([str(blk.id)], body))
        self.temps["_pc_"] = "int"
        return [S("// note: the flow is written as a state machine (%s)" % why), S("_pc_ = 0;"),
                Loop("while", Value("true"), [Switch(Value("_pc_"), cases, [None])], [None])]

    # ---------------------------------------------------------------- declarations
    def drop_conversions(self, nodes):
        """`_loc3_ = int(_loc3_ + w);` into an int local: the conversion is the assignment's own, FFDec leaves it out
        (`_loc3_ += w;`). Only int, uint, Number and Boolean: String(null) is "null", a String variable keeps null"""
        regs = {}
        for ins in self.ins:
            r = self.local_index(ins) if ins.name else None
            if r is not None and r >= self.first_local:
                regs[self.local(r)] = r
        for node in nodes:
            for name in ("then", "other", "body"):
                if isinstance(getattr(node, name, None), list):
                    self.drop_conversions(getattr(node, name))
            if isinstance(node, Switch):
                for _c, b in node.cases:
                    self.drop_conversions(b)
            if isinstance(node, Try):
                self.drop_conversions(node.body)
                for _v, _t, b in node.catches:
                    self.drop_conversions(b)
            if not (isinstance(node, S) and node.meta and node.meta[0] == "assign"):
                continue
            target, v = node.meta[1], node.meta[2]
            inner = getattr(v, "conv_of", None)
            if target not in regs or inner is None or v.text == inner.text:
                continue
            t = self.local_type(regs[target])
            if t not in ("int", "uint", "Number", "Boolean") or not v.text.startswith(t + "("):
                continue
            if node.text != "%s = %s;" % (target, v.text):
                continue
            node.text = self.compound("%s = %s;" % (target, inner.text), target, inner)

    def declarations(self, body_lines=()):
        out = []
        used = set()
        code = self.ins
        if self.opaque is not None:   # not the registers of the junk between the real instructions
            code = [i for b in self.blocks if not b.dead for i in self.ins[b.start:b.end]]
        for ins in code:
            r = self.local_index(ins) if ins.name else None
            if r is not None:
                used.add(r)
            if ins.name == "hasnext2":
                used.update((ins.operands[0][1], ins.operands[1][1]))
        if self.exec.has_activation or any(v.kind == "activation" for v in self.aliases.values()):
            for t in self.body.traits:
                if t.kind in (0, 6) and t.slot_id is not None:
                    tt = self.names.type(t.type_name) if t.type_name else "*"
                    out.append("var %s:%s;" % (self.names.short(t.name), tt))
        # in the order the body first uses them, as FFDec declares them (the C locals follow the declarations: the
        # generated function then matches the one a port/ override was made from)
        text = "\n".join(body_lines)

        def first_use(r):
            m = re.search(r"(?<![\w$])%s(?![\w$])" % re.escape(self.local(r)), text)
            return (m.start() if m else len(text) + 1, r)
        for r in sorted(used, key=first_use):
            if r < self.first_local or (r in self.aliases and r not in self.plain):
                continue
            if self.opaque is not None and r in self.opaque.registers:
                continue
            out.append("var %s:%s;" % (self.local(r), self.local_type(r)))
        for name, t in self.temps.items():
            out.append("var %s:%s;" % (name, t or "*"))
        return out

    def local_type(self, r, asked=()):
        ev = set()
        for t, s in self.local_types.get(r) or ():
            if isinstance(t, tuple):
                if t[1] == r or t[1] in asked:
                    continue      # a = b and b = a: the others say it
                t = self.local_type(t[1], asked + (r,))
                if t is None:
                    continue
                if t == "*":
                    t, s = "?", False
            ev.add((t, s))
        if not ev:
            return None if asked and r in self.local_types else "*"   # only copies of the asking one: no evidence
        strong = {t for t, s in ev if s and t != "?"}
        weak = {t for t, s in ev if not s}
        if len(strong) == 1:
            return next(iter(strong))
        if len(strong) > 1:
            return "Number" if strong <= NUMERIC else "*"
        if "?" in weak:
            return "*"
        if len(weak) == 2 and "null" in weak and not weak & (NUMERIC | {"Boolean", "*"}):
            weak = weak - {"null"}
        if len(weak) == 1:
            t = next(iter(weak))
            return "*" if t == "null" else t
        if weak <= NUMERIC:
            return "Number"
        return "*"

    # ---------------------------------------------------------------- printing
    @staticmethod
    def rest_follows(node):
        """is the else part of this if printed after it, without an else? The other arm ends (return, throw, break,
        continue), and FFDec writes it so"""
        then = node.then
        return bool(node.other and then and (isinstance(then[-1], Jump) or isinstance(then[-1], S) and then[-1].terminal))

    def print_tree(self, nodes, indent):
        out = []
        pad = "    " * indent
        for node in nodes:
            if isinstance(node, S):
                lines = node.text.split("\n")
                out.append(pad + lines[0])
                out.extend(pad + line if line else "" for line in lines[1:])
            elif isinstance(node, If):
                cond, then, other = node.cond, node.then, node.other
                if not then and other:
                    cond, then, other = negate(cond), other, []
                out.append(pad + "if (%s)" % self.cond_text(cond))
                out.append(pad + "{")
                out.extend(self.print_tree(then, indent + 1))
                out.append(pad + "}")
                if self.rest_follows(If(cond, then, other)):
                    out.extend(self.print_tree(other, indent))
                elif other:
                    # (an if whose rest follows it is two statements: they need the else's braces)
                    if len(other) == 1 and isinstance(other[0], If) and not self.rest_follows(other[0]):
                        sub = self.print_tree(other, indent)
                        out.append(pad + "else " + sub[0].lstrip())
                        out.extend(sub[1:])
                    else:
                        out.append(pad + "else")
                        out.append(pad + "{")
                        out.extend(self.print_tree(other, indent + 1))
                        out.append(pad + "}")
            elif isinstance(node, Loop):
                if node.label[0]:
                    out.append(pad + "%s:" % node.label[0])
                if node.each:
                    kind, var, o, i = node.each
                    out.append(pad + "for %s(%s in %s)" % ("each " if kind == "each" else "", var, o))
                    out.append(pad + "{")
                    out.extend(self.print_tree(node.body, indent + 1))
                    out.append(pad + "}")
                elif node.kind == "while":
                    out.append(pad + "while (%s)" % self.cond_text(node.cond))
                    out.append(pad + "{")
                    out.extend(self.print_tree(node.body, indent + 1))
                    out.append(pad + "}")
                else:
                    out.append(pad + "do")
                    out.append(pad + "{")
                    out.extend(self.print_tree(node.body, indent + 1))
                    out.append(pad + "}")
                    out.append(pad + "while (%s);" % self.cond_text(node.cond))
            elif isinstance(node, Switch):
                if node.label[0]:
                    out.append(pad + "%s:" % node.label[0])
                out.append(pad + "switch (%s)" % node.subject.text)
                out.append(pad + "{")
                for texts, body in node.cases:
                    for t in texts:
                        out.append(pad + "    " + ("default:" if t is None else "case %s:" % t))
                    out.extend(self.print_tree(body, indent + 2))
                out.append(pad + "}")
            elif isinstance(node, Try):
                out.append(pad + "try")
                out.append(pad + "{")
                out.extend(self.print_tree(node.body, indent + 1))
                out.append(pad + "}")
                for var, t, body in node.catches:
                    out.append(pad + "catch (%s:%s)" % (var, t))
                    out.append(pad + "{")
                    out.extend(self.print_tree(body, indent + 1))
                    out.append(pad + "}")
            elif isinstance(node, Jump):
                if node.labelled and node.frame[0]:
                    out.append(pad + "%s %s;" % (node.kind, node.frame[0]))
                else:
                    out.append(pad + node.kind + ";")
        return out

    def cond_text(self, v):
        return v.text
