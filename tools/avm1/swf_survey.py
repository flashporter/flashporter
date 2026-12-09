#!/usr/bin/env python3
"""What a SWF is made of, for the AS2 / AVM1 line (audit/plans/AS2_PLAN.md):

    python tools/avm1/swf_survey.py <file.swf | folder> ...        a summary of each
    python tools/avm1/swf_survey.py --api <file.swf> ...           also the pushed strings

A file with AVM1 action blocks and no DoABC is an AS2 movie; both means a mixed
one (an AS3 shell with an AS2 movie in it). The AVM1 actions are decoded
(tools/avm1/bytecode.py), not run: the plan needs which opcodes and which API
names a game really uses.
"""
import sys
from collections import Counter
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

from bytecode import NAMES, walk  # noqa: E402
from swf import read  # noqa: E402


def survey(path):
    """-> (kind, blocks, ops, strings, errors)"""
    m = read(path)
    decoded, errors = m.decode()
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


def show(path, api=False):
    try:
        kind, blocks, ops, strings, errors, trunc = survey(path)
    except (OSError, ValueError) as e:
        print("%s: %s" % (path, e))
        return 1
    print("%-60s %-6s blocks %3d  AVM1 ops %6d  decode errors %d  truncated %d" %
          (path.name, kind, len(blocks), sum(ops.values()), len(errors), trunc))
    if ops:
        print("    top: " + ", ".join("%s %d" % (NAMES.get(k, "0x%02X" % k), n) for k, n in ops.most_common(10)))
    for where, why in errors[:8]:
        print("    ERROR %s: %s" % (where, why))
    if api and strings:
        print("    strings: " + ", ".join("%r %d" % (s, n) for s, n in strings.most_common(30)))
    return 0 if not errors else 1


def main():
    args = sys.argv[1:]
    api = "--api" in args
    args = [a for a in args if a != "--api"]
    if not args:
        print(__doc__)
        return 2
    files = []
    for a in args:
        p = Path(a)
        files += sorted(p.rglob("*.swf")) if p.is_dir() else [p]
    bad = 0
    for f in files:
        bad += show(f, api)
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
