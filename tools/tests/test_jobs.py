#!/usr/bin/env python3
"""Tests of tools/jobs.py: the records of jobs.bin, and whether a cost is told from a size.

    python -m unittest discover tools/tests
"""
import struct
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import jobs  # noqa: E402


def record(seq, frame, us, a, b, kind, flags=0, n=0, end=0):
    return struct.pack(jobs.FORM, seq, frame, end, us, a, b, kind, flags, n)


class JobsTest(unittest.TestCase):
    def test_records_and_what_is_lost(self):
        with tempfile.TemporaryDirectory() as folder:
            f = Path(folder) / "jobs.bin"
            f.write_bytes(record(1, 5, 900, 10, 20, 3) + record(4, 6, 800, 11, 21, 4, 1, 7) + b"cut")
            got, lost = jobs.read(f)
        self.assertEqual((got[1].frame, got[1].us, got[1].a, got[1].b, got[1].kind, got[1].flags, got[1].n), (6, 800, 11, 21, 4, 1, 7))
        self.assertEqual(lost, 2)

    def test_a_cost_that_follows_its_size(self):
        rows = [((x,), 300 + 2.0 * x) for x in range(100, 9000, 37)]
        model = jobs.fit(rows[::2])
        self.assertTrue(all(abs(jobs.guess(model, x) / y - 1) < 0.02 for x, y in rows[1::2]))

    def test_a_cost_that_does_not(self):
        rows = [((1000,), 200 if i % 2 else 9000) for i in range(200)]
        near, _time = jobs.hits(jobs.fit(rows), rows)
        self.assertLess(near, 0.6)

    def test_lead(self):
        r = [jobs.Record(1, 10, 0, 0, 77, 0, jobs.ASK, 1, 0), jobs.Record(2, 30, 0, 0, 77, 0, jobs.NEED, 1, 0), jobs.Record(3, 31, 0, 0, 78, 0, jobs.NEED, 0, 0)]
        self.assertEqual(jobs.leads(r), ([(20, True)], 1))

    def test_the_time_that_another_thread_took(self):
        def r(kind, since, end):
            return jobs.Record(0, 0, end, end - since, 0, 0, kind, 0, 0)
        got = jobs.alone([r(jobs.UNPACK, 1000, 9000), r(jobs.PACK, 2000, 5000), r(jobs.HELP, 4000, 6000), r(jobs.PACK, 8500, 9500), r(jobs.PAGE, 0, 9000)])
        self.assertEqual([x.us for x in got], [8000 - 4000 - 500, 2000, 2000, 1000, 9000])


if __name__ == "__main__":
    unittest.main()
