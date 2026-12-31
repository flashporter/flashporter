#!/usr/bin/env python3
"""What a game will ask for next (flash/foresee.h): assets/foresee.txt from the files that plays on the PC asked for.

tools/port.py check runs the PC program with FLASH_FILES_LOG=<file>: a line "frame name" for each picture and font that is asked for.
A file counts when a play asks for it for the first time. Files asked for within GAP frames of each other are one scene."""

GAP = 15  # frames without a new file that end a scene


def scenes(log):
    """[[name, ...], ...] of one play's log"""
    out, seen, last = [], set(), None
    for line in log.splitlines():
        frame, _space, name = line.partition(" ")
        if not name or name in seen or not frame.isdigit():
            continue
        seen.add(name)
        if last is None or int(frame) - last > GAP:
            out.append([])
        out[-1].append(name)
        last = int(frame)
    return out


def text(logs):
    """foresee.txt: the plays one after another, the one with the most files first. A play that adds no file of its own is left out"""
    plays = sorted((scenes(log) for log in logs), key=lambda p: -sum(map(len, p)))
    said, kept = set(), []
    for play in plays:
        names = {n for scene in play for n in scene}
        if len(play) > 1 and not names <= said:
            said |= names
            kept.append("\n\n".join("\n".join(scene) for scene in play))
    return "\n--\n".join(kept) + "\n" if kept else ""


def write(logs, path):
    """the logs that are there, into path. Nothing learned: no file"""
    made = text([f.read_text(encoding="utf-8", errors="replace") for f in logs if f.is_file()])
    if made:
        path.write_text(made, encoding="utf-8", newline="\n")
    elif path.exists():
        path.unlink()
    return made.count("\n\n") + 1 if made else 0
