#!/usr/bin/env python3
"""vendor/opendsp: the DSP program that plays the sound on a console without the dumped dspfirm.cdc. It must be upstream's file,
one that the console's dsp module (and Azahar, since 2026-11-29) takes, and the 3DS build must hold it.

    python -m unittest discover tools/tests
"""
import hashlib
import re
import struct
import sys
import unittest
import zlib
from pathlib import Path

ENGINE = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ENGINE / "tools"))
import game_sync  # noqa: E402

FOLDER = ENGINE / "vendor/opendsp"
SHA256 = "0039935e1f4dc4962d7331f557a88c110beea3144276de1a477d4dec71c7e500"  # firmware/opendsp.cdc at the revision in README.md


def problems(component):
    """what the dsp module finds wrong with a component (3dbrew, "DSP Binary")"""
    if len(component) < 0x300:
        return ["%d bytes: shorter than the header" % len(component)]
    bad = []
    if component[0x100:0x104] != b"DSP1":
        bad.append("no DSP1 at 0x100")
    size, = struct.unpack_from("<I", component, 0x104)
    if size != len(component) or size >= 0x100000:
        bad.append("the header says %d bytes, there are %d" % (size, len(component)))
    segments = component[0x10E]
    if not 1 <= segments <= 10:
        bad.append("%d segments" % segments)
        segments = 0
    for i in range(segments):
        at = 0x120 + 0x30 * i
        offset, address, length = struct.unpack_from("<III", component, at)
        kind = component[at + 0xF]
        words = 0x20000 if kind == 0 else 0x10000
        if offset + length > len(component):
            bad.append("segment %d is not inside the component" % i)
        if kind > 3 or address >= words or address + length // 2 > words:
            bad.append("segment %d is not inside the DSP's memory" % i)
        if hashlib.sha256(component[offset:offset + length]).digest() != component[at + 0x10:at + 0x30]:
            bad.append("segment %d: another SHA-256" % i)
    return bad


class OpenDspTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.image = zlib.decompress((FOLDER / "opendsp.cdc.deflate").read_bytes(), -15)

    def test_it_is_upstreams_file(self):
        self.assertEqual(hashlib.sha256(self.image).hexdigest(), SHA256)
        self.assertIn(SHA256, (FOLDER / "README.md").read_text(encoding="utf-8"))

    def test_the_length_the_program_expects(self):
        header = (ENGINE / "platform/3ds/opendsp.h").read_text(encoding="utf-8")
        self.assertEqual(int(re.search(r"OPENDSP_BYTES (\d+)", header).group(1)), len(self.image))

    def test_the_dsp_module_takes_it(self):
        self.assertEqual(problems(self.image), [])

    def test_what_stood_in_for_it_was_refused(self):
        self.assertNotEqual(problems(b"FlashPorter: stand-in DSP component for Azahar HLE audio\0"), [])
        self.assertNotEqual(problems(bytes(0x8000)), [])  # the file that `port.py deploy` wrote for an emulator

    def test_a_games_repository_gets_it_with_the_licence(self):
        files = game_sync.engine_files(ENGINE)
        self.assertEqual(files["vendor/opendsp/opendsp.cdc.deflate"], (FOLDER / "opendsp.cdc.deflate").read_bytes())
        self.assertIn(b"Copyright (c) 2026, Cellenseres", files["vendor/opendsp/LICENSE"])
        self.assertIn("platform/3ds/opendsp.c", files)
        self.assertIn('"platform/3ds/opendsp.c"', files["tools/port.py"].decode())
        self.assertIn("engine/vendor/opendsp/LICENSE", game_sync.readme({}, "demo", "Demo", True))


if __name__ == "__main__":
    unittest.main()
