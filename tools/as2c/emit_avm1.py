"""Lower frequent straight-line AVM1 sequences to the AS2C expression backend.

A template depends on operand kinds and offsets, never on their values.
Each start is marked separately. Branches into a sequence can still resume
from the original bytes. Unsupported and malformed records stay interpreted.
"""
from collections import Counter
from emit_base import any_binary

BINARY = {0x0a: "+", 0x47: "+", 0x49: "==", 0x66: "===", 0x0b: "-", 0x0c: "*",
          0x0d: "/", 0x0e: "==num", 0x0f: "<"}
UNARY = {0x12: "!any_to_bool(%s)", 0x50: "any_to_num(%s) + 1", 0x51: "any_to_num(%s) - 1",
         0x4a: "any_to_num(%s)"}
NEEDS = {**dict.fromkeys(BINARY, 2), **dict.fromkeys(UNARY, 1),
         0x22: 2, 0x23: 3, 0x48: 2, 0x67: 2, 0x87: 1, 0x4b: 1, 0x1c: 1, 0x1d: 2, 0x4e: 2, 0x4f: 3, 0x4c: 1, 0x4d: 2, 0x17: 1}
SIZES = {1: 4, 6: 8, 2: 0, 3: 0, 4: 1, 5: 1, 7: 4, 8: 1, 9: 2}


def pushes(code, pos, end):
    fields = []
    while pos < end:
        kind = code[pos]
        pos += 1
        fields.append((kind, pos))
        if kind == 0:
            pos = code.find(b"\0", pos, end) + 1
            if not pos:
                return ()
        elif kind in SIZES:
            pos += SIZES[kind]
        else:
            return ()
    return tuple(fields) if pos == end else ()


def stack_effect(op, fields):
    if fields:
        return 0, len(fields)
    return NEEDS[op], {0x23: 0, 0x1d: 0, 0x4f: 0, 0x17: 0, 0x4c: 2, 0x4d: 2}.get(op, 1)


def runs(code):
    pos = depth = inputs = 0
    ops = []
    while pos < len(code):
        at = pos
        op = code[pos]
        pos += 1
        fields = ()
        if op >= 128:
            if pos + 2 > len(code):
                break
            size = int.from_bytes(code[pos:pos + 2], "little")
            pos += 2
            if pos + size > len(code):
                break
            if op == 0x96:
                fields = pushes(code, pos, pos + size)
            pos += size
        need = NEEDS.get(op, 99)
        if op == 0x87 and size != 1:
            need = 99
        missing = max(0, need - depth) if not fields else 0
        if not fields and (not ops or inputs + missing > 2):
            if len(ops) >= 2:
                yield start, tuple(ops)
            ops, depth, inputs = [], 0, 0
            continue
        if not ops:
            start = at
        inputs += missing
        consumed, produced = stack_effect(op, fields)
        depth += missing + produced - consumed
        ops.append((op, pos - start, tuple((k, i - start) for k, i in fields)))
        if not depth or len(ops) >= 12 or depth >= 8:
            if len(ops) >= 2 and depth <= 12:
                yield start, tuple(ops)
            ops, depth, inputs = [], 0, 0
    if len(ops) >= 2:
        yield start, tuple(ops)


def value(kind, i):
    if kind == 0:
        return "any_str((const char *)(p + %d))" % i
    if kind in (1, 6):
        return "Avm1_pushNumber(p + %d, %s)" % (i, "true" if kind == 6 else "false")
    if kind == 7:
        return "any_num((int32_t)Avm1_u32(p + %d))" % i
    if kind in (8, 9):
        index = "p[%d]" % i if kind == 8 else "(p[%d] | ((unsigned)p[%d] << 8))" % (i, i + 1)
        return "Avm1_constant(vm, %s)" % index
    return {2: "ANY_NULL", 3: "ANY_UNDEF", 4: "vm->registers[p[%d]]" % i,
            5: "any_bool(p[%d] != 0)" % i}[kind]


CALLS = {0x52: "Avm1_callMethod", 0x3d: "Avm1_callFunction"}


def singles(code):
    """Record valid entry points even after a short compiled prefix or a call."""
    pos = 0
    while pos < len(code):
        at = pos
        op = code[pos]
        pos += 1
        fields = ()
        if op >= 128:
            if pos + 2 > len(code):
                break
            size = int.from_bytes(code[pos:pos + 2], "little")
            pos += 2
            if pos + size > len(code):
                break
            if op == 0x96:
                fields = pushes(code, pos, pos + size)
            pos += size
            if not (0 < len(fields) <= 12 or (op == 0x87 and size == 1)
                    or (op in (0x99, 0x9d) and size == 2)):
                continue
        elif op not in NEEDS and op not in CALLS:
            continue
        yield at, ((op, pos - at, tuple((k, i - at) for k, i in fields)),)


def body(ops):
    first = ops[0][0]
    if first in CALLS:
        return ("\tif (!room || !budget) {\n\t\treturn false;\n\t}\n"
                "\tvm->at++;\n\tvm->steps++;\n\tvm->compiledSteps++;\n"
                "\treturn %s(vm);" % CALLS[first])
    if first in (0x99, 0x9d):
        dest = "target" if first == 0x99 else "any_to_bool(Avm1_takeOperand(vm)) ? target : vm->at + 5"
        return ("\tif (room < 5 || !budget) {\n\t\treturn false;\n\t}\n"
                "\tuint32_t target = vm->at + 5 + (int16_t)(p[3] | (p[4] << 8));\n"
                "\tif (target > vm->length) {\n\t\treturn false;\n\t}\n"
                "\tvm->at = %s;\n\tvm->steps++;\n\tvm->compiledSteps++;\n\treturn true;" % dest)

    stack, lines = [], []
    regs = [i for _, _, fields in ops for k, i in fields if k == 4]
    regs.extend(end - 1 for op, end, _ in ops if op == 0x87)
    # A branch can arrive here with a shorter operand stack. Check every
    # precondition before consuming anything, so fallback is side-effect free.
    inputs = 0
    for op, _, fields in reversed(ops):
        consumed, produced = stack_effect(op, fields)
        inputs = consumed + max(0, inputs - produced)
    guard = ["room < %d" % ops[-1][1], "budget < %d" % len(ops)]
    if inputs:
        guard.append("(vm->stack->length - vm->stackBase) < %d" % inputs)
    guard.extend("p[%d] >= vm->registerCount" % i for i in regs)
    lines.extend(["if (%s) {" % " || ".join(guard), "\treturn false;", "}"])

    def bind(expr):
        local = "v%d" % len(lines)
        lines.append("Any %s = %s;" % (local, expr))
        stack.append(local)

    for _ in range(inputs):
        bind("Avm1_takeOperand(vm)")
    stack.reverse()
    for op, end, fields in ops:
        if op == 0x87:
            lines.append("AS3_STORE_WB_ANY(vm->registers[p[%d]], %s);" % (end - 1, stack[-1]))
        elif op == 0x4b:
            bind("any_str(any_String(%s))" % stack.pop())
        elif fields:
            for kind, i in fields:
                bind(value(kind, i))
        elif op in (0x48, 0x67):  # (a > b is b < a)
            right, left = stack.pop(), stack.pop()
            if op == 0x67:
                right, left = left, right
            bind("Avm1_less(%s, %s)" % (left, right))
        elif op == 0x22:
            index, target = stack.pop(), stack.pop()
            bind("Avm1_loadProperty(vm, *current, %s, %s)" % (target, index))
        elif op == 0x23:
            val, index, target = stack.pop(), stack.pop(), stack.pop()
            lines.append("Avm1_storeProperty(vm, *current, %s, %s, %s);" % (target, index, val))
        elif op in BINARY:
            right, left = stack.pop(), stack.pop()
            expr = any_binary(BINARY[op], left, right)
            bind(expr.c if expr.ct == "Any" else ("any_bool" if expr.t == "Boolean" else "any_num") + "(" + expr.c + ")")
        elif op in UNARY:
            bind(("any_bool" if op == 0x12 else "any_num") + "(" + UNARY[op] % stack.pop() + ")")
        elif op == 0x1c:
            bind("Avm1_loadVariable(vm, %s)" % stack.pop())
        elif op == 0x4e:
            key, obj = stack.pop(), stack.pop()
            bind("Avm1_loadMember(%s, %s)" % (obj, key))
        elif op == 0x1d:
            val, key = stack.pop(), stack.pop()
            lines.append("Avm1_storeVariable(vm, %s, %s);" % (key, val))
        elif op == 0x4f:
            val, key, obj = stack.pop(), stack.pop(), stack.pop()
            lines.append("Avm1_storeMember(%s, %s, %s);" % (obj, key, val))
        elif op == 0x4c:
            stack.append(stack[-1])
        elif op == 0x4d:
            stack[-2:] = stack[-2:][::-1]
        elif op == 0x17:
            lines.append("(void)%s;" % stack.pop())
        else:
            raise AssertionError(op)
    lines.extend("List_push(vm->stack, %s);" % v for v in stack)
    lines += ["vm->at += %d;" % ops[-1][1], "vm->steps += %d;" % len(ops),
              "vm->compiledSteps += %d;" % len(ops), "return true;"]
    return "\n".join("\t" + line for line in lines)


def compile_sequences_for_spans(spans, stream_len, array):
    """Build capped (<= 255) sequence lookup table for any blocks not whole-body compiled."""
    if not spans:
        return ([], 0, 0)
    sites = {}
    freq = Counter()
    individual = Counter()
    for base, code in spans:
        individual.update(ops for _, ops in singles(code))
        for at, ops in runs(code):
            sites[base + at] = ops
            for n in range(2, len(ops) + 1):
                freq[ops[:n]] += n - 1
    if not individual and not freq:
        return ([], 0, 0)
    ranked = [ops for ops, _ in individual.most_common(128)]
    ranked.extend(ops for ops, _ in freq.most_common(255 - len(ranked)))
    choices = {ops: i for i, ops in enumerate(ranked, 1)}
    lookup = bytearray(stream_len)
    covered = 0
    for pos, ops in sites.items():
        while len(ops) >= 2 and ops not in choices:
            ops = ops[:-1]
        if len(ops) >= 2:
            lookup[pos] = choices[ops]
            covered += len(ops)
    for base, code in spans:
        skip = 0
        for at, single in singles(code):
            pos = base + at
            if lookup[pos]:
                skip = at + ranked[lookup[pos] - 1][-1][1]
            elif single in choices:
                lookup[pos] = choices[single]
                if at >= skip:
                    covered += 1
    out = array("avm1_sites", bytes(lookup))
    for ops, idx in choices.items():
        out += ["static bool avm_seq_%d(Avm1 *vm, const unsigned char *p, uint32_t room, uint32_t budget, const Any *current)" % idx,
                "{", body(ops), "}"]
    out += ["static const Avm1Sequence avm1_sequences[] = {NULL" +
            "".join(", avm_seq_%d" % i for i in choices.values()) + "};"]
    return (out, len(choices), covered)


def compile_movie_split(unique, array, split=0):
    from emit_avm1_body import compile_whole_bodies
    stream = b"".join(unique)
    return compile_whole_bodies(unique, stream, array, compile_sequences_for_spans, split=split)


def compile_movie(unique, array):
    out, _ = compile_movie_split(unique, array, split=0)
    return out
