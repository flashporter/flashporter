#!/usr/bin/env python3
"""What the translator can do and what the tests never exercise: a coverage matrix.

Idea from Flash3DS (FlashGamesHub-Data): the converter has an acceptance subtest for every AVM1
opcode it claims to support. Here the "opcodes" are the syntax tree kinds tools/as2c/parse.py makes
and the Flash API classes of the registry (tools/api_registry/flash_api.json).

    python tools/as2c/tests/coverage.py            the report
    python tools/as2c/tests/coverage.py --strict    exit code 1 when a syntax kind has no test

It parses every tests/cases/*.as with as2c's own parser and collects the node kinds of the trees,
so a case covers a kind when it really makes the parser produce it. A kind that no test makes is a
gap, unless it is in coverage_allow.txt with its reason (one `Kind # reason` a line).

The API part is a report only: the registry's own "tests" lists are read; an implemented class
without a test is printed, not failed (the registry is filled as APIs are verified).
"""
import argparse
import json
import re
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
ENGINE = HERE.parents[2]
AS2C = ENGINE / "tools" / "as2c"
CASES = HERE / "cases"
ALLOW = HERE / "coverage_allow.txt"
REGISTRY = ENGINE / "tools" / "api_registry" / "flash_api.json"

sys.path.insert(0, str(AS2C))
import parse  # noqa: E402


def parser_kinds():
    """the node kinds parse.py makes: Node("Kind" ...)"""
    text = (AS2C / "parse.py").read_text(encoding="utf-8")
    return set(re.findall(r'Node\(\s*"([A-Za-z_][\w]*)"', text))


def walk(node):
    yield node.kind
    for value in node.__dict__.values():
        yield from walk_value(value)


def walk_value(value):
    """a field of a node: a node, or a list/tuple of them (VarDecl's decls are (name, type, init))"""
    if isinstance(value, parse.Node):
        yield from walk(value)
    elif isinstance(value, (list, tuple)):
        for item in value:
            yield from walk_value(item)


def tested_kinds():
    """kind -> the test files that make it (a file that does not parse is listed apart)"""
    seen, skipped = {}, []
    for path in sorted(CASES.glob("*.as")):
        try:
            tree = parse.parse_file(path)
        except parse.ParseError as e:
            skipped.append((path.name, str(e)))
            continue
        for kind in set(walk(tree)):
            seen.setdefault(kind, []).append(path.name)
    return seen, skipped


def allowed_kinds():
    """coverage_allow.txt: Kind # reason -> {kind: reason}"""
    allowed = {}
    if ALLOW.exists():
        for line in ALLOW.read_text(encoding="utf-8").splitlines():
            line = line.split("#", 1)[0].strip()
            if line:
                allowed[line] = "allowed"
    return allowed


def api_gaps():
    """implemented API classes of the registry with no test listed"""
    if not REGISTRY.exists():
        return None
    classes = json.loads(REGISTRY.read_text(encoding="utf-8")).get("classes", {})
    return sorted(name for name, info in classes.items()
                  if info.get("status") == "implemented" and not info.get("tests"))


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--strict", action="store_true", help="exit code 1 when a syntax kind has no test")
    ap.add_argument("--verbose", action="store_true", help="every kind and where it is tested")
    a = ap.parse_args(argv)
    kinds = parser_kinds()
    seen, skipped = tested_kinds()
    allowed = allowed_kinds()
    uncovered = sorted(k for k in kinds if k not in seen and k not in allowed)
    print("syntax kind: %d made by parse.py, %d seen in the tests, %d not seen (%d allowed)"
          % (len(kinds), len(kinds & set(seen)), len(uncovered), len(set(allowed) & kinds)))
    for kind in uncovered:
        print("  not tested: %s" % kind)
    for kind in sorted(set(allowed) & kinds):
        print("  allowed: %s" % kind)
    if skipped:
        print("%d test file(s) did not parse (their kinds not counted):" % len(skipped))
        for name, error in skipped:
            print("  %s: %s" % (name, error))
    if a.verbose:
        for kind in sorted(kinds):
            print("  %-20s %s" % (kind, ", ".join(seen.get(kind, [])[:6]) or "-"))
    gaps = api_gaps()
    if gaps is not None:
        print("API: %d implemented class(es) of the registry with no test listed" % len(gaps))
        for name in gaps[:40]:
            print("  %s" % name)
        if len(gaps) > 40:
            print("  ... %d more" % (len(gaps) - 40))
    return 1 if a.strict and uncovered else 0


if __name__ == "__main__":
    raise SystemExit(main())
