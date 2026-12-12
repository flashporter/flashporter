#!/usr/bin/env python3
"""What a SWF is made of, for the AS2 / AVM1 line (audit/plans/AS2_PLAN.md):

    python tools/avm1/swf_survey.py <file.swf | folder> ...        a summary of each
    python tools/avm1/swf_survey.py --api <file.swf> ...           also the pushed strings

    python tools/avm1/swf_survey.py --vm <file.swf> ...            actions missing from the VM

A file with AVM1 action blocks and no DoABC is an AS2 movie; both means a mixed
one (an AS3 shell with an AS2 movie in it). The AVM1 actions are decoded
(tools/avm1/bytecode.py), not run: the plan needs which opcodes and which API
names a game really uses.
"""
import re
import sys
from collections import Counter
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

from bytecode import NAMES, walk  # noqa: E402
from swf import read  # noqa: E402


def vm_gaps(decoded):
    """Static dispatch inventory. A case label cannot prove runtime or API compatibility."""
    source = (Path(__file__).resolve().parents[2] / "as3/avm1.c").read_text(encoding="utf-8")
    # Read just the interpreter's switch. A push type with the same value is not an opcode.
    dispatch = source.split("static bool run_to(", 1)[1].split("bool Avm1_run(", 1)[0]
    dispatch = re.sub(r"/\*.*?\*/|//[^\n]*", "", dispatch, flags=re.S)
    cases = {int(value, 16) for value in re.findall(r"\bcase\s+(0[xX][\da-fA-F]+)\s*:", dispatch)}
    if not {0, 0x96, 0x1c}.issubset(cases):
        raise ValueError("cannot identify the opcode switch in as3/avm1.c")
    gaps = {}
    for place, actions in decoded.items():
        for a in walk(actions):
            if a.code not in cases:
                gaps.setdefault(a.code, []).append(place)
    return gaps


def survey(path, gaps=None):
    """-> (kind, blocks, ops, strings, errors)"""
    m = read(path)
    decoded, errors = m.decode()
    if gaps is not None:
        gaps.update(vm_gaps(decoded))
    errors = list(m.errors) + errors
    ops, strings = Counter(), Counter()
    trunc = 0
    for actions in decoded.values():
        for a in walk(actions):
            ops[a.code] += 1
            trunc += 1 if a.parsed.get("truncated") or a.parsed.get("pushIncomplete") else 0
            for kind, v in a.parsed.get("values", []):
                if kind == "str":
                    strings[v] += 1
            for s in a.parsed.get("strings", []):
                strings[s] += 1
    kind = ("AS2" if m.action_blocks and not m.has_abc else
            "AS3" if m.has_abc and not m.action_blocks else
            "mixed" if m.action_blocks else "no code")
    return kind, m.action_blocks, ops, strings, errors, trunc


def show(path, api=False, vm=False, strict_as2=False):
    gaps = {} if vm else None
    try:
        kind, blocks, ops, strings, errors, trunc = survey(path, gaps)
    except (OSError, ValueError) as e:
        print("%s: %s" % (path, e))
        return 1
    print("%-60s %-6s blocks %3d  AVM1 ops %6d  decode errors %d  truncated %d" %
          (path.name, kind, len(blocks), sum(ops.values()), len(errors), trunc))
    if ops:
        print("    top: " + ", ".join("%s %d" % (NAMES.get(k, "0x%02X" % k), n) for k, n in ops.most_common(10)))
    if vm and ops:
        print("    without a VM case: %d opcode(s), %d occurrences across %d blocks (static scan)" % (
            len(gaps), sum(map(len, gaps.values())), len({p for places in gaps.values() for p in places})))
        for k, places in sorted(gaps.items(), key=lambda item: (-len(item[1]), item[0])):
            print("    0x%02X %-16s %5d  first in %s" % (k, NAMES.get(k, "?"), len(places), places[0]))
    for where, why in errors[:8]:
        print("    ERROR %s: %s" % (where, why))
    if api and strings:
        print("    strings: " + ", ".join("%r %d" % (s, n) for s, n in strings.most_common(30)))
    if strict_as2 and (kind != "AS2" or trunc):
        print("    expected an AVM1-only SWF with complete action records", file=sys.stderr)
        return 1
    return 0 if not errors else 1


def main():
    args = sys.argv[1:]
    api = "--api" in args
    vm = "--vm" in args
    strict = "--strict-as2" in args
    args = [a for a in args if a not in ("--api", "--vm", "--strict-as2")]
    if not args:
        print(__doc__)
        return 2
    files = []
    for a in args:
        p = Path(a)
        files += sorted(p.rglob("*.swf")) if p.is_dir() else [p]
    bad = 0
    for f in files:
        bad += show(f, api, vm, strict)
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
