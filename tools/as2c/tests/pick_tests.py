"""Which tests a change needs (run_tests.py --changed): between two full runs only what the change can reach is run.

The last full run that passed is kept as numbers (hashes) of every top-level piece of the engine's C code, of the C code each
test case became, and of the other files. A later run compares:
  a piece of as3/, flash/, platform/ changed    the cases that name what the piece defines, or that name something that names it
                                                 (CALLERS steps); the @ checks (they are quick)
  the C code of a case changed                  that case (a change of tools/as2c shows here and nowhere else)
  a file of the test cases changed              its case
  a tool changed                                its group (GROUPS)
A guess: a piece reached in more steps, or by a table, is missed. So the FULL run stays the one that counts, once at the end of a
series of changes (AGENTS.md rule 4), and only that one is kept to compare with."""
import hashlib
import json
import pathlib
import re

ENGINE = pathlib.Path(__file__).resolve().parents[3]
KEPT = ENGINE / "out" / "tests_passed.json"
CALLERS = 2
C_DIRS = ("as3", "flash", "platform")
# the start of a tool's path -> the groups of run_tests.py that look at it
GROUPS = (("tools/port_override", "override"), ("tools/api_registry", "api"), ("tools/pictures", "depth"), ("tools/dspadpcm", "dspadpcm"),
          ("tools/as2c/model", "headers"), ("tools/as2c/", "roots"), ("tools/as2c/", "only"), ("tools/", "tools"))
NAME = re.compile(r"[A-Za-z_]\w{2,}")
DEFINES = re.compile(r"#\s*define\s+(\w+)|(\w+)\s*(?:\[[^\]]*\]\s*)*(?=\(|=|;|\{|$)")


def number(text):
    return hashlib.sha1(text.encode("utf-8", "replace")).hexdigest()[:16]


def pieces(text):
    """a C file's top-level pieces (a function, a table, a macro ...): [(the names it defines, its text)]. A piece ends at a line
    that begins with } or, outside braces, ends with ;"""
    out, now = [], []
    for line in text.replace("\r\n", "\n").split("\n"):
        now.append(line)
        macro = now[0].startswith("#")
        if (macro and not line.endswith("\\")) or line.startswith("}") or (len(now) == 1 and line.rstrip().endswith((";", "}"))) or not line.strip() and not any(
                l.startswith(("static", "{")) or l.rstrip().endswith("{") for l in now):
            whole = "\n".join(now)
            if whole.strip():
                out.append((defined(now), whole))
            now = []
    if "\n".join(now).strip():
        out.append((defined(now), "\n".join(now)))
    return out


def defined(lines):
    names = set()
    for line in [l for l in lines if l and not l[0].isspace() and not l.startswith(("/", "*", "{"))]:
        found = [a or b for a, b in DEFINES.findall(line)]
        names.update(n for n in found[:1] if len(n) > 2)
        if line.startswith("}"):
            names.update(NAME.findall(line))
    return names - {"static", "const", "void", "bool", "int", "return", "struct", "enum", "typedef", "include", "define"}


def engine_files():
    return [p for d in C_DIRS for p in sorted((ENGINE / d).rglob("*")) if p.suffix in (".c", ".h", ".inc")]


def other_files():
    return [p for p in sorted((ENGINE / "tools").rglob("*")) if p.suffix in (".py", ".json", ".as", ".expected", ".c") and p.is_file()
            and not {"build", "__pycache__", "node_modules"} & set(p.relative_to(ENGINE).parts)]


def rel(p):
    return p.relative_to(ENGINE).as_posix()


def state(gen):
    """the numbers of now; gen: the folder of the cases' C code"""
    return {"pieces": {rel(p): [number(t) for _, t in pieces(p.read_text(encoding="utf-8", errors="replace"))] for p in engine_files()},
            "gen": {p.name: number(p.read_text(encoding="utf-8", errors="replace")) for p in sorted(gen.glob("T_*.c"))},
            "files": {rel(p): hashlib.sha1(p.read_bytes()).hexdigest()[:16] for p in other_files()}}


def keep(gen):
    KEPT.parent.mkdir(parents=True, exist_ok=True)
    KEPT.write_text(json.dumps(state(gen)), encoding="utf-8")


def reached(changed, all_pieces, cases):
    """the cases (name -> C code) that name one of the names `changed`, or something that names it, CALLERS steps up"""
    words = [(names, set(NAME.findall(text))) for names, text in all_pieces]
    names = set(changed)
    for _ in range(CALLERS):
        names |= {n for d, w in words if w & names for n in d}
    return {c for c, text in cases.items() if set(NAME.findall(text)) & names}


def pick(gen, cases):
    """-> (the wanted cases, the wanted groups, why) or None: there is no full run to compare with"""
    if not KEPT.exists():
        return None
    old = json.loads(KEPT.read_text(encoding="utf-8"))
    now = state(gen)
    changed, all_pieces = set(), []
    for p in engine_files():
        mine = pieces(p.read_text(encoding="utf-8", errors="replace"))
        all_pieces += mine
        was = set(old["pieces"].get(rel(p), ()))
        for names, text in mine:
            if number(text) not in was:
                changed |= names
    engine = now["pieces"] != old["pieces"]
    code = {c: (gen / (c + ".c")).read_text(encoding="utf-8", errors="replace") for c in cases if (gen / (c + ".c")).exists()}
    wanted = reached(changed, all_pieces, code) if changed else set()
    wanted |= {c for c in cases if now["gen"].get(c + ".c") != old["gen"].get(c + ".c")}
    groups = {"pool"} if engine else set()
    for f in {f for f in now["files"].keys() | old["files"].keys() if now["files"].get(f) != old["files"].get(f)}:
        if f.startswith("tools/as2c/tests/cases/"):
            wanted |= {pathlib.PurePosixPath(f).name.split(".")[0]} & set(cases)
        elif f.startswith("tools/as2c/tests/"):
            groups.add("pool")
        else:
            groups |= {g for start, g in GROUPS if f.startswith(start)}
    if engine:
        groups |= {"headers", "api", "standalone"}
    return sorted(wanted), sorted(groups), sorted(changed)
