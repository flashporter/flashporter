"""tools/devloop_run.py: a test run on a console stays out of the player's folder"""
import re
import sys
import unittest
from pathlib import Path
from unittest import mock

ENGINE = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ENGINE / "tools"))
import devloop_run  # noqa: E402
import port  # noqa: E402


class OwnFolder(unittest.TestCase):
    def test_the_players_saves_and_logs_are_not_in_it(self):
        with mock.patch.object(port, "DATA_ROOT", "sdmc:/3ds/somegame"):
            self.assertEqual(devloop_run.card_data_root(), "/3ds/somegame-devloop")
            self.assertEqual(devloop_run.test_data_root(), "sdmc:/3ds/somegame-devloop")

    def test_the_build_gets_the_same_folder(self):
        text = (ENGINE / "tools/devloop_run.py").read_text(encoding="utf-8")
        self.assertIn("-DPORT_DATA_ROOT=\"{test_data_root()}\"", text)
        self.assertEqual(len(re.findall(r"port\.DATA_ROOT", text)), 2)  # the folder it is made from, and the message of a wrong one

    def test_only_the_file_that_is_compiled_again_knows_the_folder(self):
        users = [p.relative_to(ENGINE).as_posix() for d in ("as3", "flash", "platform") for p in (ENGINE / d).rglob("*.[chi]*")
                 if p.suffix in (".c", ".h", ".inc") and "PORT_DATA_ROOT" in p.read_text(encoding="utf-8", errors="replace")]
        self.assertEqual(users, ["platform/flash/main_3ds.c"])


if __name__ == "__main__":
    unittest.main()
