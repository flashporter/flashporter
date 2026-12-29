"""Trace controls. Archive rows are warning classifications only."""
import unittest
from tools.memory_replay import replay, warning

K = 1024
Q = 256 * K


def need(key, size=Q, place=None, owner="texture", **extra):
    return dict(op="take", id=key, requested=size, charged=size, alignment=Q,
                offset=place, owner=owner, **extra)


def event(op, key, **extra):
    return dict(op=op, id=key, **extra)


def run(events, capacity=4*Q):
    rows = [dict(e, seq=i, us=10*i) for i, e in enumerate(events, 1)]
    return replay(dict(domain="linear", bank=0, capacity=capacity, base=0,
                       initial="empty", lost=0, count=len(rows)), rows)


class Replay(unittest.TestCase):
    def test_archived_warnings_are_only_signals(self):
        for values in [(4096, 8535, 2067), (4096, 10455, 2103), (2048, 9139, 1539),
                       (2048, 11405, 1726), (256, 1127, 242), (512, 2050, 460),
                       (2048, 5172, 1762)]:
            self.assertEqual(warning(*values), "signal")
        self.assertEqual(warning(3, 2, None), "shortage")
        self.assertEqual(warning(3, 4, None), "unknown")
        self.assertEqual(warning(3, 4, 3), "unknown")

    def test_four_slots_and_controls(self):
        def case(layout, pin=False, third=False):
            rows = [need(i+1, place=j*Q) for i, j in enumerate(layout)]
            if pin:
                rows += [event("pin", 2, reader="gpu")]
            rows += [event("release", 2)]
            if not third:
                rows += [event("release", 4)]
            rows += [need(5, 2*Q, None if pin or third or layout[1]==1 else 2*Q)]
            if pin:
                rows += [event("complete", 2, reader="gpu"), need(5, 2*Q, 2*Q)]
            return run(rows)
        split = case([0, 1, 2, 3])
        self.assertEqual(split["failures"][0]["reason"], "split")
        self.assertEqual(split["free"], 2*Q)
        self.assertEqual(split["largest"], Q)
        self.assertFalse(case([0, 3, 1, 2])["failures"])
        pinned = case([0, 3, 1, 2], True)
        self.assertEqual(pinned["failures"][0]["restored_by"], 2)
        self.assertEqual(pinned["failures"][0]["wait_us"], 10)
        self.assertEqual(pinned["free"], 0)
        self.assertEqual(case([0, 3, 1, 2], third=True)["failures"][0]["reason"], "shortage")

    def test_reservation_charge_and_retry(self):
        rows = [need(1, owner="sound", place=0, reserved=True), event("commit", 1),
                need(2, owner="fallback", place=Q),
                need(3, 3*K, owner="fallback"), event("release", 1),
                need(3, 3*K, 0, owner="fallback")]
        rep = run(rows, 2*Q)
        self.assertEqual(rep["free"], Q - 3*K)
        self.assertEqual(rep["peak"], 2*Q)
        self.assertEqual(rep["failures"][0]["retry_us"], 20)
        self.assertEqual(run([need(1)])["failures"][0]["reason"], "unexplained")
        self.assertEqual(run([need(1, Q-1, 0), need(2)], 2*Q-1)["failures"][0]["reason"], "alignment")

    def test_reject_incomplete_or_inconsistent_history(self):
        for rows in [[need(1, place=0), need(2, place=0)], [need(1, place=7)],
                     [need(1, owner="unknown")], [event("release", 1)],
                     [need(1, place=0), event("release", 1), event("release", 1)],
                     [dict(op="check", free=Q, largest=Q, alignment=Q)],
                     [need(1, place=0), event("complete", 1, reader="gpu")]]:
            with self.assertRaises(ValueError):
                run(rows)
        header = dict(count=1, lost=0, capacity=Q, domain="linear", bank=0, initial="empty", base=0)
        for change in [dict(lost=1), dict(count=2), dict(initial="unknown")]:
            with self.assertRaises(ValueError):
                replay({**header, **change}, [dict(need(1), seq=1, us=0)])
