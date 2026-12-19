#!/usr/bin/env python3
"""Builds tools/api_registry/flash_api.json from what already exists (docs/MIMARI_HEDEFLER.md 2.3):

  tools/as2c/lib, lib_native, flash/*.c   the classes a source defines (status implemented)
  tools/api_registry/missing_flash_api.csv  the classes known missing (status unsupported)
  game/gen_report.txt                    which game links a class (written, not "not linked")
  tests/cases/T_*.as                     the tests that name a class

  python tools/api_registry/build.py            write flash_api.json
  python tools/api_registry/build.py --check    fail if it is out of date (a full environment: it reads the games)

No status is made up: implemented needs a source, unsupported needs the CSV, partial / stub /
platform-limited need a note and a test (class_fields below says what each one holds).
"""
import argparse
import csv
import json
import re
import sys
from pathlib import Path

ENGINE = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ENGINE / "tools"))
from all_games import game_folders  # noqa: E402  the games list, read once
LIB = ENGINE / "tools/as2c/lib"
LIB_NATIVE = ENGINE / "tools/as2c/lib_native"
CSV = ENGINE / "tools/api_registry/missing_flash_api.csv"
OUT = Path(__file__).resolve().parent / "flash_api.json"

STATUSES = ("implemented", "partial", "stub", "unsupported", "platform-limited")


def as3_members(text):
    """the members of a class file: its public functions (getters and setters too), vars and consts"""
    out = {}
    for m in re.finditer(r"^\s*public\s+(?:static\s+)?(?:override\s+)?(?:final\s+)?(function\s+(?:get\s+|set\s+)?|var\s+|const\s+)(\w+)", text, re.M):
        what = m.group(1).split()[0]
        kind = {"function": "get" if "get " in m.group(1) else "set" if "set " in m.group(1) else "method",
                "var": "field", "const": "const"}[what]
        out[m.group(2)] = kind
    return out


def as3_classes(folder, kind):
    """package.Class -> {where, kind, members} of the .as files under folder"""
    out = {}
    for f in sorted(folder.rglob("*.as")):
        text = f.read_text(encoding="utf-8", errors="replace")
        pkg = re.search(r"^\s*package\s+([\w.]+)", text, re.M)
        cls = re.search(r"^\s*(?:public\s+|internal\s+|final\s+|dynamic\s+)*class\s+(\w+)", text, re.M)
        if cls:
            full = (pkg.group(1) + "." if pkg else "") + cls.group(1)
            out[full] = {"where": f.relative_to(ENGINE).as_posix(), "kind": kind, "members": as3_members(text)}
    return out


def c_classes():
    """the engine's native classes (const As3Class X = {"Name", ...} in flash/*.c), with the members its
    C prototypes name (Class_member). A class whose C prefix is not its name (Bitmap -> NativeBitmap)
    gets no native members here - they are not derivable - but its AS3 source's are."""
    sys.path.insert(0, str(ENGINE / "tools/as2c"))
    import model
    w = model.World()
    w.add_c_headers([ENGINE / "as3/as3.h"] + sorted((ENGINE / "flash").glob("*.h")) + [ENGINE / "as3/as3rt.h"])
    out = {}
    for f in sorted((ENGINE / "flash").glob("*.c")):
        text = f.read_text(encoding="utf-8", errors="replace")
        for m in re.finditer(r'^const As3Class \w+ = \{"([\w.]+)"', text, re.M):
            name = m.group(1)
            out[name] = {"where": f.relative_to(ENGINE).as_posix(), "kind": "c",
                         "members": {fn[len(name) + 1:]: "native" for fn in w.cprotos if fn.startswith(name + "_")}}
    return out


def game_usage(names):
    """simple class name -> the games that link it: written by as2c, not in its "classes not linked" list"""
    used = {n: [] for n in names}
    for g in game_folders():
        rep = g / "generated/game/gen/gen_report.txt"
        if not rep.exists():
            continue
        not_linked = set()
        lines = rep.read_text(encoding="utf-8", errors="replace").splitlines()
        for i, line in enumerate(lines):
            if line.startswith("classes not linked"):
                for l in lines[i + 1:]:
                    if not l.startswith("  "):
                        break
                    not_linked.add(l.strip().split(" (")[0])
        for n in names:
            if n not in not_linked:
                used[n].append(g.name)
    return used


def test_refs(names):
    """simple class name -> the tests whose AS3 source names it"""
    refs = {n: [] for n in names}
    for f in sorted((ENGINE / "tools/as2c/tests/cases").glob("T_*.as")):
        text = f.read_text(encoding="utf-8", errors="replace")
        for n in names:
            if re.search(r"\b%s\b" % re.escape(n), text):
                refs[n].append(f.stem)
    return refs


def build():
    defined, members = {}, {}
    for source in (as3_classes(LIB, "as3"), as3_classes(LIB_NATIVE, "native"), c_classes()):
        for n, e in source.items():
            defined.setdefault(n, []).append(e["where"])
            members.setdefault(n, {}).update(e.get("members") or {})
    rows = {}
    with CSV.open(encoding="utf-8", newline="") as f:
        for row in csv.DictReader(f):
            name = row["class"]
            package = name.endswith(".*")  # the inventory names a package here, not a class
            rows[name[:-2] if package else name] = dict(row, package=package)
    names = sorted(set(defined) | set(rows))
    used, tested = game_usage(names), test_refs(names)
    classes = {}
    for n in names:
        e = {"status": None, "where": defined.get(n, []), "games": used.get(n, []), "tests": tested.get(n, []),
             "members": members.get(n, {})}
        if n in defined and n in rows:
            # a source defines it AND the inventory says missing: which is right is not verified (the
            # members may be stubs); never resolved by a guess
            row = rows[n]
            e["status"] = "partial"
            e["priority"] = row["priority"]
            e["note"] = "the API inventory says missing (%s): %s" % (row["priority"], row["notes"])
        elif n in defined:
            e["status"] = "implemented"
        else:
            row = rows[n]
            e["status"] = "unsupported"
            e["priority"] = row["priority"]
            e["note"] = row["notes"]
            if row.get("package"):
                e["package"] = True
            e["games"] = [g.strip() for g in (row["used_by_games"] or "").split(",") if g.strip()]
        classes[n] = e
    return {"schema": 1,
            "about": "Derived by tools/api_registry/build.py: a status is evidence, never a guess. "
                     "implemented = a source defines it; unsupported = missing_flash_api.csv; partial / stub / "
                     "platform-limited = a person's note and a test (run_tests.py 'api'). Members are added "
                     "as they are verified.",
            "classes": classes}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--check", action="store_true", help="compare with flash_api.json, write nothing")
    a = ap.parse_args()
    text = json.dumps(build(), ensure_ascii=False, indent=1, sort_keys=True) + "\n"
    if a.check:
        if OUT.read_text(encoding="utf-8") != text:
            print("flash_api.json is out of date: run python tools/api_registry/build.py", file=sys.stderr)
            sys.exit(1)
        print("api registry: up to date")
        return 0
    OUT.write_text(text, encoding="utf-8", newline="\n")
    reg = json.loads(text)
    count = {}
    for e in reg["classes"].values():
        count[e["status"]] = count.get(e["status"], 0) + 1
    print("api registry: %d classes %s -> %s" % (len(reg["classes"]), dict(sorted(count.items())), OUT))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
