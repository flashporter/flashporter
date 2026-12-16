#!/usr/bin/env python3
"""What a failed build said, sorted into a few known kinds, each with where to look first.

    python tools/build_log.py build.log         a saved compiler/linker log (gcc, devkitARM ld, MSVC cl/link)
    python tools/build_log.py - < build.log     the same from standard input
    (--json: the same as JSON)

port.py build and port.py host call hints() when a compile or link fails and print the hints under the
compiler's own lines. A hint is where to look first, not a fix that was checked: the compiler's lines stay
the evidence, and only the next build shows whether a change helped.

Kinds: missing header, undefined symbol, a symbol defined twice, `if`/`else` without braces (rule 5),
implicit declaration, missing library, program too large for its memory region. Lines of no known kind
are not listed; the first 40 findings are kept.

Adapted from the build log classification of PocketPort Anything (pocketport/build_diagnostics.py: line
rules with a subsystem and a next action, bounded input, "correction not verified"),
https://github.com/Alexispher/pocketport-anything, MIT License, Copyright (c) 2026 Hcvll. The rules and
hints here are FlashPorter's own; no code of it is copied verbatim.
"""
import argparse
import json
import re
import sys
from pathlib import Path

MAX_BYTES = 8 * 1024 * 1024
MAX_FINDINGS = 40

# (kind, pattern, hint); the first rule that matches a line names it. {0} is the pattern's first group.
# gcc quotes a name as \u2018name\u2019 in a UTF-8 locale and as 'name' in the C locale (ld always as `name').
RULES = (
    ("braces", re.compile(r"misleading-indentation|this '(?:if|else)' clause does not guard"),
     "an `if`/`else` without braces (AGENTS.md rule 5): python tools/braces.py --fix"),
    ("missing-header", re.compile(r"fatal error: ([^:\s]+): No such file or directory|C1083: Cannot open include file: '([^']+)'"),
     "header {0} not found: a generated/ header means gen is older than the code (python tools/port.py --game ../<name> gen); "
     "3ds.h, citro2d.h or citro3d.h means the devkitPro packages (dkp-pacman -S 3ds-dev); otherwise the include paths"),
    ("undefined-symbol", re.compile(r"undefined reference to [`']([^'`]+)'|unresolved external symbol \"?([^\s\"(]+)"),
     "nothing built defines {0}: git grep -n \"{0}\" in as3/ flash/ platform/ tools/as2c/lib*; a game class's function "
     "missing means gen is older than the code; a port/ override must keep the generated name and signature "
     "(tools/port_override.py); a Flash API the runtime lacks is listed by tools/api_report.py"),
    ("defined-twice", re.compile(r"multiple definition of [`']([^'`]+)'|LNK2005: \"?([^\s\"(]+)"),
     "{0} is defined twice: a non-static function or variable in a header, or a port/ file that defines a name "
     "the generated program already has (tools/port_override.py says what an override may add)"),
    ("implicit-declaration", re.compile(r"implicit declaration of function [`'\u2018]([^'`\u2019]+)['\u2019]|C4013: '([^']+)' undefined"),
     "{0} is called without a prototype: include its header (a pointer returned through an implied int is cut on a 64-bit PC)"),
    ("missing-library", re.compile(r"cannot find -l([^\s:]+)|LNK1104: cannot open file '([^']+)'"),
     "library {0} not found: for citro2d, citro3d and ctru install the devkitPro 3DS packages (dkp-pacman -S 3ds-dev); "
     "LNK1104 on the program itself: it is still running (close it) or the folder is read-only"),
    ("too-large", re.compile(r"will not fit in region|region [`']?\S+'? overflowed"),
     "the program does not fit its memory region: look at what grew (a large static table, an embedded file) before changing the link"),
)


def hints(text):
    """-> [{line, kind, hint, evidence}] for the lines of known kinds, at most MAX_FINDINGS; one per kind and name"""
    found, seen = [], set()
    for number, line in enumerate(text.splitlines(), 1):
        for kind, pattern, hint in RULES:
            m = pattern.search(line)
            if not m:
                continue
            name = next((g for g in m.groups() if g), "") if m.groups() else ""
            if (kind, name) not in seen:
                seen.add((kind, name))
                found.append({"line": number, "kind": kind, "hint": hint.format(name or "it"), "evidence": line.strip()[:300]})
            break
        if len(found) >= MAX_FINDINGS:
            break
    return found


def show(text, out=sys.stdout):
    """print the hints for a failed build (port.py); nothing when no line is of a known kind"""
    found = hints(text)
    if not found:
        return
    out.write("\nwhere to look first (tools/build_log.py; hints, not checked fixes):\n")
    for f in found:
        out.write("  line %d [%s]: %s\n" % (f["line"], f["kind"], f["hint"]))


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("log", help="the log file, or - for standard input")
    ap.add_argument("--json", action="store_true")
    a = ap.parse_args(argv)
    if a.log == "-":
        text = sys.stdin.read(MAX_BYTES + 1)
    else:
        p = Path(a.log)
        if not p.is_file():
            raise SystemExit("no such file: %s" % p)
        with p.open(encoding="utf-8", errors="replace") as f:
            text = f.read(MAX_BYTES + 1)
    if len(text) > MAX_BYTES:
        raise SystemExit("the log is larger than %d MB" % (MAX_BYTES // (1024 * 1024)))
    found = hints(text)
    if a.json:
        print(json.dumps(found, indent=2))
    elif found:
        for f in found:
            print("line %d [%s]: %s\n    %s" % (f["line"], f["kind"], f["hint"], f["evidence"]))
    else:
        print("no line of a known kind; read the compiler's first error")
    return 0


if __name__ == "__main__":
    sys.exit(main())
