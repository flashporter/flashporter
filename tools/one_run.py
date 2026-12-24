"""One run at a time in a folder: a second run (another session, another window) waits for the first.

Two at once emptied each other's build folder and gave results that were wrong for both (2026-12-24: "crashed?" for a
test that was right). Used by run_tests.py (its build folder), port.py (a game's build) and all_games.py.
"""
import os
import time
from pathlib import Path


def only_run(path, what):
    """the open file: keep it while the work goes on (the system lets it go with the program, however that ends)"""
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    f = open(path, "a+b")
    said = False
    while True:
        try:
            f.seek(0)
            if os.name == "nt":
                import msvcrt
                msvcrt.locking(f.fileno(), msvcrt.LK_NBLCK, 1)
            else:
                import fcntl
                fcntl.flock(f, fcntl.LOCK_EX | fcntl.LOCK_NB)
            return f
        except OSError:
            if not said:
                print("another run uses %s: waiting for it" % what, flush=True)
                said = True
            time.sleep(1)
