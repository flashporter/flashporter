#!/usr/bin/env python3
"""A build tells when the timeline's pictures were made by another version of the converter (tools/port.py timeline_age). Four films were built for
a week with pictures from before the converter made half-size copies: a frame of littleFoot took 50 ms longer, and nothing said why (2027-01-01).

    python -m unittest discover tools/tests
"""
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import port  # noqa: E402


class TimelineAgeTest(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.book = Path(folder.name) / "timeline_tools.txt"

    def test_pictures_of_this_converter(self):
        port.timeline_noted(self.book)
        self.assertIsNone(port.timeline_age(self.book))

    def test_pictures_of_another_converter(self):
        self.book.write_text("an older one", encoding="utf-8")
        self.assertIn("another version of the converter", port.timeline_age(self.book))

    def test_not_known_who_made_them(self):
        self.assertIn("another version of the converter", port.timeline_age(self.book))


if __name__ == "__main__":
    unittest.main()
