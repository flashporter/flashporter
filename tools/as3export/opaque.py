"""The false branches a code scrambler (secureSWF and its like) puts into a method, found before the code is structured.

Such a method begins, before its first pushscope, with registers set to true or false that nothing writes again:

    pushfalse, pushtrue, setlocal_2, jump over junk bytes, setlocal_3, getlocal_0, pushscope

and `getlocal_2, iffalse somewhere` (also `getlocal_2, dup, iftrue, pop, getlocal_3, convertb, iffalse`) stands between
the real instructions. The branches always go one way, but read as real ones they make loops that jump into each other:
the text became `switch (_pc_)` in 283 of Big Pixel Racing's 485 files (2026-12-22), and as2c's C ran that machine.

    find(ins, shape, targets_of, handlers, first_local) -> Opaque or None

A compiler's own code never writes a register before pushscope, so nothing else is touched.
"""
from dataclasses import dataclass, field

QUIET = {"nop", "label", "debug", "debugline", "debugfile", "jump"}
BRANCH2 = {"ifeq", "ifne", "iflt", "ifle", "ifgt", "ifge", "ifnlt", "ifnle", "ifngt", "ifnge", "ifstricteq", "ifstrictne"}
ENDS = {"returnvalue", "returnvoid", "throw"}
WRITES = {"kill", "inclocal", "inclocal_i", "declocal", "declocal_i"}


@dataclass
class Opaque:
    registers: dict = field(default_factory=dict)   # register -> True or False
    taken: dict = field(default_factory=dict)       # index of an iftrue / iffalse -> does it jump


def register_of(ins, name):
    """the register a getlocal / setlocal (name) uses, or None"""
    if ins.name == name:
        return ins.operands[0][1]
    if ins.name is not None and ins.name.startswith(name + "_") and ins.name[len(name) + 1:].isdigit():
        return int(ins.name[len(name) + 1:])
    return None


def written_by(ins):
    r = register_of(ins, "setlocal")
    if r is not None:
        return [r]
    if ins.name in WRITES:
        return [ins.operands[0][1]]
    if ins.name == "hasnext2":
        return [ins.operands[0][1], ins.operands[1][1]]
    return []


def prologue(ins, targets_of, first_local):
    """the registers given true or false before the first pushscope, and the instructions that did it"""
    found, at, stack, k, steps = {}, set(), [], 0, 0
    while 0 <= k < len(ins) and steps < 64:
        steps += 1
        i = ins[k]
        r = register_of(i, "setlocal")
        if i.name in ("pushtrue", "pushfalse"):
            stack.append(i.name == "pushtrue")
        elif i.name == "swap" and len(stack) >= 2:
            stack[-1], stack[-2] = stack[-2], stack[-1]
        elif i.name == "dup" and stack:
            stack.append(stack[-1])
        elif i.name == "pop" and stack:
            stack.pop()
        elif r is not None and stack and r >= first_local and r not in found:
            found[r] = stack.pop()
            at.add(k)
        elif i.name == "jump":
            to = targets_of(k)
            if not to:
                break
            k = to[0]
            continue
        elif i.name not in QUIET:
            break
        k += 1
    return found, at


def flow(ins, shape, targets_of, handlers, known):
    """every reachable instruction with what is known of the stack before it (True, False or None an entry), or None when
    the code does not add up"""
    before = {0: ()}
    work = [0]

    def reach(k, stack):
        if k is None or not 0 <= k < len(ins):
            return False
        old = before.get(k)
        if old is None:
            before[k] = stack
        else:
            if len(old) != len(stack):
                return False
            new = tuple(a if a is b else None for a, b in zip(old, stack))
            if new == old:
                return True
            before[k] = new
        work.append(k)
        return True

    entered = set()
    while work:
        k = work.pop()
        i, stack = ins[k], list(before[k])
        for h, (first, last, target) in enumerate(handlers):
            if h not in entered and first <= k < last:
                entered.add(h)
                if not reach(target, (None,)):
                    return None
        name = i.name
        if name is None:
            return None
        r = register_of(i, "getlocal")
        targets = None
        if name in ("pushtrue", "pushfalse"):
            stack.append(name == "pushtrue")
        elif r is not None:
            stack.append(known.get(r))
        elif name in ("convertb", "coerce_b") and stack:
            pass
        elif name == "not" and stack:
            stack[-1] = None if stack[-1] is None else not stack[-1]
        elif name == "dup" and stack:
            stack.append(stack[-1])
        elif name == "swap" and len(stack) >= 2:
            stack[-1], stack[-2] = stack[-2], stack[-1]
        elif name in ("iftrue", "iffalse"):
            if not stack or not targets_of(k):
                return None
            v = stack.pop()
            targets = [targets_of(k)[0], k + 1]
            if v is not None:
                targets = targets[:1] if v == (name == "iftrue") else targets[1:]
        elif name in BRANCH2 or name == "lookupswitch" or name == "jump":
            pops = 2 if name in BRANCH2 else 1 if name == "lookupswitch" else 0
            if len(stack) < pops or not targets_of(k):
                return None
            del stack[len(stack) - pops:]
            targets = list(targets_of(k)) + ([k + 1] if name in BRANCH2 else [])
        else:
            pops, pushes = shape(i)
            if len(stack) < pops:
                return None
            del stack[len(stack) - pops:]
            stack += [None] * pushes
            if name in ENDS:
                continue
        for t in targets if targets is not None else [k + 1]:
            if not reach(t, tuple(stack)):
                return None
    return before


def find(ins, shape, targets_of, handlers, first_local, literals=False):
    """the registers and the branches of a scrambled method, or None. shape(ins): (pops, pushes); targets_of(k): the
    instruction indexes branch k can jump to (without the one after it), [] when one is no instruction; handlers: (first,
    last, target) indexes of the try ranges; first_local: the first register that is no parameter; literals: also the
    tests of a true or false pushed right there (Battle Panic: `pushtrue, iffalse` into the middle of a loop). A
    compiler writes `while (true)` that way, so body.py asks for these only when the flow has no other reading"""
    known, at = prologue(ins, targets_of, first_local)
    while known or literals:
        before = flow(ins, shape, targets_of, handlers, known)
        if before is None:
            return None
        again = {r for k in before if k not in at for r in written_by(ins[k])} & set(known)
        if again:  # a real variable of the method: read it as one
            for r in again:
                del known[r]
            continue
        taken = {}
        for k, stack in before.items():
            if ins[k].name in ("iftrue", "iffalse") and stack[-1] is not None:
                taken[k] = stack[-1] == (ins[k].name == "iftrue")
        return Opaque(known, taken) if taken else None
    return None
