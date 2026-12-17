#!/usr/bin/env python3
"""Two export folders file by file, by sha256: for example tools/as3export's output against FFDec's
(both write FFDec's layout: the classes, scripts/_assets), or two exports of the same SWF before and
after a change to tools/swfexport:

    python tools/compare_exports.py A B [--out manifest.json]

prints one line per file that is not the same on both sides ("differs", "only in A", "only in B")
and a count. With --out the whole list goes in a JSON file too: {"schema": 1, "hash": "sha256",
"inputs": {"a", "b"}, "records": [{"name", "a", "b", "status"}]}, where status is "same",
"differs", "only_a", "only_b" or "broken" and a, b are the hashes (null where a side has no file).
The exit code is 0 when every file is the same, 1 when not, 2 when neither folder has a file.

The bytes are compared: two texts that differ only in their line endings or spaces differ.
A symbolic link whose target is gone is listed as "broken" (its side's hash is null), not left out:
a folder with such a link is not the same as one with the file.
"""
import argparse
import hashlib
import json
import pathlib
import sys


def sha256_file(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            h.update(block)
    return h.hexdigest()


def files_of(root):
    """-> {relative path with "/": path} of every file under root, and of every link to nothing there
    ({} when root is not a folder). is_file() is False for a link whose target is gone, so it was left out
    without a word"""
    root = pathlib.Path(root)
    if not root.is_dir():
        return {}
    return {p.relative_to(root).as_posix(): p for p in root.rglob("*") if p.is_file() or broken_link(p)}


def broken_link(path):
    return path.is_symlink() and not path.exists()


def compare(a_dir, b_dir):
    a, b = files_of(a_dir), files_of(b_dir)
    records = []
    for name in sorted(set(a) | set(b)):
        ah = sha256_file(a[name]) if name in a and not broken_link(a[name]) else None
        bh = sha256_file(b[name]) if name in b and not broken_link(b[name]) else None
        if any(name in side and broken_link(side[name]) for side in (a, b)):
            status = "broken"
        else:
            status = "only_a" if bh is None else "only_b" if ah is None else "same" if ah == bh else "differs"
        records.append({"name": name, "a": ah, "b": bh, "status": status})
    return {"schema": 1, "hash": "sha256", "inputs": {"a": str(a_dir), "b": str(b_dir)}, "records": records}


def exit_code(manifest):
    records = manifest.get("records") or []
    if not records:
        return 2
    return 0 if all(r["status"] == "same" for r in records) else 1


def main(argv=None):
    ap = argparse.ArgumentParser(description="Compare two export folders file by file.")
    ap.add_argument("a")
    ap.add_argument("b")
    ap.add_argument("--out", help="write the whole list here as JSON")
    args = ap.parse_args(argv)
    if hasattr(sys.stdout, "reconfigure"):
        # a file name the console's code page cannot hold (cp1252) ended the run with 1, the code for "differs"
        sys.stdout.reconfigure(errors="backslashreplace")
    for d in (args.a, args.b):
        if not pathlib.Path(d).is_dir():
            ap.error("not a folder: %s" % d)
    manifest = compare(args.a, args.b)
    code = exit_code(manifest)
    if code == 2:
        print("no files in either folder", file=sys.stderr)
        return code
    if args.out:
        out = pathlib.Path(args.out)
        out.parent.mkdir(parents=True, exist_ok=True)
        out.write_text(json.dumps(manifest, indent=2, sort_keys=True) + "\n", encoding="utf-8")
    say = {"differs": "differs", "only_a": "only in A", "only_b": "only in B", "broken": "broken link"}
    counts = {}
    for r in manifest["records"]:
        counts[r["status"]] = counts.get(r["status"], 0) + 1
        if r["status"] != "same":
            print("%-10s %s" % (say[r["status"]], r["name"]))
    kinds = ("same", "differs", "only_a", "only_b") + (("broken",) if counts.get("broken") else ())
    print(", ".join("%d %s" % (counts.get(s, 0), s) for s in kinds))
    return code


if __name__ == "__main__":
    sys.exit(main())
