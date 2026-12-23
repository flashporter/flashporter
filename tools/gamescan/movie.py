"""A SWF, or a zip with SWFs in it (Flashpoint's content zips), as a folder that scan.py can read: its ActionScript 3 written out by
tools/as3export, its stage size and frame rate from the file's head. No FFDec, no translation, no build.

    folder, cfg, stage, note = opened(path, keep)      keep: where the written code stays (a second scan does not write it again)
"""
import hashlib
import subprocess
import sys
import zipfile
from pathlib import Path

TOOLS = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(TOOLS / "swfedit"))
import swfedit  # noqa: E402

DO_ABC = {72, 82}
DO_ACTION = {12, 59}


def main_swf(path):
    """-> (name, bytes) of the SWF; of a zip the one Flash runs is taken to be the largest"""
    if path.suffix.lower() != ".zip":
        return path.name, path.read_bytes()
    with zipfile.ZipFile(path) as z:
        movies = [i for i in z.infolist() if i.filename.lower().endswith(".swf")]
        if not movies:
            return None, None
        i = max(movies, key=lambda i: i.file_size)
        return i.filename, z.read(i)


def head(data):
    """-> ((width, height, frames a second), {tag codes})"""
    body = swfedit.decompress(data)
    body = body[1] if isinstance(body, tuple) else body
    body = body[8:] if body[:3] in (b"FWS", b"CWS", b"ZWS") else body
    bits = body[0] >> 3
    n = (5 + 4 * bits + 7) // 8
    whole = int.from_bytes(body[:n], "big")
    edge = []
    for k in range(4):
        v = whole >> (n * 8 - 5 - bits * (k + 1)) & ((1 << bits) - 1)
        edge.append(v - (1 << bits) if bits and v >> (bits - 1) else v)
    rate = int.from_bytes(body[n:n + 2], "little") / 256.0
    codes, at = set(), n + 4
    while at + 2 <= len(body):
        word = int.from_bytes(body[at:at + 2], "little")
        size, at = word & 63, at + 2
        if size == 63:
            size, at = int.from_bytes(body[at:at + 4], "little"), at + 4
        codes.add(word >> 6)
        at += size
        if word >> 6 == 0:
            break
    return ((edge[1] - edge[0]) // 20, (edge[3] - edge[2]) // 20, rate), codes


def opened(path, keep):
    """-> (the folder or None, port.json's part that is known, stage, a note: why not, or what it is)"""
    name, data = main_swf(Path(path))
    if data is None:
        return None, {}, None, "no SWF in it"
    try:
        stage, codes = head(data)
    except Exception as e:  # noqa: BLE001 - a file from anywhere: told, and the next one is read
        return None, {}, None, "not a SWF that can be read (%s: %s)" % (type(e).__name__, e)
    if not codes & DO_ABC:
        return None, {}, stage, "ActionScript 1 or 2" if codes & DO_ACTION else "no program in it"
    folder = Path(keep) / hashlib.sha256(data).hexdigest()[:16]
    if not (folder / "summary.json").exists():
        folder.mkdir(parents=True, exist_ok=True)
        swf = folder / "game.swf"
        swf.write_bytes(data)
        r = subprocess.run([sys.executable, "-E", "-s", str(TOOLS / "as3export/export_as3.py"), str(swf), str(folder), "--no-assets"], stdin=subprocess.DEVNULL,
                           capture_output=True, text=True, errors="replace", cwd=str(TOOLS))
        if r.returncode != 0 or not (folder / "summary.json").exists():
            return None, {}, stage, "its code could not be written out: %s" % (r.stderr or r.stdout).strip()[-200:]
    return folder, {"translated": {"src": "."}}, stage, name
