#!/usr/bin/env python3
"""Where one exact build of a game was tried, and with what result: a record per run, tied to the file's SHA-256.

    python tools/build_evidence.py --game ../<name> record --where azahar --result pass --note "level 1 to 3"
    python tools/build_evidence.py --game ../<name> record --where 3ds --result fail --by Furkan --note "crash in level 2"
    python tools/build_evidence.py --game ../<name> show        what the current release/<name>.3dsx was tried on
    python tools/build_evidence.py --game ../<name> check --need azahar,3ds   exit 1 unless each has a pass for it

The records are in the game's tests/evidence.json. Each one names the file (release/<name>.3dsx unless --file says
another, a .cia for example), its SHA-256 and size, where it ran (azahar: the emulator; 3ds: a real console), the
result (pass, fail or untested), who ran it, the date, FlashPorter's commit and a short note. `show` and `check` hash
the file as it is now, so a record of an older build never counts for a new one: a rebuild needs a new run.

AGENTS.md rule 12: a real 3DS is never "verified" unless a person ran it there. So `--where 3ds` needs `--by`, the
person who ran it, and is written only from what that person reported; an agent never records a 3ds run of its own.
A record says what someone wrote, not what the tool checked: it is a note with a hash, not a proof.

Adapted from the same-build evidence records of PocketPort Anything (pocketport/field_lab.py: an artifact's sha256
with host, emulator and hardware results), https://github.com/Alexispher/pocketport-anything, MIT License,
Copyright (c) 2026 Hcvll. No code of it is copied.
"""
import argparse
import datetime
import hashlib
import json
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
PLACES = ("azahar", "3ds")
RESULTS = ("pass", "fail", "untested")
NOTE_MAX = 500
VERSION = 1


def fail(msg):
    print("FAILED:", msg)
    sys.exit(1)


def game_name(game):
    """port.json "name" (as tools/port.py set_game reads it)"""
    cfg_path = game / "port.json"
    if not cfg_path.is_file():
        fail("%s has no port.json" % game)
    cfg = json.loads(cfg_path.read_text(encoding="utf-8"))
    return cfg.get("name") if isinstance(cfg.get("name"), str) else "game"


def the_file(game, given):
    """-> (path, name as written in the records: relative to the game when inside it)"""
    path = Path(given) if given else game / "release" / (game_name(game) + ".3dsx")
    if not path.is_absolute() and given:
        path = Path.cwd() / path
    path = path.resolve()
    if not path.is_file():
        fail("%s is not there: build it first (python tools/port.py --game %s build)" % (path, game))
    try:
        shown = path.relative_to(game.resolve()).as_posix()
    except ValueError:
        shown = path.name
    return path, shown


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            h.update(block)
    return h.hexdigest()


def flashporter_commit():
    """this FlashPorter's commit, "+changes" when its files differ from it; "" when git cannot say"""
    try:
        head = subprocess.run(["git", "rev-parse", "--short=12", "HEAD"], cwd=HERE, capture_output=True, text=True,
                              timeout=20).stdout.strip()
        if not head:
            return ""
        dirty = subprocess.run(["git", "status", "--porcelain", "--untracked-files=no"], cwd=HERE, capture_output=True,
                               text=True, timeout=20).stdout.strip()
        return head + ("+changes" if dirty else "")
    except (OSError, subprocess.SubprocessError):
        return ""


def load(path):
    if not path.is_file():
        return {"version": VERSION, "records": []}
    try:
        data = json.loads(path.read_text(encoding="utf-8"))
    except ValueError as e:
        fail("%s: %s" % (path, e))
    if not isinstance(data, dict) or not isinstance(data.get("records"), list):
        fail('%s: expected {"version": 1, "records": [...]}' % path)
    return data


def save(path, data):
    path.parent.mkdir(parents=True, exist_ok=True)
    tmp = path.with_suffix(".json.tmp")
    tmp.write_text(json.dumps(data, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    tmp.replace(path)


def record(game, where, result, by="", note="", given=None, now=None):
    """add one record for the file as it is now; -> the record"""
    if where not in PLACES:
        fail("--where: one of %s" % ", ".join(PLACES))
    if result not in RESULTS:
        fail("--result: one of %s" % ", ".join(RESULTS))
    by, note = (by or "").strip(), (note or "").strip()
    if where == "3ds" and not by:
        fail("--where 3ds needs --by: the person who ran it on the console (AGENTS.md rule 12)")
    if len(note) > NOTE_MAX or len(by) > 100:
        fail("--note is at most %d characters, --by 100" % NOTE_MAX)
    path, shown = the_file(game, given)
    rec = {"file": shown, "sha256": sha256(path), "size": path.stat().st_size, "where": where, "result": result,
           "by": by, "date": (now or datetime.datetime.now(datetime.timezone.utc)).strftime("%Y-%m-%dT%H:%M:%SZ"),
           "flashporter": flashporter_commit(), "note": note}
    store = game / "tests" / "evidence.json"
    data = load(store)
    data["version"] = VERSION
    data["records"].append(rec)
    save(store, data)
    return rec


def status(game, given=None):
    """-> dict: the current file, and per place the newest record of THIS file (None when there is none)"""
    path, shown = the_file(game, given)
    digest = sha256(path)
    records = [r for r in load(game / "tests" / "evidence.json")["records"] if isinstance(r, dict)]
    mine = [r for r in records if r.get("sha256") == digest]
    places = {}
    for where in PLACES:
        # the newest: by date, and of two in the same second the one written later
        here = [(str(r.get("date", "")), i, r) for i, r in enumerate(mine) if r.get("where") == where]
        places[where] = max(here, key=lambda x: x[:2])[2] if here else None
    return {"file": shown, "sha256": digest, "places": places, "records": len(mine),
            "older_builds": len({r.get("sha256") for r in records} - {digest})}


def show(st, out=sys.stdout):
    out.write("%s  sha256 %s\n" % (st["file"], st["sha256"][:16]))
    for where, r in st["places"].items():
        if r is None:
            out.write("  %-7s not tried with this build\n" % where)
        else:
            out.write("  %-7s %-8s %s%s%s\n" % (where, r.get("result"), r.get("date", "")[:10],
                                               " by " + r["by"] if r.get("by") else "",
                                               ": " + r["note"] if r.get("note") else ""))
    if st["older_builds"]:
        out.write("  (%d older build(s) have records; they do not count for this one)\n" % st["older_builds"])


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--game", required=True, help="the game folder (with port.json)")
    ap.add_argument("--file", help="the build to hash (default: release/<name>.3dsx)")
    sub = ap.add_subparsers(dest="cmd", required=True)
    r = sub.add_parser("record", help="add a record for the build as it is now")
    r.add_argument("--where", required=True, choices=PLACES)
    r.add_argument("--result", required=True, choices=RESULTS)
    r.add_argument("--by", default="", help="who ran it (needed for 3ds)")
    r.add_argument("--note", default="", help="what was played or seen, in a line")
    s = sub.add_parser("show", help="what the current build was tried on")
    s.add_argument("--json", action="store_true")
    c = sub.add_parser("check", help="exit 1 unless each named place has a pass for the current build")
    c.add_argument("--need", default="azahar", help="places, comma separated (default azahar)")
    a = ap.parse_args(argv)
    game = Path(a.game)
    if a.cmd == "record":
        rec = record(game, a.where, a.result, a.by, a.note, a.file)
        print("recorded: %s %s on %s (%s)" % (rec["file"], rec["result"], rec["where"], rec["sha256"][:16]))
        return 0
    st = status(game, a.file)
    if a.cmd == "show":
        if a.json:
            print(json.dumps(st, indent=2, ensure_ascii=False))
        else:
            show(st)
        return 0
    need = [p.strip() for p in a.need.split(",") if p.strip()]
    for p in need:
        if p not in PLACES:
            fail("--need: places from %s" % ", ".join(PLACES))
    missing = [p for p in need if (st["places"][p] or {}).get("result") != "pass"]
    show(st)
    if missing:
        print("FAILED: no pass for this build on %s" % ", ".join(missing))
        return 1
    print("OK: this build has a pass on %s" % ", ".join(need))
    return 0


if __name__ == "__main__":
    sys.exit(main())
