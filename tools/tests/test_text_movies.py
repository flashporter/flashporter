"""A SWF kept as Base64 text in a game's code is found, and its class sources are told apart by class, not by file name
(Battle Panic, 2026-12-22)."""
import base64
import sys
import tempfile
import unittest
import zlib
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import port  # noqa: E402

SWF = b"FWS\x09" + bytes(range(256)) * 4


class TextMovies(unittest.TestCase):
    def setUp(self):
        t = tempfile.TemporaryDirectory()
        self.addCleanup(t.cleanup)
        self.dir = Path(t.name)
        (self.dir / "src").mkdir()

    def found(self, *texts):
        (self.dir / "src/A.as").write_text("class A {%s}" % "".join('var t:String = "%s";' % t for t in texts), encoding="utf-8")
        with mock.patch.object(port, "BUILD", self.dir / "build"):
            return port.text_movies(self.dir / "src")

    def test_plain_and_deflated(self):
        plain = base64.b64encode(SWF).decode()
        noise = bytes((i * i * 7 + i // 3) % 251 for i in range(4000))
        packed = base64.b64encode(zlib.compress(b"FWS\x0a" + noise)).decode()
        one, two = self.found(plain, packed)
        self.assertEqual(one.read_bytes(), SWF)
        self.assertEqual(two.read_bytes(), b"FWS\x0a" + noise)
        self.assertEqual(port._TEXT_MOVIES[one], (plain, False))
        self.assertEqual(port._TEXT_MOVIES[two], (packed, True))

    def test_other_long_texts(self):
        self.assertEqual(self.found("A" * 1200, base64.b64encode(b"\x78" + bytes(1200)).decode(), "x " * 800), [])

    def test_class_names(self):
        src = self.dir / "src"
        (src / "script.as").write_text("// a.b.___\npackage a.b {}", encoding="utf-8")
        (src / "p").mkdir()
        (src / "p/Two.as").write_text("package p {}", encoding="utf-8")
        self.assertEqual(port.exported_class(src / "script.as", src), "a.b.___")
        self.assertEqual(port.exported_class(src / "p/Two.as", src), "p.Two")


if __name__ == "__main__":
    unittest.main()
