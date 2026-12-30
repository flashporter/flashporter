"""The compiler of this computer for the tests that run a piece of the console's code here (test_stage3d3ds.py, test_media3ds.py).
Those pieces are GNU C (the console's compiler is gcc), so MSVC cannot build them: on Windows it is MSYS2's gcc."""
import os
import re
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
MSYS = Path("C:/msys64/ucrt64/bin")
WINDOWS = sys.platform == "win32"
CC = shutil.which("gcc") or (shutil.which("gcc", path=str(MSYS)) if WINDOWS else shutil.which("clang"))


def environment():
    env = dict(os.environ)
    if WINDOWS and CC:  # (its parts need the DLLs beside it)
        env["PATH"] = str(Path(CC).parent) + os.pathsep + env.get("PATH", "")
    return env


def build(case, program, holes=False, flags=()):
    """compiles one case. holes: it calls parts of the runtime that no case reaches, which stay without an address: GNU ld
    has a switch for that, but not for Windows' programs, where each gets a place that stops the program. -> the errors, "" for none"""
    command = [CC, "-std=gnu11", "-g", "-I", str(case.parent), "-I", str(ROOT), "-I", str(ROOT / "vendor"), *flags]
    if holes and not WINDOWS:
        command += ["-no-pie", "-Wl,--unresolved-symbols=ignore-all"]
    command += ["-o", str(program), str(case)]

    def run(*more):
        return subprocess.run(command + list(more) + ["-lm"], capture_output=True, text=True, errors="replace", env=environment())

    r = run()
    if r.returncode and holes and WINDOWS:
        names = sorted(set(re.findall(r"undefined reference to `([^']+)'", r.stderr)))
        if names:
            stops = program.with_suffix(".holes.s")
            stops.write_text(".data\n" + "".join(".balign 16\n.globl %s\n%s: ud2\n.space 256\n" % (n, n) for n in names), encoding="ascii")
            r = run(str(stops))
    return r.stderr[-3000:] or "no message" if r.returncode else ""


def problems(folder, out, holes=False, flags=()):
    """builds and runs every case_*.c of the folder, some side by side -> {its name: what is wrong, "" for nothing}"""
    def one(case):
        program = Path(out) / (case.stem + (".exe" if WINDOWS else ""))
        wrong = build(case, program, holes, flags)
        if wrong:
            return wrong
        r = subprocess.run([str(program)], cwd=out, capture_output=True, text=True, errors="replace", timeout=60, env=environment())
        return "" if (r.returncode, r.stdout) == (0, "") else "exit %d\n%s%s" % (r.returncode, r.stdout, r.stderr)

    cases = sorted(folder.glob("case_*.c"))
    with ThreadPoolExecutor(4) as pool:
        return {case.stem: wrong for case, wrong in zip(cases, pool.map(one, cases))}
