"""tools/scanned_globals.py"""
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from scanned_globals import scanned  # noqa: E402

NM = """00100000 00000010 T main
003a9000 00001000 d small.1
003ab000 0001e000 b numbers.27
003c9000 00001b00 b kept
0049bdb8 B __start_as3plain
0049bdb8 00020000 b plain.3
004bbdb8 B __stop_as3plain
"""


class ScannedGlobals(unittest.TestCase):
    def test_a_large_table_that_nobody_decided_about(self):
        total, odd = scanned(NM)
        self.assertEqual(total, 0x1000 + 0x1E000 + 0x1B00)
        self.assertEqual(odd, [("numbers.27", 0x1E000), ("small.1", 0x1000)])

    def test_without_the_section(self):
        self.assertEqual(scanned("003ab000 00002000 b numbers\n"), (0x2000, [("numbers", 0x2000)]))


if __name__ == "__main__":
    unittest.main()
