"""tools/devloop.py sends a file in pieces and says how far it is: a 209 MB game went out for half an hour and nothing told
whether it moved (2026-12-31)"""
import contextlib
import io
import socket
import struct
import sys
import threading
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import devloop  # noqa: E402


def console(server, got):
    """one request, as the receiver on the 3DS reads it"""
    s, _ = server.accept()
    with s, s.makefile("rb") as f:
        head = f.read(32 + 4 + 8)
        path, size = struct.unpack("<II", head[36:])
        got["path"] = f.read(path).decode()
        got["data"] = f.read(size)
        s.sendall(struct.pack("<II", 0, 2) + b"ok")


class Send(unittest.TestCase):
    def send(self, data):
        got = {}
        with socket.create_server(("127.0.0.1", 0)) as server, mock.patch.object(devloop, "PORT", server.getsockname()[1]), \
                mock.patch.object(devloop, "PIECE", 1 << 7):
            t = threading.Thread(target=console, args=(server, got))
            t.start()
            said = io.StringIO()
            with contextlib.redirect_stdout(said):
                answer = devloop.ask("W", "/3ds/a.3dsx", data, host="127.0.0.1", key=b"k")
            t.join()
        self.assertEqual((answer, got["path"], got["data"] == data), (b"ok", "/3ds/a.3dsx", True))
        return said.getvalue().splitlines()

    def test_a_large_file_arrives_whole_and_says_how_far_it_is(self):
        said = self.send(bytes(range(256)) * 157 + b"end")  # not a whole number of pieces
        self.assertEqual([x.split()[0] for x in said], [str(n) for n in range(10, 101, 10)])
        for line in said:  # its own bytes: the network adapter's count has every other program's in it
            self.assertRegex(line, r"; the last \d+ s \d+ KB/s$")

    def test_an_upload_that_got_slow_stops(self):
        fast, slow = 1000 << 10, 40 << 10
        self.assertTrue(devloop.crawls([fast] * 6 + [slow] * 6))
        self.assertFalse(devloop.crawls([fast] * 6 + [slow] * 5))
        self.assertFalse(devloop.crawls([fast] * 6 + [slow] * 5 + [fast]))  # it went on
        self.assertFalse(devloop.crawls([slow] * 60))  # a slow network from the start
        with socket.create_server(("127.0.0.1", 0)) as server, mock.patch.object(devloop, "PORT", server.getsockname()[1]), \
                mock.patch.object(devloop, "PIECE", 1 << 7), mock.patch.object(devloop, "crawls", lambda rates: len(rates) > 2), \
                contextlib.redirect_stdout(io.StringIO()):
            with self.assertRaisesRegex(devloop.Refused, "stopped at 30 %: the card takes"):
                devloop.ask("W", "/3ds/a.3dsx", bytes(40000), host="127.0.0.1", key=b"k")

    def test_a_small_one_says_nothing(self):
        self.assertEqual(self.send(b"freeze 10\n"), [])
        self.assertEqual(self.send(b""), [])


if __name__ == "__main__":
    unittest.main()
