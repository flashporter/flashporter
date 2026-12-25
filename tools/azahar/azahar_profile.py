#!/usr/bin/env python3
"""Where the 3DS time goes: samples the game running in Azahar through the emulator's GDB server.

The PC profile (--profile 1) does not show the console: a frame that costs 0.06 ms on the PC costs
16-30 ms on the 3DS (other CPU, newlib malloc, VFP doubles, uncached memory). This stops the emulated
console ~100 times a second, reads the program counter and the return address of the thread that runs,
and names both with the ELF's symbols:

    python tools/azahar/azahar_profile.py --game ../kingdom [--script soak.txt] [--skip 30] [--seconds 40]

It deploys nothing: run `port.py ... build deploy` first. The game runs as usual (tools/azahar/azahar_shot.ps1
with -GdbStub: Azahar waits for this script to connect, then the game starts). --skip: seconds to let
it run before sampling (loading); then --seconds of samples. Output: the functions where the console
was (self time), and the callers (by the return address; the caller of a leaf function).
"""
import argparse
import bisect
import collections
import json
import re
import os
import shutil
import socket
import subprocess
import time
from pathlib import Path

ENG = Path(__file__).resolve().parents[2]


def nm_path(cfg):
    root = os.environ.get("DEVKITPRO") or (cfg or {}).get("devkitpro")
    if root:
        arm = Path(root) / "devkitARM"
    else:
        arm = Path(os.environ.get("DEVKITARM", r"C:\devkitPro\devkitARM"))
    return arm / "bin" / ("arm-none-eabi-nm.exe" if os.name == "nt" else "arm-none-eabi-nm")


def starter_text(log):
    """the last lines azahar_shot.ps1 wrote (its log file), for an error message"""
    if log is None or not Path(log).exists():
        return "(no output)"
    lines = Path(log).read_text(encoding="utf-8", errors="replace").splitlines()
    return "\n".join("  " + l for l in lines[-15:]) or "(no output)"


class Gdb:
    def __init__(self, port, starter=None, starter_log=None):
        """starter: the azahar_shot.ps1 process. When it ends before the port opens (another Azahar running, the
        game not found...) its own message is shown, not only "no GDB server" (its output was thrown away, and a
        refused run looked like an emulator that does not answer, 2026-12-10)"""
        last = None
        for _ in range(240):  # Azahar opens the port once the game is loaded
            try:
                self.s = socket.create_connection(("127.0.0.1", port), timeout=5)
                break
            except OSError as e:
                last = e
                if starter is not None and starter.poll() is not None:
                    raise SystemExit("azahar_shot.ps1 ended (exit %d) before the GDB server opened:\n%s"
                                     % (starter.returncode, starter_text(starter_log)))
                time.sleep(0.25)
        else:
            raise SystemExit("no GDB server on port %d: %s\nazahar_shot.ps1 so far:\n%s" % (port, last, starter_text(starter_log)))
        self.s.settimeout(10)
        self.buf = b""

    def _read(self):
        while True:
            if b"$" in self.buf:
                start = self.buf.index(b"$")
                if b"#" in self.buf[start:]:
                    end = self.buf.index(b"#", start)
                    if len(self.buf) >= end + 3:
                        data = self.buf[start + 1:end]
                        self.buf = self.buf[end + 3:]
                        self.s.sendall(b"+")
                        return data.decode("latin1")
            chunk = self.s.recv(65536)
            if not chunk:
                raise SystemExit("GDB server closed the connection")
            self.buf += chunk

    def send(self, cmd, reply=True):
        body = cmd.encode("latin1")
        self.s.sendall(b"$" + body + b"#" + ("%02x" % (sum(body) & 0xFF)).encode())
        return self._read() if reply else None

    def interrupt(self):
        self.s.sendall(b"\x03")
        return self._read()


def symbols(elf, cfg=None):
    out = subprocess.run([str(nm_path(cfg)), "-n", "--defined-only", "-C", str(elf)], capture_output=True, text=True).stdout
    addrs, names = [], []
    for line in out.splitlines():
        parts = line.split(None, 2)
        if len(parts) == 3 and parts[1] in "tTwW":
            addrs.append(int(parts[0], 16))
            names.append(parts[2])
    return addrs, names


def source_lines(elf, cfg, addresses):
    """{address: "file:line", with the function it was inlined into the sampled one from}"""
    nm = str(nm_path(cfg))
    tool = nm[:nm.rindex("nm")] + "addr2line" + nm[nm.rindex("nm") + 2:]
    lines = {}
    addresses = sorted(addresses)
    for i in range(0, len(addresses), 500):
        part = addresses[i:i + 500]
        out = subprocess.run([tool, "-s", "-f", "-e", str(elf)] + ["%x" % x for x in part], capture_output=True, text=True).stdout.splitlines()
        for k, x in enumerate(part):
            lines[x] = "%s  %s" % (out[2 * k + 1].split(" (")[0], out[2 * k]) if 2 * k + 1 < len(out) else "?"
    return lines


def name_of(table, a):
    addrs, names = table
    i = bisect.bisect_right(addrs, a) - 1
    return names[i] if i >= 0 else "?%08x" % a


class saves_kept:
    """The saves of the game's folder on the card are put aside for the run and back afterwards. A run that was stopped in the middle left
    its copy: the next one puts that back first (a script had written over Super Mario 63's save, 2026-12-25)"""

    def __init__(self, sd, kept):
        self.sd, self.kept = sd, kept

    def put_back(self):
        for f in self.sd.glob("*.sol*"):
            f.unlink()
        for f in self.kept.glob("*.sol*"):
            shutil.copy2(f, self.sd / f.name)
        shutil.rmtree(self.kept)

    def __enter__(self):
        if (self.kept / "all").exists():
            self.put_back()
        elif self.kept.exists():
            shutil.rmtree(self.kept)
        if self.sd.exists():
            self.kept.mkdir(parents=True)
            for f in self.sd.glob("*.sol*"):
                shutil.copy2(f, self.kept / f.name)
            (self.kept / "all").touch()  # (without it the copying itself was stopped: the card has them)

    def __exit__(self, *why):
        if self.kept.exists():
            self.put_back()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--game", help="the game folder (port.json); or --product and --elf")
    ap.add_argument("--product", help="the .3dsx name in sdmc/3ds (without --game)")
    ap.add_argument("--elf", help="its ELF file (without --game)")
    ap.add_argument("--data-dir", help="its folder in sdmc/3ds (autotest.txt, runtime.log) when not the .3dsx name")
    ap.add_argument("--script", help="autotest script (default: the game's play script)")
    ap.add_argument("--skip", type=float, default=20)
    ap.add_argument("--seconds", type=float, default=30)
    ap.add_argument("--frames", metavar="FROM-TO", help="instead of --skip and --seconds: while the game is between these frames (runtime.log"
                    " tells its frame about once in 60)")
    ap.add_argument("--rate", type=float, default=100, help="samples a second")
    ap.add_argument("--port", type=int, default=24689)
    ap.add_argument("--top", type=int, default=40)
    ap.add_argument("--catch", action="store_true", help="no sampling: run until the console stops by itself (a crash,"
                    " abort, breakpoint) and print where, with the return addresses found on the stack")
    ap.add_argument("--lines", metavar="FUNCTION", help="also: the source lines of this function where the samples were")
    a = ap.parse_args()
    first, last = (int(v) for v in a.frames.split("-")) if a.frames else (0, 0)
    if a.frames:
        a.skip, a.seconds = 540, 300
    if a.game:
        game = Path(a.game).resolve()
        cfg = json.loads((game / "port.json").read_text())
        name = cfg["name"]
        elf = game / "build" / "translated" / "3ds" / (name + ".elf")
    else:
        game, cfg, name, elf = None, {}, a.product, Path(a.elf)
    if not elf.exists():
        raise SystemExit("no %s: build first" % elf)
    table = symbols(elf, cfg)
    script = Path(a.script) if a.script else None
    if script is not None and not script.is_absolute() and not script.exists() and game is not None and (game / script).exists():
        script = game / script  # as port.py azahar --script: a path in the game's folder
    if script is not None and not script.exists():
        raise SystemExit("no script %s (here or in the game's folder)" % a.script)
    if script is None and game is not None:
        for n in ("tests/play_translated.txt", "tests/play.txt"):
            if (game / n).exists():
                script = game / n
                break
    data_root = cfg.get("data_root", "sdmc:/3ds/" + name)
    data_dir = a.data_dir or data_root.rstrip("/").split("/")[-1]
    sd_root = os.path.expandvars(cfg.get("azahar_sdmc", "%APPDATA%/Azahar/sdmc"))
    cmd = ["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", str(ENG / "tools" / "azahar" / "azahar_shot.ps1"),
           "-Product", name, "-DataDir", data_dir, "-Wait", str(int(a.skip + a.seconds + 30)), "-GdbStub",
           "-SdRoot", sd_root, "-Out", str(ENG / "out" / "azahar_profile.png")]
    if cfg.get("azahar_exe"):
        cmd += ["-Azahar", os.path.expandvars(cfg["azahar_exe"])]
    if script is not None:
        cmd += ["-ScriptFile", str(script)]
    log = Path(sd_root) / "3ds" / data_dir / "runtime.log"
    started = time.time()

    def frame_now():
        """the last frame that this run's log tells of"""
        try:
            if log.stat().st_mtime < started:
                return 0
            with open(log, "rb") as f:
                f.seek(max(0, log.stat().st_size - 20000))
                seen = re.findall(rb"^(?:frames| *slow frame) (\d+)", f.read(), re.M)
        except OSError:
            return 0
        return max(map(int, seen)) if seen else 0

    shot_log = ENG / "out" / "azahar_profile_shot.log"
    shot_log.parent.mkdir(parents=True, exist_ok=True)
    saves = saves_kept(log.parent, ENG / "out" / "azahar_profile_saves" / data_dir)
    saves.__enter__()
    with open(shot_log, "w", encoding="utf-8") as out:
        shot = subprocess.Popen(cmd, stdout=out, stderr=subprocess.STDOUT)
    try:
        g = Gdb(a.port, shot, shot_log)
        g.send("?")
        if a.catch:  # a program that ends by itself passes one of these (abort: an uncaught error, OUT OF MEMORY)
            addrs, names = table
            for want in ("abort", "_exit", "exit", "svcExitProcess", "__assert_func", "svcBreak"):
                if want in names:
                    r = g.send("Z0,%x,4" % addrs[names.index(want)])
                    print("breakpoint", want, r or "(not supported)")
        g.send("c", reply=False)
        if a.catch:
            g.s.settimeout(a.skip + a.seconds)
            try:
                stop = g._read()
            except socket.timeout:
                print("no stop within %.0f s" % (a.skip + a.seconds))
                return
            regs = g.send("g")
            def reg(k):
                return int.from_bytes(bytes.fromhex(regs[k * 8:k * 8 + 8]), "little")
            print("stopped:", stop[:80])
            for k, label in ((15, "pc"), (14, "lr")):
                print("  %s %08x %s" % (label, reg(k), name_of(table, reg(k) & ~1)))
            sp = reg(13)
            mem = g.send("m%x,%x" % (sp, 4096))
            lo, hi = table[0][0], table[0][-1]
            shown = 0
            for off in range(0, len(mem) // 8):
                w = int.from_bytes(bytes.fromhex(mem[off * 8:off * 8 + 8]), "little")
                if lo <= w <= hi and shown < 40:
                    print("  stack+%04x %08x %s" % (off * 4, w, name_of(table, w & ~1)))
                    shown += 1
            g.send("D")
            return
        # (from a line of the log before the first frame on: one endless frame writes none, and it was over when its number was seen)
        waited = time.time() + a.skip
        while time.time() < waited and (not a.frames or frame_now() <= max(0, first - 60)):
            time.sleep(0.2 if a.frames else max(0, waited - time.time()))
        self_count = collections.Counter()
        pair_count = collections.Counter()
        places = collections.Counter()
        n = 0
        end = time.time() + a.seconds
        while time.time() < end:
            if a.frames and n % 20 == 0 and frame_now() >= last:
                break
            time.sleep(1.0 / a.rate)
            g.interrupt()
            regs = g.send("g")
            if len(regs) < 16 * 8:
                g.send("c", reply=False)
                continue
            def reg(k):
                return int.from_bytes(bytes.fromhex(regs[k * 8:k * 8 + 8]), "little")
            pc, lr = reg(15), reg(14) & ~1
            f = name_of(table, pc)
            self_count[f] += 1
            if a.lines is not None and f == a.lines:
                places[pc] += 1
            lo, hi = table[0][0], table[0][-1]
            caller = name_of(table, lr) if lo <= lr < hi else None
            if caller is None or caller == f:
                # LR used as a scratch register (memset, hand-written code): the first code address on
                # the stack instead (a guess: a return address saved by the caller)
                try:
                    mem = g.send("m%x,%x" % (reg(13), 256))
                    for k in range(len(mem) // 8):
                        w = int.from_bytes(bytes.fromhex(mem[k * 8:k * 8 + 8]), "little") & ~1
                        if lo <= w < hi and name_of(table, w) != f:
                            caller = "~" + name_of(table, w)
                            break
                except Exception:
                    pass
            pair_count[(f, caller or "?")] += 1
            n += 1
            g.send("c", reply=False)
        try:
            g.interrupt()
            g.send("D")
        except Exception:
            pass
    finally:
        shot.wait()
        saves.__exit__()
    print("%d samples over %.0f s (%s)" % (n, a.seconds, name))
    print("self time:")
    for f, c in self_count.most_common(a.top):
        print("  %5.1f%%  %s" % (100.0 * c / max(n, 1), f))
    print("function <- caller (return address):")
    for (f, c2), c in pair_count.most_common(a.top):
        print("  %5.1f%%  %s  <-  %s" % (100.0 * c / max(n, 1), f, c2))
    if a.lines is not None:
        where = source_lines(elf, cfg, places)
        by_line = collections.Counter()
        for pc, c in places.items():
            by_line[where[pc]] += c
        print("source lines of %s:" % a.lines)
        for line, c in by_line.most_common(a.top):
            print("  %5.1f%%  %s" % (100.0 * c / max(n, 1), line))


if __name__ == "__main__":
    main()
