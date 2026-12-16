"""Every `if` and `else` of the C code has braces (AGENTS.md rule 11).

    python tools/braces.py                 the engine's C files (as3, flash, platform, vendor): lists those without
    python tools/braces.py --fix [FILE..]  writes the braces

Why: a line put in front of the only statement of an `else` made the old statement run always: a game's lower
screen was drawn twice in every frame (2026-12-03). `else if` is one chain and needs no braces between the two
words. Macros (#define) are not read. run_tests.py and port_override.py (the games' port/ files) call check().
"""
import re
import sys
from pathlib import Path

ENG = Path(__file__).resolve().parent.parent
DIRS = ("as3", "flash", "platform", "vendor", "tools/as2c/tests/c")  # the last: the C tests of run_tests.py
TOKEN = re.compile(r"""
    (?P<skip>\s+ | /\*.*?\*/ | //[^\n]*)
  | (?P<pp>\#(?:\\\r?\n|/\*.*?\*/|[^\n])*)
  | (?P<lit>"(?:\\.|[^"\\])*" | '(?:\\.|[^'\\])*')
  | (?P<word>[A-Za-z_]\w*)
  | (?P<num>\.?\d(?:[\w.]|[eEpP][+-])*)
  | (?P<op>.)""", re.X | re.S)
OPEN, CLOSE = {"(": ")", "[": "]", "{": "}"}, ")]}"


class BraceError(Exception):
    pass


def tokens(text):
    """[(text, start, end)] without white space, comments and preprocessor lines; and the starts of those lines"""
    out, pps, bol = [], [], True
    i = 0
    while i < len(text):
        m = TOKEN.match(text, i)
        kind = m.lastgroup
        if kind == "pp" and not bol:
            kind, end = "op", i + 1
        else:
            end = m.end()
        s = text[i:end]
        if kind == "pp":
            pps.append(i)
        elif kind != "skip":
            out.append((s, i, end))
            bol = False
        if kind == "pp" or (kind == "skip" and "\n" in s):
            bol = True
        i = end
    return out, pps


def _match(t, i):
    """the index of the bracket that closes t[i]"""
    stack = []
    for k in range(i, len(t)):
        s = t[k][0]
        if s in OPEN:
            stack.append(OPEN[s])
        elif s in CLOSE and len(s) == 1:
            if not stack or stack.pop() != s:
                raise BraceError("brackets do not match")
            if not stack:
                return k
    raise BraceError("a bracket that does not close")


def _end(t, i):
    """the index of the last token of the statement that starts at t[i]"""
    if i >= len(t):
        raise BraceError("statement past the end")
    s = t[i][0]
    if s == "{":
        return _match(t, i)
    if s in ("if", "for", "while", "switch"):
        e = _end(t, _match(t, i + 1) + 1)
        if s == "if" and e + 1 < len(t) and t[e + 1][0] == "else":
            return _end(t, e + 2)
        return e
    if s == "do":
        e = _end(t, i + 1)
        return _match(t, e + 2) + 1  # while ( .. ) ;
    if s in ("case", "default") or (re.match(r"[A-Za-z_]", s) and i + 1 < len(t) and t[i + 1][0] == ":"):
        while t[i][0] != ":":
            i = _match(t, i) + 1 if t[i][0] in OPEN else i + 1
        return _end(t, i + 1)
    while i < len(t) and t[i][0] != ";":
        i = _match(t, i) + 1 if t[i][0] in OPEN else i + 1
    if i >= len(t):
        raise BraceError("statement without ';'")
    return i


def bodies(t):
    """(the token before the body, its first, its last token, is it the body of an `else`, the `if` / `else` token) of
    every body without braces"""
    for i, (s, _a, _b) in enumerate(t):
        if s == "if":
            close = _match(t, i + 1)
        elif s == "else":
            close = i
            if t[i + 1][0] == "if":
                continue
        else:
            continue
        if t[close + 1][0] != "{":
            yield close, close + 1, _end(t, close + 1), s == "else", i


def check_text(text, name):
    t, _ = tokens(text)
    return ["%s:%d: `%s` without braces (python tools/braces.py --fix)" % (name, text.count("\n", 0, t[i][1]) + 1, "else" if e else "if")
            for _c, _f, _l, e, i in bodies(t)]


def _indent(text, pos):
    a = text.rfind("\n", 0, pos) + 1
    return re.match(r"[ \t]*", text[a:]).group(0)


def _line_rest(text, pos):
    """the end of what follows on the line when that is only white space and comments, else pos"""
    i, n = pos, len(text)
    while True:
        while i < n and text[i] in " \t":
            i += 1
        if not text.startswith("/*", i):
            break
        end = text.find("*/", i + 2)
        nl = text.find("\n", i + 2)
        if end < 0 or (0 <= nl < end):
            return pos  # not closed on this line
        i = end + 2
    if text.startswith("//", i):
        nl = text.find("\n", i)
        return n if nl < 0 else nl
    if i == n or text[i] == "\n" or (text[i] == "\r" and i + 1 < n and text[i + 1] == "\n"):
        return i
    return pos


def fix_text(text, name="?"):
    nl = "\r\n" if "\r\n" in text else "\n"
    t, pps = tokens(text)
    opens, closes, joins = {}, {}, {}
    for close, first, last, _is_else, i in bodies(t):
        a, b = t[close][2], t[last][2]
        if any(a < p < b for p in pps):
            raise BraceError("%s:%d: a preprocessor line in a body without braces: write the braces by hand"
                             % (name, text.count("\n", 0, t[i][1]) + 1))
        opens[a] = " {" if text[a:a + 1] in " \t\r\n/" else " { "
        if "\n" not in text[a:t[first][1]]:
            closes.setdefault(b, []).append(" }")  # on one line with its if
        else:
            at = _line_rest(text, b)
            closes.setdefault(at, []).append(nl + _indent(text, t[i][1]) + "}")
            n = last + 1
            if n < len(t) and t[n][0] == "else" and text[at:t[n][1]].strip() == "":
                joins[at] = t[n][1]  # "}" and "else" on one line
    out, i = [], 0
    for pos in sorted(set(opens) | set(closes)):
        out.append(text[i:pos])
        i = pos
        for s in sorted(closes.get(pos, []), key=len, reverse=True):  # the innermost first
            out.append(s)
        if pos in joins:
            out.append(" ")
            i = joins[pos]
        out.append(opens.get(pos, ""))
    out.append(text[i:])
    return "".join(out)


def engine_files():
    return [f for d in DIRS for f in sorted((ENG / d).rglob("*.[ch]")) if "build" not in f.parts]


def check(files=None):
    """the problems (file:line: ..) of these files, default the engine's"""
    out = []
    for f in files if files is not None else engine_files():
        out += check_text(f.read_text(encoding="utf-8", errors="replace"), str(f))
    return out


if __name__ == "__main__":
    args = [a for a in sys.argv[1:] if a != "--fix"]
    files = [Path(a) for a in args] or engine_files()
    if "--fix" in sys.argv:
        for f in files:
            old = f.read_bytes().decode("utf-8")
            new = fix_text(old, str(f))
            if new != old:
                f.write_bytes(new.encode("utf-8"))
                print("fixed", f)
    problems = check(files)
    print("\n".join(problems[:40]))
    print("%d without braces in %d files" % (len(problems), len(files)))
    sys.exit(bool(problems))
