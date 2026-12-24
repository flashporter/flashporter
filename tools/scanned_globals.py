"""The large global tables that the memory collector still reads (as3/plain.h).

Every minor collection reads all global variables; 0.7 MB of tables without a pointer in them made each one 6 ms longer, in every
game (2026-12-24). A new large table is either AS3_PLAIN or named here, with the reason: tools/port.py says so after a console build.
"""
import re

LEAST = 4096  # bytes
# they hold pointers to blocks, or are the libraries' own
SCANNED = {
    "kept": "flash/gpu.c KeptBake: pictures",
    "textCache": "texts of the game",
    "areas": "platform/flash: skipped when it is first used",
    "Gpu_list": "the frame's commands: pictures",
    "table": "as3rt.c: classes", "keys": "as3rt.c: classes", "values": "as3rt.c: classes",
    "as3_shownLog": "as3rt.c: read with a barrier of its own", "langCache": "as3rt.c: texts", "reliefKept": "flash.c: pictures",
    "stripCaches": "flash/gpu.c: pictures", "saves": "skipped when it is first used", "findCache": "skipped when it is first used",
    "thunkCache": "skipped when it is first used", "siteWays": "skipped when it is first used", "rampsKept": "skipped when it is first used",
    "shiftedOf": "skipped when it is first used", "shared": "skipped at the start", "voices": "skipped at the start",
    "part": "skipped when it is first used", "cell": "skipped when it is first used", "direct": "skipped at the start",
    "handles": "newlib", "aptParameters": "libctru", "dspVar5Backup": "libctru",
}


def scanned(nm, least=LEAST):
    """nm: the lines of `nm -S` of a linked program -> (bytes read at each collection, [(name, bytes)] large and not known)"""
    rows, plain = [], (0, 0)
    marks = {}
    for line in nm.splitlines():
        m = re.match(r"([0-9a-f]+) (?:([0-9a-f]+) )?(\S) (\S+)", line)
        if not m:
            continue
        if m[2] is None or m[4].startswith("__s"):
            marks[m[4]] = int(m[1], 16)
        if m[2] and m[3] in "bBdD":
            rows.append((int(m[1], 16), int(m[2], 16), m[4]))
    if "__start_as3plain" in marks:
        plain = marks["__start_as3plain"], marks["__stop_as3plain"]
    left = [(at, n, name) for at, n, name in rows if not plain[0] <= at < plain[1]]
    odd = [(name, n) for at, n, name in left if n >= least and name.split(".")[0] not in SCANNED and not name.startswith("s3d")]
    return sum(n for _, n, _ in left), sorted(odd, key=lambda r: -r[1])
