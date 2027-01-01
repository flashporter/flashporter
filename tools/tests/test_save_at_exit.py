#!/usr/bin/env python3
"""The saves that a game leaves to Flash's end (SharedObject.keep) are written when the console's program ends or may be
ended, not only every 300 frames. The piece of platform/flash/main_3ds.c runs here with the console's calls made up.
What this cannot show: a real HOME menu.

    python -m unittest discover tools/tests
"""
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import host_cc  # noqa: E402

MAIN = (host_cc.ROOT / "platform/flash/main_3ds.c").read_text(encoding="utf-8")

PROGRAM = """
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef uint64_t u64;
typedef enum { APTHOOK_ONSUSPEND, APTHOOK_ONRESTORE, APTHOOK_ONSLEEP, APTHOOK_ONWAKEUP, APTHOOK_ONEXIT } APT_HookType;
static char did[64]; /* k: the saves are kept, s: what was kept is on the card */
static void apt_hook(APT_HookType type, void *param);
static u64 svcGetSystemTick(void) { return 0; }
static FILE *rlog;
#define gxCmdQueueWait(queue, time) ((void)0)
static void Lead_pause(bool on) { (void)on; }
static void AsyncLog_away(bool on) { (void)on; }
static void AsyncLog_sync(void) {}
static void PlayLog_flush(void) {}
static void Flash_keepSaves(void) { strcat(did, "k"); }
static void NativeFile_settle(void) { strcat(did, "s"); }
static APT_HookType next;
static bool on;
static bool aptMainLoop(void) { apt_hook(next, NULL); return on; }
%s
static int is(const char *what, const char *want)
{
	if (strcmp(did, want) != 0) {
		printf("%%s: \\"%%s\\" instead of \\"%%s\\"\\n", what, did, want);
		return 1;
	}
	did[0] = 0;
	return 0;
}
int main(void)
{
	int bad = 0;
	on = true;
	next = APTHOOK_ONSUSPEND, main_loop(), bad += is("the HOME menu", "ks");
	next = APTHOOK_ONSLEEP, main_loop(), bad += is("the lid", "ks");
	next = APTHOOK_ONRESTORE, main_loop(), bad += is("back again", "");
	next = APTHOOK_ONEXIT, main_loop(), bad += is("libctru's own exit", "");
	apt_hook(APTHOOK_ONSUSPEND, NULL), bad += is("the HOME menu from the keyboard, inside a frame", "s");
	on = false, next = APTHOOK_ONRESTORE;
	bad += main_loop() + is("closed", "");
	return bad;
}
"""


class SaveAtExit(unittest.TestCase):
    @unittest.skipIf(host_cc.CC is None, "no gcc (on Windows: MSYS2's ucrt64)")
    def test_the_hook(self):
        piece = re.search(r"^static volatile bool appWasAway;.*?^static void apt_hook\(.*?^}\n", MAIN, re.S | re.M).group(0)
        if "main_loop(void)" not in piece:  # (before: the loop asked aptMainLoop itself)
            piece += "static bool main_loop(void) { return aptMainLoop(); }\n"
        with tempfile.TemporaryDirectory() as d:
            case, program = Path(d) / "hook.c", Path(d) / "hook.exe"
            case.write_text(PROGRAM % piece, encoding="utf-8")
            self.assertEqual(host_cc.build(case, program), "")
            r = subprocess.run([str(program)], capture_output=True, text=True, env=host_cc.environment())
        self.assertEqual((r.returncode, r.stdout), (0, ""))

    def test_the_end_of_the_program(self):
        end = MAIN[MAIN.index("	while (main_loop()) {" if "main_loop()" in MAIN else "	while (aptMainLoop()) {"):]
        end = end[end.index("\n	}\n"):]
        self.assertRegex(end[:end.index("Lead_exit();")], r"Flash_keepSaves\(\);[^;]*NativeFile_settle\(\);")


if __name__ == "__main__":
    unittest.main()
