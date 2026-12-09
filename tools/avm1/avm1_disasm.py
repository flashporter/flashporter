#!/usr/bin/env python3
"""Readable AVM1: the actions of a SWF (or a raw action block) as a tree.

    python tools/avm1/avm1_disasm.py <file.swf>
    python tools/avm1/avm1_disasm.py --raw <actions.bin>

The bodies of functions, try blocks and with blocks are shown indented.
"""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

from bytecode import decode_block  # noqa: E402
from swf import read  # noqa: E402


def detail(a):
    p = a.parsed
    out = ""
    if "values" in p:
        out = " " + ", ".join(repr(v) if k == "str" else "%s:%s" % (k, v) for k, v in p["values"])
    elif "strings" in p:
        out = " " + ", ".join(repr(s) for s in p["strings"][:8])
    elif "name" in p:
        names = [n if isinstance(n, str) else n[1] for n in p.get("params", [])]
        out = " %s(%s)" % (p["name"], ", ".join(names))
    elif "offset" in p:
        out = " -> %+d" % p["offset"]
    elif "frame" in p:
        out = " frame %s" % p["frame"]
    elif "register" in p:
        out = " r%d" % p["register"]
    if p.get("truncated"):
        out += " [truncated]"
    return out


def show(actions, ind=0):
    for a in actions:
        print("%s%-14s %4d..%-4d%s" % ("  " * ind, a.name, a.offset, a.end, detail(a)))
        for key in ("actions", "try", "catch", "finally"):
            sub = a.parsed.get(key)
            if isinstance(sub, list) and sub:
                print("%s%s:" % ("  " * (ind + 1), key))
                show(sub, ind + 2)


def main(argv):
    if len(argv) == 2 and argv[0] == "--raw":
        actions, errors = decode_block(Path(argv[1]).read_bytes())
        show(actions)
        for at, why in errors:
            print("ERROR +%d: %s" % (at, why))
        return 1 if errors else 0
    if len(argv) != 1:
        print(__doc__)
        return 2
    movie = read(argv[0])
    blocks, errors = movie.decode()
    for place, actions in blocks.items():
        print("== %s" % place)
        show(actions)
    for where, why in list(movie.errors) + errors:
        print("ERROR %s: %s" % (where, why))
    return 1 if errors else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
