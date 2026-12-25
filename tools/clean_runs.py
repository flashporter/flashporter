#!/usr/bin/env python3
"""Free the room that finished runs hold in a folder of trials (an agent's scratch folder: 56 GB on 2026-12-25).

    python tools/clean_runs.py FOLDER            what would go, and how much
    python tools/clean_runs.py FOLDER --do       do it (--hours 3: files younger than that stay)

What goes is only what a new run or build makes again: the pictures of PC and Azahar runs (frame_00100_stage.png, *.bmp of
a farm, pictures.tmp), a farm window's copy of a game (.3dsx), object files. Logs, texts, plays (play.txt), saves (.sol),
scripts and sheets stay: "no log is deleted" (the user). A log over 20 MB is packed (.gz) and stays readable (zcat).
A path with flash, film, ask, truth, keep or kept in one of its folders' names, below FOLDER, is left alone, pictures too:
the real Flash Player is recorded once.
"""
import argparse
import collections
import gzip
import os
import re
import shutil
import sys
import time
from pathlib import Path

KEPT = re.compile(r"flash|film|ask|truth|keep|kept", re.I)
RUN_PICTURE = re.compile(r"frame_\d+(_\w+)?\.(png|bmp)")  # (249.png may be a game's own picture: only in a run's frames/)
OBJECTS = {".obj", ".o", ".pdb", ".ilk"}
LOGS = {".log", ".output", ".txt", ".csv"}
PACK_OVER = 20_000_000


def fate(path, size):
    """'go', 'pack' or 'stay' of a file, by its path below the folder"""
    parts, name = path.parts[:-1], path.name.lower()
    suffix = path.suffix.lower()
    if suffix in LOGS:
        return "pack" if size > PACK_OVER else "stay"
    if any(KEPT.search(p) for p in parts):
        return "stay"
    in_farm = bool(parts) and parts[0].lower().startswith("farm")
    if name == "pictures.tmp" or suffix in OBJECTS or RUN_PICTURE.fullmatch(name):
        return "go"
    if parts and parts[-1] == "frames" and re.fullmatch(r"\d+\.png", name):
        return "go"
    if in_farm and suffix in (".3dsx", ".bmp"):
        return "go"
    return "stay"


def files(folder):
    stack = [folder]
    while stack:
        try:
            with os.scandir(stack.pop()) as entries:
                for e in entries:
                    if e.is_dir(follow_symlinks=False) and not e.is_junction() if hasattr(e, "is_junction") else e.is_dir(follow_symlinks=False):
                        stack.append(e.path)
                    elif e.is_file(follow_symlinks=False):
                        yield Path(e.path), e.stat(follow_symlinks=False)
        except OSError:
            continue


def pack(path):
    """path -> path.gz, the original gone only after the whole packed file reads back at its size"""
    out = path.with_name(path.name + ".gz")
    with open(path, "rb") as src, gzip.open(out, "wb", compresslevel=3) as dst:
        shutil.copyfileobj(src, dst, 1 << 20)
    size = 0
    with gzip.open(out, "rb") as f:
        while block := f.read(1 << 20):
            size += len(block)
    if size != path.stat().st_size:
        out.unlink()
        return 0
    path.unlink()
    return size - out.stat().st_size


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("folder", type=Path)
    ap.add_argument("--do", action="store_true")
    ap.add_argument("--hours", type=float, default=3)
    a = ap.parse_args(argv)
    if not a.folder.is_dir():
        ap.error("no folder %s" % a.folder)
    if any((p / ".git").exists() for p in (a.folder.resolve(), *a.folder.resolve().parents)):
        ap.error("%s is in a repository: this is for trials only" % a.folder)
    young = time.time() - a.hours * 3600
    sizes, freed, failed = collections.defaultdict(collections.Counter), 0, 0
    for path, stat in list(files(a.folder)):
        what = "young" if stat.st_mtime > young else fate(path.relative_to(a.folder), stat.st_size)
        sizes[what][path.suffix.lower() or "-"] += stat.st_size
        if a.do and what in ("go", "pack"):
            try:
                if what == "pack":
                    freed += pack(path)
                else:
                    path.unlink()
                    freed += stat.st_size
            except OSError:
                failed += 1
    for what in ("go", "pack", "stay", "young"):
        print("%-5s %8.1f MB  %s" % (what, sum(sizes[what].values()) / 1e6, ", ".join("%s %.0f" % (k, v / 1e6) for k, v in sizes[what].most_common(8))))
    print("freed %.1f MB, %d files in use" % (freed / 1e6, failed) if a.do else "nothing changed (--do)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
