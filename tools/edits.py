#!/usr/bin/env python3
"""Exact replacements in several files at once: all of them, or none.

A script of edits that stopped at its second file left the first one changed (2026-12-25): half a fix, in a tree that others
build from. Here every edit is tried in memory first; one that does not fit names itself, and nothing is written.

    import sys
    sys.path.insert(0, "C:/.../flashporter/tools")
    import edits
    edits.main({
        "as3/avm1.c": [("the old text", "the new text"), ("twice there", "changed in both", 2)],
        "tools/new_file.py": "the whole text of a file that is not there yet",
    })

    python my_edits.py ROOT              all of it, in the tree ROOT
    python my_edits.py ROOT --tests      only the files under a tests/ folder: the tree where the new test must fail
    python my_edits.py ROOT --dry        try only

An old text must be there exactly as often as said (once, unless a third value says how often). Line ends stay as the file has
them. A .py file must still parse. A write that fails (a file held open) puts back the files written before it."""
import ast
import sys
from pathlib import Path


class EditError(Exception):
    pass


def changed(name, text, pairs):
    """the text after its edits, each seeing what the ones before it made"""
    for n, pair in enumerate(pairs, 1):
        old, new, times = pair if len(pair) == 3 else (*pair, 1)
        have = text.count(old) if old else 0
        if have != times:
            raise EditError("%s, edit %d: there %d times, not %d: %r" % (name, n, have, times, old[:100]))
        text = text.replace(old, new)
    return text


def plan(root, files):
    """{path: (the bytes now or None, the bytes to be)}; EditError with every edit that does not fit"""
    out, wrong = {}, []
    for name, pairs in files.items():
        path = Path(root) / name
        try:
            if isinstance(pairs, str):
                if path.exists():
                    raise EditError("%s: is there already" % name)
                was, text, crlf = None, pairs, False
            else:
                if not path.is_file():
                    raise EditError("%s: no such file" % name)
                was = path.read_bytes()
                raw = was.decode("utf-8")
                crlf = "\r\n" in raw
                if crlf and raw.replace("\r\n", "").count("\n"):
                    raise EditError("%s: line ends of both kinds" % name)
                text = changed(name, raw.replace("\r\n", "\n"), pairs)
            if path.suffix == ".py":
                try:
                    ast.parse(text)
                except SyntaxError as e:
                    raise EditError("%s: would not parse any more: line %s, %s" % (name, e.lineno, e.msg)) from None
            out[path] = (was, (text.replace("\n", "\r\n") if crlf else text).encode("utf-8"))
        except EditError as e:
            wrong.append(str(e))
    if wrong:
        raise EditError("nothing was changed:\n  " + "\n  ".join(wrong))
    return out


def write(planned):
    done = []
    try:
        for path, (was, now) in planned.items():
            done.append((path, was))
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(now)
    except OSError:
        for path, was in done:
            try:
                if was is not None:
                    path.write_bytes(was)
                elif path.exists():
                    path.unlink()
            except OSError as e:
                print("NOT PUT BACK: %s (%s)" % (path, e), file=sys.stderr)
        raise


def main(files, argv=None):
    argv = sys.argv[1:] if argv is None else argv
    roots = [a for a in argv if not a.startswith("--")]
    unknown = {a for a in argv if a.startswith("--")} - {"--tests", "--dry"}
    if len(roots) != 1 or unknown:
        sys.exit("usage: ROOT [--tests] [--dry]")
    if "--tests" in argv:
        files = {n: p for n, p in files.items() if "tests" in Path(n).parts[:-1]}
        if not files:
            sys.exit("--tests: no file under a tests/ folder among them")
    try:
        planned = plan(roots[0], files)
    except EditError as e:
        sys.exit(str(e))
    if "--dry" not in argv:
        write(planned)
    print("%s: %s" % ("would change" if "--dry" in argv else "changed", ", ".join(files)))


if __name__ == "__main__":
    sys.exit(__doc__)
