"""Whole-body AVM1-to-C compiler (B2): compiles ActionScript 1/2 bodies into C."""
import math
import re
from collections import Counter
import sys
from pathlib import Path

from emit_base import E, any_binary, cstr

_TOOLS = Path(__file__).resolve().parents[1]
if str(_TOOLS / "avm1") not in sys.path:
    sys.path.insert(0, str(_TOOLS / "avm1"))
import bytecode

SUPPORTED_OPS = frozenset({
    0x00, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09,
    0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F, 0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x17, 0x18,
    0x1C, 0x1D, 0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2A, 0x2B, 0x2C,
    0x30, 0x31, 0x32, 0x33, 0x34, 0x35, 0x36, 0x37, 0x3A, 0x3B, 0x3C, 0x3D, 0x3E, 0x3F,
    0x40, 0x41, 0x42, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x49, 0x4A, 0x4B, 0x4C, 0x4D, 0x4E, 0x4F,
    0x50, 0x51, 0x52, 0x53, 0x54, 0x55,
    0x60, 0x61, 0x62, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69,
    0x81, 0x83, 0x87, 0x88, 0x8A, 0x8B, 0x8C, 0x8D, 0x8E, 0x8F, 0x94, 0x96, 0x99, 0x9A, 0x9B, 0x9D, 0x9E, 0x9F,
})
# what they take or leave is known only when they run: for..in's names, StartDrag's box, the interfaces of a class
STACK_OPS = frozenset({0x27, 0x2C, 0x46, 0x55})

DISALLOW_NO_LOCAL_BASE = frozenset({
    0x20, 0x3B, 0x3C, 0x41, 0x8B, 0x8F, 0x94, 0x9B, 0x9E,
})


def _allows_no_local_scope(cfg, is_v2, parsed):
    if not is_v2:
        return False
    flags = parsed["flags"]
    if not all(reg > 0 for reg, _ in parsed["params"]):
        return False
    if not ((flags & 0x08) != 0 and (flags & 0x04) == 0):
        return False
    for blk in cfg["blocks"]:
        for a in blk["actions"]:
            if a.code in DISALLOW_NO_LOCAL_BASE:
                return False
            if a.code == 0x8E:
                if (flags & 3) == 0 or (a.parsed.get("flags", 0) & 3) == 0:
                    return False
    return True


def _allows_no_arguments(cfg, is_v2, parsed):
    if is_v2:
        flags = parsed["flags"]
        if (flags & 0x04) != 0:
            return False
        if (flags & 0x08) != 0:
            return True
    for blk in cfg["blocks"]:
        acts = blk["actions"]
        pools = blk["act_pools"]
        for idx, a in enumerate(acts):
            if a.code in (0x8E, 0x9B, 0x8F, 0x94, 0x46, 0x9E):
                return False
            if a.code in (0x1C, 0x1D):
                if idx == 0 or acts[idx - 1].code != 0x96:
                    return False
                vals = acts[idx - 1].parsed.get("values") or ()
                if len(vals) != 1:
                    return False
                kind, val = vals[0]
                if kind == "const":
                    pool = pools[idx - 1]
                    if not isinstance(pool, list) or val >= len(pool) or pool[val] == "arguments":
                        return False
                elif kind == "str":
                    if val == "arguments":
                        return False
                else:
                    return False
    return True

SPECIAL_NAMES = frozenset({
    "this", "_global", "_level0", "_target", "_xmouse", "_ymouse",
    "_x", "_y", "_xscale", "_yscale", "_alpha", "_visible", "_rotation", "_width", "_height",
    "position",
})

# two operands -> one value, one operand -> one value (_bin_expr, _unary_expr)
BINARY_OPS = frozenset({
    0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F, 0x10, 0x11, 0x13, 0x21, 0x29, 0x2B, 0x3A, 0x3F, 0x47, 0x48, 0x49, 0x54,
    0x60, 0x61, 0x62, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68,
})
UNARY_OPS = frozenset({0x12, 0x14, 0x18, 0x30, 0x31, 0x32, 0x33, 0x36, 0x37, 0x44, 0x45, 0x4A, 0x4B, 0x50, 0x51})
MAX_FAST_DEPTH = 64
MAX_STATIC_CALL_ARGS = 16
MAX_STATIC_INIT_ARGS = 32
_MIXED = object()


def _is_plain_name(s):
    return (bool(s) and not s.startswith("_") and "." not in s and "/" not in s
            and not s.isdigit() and s not in SPECIAL_NAMES)


def _const_int_val(kind, val):
    if kind == "int":
        return val
    if kind in ("float", "double") and math.isfinite(val) and val == int(val) and -2147483648 <= val <= 2147483647:
        return int(val)
    return None


def _float_expr(val, abs_off, wide):
    if math.isfinite(val) and (val != 0.0 or not math.copysign(1.0, val) < 0.0):
        return "any_num(%s)" % repr(val)
    return "Avm1_pushNumber(avm1_source + %d, %s)" % (abs_off, "true" if wide else "false")


def _pop_delta_push_items(act, actions_by_off):
    """Return (pops, pushes, can_track_const, jump_targets) or None if dynamic."""
    c = act.code
    if c == 0x96:
        return (0, len(act.parsed.get("values", ())), ())
    if c in (0x00, 0x08, 0x09, 0x28, 0x88, 0x8A, 0x8F):
        return (0, 0, ())
    if c in (0x04, 0x05, 0x06, 0x07, 0x81, 0x83, 0x8C, 0x34):
        return (0, 1 if c == 0x34 else 0, ())
    if c == 0x8B:
        return (0, 0, ())
    if c == 0x99:
        t = act.end + act.parsed["offset"]
        return (0, 0, (t,))
    if c == 0x9D:
        t = act.end + act.parsed["offset"]
        return (1, 0, (act.end, t))
    if c in (0x3E, 0x17, 0x20, 0x25, 0x26, 0x3B, 0x41, 0x8D, 0x9E, 0x9F, 0x2A, 0x94):
        if c == 0x3B or c == 0x44:
            return (1, 1, ())
        return (1, 0, ())
    if c == 0x87:
        return (1, 1, ())
    if c == 0x4C:
        return (1, 2, ())
    if c == 0x4D:
        return (2, 2, ())
    if c in UNARY_OPS:
        return (1, 1, ())
    if c in (0x1C,):
        return (1, 1, ())
    if c in (0x1D, 0x3C, 0x69):
        return (2, 0, ())
    if c == 0x4E or c in BINARY_OPS:
        return (2, 1, ())
    if c == 0x22:
        return (2, 1, ())
    if c == 0x9A:
        return (2, 0, ())
    if c in (0x15, 0x23, 0x24, 0x35, 0x4F):
        return (3, 1 if c in (0x15, 0x35) else 0, ())
    if c in (0x9B, 0x8E):
        has_name = bool(act.parsed.get("name"))
        return (0, 0 if has_name else 1, ())
    if c in STACK_OPS:
        return None
    return "DYNAMIC"


TRY_PARTS = ("try", "catch", "finally")


def _try_parts(a):
    """a Try's parts that hold something: [(name, place in the body, length, actions)]"""
    at = a.offset + 3 + len(a.data)
    sizes = [int.from_bytes(a.data[i:i + 2], "little") for i in (1, 3, 5)]
    return [(name, at + sum(sizes[:k]), sizes[k], a.parsed[name]) for k, name in enumerate(TRY_PARTS) if sizes[k] > 0]


def _leaps(a):
    """where the branches out of a Try's parts go (break and continue), as places in the body that holds the Try"""
    out = set()
    for _, at, length, actions in _try_parts(a):
        for b in actions:
            if b.code in (0x99, 0x9D) and "offset" in b.parsed:
                to = [b.end + b.parsed["offset"]]
            elif b.code == 0x8F and "try" in b.parsed:
                to = _leaps(b)
            else:
                continue
            out.update(at + t for t in to if not 0 <= t <= length)
    return sorted(out)


def _analyze_cfg(actions, body_len, init_pool):
    """Build CFG, verify bytecode validity, and compute ConstantPool dataflow."""
    by_off = {a.offset: a for a in actions}
    starts = set(by_off)
    if actions and any(
        "truncated" in a.parsed or "pushIncomplete" in a.parsed or a.code not in SUPPORTED_OPS or (a.code == 0x8F and "try" not in a.parsed)
        for a in actions
    ):
        return None
    # Verify all jump targets land on a decoded action start or >= body_len / < 0 (exit)
    leaders = {0} if actions else set()
    for a in actions:
        if a.code in (0x99, 0x9D):
            t = a.end + a.parsed["offset"]
            if 0 <= t < body_len:
                if t not in starts:
                    return None
                leaders.add(t)
            if a.code == 0x9D and a.end < body_len:
                if a.end not in starts:
                    return None
                leaders.add(a.end)
        elif a.code == 0x8F:
            for t in _leaps(a):
                if 0 <= t < body_len:
                    if t not in starts:
                        return None
                    leaders.add(t)
    # Build linear basic blocks
    sorted_offs = [a.offset for a in actions]
    idx_map = {off: i for i, off in enumerate(sorted_offs)}
    blocks = []
    block_by_off = {}
    i = 0
    while i < len(actions):
        b_off = actions[i].offset
        b_acts = []
        while i < len(actions):
            a = actions[i]
            if b_acts and a.offset in leaders:
                break
            b_acts.append(a)
            i += 1
            if a.code in (0x00, 0x3E, 0x2A, 0x99, 0x9D) or (a.code == 0x8F and _leaps(a)):
                break
        last = b_acts[-1]
        succs = []
        if last.code == 0x99:
            t = last.end + last.parsed["offset"]
            if 0 <= t < body_len:
                succs.append(t)
        elif last.code == 0x9D:
            t = last.end + last.parsed["offset"]
            if 0 <= t < body_len:
                succs.append(t)
            if last.end < body_len:
                succs.append(last.end)
        elif last.code not in (0x00, 0x3E, 0x2A):
            if last.end < body_len:
                if last.end not in starts:
                    return None
                succs.append(last.end)
            if last.code == 0x8F:
                succs += [t for t in _leaps(last) if 0 <= t < body_len and t not in succs]
        # A final If can jump back and still exit on its false edge.
        falls_out = last.end == body_len and last.code not in (0x00, 0x3E, 0x2A, 0x99)
        blk = {"offset": b_off, "actions": b_acts, "succs": succs, "is_back_target": False,
               "falls_out": falls_out}
        block_by_off[b_off] = blk
        blocks.append(blk)
    # Check all succs exist and mark back-edge targets
    for b in blocks:
        for s in b["succs"]:
            if s not in block_by_off:
                return None
            if s <= b["offset"]:
                block_by_off[s]["is_back_target"] = True
    # ConstantPool forward dataflow
    if blocks:
        in_pool = {0: init_pool}
        work = [0]
        while work:
            boff = work.pop()
            cur = in_pool[boff]
            blk = block_by_off[boff]
            pools_per_act = []
            for a in blk["actions"]:
                pools_per_act.append(cur)
                if a.code == 0x88:
                    cur = tuple(a.parsed["strings"])
            blk["act_pools"] = pools_per_act
            blk["out_pool"] = cur
            for s in blk["succs"]:
                if s not in in_pool:
                    in_pool[s] = cur
                    work.append(s)
                elif in_pool[s] != cur and in_pool[s] is not _MIXED:
                    in_pool[s] = _MIXED
                    work.append(s)
        blocks = [b for b in blocks if b["offset"] in in_pool]
    else:
        in_pool = {}
    return {"blocks": blocks, "block_by_off": block_by_off, "in_pool": in_pool, "idx_map": idx_map}


def _simulate_fast_mode(cfg, body_len):
    """Try assigning fixed static stack depths across the CFG. Return (max_depth, depths) or None."""
    blocks = cfg["blocks"]
    if not blocks:
        return (0, {0: 0})
    bmap = cfg["block_by_off"]
    in_depth = {0: 0}
    max_depth = 0
    work = [0]
    while work:
        boff = work.pop()
        blk = bmap[boff]
        sp = in_depth[boff]
        # Track constant integer stack items within this linear block to resolve argc
        consts = [None] * sp
        for a in blk["actions"]:
            c = a.code
            if c == 0x96:
                for kind, val in a.parsed["values"]:
                    sp += 1
                    consts.append(_const_int_val(kind, val))
                    if sp > max_depth:
                        max_depth = sp
                    if sp > MAX_FAST_DEPTH:
                        return None
            elif c == 0x3E:
                # Return pops 1 if present (or returns undef at depth 0)
                sp = max(0, sp - 1)
                consts = consts[:sp]
            elif c in STACK_OPS:
                return None
            elif c in (0x3D, 0x52, 0x40, 0x53, 0x42, 0x43):
                # Variable pop count determined by top (after name/obj if applicable)
                if c in (0x3D, 0x40, 0x52, 0x53):
                    need_hdr = 3 if c in (0x52, 0x53) else 2
                    if sp < need_hdr:
                        return None
                    argc_val = consts[sp - need_hdr]
                    if not isinstance(argc_val, int) or argc_val < 0 or argc_val > MAX_STATIC_CALL_ARGS:
                        return None
                    total_pop = need_hdr + argc_val
                else:
                    if sp < 1:
                        return None
                    cnt = consts[sp - 1]
                    if not isinstance(cnt, int) or cnt < 0 or cnt > MAX_STATIC_INIT_ARGS:
                        return None
                    total_pop = 1 + (2 * cnt if c == 0x43 else cnt)
                if sp < total_pop:
                    return None
                sp -= total_pop
                consts = consts[:sp]
                sp += 1
                consts.append(None)
                if sp > max_depth:
                    max_depth = sp
            else:
                info = _pop_delta_push_items(a, None)
                assert info not in (None, "DYNAMIC"), f"unhandled op 0x{c:02X}"
                pops, pushes, _ = info
                if c == 0x4C:
                    if sp < 1:
                        return None
                    top_c = consts[-1] if consts else None
                    sp += 1
                    consts.append(top_c)
                elif c == 0x4D:
                    if sp < 2:
                        return None
                    c1 = consts.pop()
                    c0 = consts.pop()
                    sp -= 2
                    sp += 2
                    consts.extend([c1, c0])
                elif c in BINARY_OPS:
                    sp -= 2
                    consts = consts[:sp]
                    sp += 1
                    consts.append(None)
                else:
                    if sp < pops:
                        return None
                    sp -= pops
                    consts = consts[:sp]
                    sp += pushes
                    consts.extend([None] * pushes)
                if sp > max_depth:
                    max_depth = sp
                if sp > MAX_FAST_DEPTH:
                    return None
        for s in blk["succs"]:
            if s not in in_depth:
                in_depth[s] = sp
                work.append(s)
            elif in_depth[s] != sp:
                return None
    return (max_depth, in_depth)


def _header(code):
    """the operands of a call on top of its arguments (with the count itself), else None"""
    return {0x3D: 2, 0x40: 2, 0x52: 3, 0x53: 3, 0x42: 1, 0x43: 1}.get(code)


def _plan_runs(actions):
    """A block cut into runs whose stack use is known: [(fixed, first, behind the last, operands taken from before it, deepest, left at
    its end)].
    fixed False: one action alone that goes through the stack (for..in's names, a call whose number of arguments is worked out)."""
    runs = []
    i = 0
    while i < len(actions):
        first, known, under, deepest = i, [], 0, 0

        def take(n):
            nonlocal under
            if len(known) < n:
                under += n - len(known)
                known[:0] = [None] * (n - len(known))
            got = known[len(known) - n:]
            del known[len(known) - n:]
            return got

        while i < len(actions):
            a = actions[i]
            c = a.code
            header = _header(c)
            if c in STACK_OPS or len(known) + len(a.parsed.get("values", ())) >= MAX_FAST_DEPTH:
                break
            if header is not None:
                count = known[-header] if len(known) >= header else None
                if not isinstance(count, int) or not 0 <= count <= (MAX_STATIC_INIT_ARGS if c in (0x42, 0x43) else MAX_STATIC_CALL_ARGS):
                    break
                take(header + count * (2 if c == 0x43 else 1))
                known.append(None)
            elif c == 0x96:
                known.extend(_const_int_val(kind, val) for kind, val in a.parsed["values"])
            elif c == 0x3E:
                take(1)
            elif c == 0x4C:
                top = take(1)[0]
                known.extend([top, top])
            elif c == 0x4D:
                known.extend(reversed(take(2)))
            elif c == 0x87:
                known.append(take(1)[0])
            else:
                pops, pushes, _ = _pop_delta_push_items(a, None)
                take(pops)
                known.extend([None] * pushes)
            # (what is taken later from before the run lies under everything: counted in at the end)
            deepest = max(deepest, len(known) - under)
            i += 1
        if i > first:
            runs.append((True, first, i, under, deepest + under, len(known)))
        if i < len(actions) and (i == first or actions[i].code in STACK_OPS or _header(actions[i].code) is not None):
            runs.append((False, i, i + 1, 0, 0, 0))
            i += 1
    return runs


def _why_interpreted(info):
    """why a body is not compiled, for the report"""
    if info["errs"]:
        return "cannot be read"
    other = {bytecode.name(a.code) for a in info["actions"] if a.code not in SUPPORTED_OPS}
    if other:
        return ", ".join(sorted(other))
    if info["cfg"] is None:
        return "a jump into an action"
    return info.get("why", "takes operands that it did not push")


def _check_dynamic_entry_ok(cfg):
    """False: a piece of code that takes operands it did not push (test_native_calls_and_branch). Counted as the C takes them: the
    older count forgot what lay under an array or an object that is made, and such bodies were interpreted (2027-01-01)."""
    if not cfg["blocks"]:
        return True
    actions = cfg["blocks"][0]["actions"]
    runs = _plan_runs(actions)
    fixed, _, _, under, _, left = runs[0]
    if not fixed or under > 0:
        return False
    return len(runs) == 1 or left >= (_header(actions[runs[1][1]].code) or 1)


def _push_offset(act):
    """Exact byte offset in parent stream of each Push item payload? Unused except non-finite floats."""
    # Walk payload bytes inside Push (0x96) to record item payload offsets for f32/f64
    p = 0
    data = act.data
    offs = []
    hdr = act.offset + 3
    while p < len(data):
        kind = data[p]
        p += 1
        offs.append(hdr + p)
        if kind == 0:
            nul = data.find(0, p)
            if nul < 0:
                break
            p = nul + 1
        elif kind == 1 or kind == 7:
            p += 4
        elif kind == 4 or kind == 5 or kind == 8:
            p += 1
        elif kind == 6:
            p += 8
        elif kind == 9:
            p += 2
    return offs


def _const_str(tok):
    return tok[1] if tok is not None and tok[0] == "str" else None


def _const_int(tok):
    return tok[1] if tok is not None and tok[0] == "int" else None


class _Emitter:
    def __init__(self, body_idx, abs_off, body_len, actions, cfg, is_fast, max_depth, in_depths,
                 child_map, func_defs, shard_decls, pool_counter, hint_counter, split=False, part=False):
        self.body_idx = body_idx
        self.part = part  # of a Try: a branch out of it goes on in the body around it
        self.tries = 0
        self.split = split
        self.abs_off = abs_off
        self.body_len = body_len
        self.actions = actions
        self.cfg = cfg
        self.is_fast = is_fast
        self.max_depth = max_depth
        self.in_depths = in_depths
        self.child_map = child_map
        self.func_defs = func_defs
        self.shard_decls = shard_decls
        self.pool_counter = pool_counter
        self.hint_counter = hint_counter
        self.lines = []
        self.decls = []
        self.tmp_id = 0
        self.pool_id = 0
        self.used_exit_ret = False
        self.used_exit_fall = False
        self.used_regs = False
        self.checked_reg = -1
        self.max_reg = -1
        self.step_acc = 0

    def _to_stack(self, sp_ref):
        """the end of a run in a body without a fixed depth: what it leaves goes to the machine's stack"""
        for k, d in enumerate(sp_ref[2]):
            self.lines.append("Avm1_push(vm, %s);" % (d if d is not None else "s%d" % k))
        sp_ref[:] = [0, [], []]

    def _hint(self):
        idx = self.hint_counter[0]
        self.hint_counter[0] += 1
        return "&avm1_hints[%d]" % idx

    def _reg_check(self, reg):
        # The register count of a body is fixed while it runs (nested calls save and restore it):
        # one check of the highest register at the body's entry stands for the check every block
        # made at each register access (section 8 of the AVM1 plan: per-block checks and code size).
        self.used_regs = True
        if reg > self.max_reg:
            self.max_reg = reg

    def _flush_steps(self, guard=False):
        if self.step_acc > 0:
            self.lines.append("vm->steps += %d;" % self.step_acc)
            self.lines.append("vm->compiledSteps += %d;" % self.step_acc)
            self.step_acc = 0
        if guard:
            self.lines.append("if (vm->steps > AVM1_MAX_STEPS) {")
            self.lines.append("\treturn false;")
            self.lines.append("}")

    def _push_fast(self, expr, sp_ref, const_tok=None, pure=False):
        slot = sp_ref[0]
        if pure:
            sp_ref[2].append(expr)
        else:
            self.lines.append("s%d = %s;" % (slot, expr))
            sp_ref[2].append(None)
        sp_ref[1].append(const_tok)
        sp_ref[0] = slot + 1

    def _pop_fast_expr(self, sp_ref):
        sp_ref[0] -= 1
        slot = sp_ref[0]
        tok = sp_ref[1].pop()
        deferred = sp_ref[2].pop()
        return (deferred if deferred is not None else "s%d" % slot, tok)

    def _leave_block(self, sp_ref):
        if self.is_fast:
            self._flush_deferred(sp_ref)
        else:
            self._to_stack(sp_ref)

    def _flush_deferred(self, sp_ref):
        for k, d in enumerate(sp_ref[2]):
            if d is not None:
                self.lines.append("s%d = %s;" % (k, d))
                sp_ref[2][k] = None

    def _emit_push_value(self, kind, val, abs_item_off, pool):
        if kind == "str":
            return ("any_str(%s)" % cstr(val), ("str", val), True)
        if kind == "float":
            e = _float_expr(val, abs_item_off, False)
            iv = _const_int_val(kind, val)
            return (e, ("int", iv) if iv is not None else None, e.startswith("any_num("))
        if kind == "double":
            e = _float_expr(val, abs_item_off, True)
            iv = _const_int_val(kind, val)
            return (e, ("int", iv) if iv is not None else None, e.startswith("any_num("))
        if kind == "null":
            return ("ANY_NULL", None, True)
        if kind == "undefined":
            return ("ANY_UNDEF", None, True)
        if kind == "bool":
            return ("any_bool(%s)" % ("true" if val else "false"), None, True)
        if kind == "int":
            return ("any_num(%d)" % val, ("int", val), True)
        if kind == "register":
            self._reg_check(val)
            return ("regs[%d]" % val, None, False)
        if kind == "constant":
            if pool is not _MIXED and pool is not None and 0 <= val < len(pool):
                s = pool[val]
                return ("any_str(%s)" % cstr(s), ("str", s), True)
            return ("Avm1_constant(vm, %d)" % val, None, False)
        raise ValueError(kind)

    def _var_get_expr(self, name_expr, name_tok):
        s = _const_str(name_tok)
        if s == "this":
            return "vm->thisArg"
        if s == "_global":
            return "any_obj(vm->global)"
        if s is not None:
            if _is_plain_name(s):
                return "Avm1_getVarPlain(vm, %s, %s)" % (cstr(s), self._hint())
            return "Avm1_getVarName(vm, %s)" % cstr(s)
        return "Avm1_loadVariable(vm, %s)" % name_expr

    def _var_set_stmt(self, name_expr, name_tok, val_expr):
        s = _const_str(name_tok)
        if s is not None:
            if _is_plain_name(s):
                return "Avm1_setVarPlain(vm, %s, %s, %s);" % (cstr(s), val_expr, self._hint())
            return "Avm1_setVarName(vm, %s, %s);" % (cstr(s), val_expr)
        return "Avm1_storeVariable(vm, %s, %s);" % (name_expr, val_expr)

    def _mem_get_expr(self, obj_expr, key_expr, key_tok):
        s = _const_str(key_tok)
        if s is not None:
            if _is_plain_name(s):
                return "Avm1_getMemberPlain(%s, %s, %s)" % (obj_expr, cstr(s), self._hint())
            return "Avm1_getMemberName(%s, %s)" % (obj_expr, cstr(s))
        return "Avm1_loadMember(%s, %s)" % (obj_expr, key_expr)

    def _mem_set_stmt(self, obj_expr, key_expr, key_tok, val_expr):
        s = _const_str(key_tok)
        if s is not None:
            if _is_plain_name(s):
                return "Avm1_setMemberPlain(%s, %s, %s, %s);" % (obj_expr, cstr(s), val_expr, self._hint())
            return "Avm1_setMemberName(%s, %s, %s);" % (obj_expr, cstr(s), val_expr)
        return "Avm1_storeMember(%s, %s, %s);" % (obj_expr, key_expr, val_expr)

    def _bin_expr(self, code, a_expr, b_expr):
        bin_map = {
            0x0A: ("+", None), 0x47: ("+", None),
            0x0B: ("-", "any_num"), 0x0C: ("*", "any_num"), 0x0D: ("/", "any_num"),
            0x49: ("==", "any_bool"), 0x66: ("===", "any_bool"),
            0x0E: ("==num", "any_bool"), 0x0F: ("<", "any_bool"),
        }
        if code in bin_map:
            op, wrap = bin_map[code]
            expr = any_binary(op, a_expr, b_expr).c
            return "%s(%s)" % (wrap, expr) if wrap else expr
        if code == 0x3F:
            return "any_num(fmod(any_to_num(%s), any_to_num(%s)))" % (a_expr, b_expr)
        if code == 0x48:
            return "Avm1_less(%s, %s)" % (a_expr, b_expr)
        if code == 0x67:  # (a > b is b < a: two texts are compared as texts)
            return "Avm1_less(%s, %s)" % (b_expr, a_expr)
        if code == 0x10:
            return "any_bool(any_to_bool(%s) && any_to_bool(%s))" % (a_expr, b_expr)
        if code == 0x11:
            return "any_bool(any_to_bool(%s) || any_to_bool(%s))" % (a_expr, b_expr)
        if code == 0x13:
            return "any_bool(strcmp(any_String(%s), any_String(%s)) == 0)" % (a_expr, b_expr)
        if code == 0x21:
            return "any_str(AS3_CAT(any_String(%s), any_String(%s)))" % (a_expr, b_expr)
        if code == 0x29:
            return "any_bool(as3_str_compare(any_String(%s), any_String(%s)) < 0)" % (a_expr, b_expr)
        if code == 0x68:
            return "any_bool(as3_str_compare(any_String(%s), any_String(%s)) > 0)" % (a_expr, b_expr)
        if code in (0x60, 0x61, 0x62, 0x63, 0x64, 0x65):
            return "Avm1_bitOp(%d, %s, %s)" % (code, a_expr, b_expr)
        if code == 0x54:
            return "Avm1_instanceOf(%s, %s)" % (a_expr, b_expr)
        if code == 0x2B:
            return "Avm1_castTo(%s, %s)" % (a_expr, b_expr)
        if code == 0x3A:
            return "Avm1_deleteMember(%s, %s)" % (a_expr, b_expr)
        raise ValueError(code)

    def _unary_expr(self, code, a_expr):
        if code == 0x12:
            return "any_bool(!any_to_bool(%s))" % a_expr
        if code == 0x4A:
            return "any_num(any_to_num(%s))" % a_expr
        if code == 0x4B:
            return "any_str(any_String(%s))" % a_expr
        if code == 0x50:
            return "any_num(any_to_num(%s) + 1)" % a_expr
        if code == 0x51:
            return "any_num(any_to_num(%s) - 1)" % a_expr
        if code == 0x18:
            return "any_num(AS3_INT(any_to_num(%s)))" % a_expr
        if code in (0x32, 0x36):
            return "Avm1_codeOf(any_String(%s))" % a_expr
        if code == 0x45:
            return "Avm1_targetPath(%s)" % a_expr
        if code in (0x14, 0x31):
            return "any_num(as3_strlen(any_String(%s)))" % a_expr
        if code in (0x33, 0x37):
            return "any_str(as3_fromCharCode(AS3_INT(any_to_num(%s)) & 65535))" % a_expr
        if code == 0x30:
            return "Avm1_random(%s)" % a_expr
        if code == 0x44:
            return "Avm1_typeOf(%s)" % a_expr
        raise ValueError(code)

    def _emit_const_pool(self, a):
        strings = a.parsed["strings"]
        cname = "cp_%d" % self.pool_id
        self.pool_id += 1
        arr = ", ".join(cstr(s) for s in strings) if strings else "NULL"
        self.decls.append("static const char *const %s[] = {%s};" % (cname, arr))
        gid = self.pool_counter[0]
        self.pool_counter[0] += 1
        self.lines.append("Avm1_setConstPool(vm, %du, %s, %d);" % (gid, cname, len(strings)))

    def _emit_define_func(self, a):
        child_off = self.abs_off + a.offset + 3 + len(a.data)
        child_len = a.end - (a.offset + 3 + len(a.data))
        c_idx = self.child_map.get((child_off, child_len))
        is_v2 = (a.code == 0x8E)
        fn_name = a.parsed["name"]
        params = a.parsed["params"] if is_v2 else [(0, p) for p in a.parsed["params"]]
        reg_count = a.parsed["registerCount"] if is_v2 else -1
        flags = a.parsed["flags"] if is_v2 else 0
        fidx = len(self.func_defs)
        pname = "NULL"
        if params:
            pname = "avm1_fp_%d_%d" % (self.body_idx, fidx)
            rows = ", ".join("{%s, %d}" % (cstr(pn), reg) for reg, pn in params)
            self.shard_decls.append("static const Avm1Param %s[] = {%s};" % (pname, rows))
        dname = "avm1_fd_%d_%d" % (self.body_idx, fidx)
        body_ref = "&avm1_bodies[%d]" % c_idx if c_idx is not None else "NULL"
        self.func_defs.append((dname, child_off, child_len, fn_name, pname, len(params), reg_count, flags, body_ref))
        if fn_name:
            self.lines.append("Avm1_defineFunc(vm, &%s);" % dname)
            return None
        return "Avm1_defineFunc(vm, &%s)" % dname

    def _emit_with(self, a):
        """ActionWith: run its body (compiled as a body of its own) in the object's scope, else skip it."""
        body_off = self.abs_off + a.offset + 3 + len(a.data)
        body_len = a.end - (a.offset + 3 + len(a.data))
        c_idx = self.child_map.get((body_off, body_len))
        if c_idx is None:
            raise ValueError("With body is not a compiled body")
        self.shard_decls.append("%sbool avm1_b_%d(Avm1 *vm, Any *targetClip, As3Dict *baseScope, bool *returned);"
                                % ("" if self.split else "static ", c_idx))
        return c_idx

    def _emit_try(self, a):
        """ActionTry: its parts are compiled bodies, avm1.c Avm1_try runs them; then a branch that left one of them goes on here"""
        parts = []
        found = {name: self.child_map[(self.abs_off + at, length)] for name, at, length, _ in _try_parts(a)}
        for name in TRY_PARTS:
            parts.append("avm1_b_%d" % found[name] if name in found else "NULL")
            if name in found:
                self.shard_decls.append("%sbool avm1_b_%d(Avm1 *vm, Any *targetClip, As3Dict *baseScope, bool *returned);"
                                        % ("" if self.split else "static ", found[name]))
        var = a.parsed["catchVar"]
        register = var if isinstance(var, int) else -1
        if register >= 0:
            self._reg_check(register)
        dname = "avm1_td_%d_%d" % (self.body_idx, self.tries)
        self.tries += 1
        self.shard_decls.append("static const Avm1TryDef %s = {%s, %d, %s, {%s}, {0, 0, 0}, {0, 0, 0}};" % (
            dname, "true" if a.parsed["flags"] & 1 else "false", register, "NULL" if register >= 0 else cstr(var), ", ".join(parts)))
        self.lines += ["{ bool _tr = false;", "  if (!Avm1_try(vm, &%s, targetClip, &_tr)) { return false; }" % dname,
                       "  if (_tr) { *returned = true; return true; } }"]
        self._gone_check()
        leaps = _leaps(a)
        for t in leaps:
            if 0 <= t < self.body_len:
                self.lines += ["if (vm->leap == %du) {" % (self.abs_off + t + 1), "\tvm->leap = 0;", "\tgoto L_%d;" % t, "}"]
        if any(not 0 <= t < self.body_len for t in leaps):
            self.lines += ["if (vm->leap != 0) {", "\t*returned = false;", "\treturn true;", "}"]

    def _leave_body(self, t, tab):
        """a branch to a place outside the body"""
        if self.part and t != self.body_len:
            self.lines.append("%svm->leap = %du;" % (tab, self.abs_off + t + 1))

    def _with_lines(self, c_idx, obj_expr):
        return [
            "{ Any _w = %s;" % obj_expr,
            "  if (_w.tag != ANY_T_NULL && _w.tag != ANY_T_UNDEF) {",
            "    As3Dict *_ws = Avm1_withEnter(vm, _w);",
            "    bool _wr = false;",
            "    if (!avm1_b_%d(vm, targetClip, vm->scope, &_wr)) { Avm1_withLeave(vm, _ws); return false; }" % c_idx,
            "    Avm1_withLeave(vm, _ws);",
            "    if (_wr) { *returned = true; return true; }",
            "  } }",
        ]

    def _emit_block_head(self, blk):
        b_off = blk["offset"]
        self.checked_reg = -1
        self.lines.append("L_%d:;" % b_off)
        if blk["is_back_target"]:
            self.lines.append("if (vm->steps > AVM1_MAX_STEPS) {")
            self.lines.append("\treturn false;")
            self.lines.append("}")

    def _emit_fast_block(self, blk):
        self._emit_block_head(blk)
        self._emit_run(blk["actions"], blk["act_pools"], self.in_depths[blk["offset"]], blk["falls_out"])

    def _emit_run(self, actions, pools, sp, falls_out):
        """actions one after the other, their operands in the C variables s0, s1...; sp: how many of them hold something at the start"""
        sp_ref = [sp, [None] * sp, [None] * sp]
        ai = 0
        while ai < len(actions):
            a = actions[ai]
            pool = pools[ai]
            c = a.code
            if c == 0x12 and ai + 1 < len(actions) and actions[ai + 1].code == 0x9D:
                nxt = actions[ai + 1]
                cond_expr, _ = self._pop_fast_expr(sp_ref)
                t = nxt.end + nxt.parsed["offset"]
                self.step_acc += 2
                self._flush_steps()
                self._leave_block(sp_ref)
                self.lines.append("if (!any_to_bool(%s)) {" % cond_expr)
                if 0 <= t < self.body_len:
                    self.lines.append("\tgoto L_%d;" % t)
                else:
                    self._leave_body(t, "\t")
                    for k in range(sp_ref[0]):
                        self.lines.append("\tAvm1_push(vm, s%d);" % k)
                    self.lines.append("\tgoto L_exit_fall;")
                    self.used_exit_fall = True
                self.lines.append("}")
                ai += 2
                continue
            ai += 1
            self.step_acc += 1
            if c == 0x96:
                ioffs = _push_offset(a)
                for (kind, val), roff in zip(a.parsed["values"], ioffs):
                    expr, ctok, pure = self._emit_push_value(kind, val, self.abs_off + roff, pool)
                    self._push_fast(expr, sp_ref, ctok, pure=pure)
            elif c == 0x00:
                self._flush_steps()
                for k in range(sp_ref[0]):
                    v = sp_ref[2][k] if sp_ref[2][k] is not None else ("s%d" % k)
                    self.lines.append("Avm1_push(vm, %s);" % v)
                self.lines.append("*returned = true;")
                self.lines.append("return true;")
            elif c == 0x3E:
                val_expr = self._pop_fast_expr(sp_ref)[0] if sp_ref[0] > 0 else "ANY_UNDEF"
                self._flush_steps()
                self.lines.append("AS3_STORE_WB_ANY(vm->returnValue, %s);" % val_expr)
                self.lines.append("*returned = true;")
                self.lines.append("return true;")
            elif c == 0x2A:
                val_expr = self._pop_fast_expr(sp_ref)[0]
                self._flush_steps()
                self.lines.append("as3_throw(%s);" % val_expr)
                self.lines.append("return true;")
            elif c == 0x17:
                self._pop_fast_expr(sp_ref)
            elif c == 0x4C:
                top_tok = sp_ref[1][-1]
                top_def = sp_ref[2][-1]
                if top_def is not None:
                    self._push_fast(top_def, sp_ref, top_tok, pure=True)
                else:
                    self._push_fast("s%d" % (sp_ref[0] - 1), sp_ref, top_tok, pure=False)
            elif c == 0x4D:
                d0, d1 = sp_ref[2][-2], sp_ref[2][-1]
                t0, t1 = sp_ref[1][-2], sp_ref[1][-1]
                if d0 is not None and d1 is not None:
                    sp_ref[2][-2], sp_ref[2][-1] = d1, d0
                else:
                    s0, s1 = sp_ref[0] - 2, sp_ref[0] - 1
                    if d0 is not None:
                        self.lines.append("s%d = %s;" % (s0, d0))
                        sp_ref[2][-2] = None
                    if d1 is not None:
                        self.lines.append("s%d = %s;" % (s1, d1))
                        sp_ref[2][-1] = None
                    self.lines.append("{ Any _sw = s%d; s%d = s%d; s%d = _sw; }" % (s0, s0, s1, s1))
                sp_ref[1][-2], sp_ref[1][-1] = t1, t0
            elif c == 0x87:
                reg = a.parsed["register"]
                top_v = sp_ref[2][-1] if sp_ref[2][-1] is not None else ("s%d" % (sp_ref[0] - 1))
                self._reg_check(reg)
                self.lines.append("AS3_STORE_WB_ANY(regs[%d], %s);" % (reg, top_v))
            elif c == 0x88:
                self._emit_const_pool(a)
            elif c == 0x1C:
                n_expr, n_tok = self._pop_fast_expr(sp_ref)
                self._push_fast(self._var_get_expr(n_expr, n_tok), sp_ref)
            elif c == 0x1D:
                v_expr, _ = self._pop_fast_expr(sp_ref)
                n_expr, n_tok = self._pop_fast_expr(sp_ref)
                self.lines.append(self._var_set_stmt(n_expr, n_tok, v_expr))
            elif c == 0x4E:
                k_expr, k_tok = self._pop_fast_expr(sp_ref)
                o_expr, _ = self._pop_fast_expr(sp_ref)
                self._push_fast(self._mem_get_expr(o_expr, k_expr, k_tok), sp_ref)
            elif c == 0x4F:
                v_expr, _ = self._pop_fast_expr(sp_ref)
                k_expr, k_tok = self._pop_fast_expr(sp_ref)
                o_expr, _ = self._pop_fast_expr(sp_ref)
                self.lines.append(self._mem_set_stmt(o_expr, k_expr, k_tok, v_expr))
            elif c == 0x22:
                i_expr, _ = self._pop_fast_expr(sp_ref)
                t_expr, _ = self._pop_fast_expr(sp_ref)
                self._push_fast("Avm1_loadProperty(vm, *targetClip, %s, %s)" % (t_expr, i_expr), sp_ref)
            elif c == 0x23:
                v_expr, _ = self._pop_fast_expr(sp_ref)
                i_expr, _ = self._pop_fast_expr(sp_ref)
                t_expr, _ = self._pop_fast_expr(sp_ref)
                self.lines.append("Avm1_storeProperty(vm, *targetClip, %s, %s, %s);" % (t_expr, i_expr, v_expr))
            elif c in BINARY_OPS:
                b_expr, _ = self._pop_fast_expr(sp_ref)
                a_expr, _ = self._pop_fast_expr(sp_ref)
                self._push_fast(self._bin_expr(c, a_expr, b_expr), sp_ref)
            elif c in UNARY_OPS:
                a_expr, _ = self._pop_fast_expr(sp_ref)
                self._push_fast(self._unary_expr(c, a_expr), sp_ref)
            elif c in (0x15, 0x35):
                cnt, _ = self._pop_fast_expr(sp_ref)
                idx, _ = self._pop_fast_expr(sp_ref)
                s_e, _ = self._pop_fast_expr(sp_ref)
                self._push_fast("Avm1_extract(%s, %s, %s)"
                                % (s_e, idx, cnt), sp_ref)
            elif c == 0x34:
                self._push_fast("any_num(as3_getTimerPolled(vm->steps))", sp_ref)
            elif c == 0x3B:
                n_expr, n_tok = self._pop_fast_expr(sp_ref)
                ns = _const_str(n_tok)
                arg = cstr(ns) if ns is not None else "Avm1_nameOf(%s)" % n_expr
                self._push_fast("Avm1_delete2(vm, %s)" % arg, sp_ref)
            elif c == 0x3C:
                v_expr, _ = self._pop_fast_expr(sp_ref)
                n_expr, n_tok = self._pop_fast_expr(sp_ref)
                ns = _const_str(n_tok)
                arg = cstr(ns) if ns is not None else "Avm1_nameOf(%s)" % n_expr
                self.lines.append("Avm1_defineLocal(vm, %s, %s);" % (arg, v_expr))
            elif c == 0x41:
                n_expr, n_tok = self._pop_fast_expr(sp_ref)
                ns = _const_str(n_tok)
                arg = cstr(ns) if ns is not None else "Avm1_nameOf(%s)" % n_expr
                self.lines.append("Avm1_defineLocal2(vm, %s);" % arg)
            elif c in (0x3D, 0x52, 0x40, 0x53):
                n_expr, n_tok = self._pop_fast_expr(sp_ref)
                obj_expr = self._pop_fast_expr(sp_ref)[0] if c in (0x52, 0x53) else None
                _, cnt_tok = self._pop_fast_expr(sp_ref)
                argc = _const_int(cnt_tok)
                arg_exprs = [self._pop_fast_expr(sp_ref)[0] for _ in range(argc)]
                self._flush_steps(guard=True)
                self._flush_deferred(sp_ref)
                ns = _const_str(n_tok)
                n_arg = cstr(ns) if ns is not None else "Avm1_nameOf(%s)" % n_expr
                res_slot = sp_ref[0]
                if argc > 0:
                    aname = "ca_%d" % self.tmp_id
                    self.tmp_id += 1
                    self.lines.append("Any %s[%d] = {%s};" % (aname, argc, ", ".join(arg_exprs)))
                    aptr = aname
                else:
                    aptr = "NULL"
                if c == 0x3D:
                    call = "Avm1_callFunctionArgs(vm, %s, %d, %s, &s%d)" % (n_arg, argc, aptr, res_slot)
                elif c == 0x52:
                    if ns is not None and _is_plain_name(ns):
                        call = "Avm1_callMethodPlain(vm, %s, %s, %d, %s, &s%d, %s)" % (
                            obj_expr, cstr(ns), argc, aptr, res_slot, self._hint())
                    else:
                        call = "Avm1_callMethodArgs(vm, %s, %s, %d, %s, &s%d)" % (obj_expr, n_arg, argc, aptr, res_slot)
                elif c == 0x40:
                    call = "Avm1_newObjectArgs(vm, %s, %d, %s, &s%d)" % (n_arg, argc, aptr, res_slot)
                else:
                    call = "Avm1_newMethodArgs(vm, %s, %s, %d, %s, &s%d)" % (obj_expr, n_expr, argc, aptr, res_slot)
                self.lines.append("if (!%s) {" % call)
                self.lines.append("\treturn false;")
                self.lines.append("}")
                if c in (0x3D, 0x52):
                    self._gone_check()
                sp_ref[1].append(None)
                sp_ref[2].append(None)
                sp_ref[0] = res_slot + 1
            elif c == 0x42:
                _, cnt_tok = self._pop_fast_expr(sp_ref)
                n = _const_int(cnt_tok)
                items = [self._pop_fast_expr(sp_ref)[0] for _ in range(n)]
                if n > 0:
                    aname = "ia_%d" % self.tmp_id
                    self.tmp_id += 1
                    self.lines.append("Any %s[%d] = {%s};" % (aname, n, ", ".join(items)))
                    self._push_fast("Avm1_initArray(%d, %s)" % (n, aname), sp_ref)
                else:
                    self._push_fast("Avm1_initArray(0, NULL)", sp_ref)
            elif c == 0x43:
                _, cnt_tok = self._pop_fast_expr(sp_ref)
                n = _const_int(cnt_tok)
                pairs = []
                for _ in range(n):
                    pairs.append(self._pop_fast_expr(sp_ref)[0])  # value
                    pairs.append(self._pop_fast_expr(sp_ref)[0])  # key
                if n > 0:
                    aname = "io_%d" % self.tmp_id
                    self.tmp_id += 1
                    self.lines.append("Any %s[%d] = {%s};" % (aname, 2 * n, ", ".join(pairs)))
                    self._push_fast("Avm1_initObject(vm, %d, %s)" % (n, aname), sp_ref)
                else:
                    self._push_fast("Avm1_initObject(vm, 0, NULL)", sp_ref)
            elif c in (0x9B, 0x8E):
                self._flush_steps()
                push_e = self._emit_define_func(a)
                if push_e is not None:
                    self._push_fast(push_e, sp_ref)
            elif c == 0x8F:
                self._flush_steps(guard=True)
                if _leaps(a):
                    self._leave_block(sp_ref)
                else:
                    self._flush_deferred(sp_ref)
                self._emit_try(a)
            elif c == 0x94:
                obj_expr, _ = self._pop_fast_expr(sp_ref)
                self._flush_steps(guard=True)
                self.lines.extend(self._with_lines(self._emit_with(a), obj_expr))
            elif c in (0x04, 0x05):
                self._flush_steps(guard=True)
                self._flush_deferred(sp_ref)
                self.lines.append("Avm1_stepFrame(vm, *targetClip, %d);" % (1 if c == 0x04 else -1))
                self._gone_check()
            elif c == 0x09:
                self.lines.append("Avm1_stopSounds(vm);")
            elif c in (0x08, 0x8A):
                pass  # (ToggleQuality, WaitForFrame: one quality here, and every frame is loaded)
            elif c == 0x8D:
                self._pop_fast_expr(sp_ref)
            elif c == 0x28:
                self.lines.append("Avm1_stopDrag(*targetClip);")
            elif c == 0x24:
                d_expr, _ = self._pop_fast_expr(sp_ref)
                n_expr, _ = self._pop_fast_expr(sp_ref)
                s_expr, _ = self._pop_fast_expr(sp_ref)
                self.lines.append("Avm1_cloneSprite(vm, *targetClip, %s, %s, %s);" % (s_expr, n_expr, d_expr))
            elif c == 0x69:
                super_expr, _ = self._pop_fast_expr(sp_ref)
                sub_expr, _ = self._pop_fast_expr(sp_ref)
                self.lines.append("Avm1_extends(vm, %s, %s);" % (sub_expr, super_expr))
            elif c == 0x9E:
                f_expr, _ = self._pop_fast_expr(sp_ref)
                self._flush_steps(guard=True)
                self._flush_deferred(sp_ref)
                self.lines.append("Avm1_callFrame(vm, *targetClip, %s);" % f_expr)
                self._gone_check()
            elif c in (0x06, 0x07):
                self.lines.append("Avm1_setPlaying(*targetClip, %s);" % ("true" if c == 0x06 else "false"))
            elif c == 0x81:
                self._flush_steps(guard=True)
                self._flush_deferred(sp_ref)
                self.lines.append("Avm1_gotoFrame(vm, *targetClip, %d, false);" % (1 + a.parsed["frame"]))
                self._gone_check()
            elif c == 0x8C:
                self._flush_steps(guard=True)
                self._flush_deferred(sp_ref)
                self.lines.append("Avm1_gotoLabel(vm, *targetClip, %s);" % cstr(a.parsed["label"]))
                self._gone_check()
            elif c == 0x9F:
                arg_expr, _ = self._pop_fast_expr(sp_ref)
                self._flush_steps(guard=True)
                self._flush_deferred(sp_ref)
                play = "true" if a.parsed["setPlaying"] else "false"
                bias = a.parsed["frame"] or 0
                self.lines.append("Avm1_gotoFrame2(vm, *targetClip, %s, %s, %d);" % (arg_expr, play, bias))
                self._gone_check()
            elif c == 0x8B:
                self.lines.append("Avm1_setTarget(vm, targetClip, baseScope, any_str(%s));" % cstr(a.parsed["target"]))
            elif c == 0x20:
                t_expr, _ = self._pop_fast_expr(sp_ref)
                self.lines.append("Avm1_setTarget(vm, targetClip, baseScope, %s);" % t_expr)
            elif c == 0x25:
                t_expr, _ = self._pop_fast_expr(sp_ref)
                self.lines.append("Avm1_removeSprite(vm, *targetClip, %s);" % t_expr)
            elif c == 0x26:
                # (any_String): the function, not avm1c.py's SWF 6 macro. Flash traces undefined as "undefined"
                # in every version (Ruffle activation.rs action_trace).
                v_expr, _ = self._pop_fast_expr(sp_ref)
                self.lines.append("as3_trace((any_String)(%s));" % v_expr)
            elif c == 0x83:
                self.lines.append("Avm1_getURL(vm, %s, %s);" % (cstr(a.parsed["url"]), cstr(a.parsed["target"])))
            elif c == 0x9A:
                t_expr, _ = self._pop_fast_expr(sp_ref)
                u_expr, _ = self._pop_fast_expr(sp_ref)
                self.lines.append("Avm1_getURL2(vm, %s, %s, %d);" % (u_expr, t_expr, a.parsed.get("flags", 0)))
            elif c == 0x99:
                t = a.end + a.parsed["offset"]
                self._flush_steps()
                self._leave_block(sp_ref)
                if 0 <= t < self.body_len:
                    self.lines.append("goto L_%d;" % t)
                else:
                    self._leave_body(t, "")
                    for k in range(sp_ref[0]):
                        self.lines.append("Avm1_push(vm, s%d);" % k)
                    self.lines.append("goto L_exit_fall;")
                    self.used_exit_fall = True
            elif c == 0x9D:
                cond_expr, _ = self._pop_fast_expr(sp_ref)
                t = a.end + a.parsed["offset"]
                self._flush_steps()
                self._leave_block(sp_ref)
                self.lines.append("if (any_to_bool(%s)) {" % cond_expr)
                if 0 <= t < self.body_len:
                    self.lines.append("\tgoto L_%d;" % t)
                else:
                    self._leave_body(t, "\t")
                    for k in range(sp_ref[0]):
                        self.lines.append("\tAvm1_push(vm, s%d);" % k)
                    self.lines.append("\tgoto L_exit_fall;")
                    self.used_exit_fall = True
                self.lines.append("}")
            else:
                raise ValueError("Unsupported opcode 0x%02X" % c)
        # Normal block fallthrough: materialize any deferred slots before next label or exit
        if falls_out:
            self._flush_steps()
            self._flush_deferred(sp_ref)
            for k in range(sp_ref[0]):
                self.lines.append("Avm1_push(vm, s%d);" % k)
            self.lines.append("*returned = false;")
            self.lines.append("return true;")
        elif not self.is_fast:
            self._flush_steps()
            if actions[-1].code not in (0x00, 0x3E, 0x2A):
                self._to_stack(sp_ref)
        elif self.step_acc > 0 or any(sp_ref[2]):
            self._flush_steps()
            self._flush_deferred(sp_ref)

    def _emit_stack_action(self, a, pool):
        """an action whose operands cannot be counted before it runs: they go through the machine's own stack"""
        c = a.code
        self.step_acc += 1
        if c == 0x55:
            self.lines.append("Avm1_enumerate2(vm, Avm1_takeOperand(vm));")
        elif c == 0x46:
            self.lines.append("Avm1_enumerate2(vm, Avm1_loadVariable(vm, Avm1_takeOperand(vm)));")
        elif c == 0x27:
            self.lines.append("Avm1_startDrag(vm, *targetClip);")
        elif c == 0x2C:
            self.lines.append("Avm1_implements(vm);")
        elif c == 0x3D:
            self._flush_steps(guard=True)
            self.lines.append("if (!Avm1_callFunction(vm)) {")
            self.lines.append("\treturn false;")
            self.lines.append("}")
            self._gone_check()
        elif c == 0x52:
            self._flush_steps(guard=True)
            self.lines.append("if (!Avm1_callMethod(vm)) {")
            self.lines.append("\treturn false;")
            self.lines.append("}")
            self._gone_check()
        elif c in (0x40, 0x53):
            self._flush_steps(guard=True)
            recv = "Avm1_takeOperand(vm)" if c == 0x53 else "ANY_UNDEF"
            call = ("Avm1_newMethodArgs(vm, _r, _m, _n, _a, &_o)" if c == 0x53
                    else "Avm1_newObjectArgs(vm, Avm1_nameOf(_m), _n, _a, &_o)")
            self.lines.append("{ Any _m = Avm1_takeOperand(vm), _r = %s; int _n = (int)any_to_num(Avm1_takeOperand(vm)); "
                              "if (_n < 0 || (uint32_t)_n > vm->stack->length - vm->stackBase) { return false; } "
                              "Any _sm[8], *_a = _n > 8 ? as3_alloc(sizeof(Any) * (size_t)_n) : _n ? _sm : NULL; "
                              "for (int _i = 0; _i < _n; _i++) { _a[_i] = Avm1_takeOperand(vm); } "
                              "Any _o; if (!%s) { return false; } Avm1_push(vm, _o); }" % (recv, call))
        elif c in (0x42, 0x43):
            self.lines.append("{ int _n = (int)any_to_num(Avm1_takeOperand(vm)); int _want = %d * _n; "
                              "if (_n < 0 || (uint32_t)_want > vm->stack->length - vm->stackBase) { return false; } "
                              "Any _sm[16], *_a = _want > 16 ? as3_alloc(sizeof(Any) * (size_t)_want) : _want ? _sm : NULL; "
                              "for (int _i = 0; _i < _want; _i++) { _a[_i] = Avm1_takeOperand(vm); } "
                              "Avm1_push(vm, %s); }"
                              % (2 if c == 0x43 else 1, "Avm1_initObject(vm, _n, _a)" if c == 0x43 else "Avm1_initArray(_n, _a)"))
        elif c == 0x96:
            for (kind, val), roff in zip(a.parsed["values"], _push_offset(a)):
                expr, _, _ = self._emit_push_value(kind, val, self.abs_off + roff, pool)
                self.lines.append("Avm1_push(vm, %s);" % expr)
        else:
            raise ValueError("Unsupported opcode 0x%02X" % c)

    def _emit_mixed_block(self, blk):
        """A block of a body whose stack has no fixed depth where blocks meet (for..in gives as many names as there are). Inside
        a block the depth is known: what a run of actions takes from before it is taken first, what it leaves is pushed at its end,
        and between them it is the C of a fixed body. Every operand went through the stack before: half of a frame of Monster
        Evolution's battle, whose hit tests are for..in loops (Azahar, 2027-01-01)."""
        self._emit_block_head(blk)
        runs = _plan_runs(blk["actions"])
        for fixed, i, j, under, _, _ in runs:
            if not fixed:
                self._emit_stack_action(blk["actions"][i], blk["act_pools"][i])
                continue
            for k in reversed(range(under)):
                self.lines.append("s%d = Avm1_takeOperand(vm);" % k)
            self._emit_run(blk["actions"][i:j], blk["act_pools"][i:j], under, blk["falls_out"] and j == len(blk["actions"]))
        if not runs[-1][0]:
            self._flush_steps()
            if blk["falls_out"]:
                self.lines.append("*returned = false;")
                self.lines.append("return true;")

    def _gone_check(self):
        """After a call, a goto or a removal: once the running block's clip is removed, Flash runs none of
        the block's remaining actions (Avm1_blockGone; a function body never matches)."""
        self.used_gone = True
        self.lines.append("if (vm->removals != rm0 && Avm1_blockGone(vm)) {")
        self.lines.append("\t*returned = false;")
        self.lines.append("\treturn true;")
        self.lines.append("}")

    def emit(self, fn_name, storage):
        if not self.cfg["blocks"]:
            return ["%s bool %s(Avm1 *vm, Any *targetClip, As3Dict *baseScope, bool *returned)" % (storage, fn_name),
                    "{", "\t(void)vm; (void)targetClip; (void)baseScope;", "\t*returned = false;", "\treturn true;", "}"]
        for blk in self.cfg["blocks"]:
            if self.is_fast:
                self._emit_fast_block(blk)
            else:
                self._emit_mixed_block(blk)
        used_labels = set()
        for line in self.lines:
            m = re.match(r"^\t*goto L_(\d+);$", line)
            if m:
                used_labels.add(m.group(1))
        kept_lines = []
        for line in self.lines:
            m = re.match(r"^L_(\d+):;$", line)
            if m and m.group(1) not in used_labels:
                continue
            kept_lines.append(line)
        out = ["%s bool %s(Avm1 *vm, Any *targetClip, As3Dict *baseScope, bool *returned)" % (storage, fn_name), "{",
               "\t(void)vm; (void)targetClip; (void)baseScope;"]
        if self.used_regs:
            out.append("\tAny *const regs = vm->registers;")
            out.append("\tconst int rc = vm->registerCount;")
            if self.max_reg >= 0:
                out.append("\tif ((unsigned)%d >= (unsigned)rc) {" % self.max_reg)
                out.append("\t\treturn false;")
                out.append("\t}")
        if self.max_depth > 0:
            body_text = "\n".join(kept_lines)
            used_slots = {int(s) for s in re.findall(r'(?:^|[^\w"])s(\d+)\b', body_text)}
            slots = ", ".join("s%d = ANY_UNDEF" % k for k in range(self.max_depth) if k in used_slots)
            if slots:
                out.append("\tAny %s;" % slots)
        if getattr(self, "used_gone", False):
            out.append("\tconst uint32_t rm0 = vm->removals;")
        for d in self.decls:
            out.append("\t" + d)
        for line in kept_lines:
            out.append("\t" + line)
        if self.used_exit_fall:
            out.append("L_exit_fall:;")
            out.append("\t*returned = false;")
            out.append("\treturn true;")
        out.append("}")
        return out


def _collect_bodies(unique, stream):
    """Discover all blocks and nested function bodies with exact offsets and parent pools."""
    discovered = []
    block_off = 0
    for u in unique:
        discovered.append((block_off, len(u), None, None))  # top-level block
        block_off += len(u)
    all_bodies = {}  # (abs_off, length) -> dict
    parts = set()  # of a Try
    queue = list(discovered)
    while queue:
        abs_off, blen, init_pool, fn_meta = queue.pop(0)
        key = (abs_off, blen)
        if key in all_bodies:
            # Merge incoming initial pool if seen multiple ways
            if all_bodies[key]["init_pool"] != init_pool:
                all_bodies[key]["init_pool"] = _MIXED
            continue
        sub = stream[abs_off:abs_off + blen]
        acts, errs = bytecode.decode_block(sub)
        cfg = None if errs else _analyze_cfg(acts, blen, init_pool)
        # Walk AST actions (even if outer body has CFG issues) to find nested functions
        # with their best known pool
        act_pools = {}
        if cfg is not None:
            for blk in cfg["blocks"]:
                for a, p in zip(blk["actions"], blk["act_pools"]):
                    act_pools[a.offset] = p
        for a in acts:
            if a.code in (0x9B, 0x8E) and "truncated" not in a.parsed:
                c_off = abs_off + a.offset + 3 + len(a.data)
                c_len = a.end - (a.offset + 3 + len(a.data))
                p_pool = act_pools.get(a.offset, _MIXED)
                if p_pool is _MIXED:
                    p_pool = None
                all_meta = (a.code == 0x8E, a.parsed)
                queue.append((c_off, c_len, p_pool, all_meta))
            elif a.code == 0x94 and "truncated" not in a.parsed:
                # ActionWith: its body is a block of its own, compiled as a body called from the With
                c_off = abs_off + a.offset + 3 + len(a.data)
                c_len = a.end - (a.offset + 3 + len(a.data))
                if c_len > 0:
                    p_pool = act_pools.get(a.offset, _MIXED)
                    if p_pool is _MIXED:
                        p_pool = None
                    queue.append((c_off, c_len, p_pool, None))
            elif a.code == 0x8F and "try" in a.parsed:
                p_pool = act_pools.get(a.offset, _MIXED)
                for _, at, length, _ in _try_parts(a):
                    parts.add((abs_off + at, length))
                    queue.append((abs_off + at, length, None if p_pool is _MIXED else p_pool, None))
        no_local_scope = False
        no_arguments = False
        if cfg is not None and fn_meta is not None:
            is_v2, parsed = fn_meta
            no_local_scope = _allows_no_local_scope(cfg, is_v2, parsed)
            no_arguments = _allows_no_arguments(cfg, is_v2, parsed)
        all_bodies[key] = {
            "offset": abs_off,
            "length": blen,
            "actions": acts,
            "cfg": cfg,
            "init_pool": init_pool,
            "no_local_scope": no_local_scope,
            "no_arguments": no_arguments,
            "errs": bool(errs),
        }
    for key, b in all_bodies.items():
        b["part"] = key in parts
    return sorted(all_bodies.values(), key=lambda b: (b["offset"], b["length"]))


def compile_whole_bodies(unique, stream, array, seq_compiler, split=0):
    """Compile all eligible whole AVM1 bodies to C; fall back to sequences for the rest."""
    bodies = _collect_bodies(unique, stream)
    compiled = []
    fast_cnt = 0
    dyn_cnt = 0
    fallback = []
    for info in bodies:
        cfg = info["cfg"]
        if cfg is None or info["errs"]:
            fallback.append(info)
            continue
        fast_sim = _simulate_fast_mode(cfg, info["length"])
        if fast_sim is not None:
            info["mode"] = "fast"
            info["max_depth"], info["in_depths"] = fast_sim
            fast_cnt += 1
            compiled.append(info)
        elif _check_dynamic_entry_ok(cfg):
            info["mode"] = "mixed"
            info["max_depth"] = max(run[4] for blk in cfg["blocks"] for run in _plan_runs(blk["actions"]))
            info["in_depths"] = {}
            dyn_cnt += 1
            compiled.append(info)
        else:
            fallback.append(info)

    # a With and a Try run their bodies through compiled bodies: keep only those whose own are compiled too
    changed = True
    while changed:
        changed = False
        compiled_keys = {(b["offset"], b["length"]) for b in compiled}
        keep = []
        for b in compiled:
            ok = True
            for a in b["actions"]:
                if a.code == 0x94 and "truncated" not in a.parsed:
                    w_off = b["offset"] + a.offset + 3 + len(a.data)
                    w_len = a.end - (a.offset + 3 + len(a.data))
                    if w_len > 0 and (w_off, w_len) not in compiled_keys:
                        ok = False
                        break
                elif a.code == 0x8F and any((b["offset"] + at, length) not in compiled_keys for _, at, length, _ in _try_parts(a)):
                    ok = False
                    break
            if ok:
                keep.append(b)
            else:
                b["why"] = "a With or a Try whose body is not compiled"
                fallback.append(b)
                changed = True
        compiled = keep
    body_idx_map = {(b["offset"], b["length"]): i for i, b in enumerate(compiled)}
    body_funcs = []  # list of (idx, fn_name, shard_decls, func_defs, lines)
    pool_counter = [0]
    hint_counter = [0]
    for i, b in enumerate(compiled):
        shard_decls = []
        func_defs = []
        em = _Emitter(i, b["offset"], b["length"], b["actions"], b["cfg"], b["mode"] == "fast",
                      b["max_depth"], b["in_depths"], body_idx_map, func_defs, shard_decls, pool_counter, hint_counter,
                      split=split > 0, part=b["part"])
        fn_name = "avm1_b_%d" % i
        fn_lines = em.emit(fn_name, "" if split > 0 else "static")
        body_funcs.append((i, fn_name, shard_decls, func_defs, fn_lines))

    spans = [(b["offset"], stream[b["offset"]:b["offset"] + b["length"]]) for b in fallback]
    seq_lines, num_seqs, covered = seq_compiler(spans, len(stream), array)

    # Assemble main file & optional split shards
    out = array("avm1_source", stream)
    if split > 0 and compiled:
        out = [line.replace("static const unsigned char avm1_source[]", "const unsigned char avm1_source[]", 1)
               if "avm1_source[]" in line else line for line in out]
    out += seq_lines

    shards = []
    hint_count = hint_counter[0]
    if compiled:
        if split > 0:
            if hint_count > 0:
                out.append("uint32_t avm1_hints[%d];" % hint_count)
            out.append("extern const Avm1Body avm1_bodies[%d];" % len(compiled))
            for _i, fn_name, _sd, _fd, _fl in body_funcs:
                out.append("bool %s(Avm1 *vm, Any *targetClip, As3Dict *baseScope, bool *returned);" % fn_name)
        else:
            if hint_count > 0:
                out.append("static uint32_t avm1_hints[%d];" % hint_count)
            out.append("static const Avm1Body avm1_bodies[%d];" % len(compiled))

    def format_func_defs(func_defs):
        lines = []
        for dname, coff, clen, fname, pname, pcnt, rcnt, flags, bref in func_defs:
            lines.append("static const Avm1FuncDef %s = {%d, %d, %s, %s, %d, %d, %d, %s};" % (
                dname, coff, clen, cstr(fname), pname, pcnt, rcnt, flags, bref))
        return lines

    if split > 0 and compiled:
        for start in range(0, len(body_funcs), split):
            chunk = body_funcs[start:start + split]
            s_lines = [
                "#include \"avm1.h\"",
                "#include <math.h>",
                "#include <string.h>",
                "",
                "extern const unsigned char avm1_source[];",
                "extern const Avm1Body avm1_bodies[];",
            ]
            if hint_count > 0:
                s_lines.append("extern uint32_t avm1_hints[];")
            for _i, _fn, sd, fd, fl in chunk:
                s_lines += sd + format_func_defs(fd) + fl
            shards.append(("_b%d.c" % (start // split), s_lines))
    else:
        for _i, _fn, sd, fd, fl in body_funcs:
            out += sd + format_func_defs(fd) + fl

    if compiled:
        prefix = "" if split > 0 else "static "
        rows = ",\n\t".join("{%d, %d, %s, %d}" % (
            b["offset"], b["length"], "avm1_b_%d" % i,
            (1 if b["no_local_scope"] else 0) | (2 if b["no_arguments"] else 0))
            for i, b in enumerate(compiled))
        out.append("%sconst Avm1Body avm1_bodies[%d] = {\n\t%s\n};" % (prefix, len(compiled), rows))

    sites_expr = "avm1_sites" if num_seqs > 0 else "NULL"
    seqs_expr = "avm1_sequences" if num_seqs > 0 else "NULL"
    bodies_expr = "avm1_bodies" if compiled else "NULL"
    hints_expr = "avm1_hints" if hint_count > 0 else "NULL"
    out.append("const Avm1Program avm1_program = {avm1_source, %s, %s, %d, %s, %d, %s, %d};" % (
        sites_expr, seqs_expr, len(stream), bodies_expr, len(compiled), hints_expr, hint_count))
    print("AS2C: %d AOT bodies (%d of a fixed depth, %d with the stack between their blocks), %d fallback, %d sequences (%d covered)" % (
        len(compiled), fast_cnt, dyn_cnt, len(fallback), num_seqs, covered))
    for why, n in Counter(map(_why_interpreted, fallback)).most_common():
        print("AS2C: %d interpreted: %s" % (n, why))
    return (out, shards)
