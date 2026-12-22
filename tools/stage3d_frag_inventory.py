#!/usr/bin/env python3
"""Aggregate the Stage3D fragment bytecode inventory written by the PC reference player.

Set FLASHPORTER_STAGE3D_INVENTORY to a file path and run a host build; stage3d_render.c appends
one F line per unique fragment program (hash, instruction count, feature flags, opcode numbers),
D lines with the decoded operands, and an E line.

Usage:
    python tools/stage3d_frag_inventory.py stage3d_frag.txt [more.txt ...]
    python tools/stage3d_frag_inventory.py --disasm <hash-prefix> stage3d_frag.txt [more.txt ...]
"""
import sys
from collections import Counter, defaultdict

OPCODES = {
    0: "mov", 1: "add", 2: "sub", 3: "mul", 4: "div", 5: "rcp", 6: "min", 7: "max",
    8: "frc", 9: "sqt", 10: "rsq", 11: "pow", 12: "log", 13: "exp", 14: "nrm",
    15: "sin", 16: "cos", 17: "crs", 18: "dp3", 19: "dp4", 20: "abs", 21: "neg",
    22: "sat", 23: "m33", 24: "m44", 25: "m34", 26: "ddx", 27: "ddy", 28: "ife",
    29: "ine", 30: "ifg", 31: "ifl", 32: "els", 33: "eif", 39: "kil", 40: "tex",
    41: "sge", 42: "slt", 43: "sgn", 44: "seq", 45: "sne",
}
TEX = 40
KIL = 39
REGS = {0: "va", 1: "fc", 2: "ft", 3: "oc", 4: "v", 5: "fs"}
SWZ = ["x", "y", "z", "w"]


def swz_text(mask, n=4):
    if mask == 0xFF:
        return ""
    out = ""
    for i in range(n):
        c = (mask >> (2 * i)) & 3
        out += SWZ[c]
    return "." + out


def dst_text(regtype, idx, mask):
    t = REGS.get(regtype, "r%d" % regtype)
    s = "%s%d" % (t, idx)
    if mask and mask != 0xF:
        s += "." + "".join(SWZ[i] for i in range(4) if mask & (1 << i))
    return s


def src_text(regtype, idx, swz):
    t = REGS.get(regtype, "r%d" % regtype)
    return "%s%d%s" % (t, idx, swz_text(swz))


def load(paths):
    programs = {}
    disasm = defaultdict(list)
    per_file = defaultdict(set)
    for path in paths:
        with open(path, encoding="utf-8", errors="replace") as f:
            for line in f:
                if line.startswith("F "):
                    parts = line.split()
                    if len(parts) < 7:
                        continue
                    h = parts[1]
                    n = int(parts[2])
                    tex_mask = int(parts[3])
                    has_kil = parts[4] == "1"
                    has_deriv = parts[5] == "1"
                    ops = [int(x) for x in parts[6:6 + n]]
                    if len(ops) < n:
                        continue
                    programs[h] = {"hash": h, "ops": ops, "texMask": tex_mask,
                                   "kil": has_kil, "deriv": has_deriv}
                    per_file[path].add(h)
                elif line.startswith("D "):
                    parts = line.split()
                    if len(parts) >= 13:
                        disasm[parts[1]].append([int(x) for x in parts[2:]])
    return programs, disasm, per_file


def main(argv=None):
    argv = argv if argv is not None else sys.argv[1:]
    disasm_hash = None
    if "--disasm" in argv:
        i = argv.index("--disasm")
        disasm_hash = argv[i + 1]
        argv = argv[:i] + argv[i + 2:]
    if not argv:
        print(__doc__)
        return 2
    programs, disasm, per_file = load(argv)
    if not programs:
        print("no fragment programs found")
        return 1
    if disasm_hash:
        for h in sorted(programs):
            if not h.startswith(disasm_hash):
                continue
            p = programs[h]
            print("program %s (%d instructions, texMask=0x%x, kil=%s, deriv=%s)" %
                  (h, len(p["ops"]), p["texMask"], p["kil"], p["deriv"]))
            for row in disasm.get(h, []):
                idx, op, dt, di, dm, s0t, s0i, s0s, s1t, s1i, s1s, sf = row
                name = OPCODES.get(op, "op%d" % op)
                dst = dst_text(dt, di, dm) if dt >= 0 else ""
                a = src_text(s0t, s0i, s0s) if s0t >= 0 else ""
                b = src_text(s1t, s1i, s1s) if s1t >= 0 else ""
                if name == "tex":
                    print("  %2d: tex %s, %s, %s <flags=0x%x>" % (idx, dst, a, b, sf))
                elif a and b:
                    print("  %2d: %-4s %s, %s, %s" % (idx, name, dst, a, b))
                elif b:
                    print("  %2d: %-4s %s, %s" % (idx, name, dst, b))
                elif a:
                    print("  %2d: %-4s %s, %s" % (idx, name, dst, a))
                else:
                    print("  %2d: %-4s %s" % (idx, name, dst))
            print()
        return 0

    by_hash = programs
    op_counts = Counter()
    for p in by_hash.values():
        for op in p["ops"]:
            op_counts[OPCODES.get(op, "op%d" % op)] += 1
    print("unique fragment programs: %d" % len(by_hash))
    for path in argv:
        print("  %-40s %d" % (path, len(per_file[path])))
    print("\nopcodes (by instruction count):")
    for name, n in op_counts.most_common():
        print("  %-8s %d" % (name, n))
    by_tex = Counter()
    by_len = Counter()
    features = Counter()
    patterns = Counter()
    for p in by_hash.values():
        tex = sum(1 for o in p["ops"] if o == TEX)
        by_tex[tex] += 1
        by_len[len(p["ops"])] += 1
        names = [OPCODES.get(o, "op%d" % o) for o in p["ops"]]
        if p["kil"]:
            features["kil"] += 1
        if p["deriv"]:
            features["ddx/ddy"] += 1
        for op in ("pow", "log", "exp", "dp3", "dp4", "nrm", "sat", "crs", "sin", "cos", "rcp", "sqt", "rsq"):
            if op in names:
                features[op] += 1
        patterns[tuple(sorted(set(names)))] += 1
    print("\nprograms by TEX count:", dict(sorted(by_tex.items())))
    print("programs by instruction count:", dict(sorted(by_len.items())))
    print("feature presence:", ", ".join("%s=%d" % kv for kv in sorted(features.items())))
    print("\ntop opcode-set patterns (instruction kinds present):")
    for pat, n in patterns.most_common(15):
        print("  %2d  %s" % (n, " ".join(pat)))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
