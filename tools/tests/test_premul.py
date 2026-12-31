#!/usr/bin/env python3
"""platform/common/premul.h against the division it stands for: every colour with every alpha, in each place, beside a neighbour of 0
and of 255.

    python -m unittest discover tools/tests
"""
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import host_cc  # noqa: E402

PROGRAM = r"""
#include <stdio.h>
#include "platform/common/premul.h"
int main(void)
{
	for (uint32_t a = 0; a < 256; a++) {
		for (uint32_t v = 0; v < 256; v++) {
			const uint32_t want = (v * a + 127) / 255, full = a;
			for (int place = 0; place < 3; place++) {
				for (int beside = 0; beside < 2; beside++) {
					const uint32_t others = beside ? 0xFFFFFFu & ~(255u << 8 * place) : 0;
					const uint32_t got = premul_texel(a << 24 | others | v << 8 * place);
					uint32_t expect = a;
					for (int k = 0; k < 3; k++) {
						expect |= (k == place ? want : beside ? full : 0) << 8 * (k + 1);
					}
					if (got != expect) {
						printf("alpha %u, colour %u in place %d: %08x, not %08x\\n", (unsigned)a, (unsigned)v, place, (unsigned)got, (unsigned)expect);
						return 1;
					}
				}
			}
		}
	}
	return 0;
}
"""


@unittest.skipIf(host_cc.CC is None, "no gcc")
class Premul(unittest.TestCase):
    def test_every_colour_and_alpha(self):
        with tempfile.TemporaryDirectory() as d:
            source, program = Path(d) / "premul.c", Path(d) / "premul.exe"
            source.write_text(PROGRAM, encoding="utf-8")
            self.assertEqual(host_cc.build(source, program), "")
            r = subprocess.run([str(program)], capture_output=True, text=True, env=host_cc.environment())
            self.assertEqual((r.returncode, r.stdout), (0, ""))


if __name__ == "__main__":
    unittest.main()
