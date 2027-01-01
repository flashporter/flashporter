#!/usr/bin/env python3
"""The console's program and a GPU that is not finished: before sleep it is waited for, and a game that stands still says when
it is the GPU (platform/3ds/gpuwait.h). What this cannot show: a real lid and a real hang.

    python -m unittest discover tools/tests
"""
import re
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import host_cc  # noqa: E402

MAIN = (host_cc.ROOT / "platform/flash/main_3ds.c").read_text(encoding="utf-8")


class GpuWait(unittest.TestCase):
    @unittest.skipIf(host_cc.CC is None, "no gcc (on Windows: MSYS2's ucrt64)")
    def test_line(self):
        with tempfile.TemporaryDirectory() as d:
            found = host_cc.problems(Path(__file__).resolve().parent / "gpu_wait", d)
        self.assertEqual(found, {"case_line": ""})

    def test_sleep_waits_first_and_not_for_ever(self):
        hook = re.search(r"^static void apt_hook\(.*?\)\n\{\n(.*?)^\}", MAIN, re.S | re.M).group(1)
        away = hook.split("APTHOOK_ONSLEEP) {", 1)[1].split("} else if", 1)[0]
        wait = re.search(r"gxCmdQueueWait\(&__C3D_Context, ([^)]*)\);", away)
        self.assertIsNotNone(wait, "the system stops the GPU's job in the middle")
        self.assertNotIn("-1", wait.group(1))
        self.assertLess(wait.start(), away.index("AsyncLog_sync()"))


if __name__ == "__main__":
    unittest.main()
