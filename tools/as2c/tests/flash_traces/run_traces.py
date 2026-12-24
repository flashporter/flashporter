#!/usr/bin/env python3
"""Runs programs whose output was recorded in Adobe AIR and counts the lines that are the same, in their order.

    python tools/as2c/tests/flash_traces/run_traces.py                 all of them, against known.json
    python tools/as2c/tests/flash_traces/run_traces.py bevel amf0      only these
    python tools/as2c/tests/flash_traces/run_traces.py --diff 20 bevel the first 20 differences (Flash's lines and ours)
    python tools/as2c/tests/flash_traces/run_traces.py --write         known.json := today's counts

cases/NAME.as is a document class, cases/NAME.txt what it traced in Flash. Most of them are not right here yet: known.json keeps, for
each, how many lines are, so a change that makes one worse is seen (exit code 1), and one that makes it better says so. A new error
that stops a program early is seen as fewer lines. This is not part of run_tests.py: the C of all cases takes minutes to compile.

Where the cases come from: README.md.
"""
import difflib
import json
import os
import re
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

HERE = Path(__file__).resolve().parent
CASES = HERE / "cases"
KNOWN = HERE / "known.json"
BUILD = HERE / "build"
sys.path.insert(0, str(HERE.parent))
import run_tests  # noqa: E402  (the translation and the compiler call are the translator tests' own)


def blanked(text):
    """the same text, as long, with comments and the insides of strings blank"""
    out, i = [], 0
    while i < len(text):
        c = text[i]
        if text.startswith("//", i):
            end = text.find("\n", i)
            end = len(text) if end < 0 else end
            out.append(" " * (end - i))
        elif text.startswith("/*", i):
            end = text.index("*/", i) + 2
            out.append(re.sub(r"[^\n]", " ", text[i:end]))
        elif c in "\"'":
            end = i + 1
            while end < len(text) and text[end] != c:
                end += 2 if text[end] == "\\" else 1
            end += 1
            out.append(c + " " * (end - i - 2) + c)
        else:
            end = i + 1
            out.append(c)
        i = end
    return "".join(out)


def classes_of(text):
    """(imports, [(name, modifiers, its text)]) of a file with a class in its package and helpers after it"""
    plain = blanked(text)
    imports = sorted(set(re.findall(r"^\s*import\s+[^;]+;", plain, re.M)))
    found, at = [], 0
    head = re.compile(r"((?:\b(?:public|internal|final|dynamic)\s+)*)\b(?:class|interface)\s+(\w+)")
    while True:
        m = head.search(plain, at)
        if m is None:
            return imports, found
        depth, end = 0, plain.index("{", m.end())
        while True:
            depth += {"{": 1, "}": -1}.get(plain[end], 0)
            end += 1
            if depth == 0:
                break
        found.append((m[2], m[1], text[m.start():end]))
        at = end


def write_case(name, known, folder):
    """the case as classes of its own (all cases are one program: their names get the case's in front), and T_NAME, which starts
    the document class on a stage as the player does and runs its frames -> the T_ class's name"""
    imports, found = classes_of((CASES / (name + ".as")).read_text(encoding="utf-8"))
    prefix = "Case" + re.sub(r"\W", "", name.title()) + "_"
    names = "|".join(re.escape(c[0]) for c in found)

    def renamed(text):
        out, last = [], 0
        for m in re.finditer(r"\b(%s)\b" % names, blanked(text)):
            out += [text[last:m.start()], prefix, m[1]]
            last = m.end()
        return "".join(out) + text[last:]
    for cname, modifiers, body in found:
        public = "" if "public" in modifiers else "public "
        (folder / (prefix + cname + ".as")).write_text(
            "package\n{\n%s\n%s%s\n}\n" % ("\n".join(imports), public, renamed(body)), encoding="utf-8")
    start, doc = "T_" + prefix[:-1], prefix + known["class"]
    (folder / (start + ".as")).write_text("""package {
	import flash.display.DisplayObject;
	import flash.display.Stage;
	public class %s {
		public static function run():void {
			var stage:Stage = new Stage(200, 100);
			DisplayObject.adoptingStage = stage;
			DisplayObject.adoptingClass = %s;
			var doc:%s = new %s();
			DisplayObject.adoptingStage = null;
			DisplayObject.adoptingClass = null;
			stage.documentReady(doc);
			for (var i:int = 0; i <= %d; i++) {
				stage.enterFrame();
			}
		}
	}
}
""" % (start, doc, doc, doc, known["frames"]), encoding="utf-8")
    return start


def build(cases):
    """every case translated and compiled as one program -> ({case: T_ class}, the program)"""
    shutil.rmtree(BUILD, ignore_errors=True)
    source = BUILD / "cases"
    source.mkdir(parents=True)
    starts = {name: write_case(name, known, source) for name, known in cases.items()}
    work = run_tests.WORK = BUILD / "work"
    run_tests.FILES = work / "files"
    for d in ("as3", "flash", "vendor", "platform"):
        shutil.copytree(run_tests.ENGINE / d, work / d)
    run_tests.embed_files()  # the fonts (and the translator tests' pictures, which no case here reads)
    r = subprocess.run([sys.executable, str(HERE.parents[1] / "as2c.py"), "--src", str(source), "--out", str(work / "game" / "gen"),
                        "--engine", str(run_tests.ENGINE)], capture_output=True, text=True)
    if r.returncode != 0:
        sys.exit("as2c failed: " + (r.stderr or r.stdout)[-2000:])
    (work / "game" / "game.h").write_text("\n".join(
        ["#ifndef GAME_H", "#define GAME_H"] + ['#include "../%s.h"' % h for h in (
            "as3/as3rt", "as3/avm1", "flash/flash", "flash/text", "flash/stage3d", "flash/filters", "flash/sound_backend")] +
        ['#include "gen/gen.h"', "#endif", ""]), encoding="utf-8")
    header = (work / "game" / "gen" / "gen.h").read_text(encoding="utf-8")
    lines = ['#include "game/game.h"', "#include <stdio.h>", "#include <string.h>", "void As3_gameTablesInit(void);",
             "void host_gc_roots(void);", "extern const char *TextField_fontRoot, *As3_dataRoot;",
             "int main(int argc, char **argv)", "{", "\tvolatile char base = 0;", "\tif (argc < 2) { return 2; }",
             "\tas3_gc_set_stack_base((const char *)&base + 256);", "\thost_gc_roots();", "\tas3_gc_enabled = true;",
             "\tAs3_traceOn = true;", "\tBitmapData_packing = BitmapData_lazyPixels = true;",
             '\tTextField_fontRoot = "%s/fonts";' % run_tests.FILES.as_posix(), '\tAs3_dataRoot = ".";',
             "\tAs3_gameTablesInit();", "\tsetvbuf(stdout, NULL, _IOLBF, 1 << 16); /* what was traced before a crash counts */"]
    for start in starts.values():
        init = "%s_static_init(); " % start if "void %s_static_init(void);" % start in header else ""
        lines.append('\tif (strcmp(argv[1], "%s") == 0) { %s%s_run(); fflush(stdout); return 0; }' % (start, init, start))
    lines += ["\treturn 3;", "}", ""]
    main = work / "traces_main.c"
    main.write_text("\n".join(lines), encoding="utf-8")
    return starts, run_tests.build(asan=False, name="flash_traces", main=main)


def run_case(exe, start):
    """what a case traces -> (lines, how it ended)"""
    home = BUILD / "runs" / start
    home.mkdir(parents=True)
    try:
        r = subprocess.run([str(exe), start], cwd=home, capture_output=True, timeout=120)
        out, end = r.stdout, "ok" if r.returncode == 0 else "stopped"
    except subprocess.TimeoutExpired as e:
        out, end = e.stdout or b"", "too long"
    return out.decode("utf-8", errors="replace").replace("\r\n", "\n").splitlines(), end


def compared(want, got):
    """-> (the lines of Flash's that are here, in order; the parts that differ: (line number, Flash's lines, ours)). One line more or
    less moves the rest, which stays right"""
    parts = difflib.SequenceMatcher(None, want, got, autojunk=False).get_opcodes()
    return (sum(b - a for kind, a, b, _, _ in parts if kind == "equal"),
            [(a + 1, want[a:b], got[c:d]) for kind, a, b, c, d in parts if kind != "equal"])


def main():
    args = sys.argv[1:]
    write = "--write" in args
    show = 0
    if "--diff" in args:
        at = args.index("--diff")
        show = int(args[at + 1])
        del args[at:at + 2]
    names = [a for a in args if not a.startswith("--")]
    known = json.loads(KNOWN.read_text(encoding="utf-8"))
    missing = [n for n in names if n not in known]
    if missing:
        sys.exit("no such case: " + ", ".join(missing))
    cases = {n: k for n, k in known.items() if not names or n in names}
    starts, exe = build(cases)
    with ThreadPoolExecutor(max_workers=int(os.environ.get("PORT_JOBS") or 0) or os.cpu_count() or 4) as pool:
        results = dict(zip(cases, pool.map(lambda n: run_case(exe, starts[n]), cases)))
    worse = better = whole = same_lines = all_lines = 0
    for name, (got, end) in results.items():
        want = (CASES / (name + ".txt")).read_text(encoding="utf-8", errors="replace").splitlines()
        same, parts = compared(want, got)
        exact = got == want and end == "ok"
        whole, same_lines, all_lines = whole + exact, same_lines + same, all_lines + len(want)
        before = known[name].get("same")
        note = "ok   " if exact else "part "
        if before is not None and same < before:
            worse, note = worse + 1, "WORSE"
        elif before is not None and same > before:
            better, note = better + 1, "more "
        was = "" if before in (None, same) else "  (known.json: %d)" % before
        print("%s %-40s %4d of %4d lines%s%s" % (note, name, same, len(want), "" if end == "ok" else ", " + end, was))
        if show and not exact:
            for at, flash, ours in parts[:show]:
                for k in range(max(len(flash), len(ours))):
                    print("      %4d Flash: %s\n           here:  %s" % (at + min(k, len(flash)), flash[k] if k < len(flash) else "(nothing)",
                                                                          ours[k] if k < len(ours) else "(nothing)"))
        if write:
            known[name]["same"], known[name]["lines"] = same, len(want)
    print("%d of %d programs whole, %d of %d lines; %d worse, %d better than known.json"
          % (whole, len(results), same_lines, all_lines, worse, better))
    if write:
        KNOWN.write_text(json.dumps(known, indent=1, sort_keys=True) + "\n", encoding="utf-8")
        return
    if better and not worse:
        print("better: run with --write and commit known.json with your change")
    sys.exit(1 if worse else 0)


if __name__ == "__main__":
    main()
