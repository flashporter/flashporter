#!/usr/bin/env python3
"""platform/3ds/dsp_standin.h: the DSP component handed to Azahar when the SD card has no dspfirm.cdc. Azahar refuses one
that the console's dsp module would refuse (since 2026-11-29): ndspInit failed and the game was silent.

    python -m unittest discover tools/tests
"""
import hashlib
import shutil
import struct
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
CC = shutil.which("cc") or shutil.which("gcc") or shutil.which("clang")

PROGRAM = """#include <stdio.h>
#include "platform/3ds/dsp_standin.h"
int main(void)
{
	for (unsigned i = 0; i < sizeof dsp_standin; i++) {
		printf("%02x", dsp_standin[i]);
	}
	return 0;
}
"""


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


class DspStandInTest(unittest.TestCase):
    def test_the_old_text_was_refused(self):
        self.assertNotEqual(problems(b"FlashPorter: stand-in DSP component for Azahar HLE audio\0"), [])

    def test_the_start_uses_it(self):
        start = (ROOT / "platform/flash/main_3ds.c").read_text(encoding="utf-8")
        self.assertIn("ndspUseComponent(dsp_standin, sizeof dsp_standin,", start)

    @unittest.skipIf(CC is None, "no C compiler")
    def test_the_component_is_accepted(self):
        with tempfile.TemporaryDirectory() as d:
            source, program = Path(d) / "standin.c", Path(d) / "standin"
            source.write_text(PROGRAM, encoding="utf-8")
            subprocess.run([CC, "-std=gnu11", "-Wall", "-Werror", "-I", str(ROOT), "-o", str(program), str(source)], check=True)
            component = bytes.fromhex(subprocess.run([str(program)], check=True, capture_output=True, text=True).stdout)
        self.assertEqual(problems(component), [])


if __name__ == "__main__":
    unittest.main()
