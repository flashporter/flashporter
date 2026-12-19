#!/usr/bin/env python3
"""tools/port.py safe_romfs: a .cia's ROMFS names for makerom, which on Linux mangles names with bytes >= 128."""
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

ENG = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ENG / "tools"))
import port  # noqa: E402


class SafeRomfsTest(unittest.TestCase):
    def test_safe_embed_name(self):
        self.assertEqual(port.safe_embed_name("a/b_c.txt"), "a/b_c.txt")
        self.assertEqual(port.safe_embed_name("_assets/59_\u00a76_menu.mp3.dsp"), "_assets/59_%C2%A76_menu.mp3.dsp")
        self.assertEqual(port.safe_embed_name("50%/x"), "50%25/x")
        self.assertEqual(port.safe_embed_name("a\nb"), "a%0Ab")

    def test_only_ascii_names_reach_makerom(self):
        with tempfile.TemporaryDirectory() as d:
            root = Path(d)
            assets, build = root / "assets", root / "build" / "translated"
            (assets / "sub").mkdir(parents=True)
            (assets / "plain.txt").write_bytes(b"plain")
            (assets / "sub" / "a\u00a7b.dsp").write_bytes(b"sound")
            (assets / "sub" / "50%off.bin").write_bytes(b"percent")
            with patch.multiple(port, ROOT=root, ROMFS=assets, BUILD=build):
                out = port.safe_romfs()
                self.assertEqual(out, build / "romfs_safe")
                got = sorted(p.relative_to(out).as_posix() for p in out.rglob("*") if p.is_file())
                self.assertEqual(got, ["plain.txt", "sub/50%25off.bin", "sub/a%C2%A7b.dsp"])
                self.assertEqual((out / "sub" / "a%C2%A7b.dsp").read_bytes(), b"sound")
                self.assertEqual((out / "sub" / "50%25off.bin").read_bytes(), b"percent")
                # made again from what is there now: a changed ROMFS leaves no old entry
                (assets / "sub" / "a\u00a7b.dsp").unlink()
                out = port.safe_romfs()
                got = sorted(p.relative_to(out).as_posix() for p in out.rglob("*") if p.is_file())
                self.assertEqual(got, ["plain.txt", "sub/50%25off.bin"])

    def test_plain_romfs_is_used_as_it_is(self):
        with tempfile.TemporaryDirectory() as d:
            root = Path(d)
            assets, build = root / "assets", root / "build"
            assets.mkdir()
            (assets / "a.txt").write_bytes(b"a")
            with patch.multiple(port, ROOT=root, ROMFS=assets, BUILD=build):
                self.assertEqual(port.safe_romfs(), assets)
                self.assertFalse((build / "romfs_safe").exists())


if __name__ == "__main__":
    unittest.main()
