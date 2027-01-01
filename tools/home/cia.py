"""The .cia of a game (port.py cia): the same ELF and romfs as the .3dsx, with a banner for the HOME menu.

Two tools that devkitPro does not bring make it: makerom (3DSGuy/Project_CTR) and bannertool. They are looked for in
the environment variables MAKEROM and BANNERTOOL, on PATH, and below %LOCALAPPDATA%/Programs/ctr-tools.

A title needs a number of its own: two games with the same one replace each other on the console. It is made from the
game's name (title_id), in the range homebrew uses, so it stays the same from build to build and an update goes over the
old version. port.json may set it: "3ds": {"cia": {"unique_id": "0xFB123", "product_code": "CTR-P-ABCD"}}.
Saves are on the SD card in the game's folder as for the .3dsx: both programs use the same ones.
"""
import os
import shutil
import struct
import subprocess
import wave
import zlib
from pathlib import Path

TOOLS = Path(__file__).resolve().parent
ID_FIRST, ID_COUNT = 0xF8000, 0x8000  # homebrew's range of unique IDs: 0xF8000 - 0xFFFFF
SMDH_TITLES, SMDH_TITLE_SIZE, SMDH_FLAGS = 8, 0x200, 0x2028
FLAG_VISIBLE, FLAG_3D, FLAG_RECORD_USAGE = 0x1, 0x4, 0x100


class CiaError(Exception):
    pass


def find_tool(name):
    """the program's path, or None"""
    own = os.environ.get(name.upper())
    if own and Path(own).exists():
        return own
    on_path = shutil.which(name)
    if on_path:
        return on_path
    base = Path(os.path.expandvars("%LOCALAPPDATA%")) / "Programs/ctr-tools"
    if base.is_dir():
        for f in sorted(base.rglob(name + (".exe" if os.name == "nt" else ""))):
            return str(f)
    return None


def title_id(name, cfg=None):
    """(unique ID, product code) of a game"""
    cfg = cfg or {}
    uid = cfg.get("unique_id")
    uid = int(uid, 16) if isinstance(uid, str) else uid if uid is not None else ID_FIRST + zlib.crc32(name.encode()) % ID_COUNT
    if not ID_FIRST <= uid < ID_FIRST + ID_COUNT:
        raise CiaError("unique_id 0x%X is outside of homebrew's range 0x%X - 0x%X" % (uid, ID_FIRST, ID_FIRST + ID_COUNT - 1))
    digits, n, code = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ", uid - ID_FIRST, ""
    for _ in range(4):
        code = digits[n % 36] + code
        n //= 36
    return uid, cfg.get("product_code", "CTR-P-" + code)


def home_smdh(src, dst, title, author):
    """the .3dsx's SMDH for the HOME menu: the title alone as the long text, shown on the HOME menu, 3D allowed"""
    d = bytearray(Path(src).read_bytes())
    if d[:4] != b"SMDH" or len(d) != 0x36C0:
        raise CiaError("%s is not an SMDH file" % src)

    def put(at, text, size):
        raw = text.encode("utf-16-le")[:size - 2]
        d[at:at + size] = raw.ljust(size, b"\0")

    for lang in range(16):
        at = SMDH_TITLES + lang * SMDH_TITLE_SIZE
        put(at, title, 0x80)
        put(at + 0x80, title, 0x100)
        put(at + 0x180, author, 0x80)
    struct.pack_into("<I", d, SMDH_FLAGS, FLAG_VISIBLE | FLAG_3D | FLAG_RECORD_USAGE)
    Path(dst).write_bytes(d)


def rsf(uid, code, title, romfs):
    """the settings file for makerom. Its title is at most 8 plain characters (the HOME menu shows the SMDH's)"""
    short = "".join(c for c in title if c.isascii() and (c.isalnum() or c == " ")).strip()[:8].strip() or "game"
    text = (TOOLS / "cia.rsf").read_text(encoding="utf-8")
    return text.replace("@TITLE@", short).replace("@CODE@", code).replace("@ID@", "0x%05X" % uid).replace("@ROMFS@", Path(romfs).as_posix())


def call(cmd):
    r = subprocess.run([str(c) for c in cmd], capture_output=True, text=True, errors="replace")
    if r.returncode != 0:
        raise CiaError("%s failed: %s" % (Path(str(cmd[0])).name, (r.stdout + r.stderr).strip()[-800:]))


def banner_sound(own, out):
    """the banner's sound: the game's home/3ds/banner.wav (home_art.py makes it), else half a second of silence, since a banner
    must have one. The HOME menu plays 16 bits, both channels, at most 3 seconds; it is silent about anything else, so that is
    an error here"""
    if not Path(own).exists():
        with wave.open(str(out), "wb") as w:
            w.setnchannels(2)
            w.setsampwidth(2)
            w.setframerate(32728)
            w.writeframes(bytes(16364 * 4))
        return
    try:
        with wave.open(str(own), "rb") as w:
            is_ok = w.getnchannels() == 2 and w.getsampwidth() == 2 and 0 < w.getnframes() <= 3 * w.getframerate()
    except (wave.Error, EOFError) as e:
        raise CiaError("%s: %s" % (own, e))
    if not is_ok:
        raise CiaError("%s: 16 bits, stereo and at most 3 seconds, or the HOME menu does not play it (port.py icon makes it from "
                       "art.json's \"sound\")" % own)
    shutil.copyfile(own, out)


def make(out, elf, smdh, romfs, banner_png, work, name, title, author, cfg):
    """out: <name>.cia, or <name>.cxi (the program without the installer's wrapping)"""
    makerom, bannertool = find_tool("makerom"), find_tool("bannertool")
    if not makerom or not bannertool:
        raise CiaError("no %s: put it on PATH or into %%LOCALAPPDATA%%/Programs/ctr-tools (tools/home/cia.py says which)"
                       % " and no ".join(n for n, p in (("makerom", makerom), ("bannertool", bannertool)) if not p))
    if not Path(banner_png).exists():
        raise CiaError("%s is missing: write home/3ds/art.json and run port.py icon (tools/home/home_art.py), or draw one (256x128)" % banner_png)
    uid, code = title_id(name, cfg)
    work = Path(work)
    icon, bnr, wav, spec = work / "home.smdh", work / "banner.bnr", work / "banner.wav", work / "cia.rsf"
    home_smdh(smdh, icon, title, author)
    banner_sound(Path(banner_png).with_suffix(".wav"), wav)
    call([bannertool, "makebanner", "-i", banner_png, "-a", wav, "-o", bnr])
    spec.write_text(rsf(uid, code, title, romfs), encoding="utf-8")
    out = Path(out)
    part = out.with_name(out.name + ".part")  # a build that stops leaves the old file
    call([makerom, "-f", "cia" if out.suffix == ".cia" else "ncch", "-o", part, "-elf", elf, "-rsf", spec, "-icon", icon,
          "-banner", bnr, "-target", "t", "-exefslogo"])
    os.replace(part, out)
    return {"id": uid, "code": code}
