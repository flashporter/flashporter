"""A SWF, or a zip with SWFs in it (Flashpoint's content zips), as a folder that faults.py can read: its ActionScript 3 written out by
tools/as3export, its stage size and frame rate from the file's head. No FFDec, no translation, no build.

    folder, cfg, stage, note = opened(path, keep)      keep: where the written code stays (a second scan does not write it again)
"""
import hashlib
import shutil
import subprocess
import sys
import zipfile
from pathlib import Path

TOOLS = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(TOOLS / "swfedit"), str(TOOLS)]
import flashpoint  # noqa: E402
import swfedit  # noqa: E402

def of_tool(*folders):
    """a number for the tools as they are: code written by an older one is written again"""
    h = hashlib.sha256()
    for f in sorted(p for d in folders for p in (TOOLS / d).glob("*.py") if not p.name.startswith("test_")):
        h.update(f.read_bytes())
    return h.hexdigest()


DO_ABC = {72, 82}
DO_ACTION = {12, 59}
KEEP = TOOLS.parent / "out" / "swf_code"  # the code of the SWFs read so far


def main_swf(path):
    """-> (name, bytes) of the SWF; of a zip the one that Flashpoint starts (tools/flashpoint.py)"""
    if path.suffix.lower() != ".zip":
        return path.name, path.read_bytes()
    with zipfile.ZipFile(path) as z:
        name = flashpoint.read(path).main
        if name is None:  # not Flashpoint's: the largest
            name = max((i for i in z.infolist() if i.filename.lower().endswith(".swf")), key=lambda i: i.file_size, default=None)
        return (None, None) if name is None else (getattr(name, "filename", name), z.read(name))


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


def old_code(data, keep):
    """the actions of an ActionScript 1 or 2 movie as text (tools/as2export) -> the folder, or None"""
    folder = Path(keep) / hashlib.sha256(data).hexdigest()[:16] / "as2"
    tool = of_tool("as2export", "swfedit")
    if not (folder / "done").exists() or (folder / "done").read_text() != tool:
        shutil.rmtree(folder, ignore_errors=True)
        folder.mkdir(parents=True, exist_ok=True)
        swf = folder.parent / "game.swf"
        swf.write_bytes(data)
        subprocess.run([sys.executable, "-E", "-s", str(TOOLS / "as2export/export_as2.py"), str(swf), str(folder)], stdin=subprocess.DEVNULL,
                       capture_output=True, text=True, errors="replace", cwd=str(TOOLS))
        if next(folder.glob("*.as"), None) is None:
            return None
        (folder / "done").write_text(tool)
    return folder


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
        if not codes & DO_ACTION and 39 not in codes:
            return None, {}, stage, "no program in it"
        folder = old_code(data, keep)
        return folder, {"avm1": {}}, stage, name if folder else "its actions could not be written out"
    folder = Path(keep) / hashlib.sha256(data).hexdigest()[:16]
    tool, done = of_tool("as3export", "abcdump", "swfedit"), folder / "done"
    if not done.exists() or done.read_text() != tool:
        shutil.rmtree(folder, ignore_errors=True)
        folder.mkdir(parents=True, exist_ok=True)
        swf = folder / "game.swf"
        swf.write_bytes(data)
        r = subprocess.run([sys.executable, "-E", "-s", str(TOOLS / "as3export/export_as3.py"), str(swf), str(folder), "--no-assets"], stdin=subprocess.DEVNULL,
                           capture_output=True, text=True, errors="replace", cwd=str(TOOLS))
        if r.returncode != 0 or not (folder / "summary.json").exists():
            return None, {}, stage, "its code could not be written out: %s" % (r.stderr or r.stdout).strip()[-200:]
        done.write_text(tool)
    return folder, {"translated": {"src": "."}}, stage, name
