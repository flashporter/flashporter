#!/usr/bin/env python3
"""system_core of platform/3ds/media.c: the share of the Old 3DS's system core has to be one that the program's limit allows.
A console refuses a larger one (3dbrew, PMApp:SetAppResourceLimit); Azahar says yes and changes nothing.

    python -m unittest discover tools/tests
"""
import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
MEDIA = ROOT / "platform" / "3ds" / "media.c"
RSF = ROOT / "tools" / "home" / "cia.rsf"
CC = shutil.which("gcc") or shutil.which("clang")

PROGRAM = """
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
typedef unsigned u32;
typedef int s32, Result;
#define R_SUCCEEDED(r) ((r) >= 0)
#define R_FAILED(r) ((r) < 0)
static u32 limit, share;
static bool refuses;
static Result APT_SetAppCpuTimeLimit(u32 percent)
{
	if (percent > limit) {
		return refuses ? -1 : 0;
	}
	share = percent;
	return 0;
}
%s
int main(int argc, char **argv)
{
	(void)argc;
	limit = (u32)atoi(argv[1]), refuses = atoi(argv[2]);
	bool ok = system_core();
	printf("%%d %%u", ok, share);
	return 0;
}
"""


@unittest.skipIf(CC is None, "needs gcc or clang")
class SystemCoreTest(unittest.TestCase):
    def test_share_within_the_limit(self):
        media = MEDIA.read_text(encoding="utf-8")
        function = re.search(r"^static bool system_core\(void\)\n.*?^}\n", media, re.M | re.S)
        # (before there was a function: what guard_start asked for)
        code = function.group(0) if function else "static bool system_core(void) { return %s; }" % re.search(
            r"R_SUCCEEDED\(APT_SetAppCpuTimeLimit\(\d+\)\)", media).group(0)
        cia = int(re.search(r"^\s*MaxCpu\s*:\s*(\w+)", RSF.read_text(encoding="utf-8"), re.M).group(1), 0) & 0x7F
        with tempfile.TemporaryDirectory() as d:
            source, program = Path(d) / "core.c", Path(d) / "core"
            source.write_text(PROGRAM % code, encoding="utf-8")
            subprocess.run([CC, "-std=gnu11", "-w", "-o", str(program), str(source)], check=True)
            for limit, refuses, want in ((89, 1, "1 50"), (cia, 1, "1 %d" % cia), (cia, 0, "1 %d" % cia), (5, 1, "0 0")):
                with self.subTest(limit=limit, refuses=refuses):
                    r = subprocess.run([str(program), str(limit), str(refuses)], capture_output=True, text=True, timeout=60)
                    self.assertEqual(r.stdout, want)


if __name__ == "__main__":
    unittest.main()
