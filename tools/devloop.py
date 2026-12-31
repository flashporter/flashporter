#!/usr/bin/env python3
"""Sends builds to the Dev Loop receiver on a 3DS, runs them and fetches the results.

First time:
  pair <address> <code>      both are on the 3DS's screen
  allow <first> <last>       the unique IDs that `install` may replace, for example: allow F7E00 F7EFF

Then:
  ping
  put <file> <card path>
  get <card path> <file>
  rm <card path>
  run <card path>
  install <build.cia> [/cias/name.cia]
  play <build.3dsx> <card path> [--put file=card] [--get card=file] [--wait seconds]
      Sends the build and the --put files, starts it, waits until the receiver is back and fetches the --get files.
      It then removes the --put files, so a test script can't run in your normal game. It never replaces a --put file.

Card paths are under /3ds/, or /cias/ for .cia files. DEVLOOP_HOST overrides the paired address."""
# SPDX-License-Identifier: MIT
import argparse
import os
import socket
import struct
import sys
import time

CONFIG = os.environ.get('DEVLOOP_CONFIG') or os.path.expanduser('~/.config/devloop-3ds')
FROZE = '/3ds/devloop.froze'  # left by devloop_watchdog.h
PORT = int(os.environ.get('DEVLOOP_PORT', 5050))
WHY = {1: 'path not allowed', 2: 'card error', 3: 'no such file', 4: 'the console has no homebrew loader', 5: 'unknown command'}
STEPS = {1: "the CIA can't be read", 2: 'this is not a good CIA',
         3: 'its unique ID is not in the allowed range (see `allow`)', 4: "the install can't start",
         5: 'the install broke off', 6: "the install can't be finished", 7: 'the title is not there afterwards'}


class Refused(Exception):
    pass


def read(path):
    with open(path, 'rb') as f:
        return f.read()


def write(path, data):
    with open(path, 'wb') as f:
        f.write(data)


def setting(name):
    try:
        return read(os.path.join(CONFIG, name)).strip()
    except FileNotFoundError:
        raise Refused('not paired yet: devloop.py pair <address> <code>') from None


PIECE = 1 << 16


def crawls(rates):
    """the speeds of an upload, one for each ten seconds or so: it was fast, and has been under an eighth of that for a minute.
    Seen on a real 3DS (2026-12-31): a 169 MB game went out for 34 minutes; with it on the card 2 MB took 59.9 s to write, with
    it removed 2.7 s, and 1.9 s to read both times. Why is unknown: the card had 10 GB free"""
    return len(rates) > 6 and max(rates[-6:]) < max(rates) / 8


def ask(cmd, path='', data=b'', timeout=30, host=None, key=None):
    host = host or os.environ.get('DEVLOOP_HOST') or setting('host').decode()
    key, p = key or setting('key'), path.encode()
    with socket.create_connection((host, PORT), timeout=5) as s:
        s.settimeout(timeout)
        s.sendall(key.ljust(32, b'\0') + cmd.encode() + bytes(3) + struct.pack('<II', len(p), len(data)) + p)
        t = since = time.time()
        told, sent, rates = 0, 0, []
        for at in range(0, len(data), PIECE):  # in pieces: a stop shows after one timeout, not after the whole file's
            s.settimeout(min(timeout, 120))
            s.sendall(data[at:at + PIECE])
            done = min(at + PIECE, len(data))
            now = time.time()
            if len(data) > 256 * PIECE and (done * 10 // len(data) > told or now - since >= 10):
                told = done * 10 // len(data)
                print(f'  {done * 100 // len(data)} % of {len(data) >> 20} MB, {done / 1024 / max(now - t, .001):.0f} KB/s; '
                      f'the last {now - since:.0f} s {(done - sent) / 1024 / max(now - since, .001):.0f} KB/s', flush=True)
                rates.append((done - sent) / max(now - since, .001))
                since, sent = now, done
                if crawls(rates):
                    raise Refused(f'{path}: stopped at {done * 100 // len(data)} %: the card takes {rates[-1] / 1024:.0f} KB/s, '
                                  f'it took {max(rates) / 1024:.0f}. Time a small file with put before anything is measured in a game')
        s.settimeout(timeout)

        def take(n):
            b = bytearray()
            while len(b) < n:
                c = s.recv(min(65536, n - len(b)))
                if not c:
                    raise ConnectionError('the 3DS closed the connection (wrong pairing code?)')
                b += c
            return bytes(b)

        status, size = struct.unpack('<II', take(8))
        if status:
            raise Refused(f'{path}: {WHY.get(status, status)}')
        return take(size)


def ping(**kw):
    """The receiver's start time (it changes with every start) and the Wi-Fi strength."""
    a, b, wifi = struct.unpack('<III', ask('P', timeout=5, **kw))
    return a | b << 32, wifi


def pair(host, code):
    key = code.replace('-', '').lower().encode()
    if not (8 <= len(key) <= 32 and key.isalnum()):
        raise Refused('the code is the one after "Pairing code:" on the 3DS')
    ping(host=host, key=key)
    os.makedirs(CONFIG, exist_ok=True)
    fd = os.open(os.path.join(CONFIG, 'key'), os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600)
    with os.fdopen(fd, 'wb') as f:
        f.write(key)
    write(os.path.join(CONFIG, 'host'), host.encode())
    print('paired with', host)


def allow(first, last):
    lo, hi = int(first, 16), int(last, 16)
    if not 0 <= lo <= hi <= 0xFFFFF:
        raise Refused('two unique IDs in hex, the lower one first, up to FFFFF')
    ask('W', '/3ds/devloop.ids', f'{lo:05X} {hi:05X}\n'.encode())
    print(f'install may now add or replace the titles {lo:05X} to {hi:05X}')


def put(src, dst):
    if not dst.startswith(('/3ds/', '/cias/')) or '..' in dst or dst.endswith('/'):
        raise Refused(f'{dst}: {WHY[1]}')  # checked here too: a refusal in the middle of a big upload can get lost
    d, t = read(src), time.time()
    ask('W', dst, d, timeout=60 + len(d) / 50000)  # a full card can be slow
    print(f'sent {dst}: {len(d)} bytes, {len(d) / 1024 / max(time.time() - t, .001):.0f} KB/s')


def install(src, dst=None):
    dst, t = dst or '/cias/' + os.path.basename(src), time.time()
    if not dst.startswith('/cias/') or not dst.endswith('.cia'):
        raise Refused(f'{dst}: a CIA goes to /cias/')
    put(src, dst)
    rc, step, title, version, size, there, _ = struct.unpack('<IIQIIII', ask('I', dst, timeout=900))
    if step:
        raise Refused(f'{dst}: {STEPS.get(step, step)} (title {title:016x}, result {rc:08x})')
    if size != os.path.getsize(src):
        raise Refused(f'{dst}: the console installed {size} bytes')
    print(f'installed {"over the old version" if there else "for the first time"}: title {title:016x}, '
          f'version {version >> 10}.{version >> 4 & 63}.{version & 15}, {time.time() - t:.0f} s in all')


def exists(path):
    try:
        ask('R', path)
        return True
    except Refused:
        return False


def frozen():
    """The note a test build's watchdog left (freeze or crash) before it restarted the console, or None."""
    try:
        return ask('R', FROZE).decode(errors='replace').strip()
    except Refused as e:
        if str(e).endswith(WHY[3]):
            return None
        raise


def verdict(note):
    """What the note says: whether it was a crash or a freeze, and the details."""
    crash = note.startswith('CRASH ')
    return ('crashed', note[6:]) if crash else ('froze', note)


def play(build, path, puts, gets, wait):
    boot, _ = ping()
    note = frozen()
    if note is not None:  # its log is still there; a new run would replace it
        what, details = verdict(note)
        raise Refused(f'an earlier run {what} and restarted the 3DS: {details}. Fetch its log, then: devloop.py rm {FROZE}')
    for _, card in puts:
        if exists(card):
            raise Refused(f'{card} is already on the card; not replacing it')
    put(build, path)
    done, failed = [], False
    try:
        for src, card in puts:
            put(src, card)
            done.append(card)
        ask('X', path)
        t = time.time()
        print('started', path)
        while True:
            time.sleep(1)
            try:
                if ping()[0] != boot:
                    break
            except OSError:
                pass
            if time.time() - t > wait:
                raise Refused(f'not back after {wait} s: look at the 3DS')
        note = frozen()
        if note is None:
            print(f'back after {time.time() - t:.0f} s')
        else:
            failed = True
            what, details = verdict(note)
            print(f'{what.upper()}, the watchdog restarted the 3DS:', details)
        for card, dst in gets:
            try:
                write(dst, ask('R', card))
                print('fetched', dst)
            except Refused as e:
                failed = True
                print('MISSING', e)
        if note is not None:
            ask('D', FROZE)
    finally:
        for card in done:
            try:
                ask('D', card)
            except (OSError, Refused):
                print('still on the card:', card)
    return 1 if failed else 0


def two(text):
    a, sep, b = text.partition('=')
    if not (a and sep and b):
        raise argparse.ArgumentTypeError('needs a=b')
    return a, b


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    c = p.add_subparsers(dest='cmd', required=True)
    for name, args in (('pair', ('host', 'code')), ('allow', ('first', 'last')), ('ping', ()), ('put', ('src', 'dst')),
                       ('get', ('src', 'dst')), ('rm', ('path',)), ('run', ('path',)), ('install', ('src',)),
                       ('play', ('build', 'path'))):
        q = c.add_parser(name)
        for x in args:
            q.add_argument(x)
        if name == 'install':
            q.add_argument('dst', nargs='?')
        if name == 'play':
            q.add_argument('--put', type=two, action='append', default=[])
            q.add_argument('--get', type=two, action='append', default=[])
            q.add_argument('--wait', type=int, default=300)
    a = p.parse_args()
    try:
        if a.cmd == 'pair':
            pair(a.host, a.code)
        elif a.cmd == 'allow':
            allow(a.first, a.last)
        elif a.cmd == 'ping':
            print(f'the receiver is up, Wi-Fi {ping()[1]}/3')
        elif a.cmd == 'put':
            put(a.src, a.dst)
        elif a.cmd == 'get':
            d = ask('R', a.src)
            write(a.dst, d)
            print(len(d), 'bytes')
        elif a.cmd == 'rm':
            ask('D', a.path)
        elif a.cmd == 'run':
            ask('X', a.path)
        elif a.cmd == 'install':
            install(a.src, a.dst)
        else:
            return play(a.build, a.path, a.put, a.get, a.wait)
    except (OSError, ValueError, Refused) as e:
        return f'{type(e).__name__}: {e}'


if __name__ == '__main__':
    sys.exit(main())
