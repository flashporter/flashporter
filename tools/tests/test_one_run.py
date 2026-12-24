"""tools/one_run.py: two runs at once emptied each other's build folder (2026-12-24); the second waits for the first."""
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

TOOLS = Path(__file__).resolve().parents[1]
HOLD = ("import sys, time; sys.path.insert(0, sys.argv[1]); from one_run import only_run; f = only_run(sys.argv[2], 'the folder'); "
        "print('mine', flush=True); time.sleep(float(sys.argv[3]))")


class OneRunTest(unittest.TestCase):
    def test_the_second_waits_for_the_first(self):
        with tempfile.TemporaryDirectory() as d:
            args = [sys.executable, "-c", HOLD, str(TOOLS), str(Path(d) / "new" / "lock")]
            first = subprocess.Popen(args + ["4"], stdout=subprocess.PIPE, text=True)
            self.assertEqual(first.stdout.readline().strip(), "mine")
            second = subprocess.run(args + ["0"], capture_output=True, text=True, timeout=60)
            self.assertEqual(second.stdout.split("\n")[:2], ["another run uses the folder: waiting for it", "mine"])
            first.wait()
            first.stdout.close()

    def test_every_tool_that_builds_uses_it(self):
        for name in ("as2c/tests/run_tests.py", "port.py", "all_games.py"):
            self.assertRegex((TOOLS / name).read_text(encoding="utf-8"), r"= only_run\(", name)

    def test_a_game_has_it_too(self):
        text = (TOOLS / "game_sync.py").read_text(encoding="utf-8")
        self.assertIn("one_run.py", re.search(r"ENGINE_TOOLS = .*?[)\]}]\n", text, re.S)[0])


if __name__ == "__main__":
    unittest.main()
