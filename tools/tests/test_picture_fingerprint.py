"""The tests of fingerprint.py (needs Pillow):

    python -m unittest tools/tests/test_picture_fingerprint.py
"""
import contextlib
import hashlib
import io
import json
import sys
import tempfile
import unittest
from pathlib import Path

from PIL import Image

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "pictures"))

import fingerprint as fp  # noqa: E402


def rec(rid, size, phash, sha=None):
    return {"id": rid, "fingerprint": {"sha256": sha or hashlib.sha256(rid.encode()).hexdigest(),
                                       "size": size, "dhash": phash}}


class ClusterTest(unittest.TestCase):
    def test_six_records_two_groups(self):
        records = [
            rec("r0", [320, 240], "0000000000000000"),
            rec("r1", [320, 240], "0000000000000003"),
            rec("r2", [320, 240], "00000000000003ff"),  # 10 bits from r0, 8 from r1
            rec("r3", [640, 480], "ffffffffffffffff"),
            rec("r4", [640, 480], "fffffffffffffffe"),
            rec("r5", [640, 480], "fffffffffffffff0"),
        ]
        self.assertEqual([(g["id"], g["count"], g["records"], g["size"], g["representative"])
                          for g in fp.cluster(records)],
                         [("g0", 3, ["r0", "r1", "r2"], [320, 240], "r0"),
                          ("g1", 3, ["r3", "r4", "r5"], [640, 480], "r3")])

    def test_size_sha_and_distance(self):
        same = "0" * 64
        records = [
            rec("a", [1, 1], "0000000000000000"),
            rec("b", [2, 1], "0000000000000000"),  # same hash, other size
            rec("c", [1, 1], "00000000000000ff"),  # 8 bits from a: alike
            rec("d", [1, 1], "00000000000001ff"),  # 9 from a, 1 from c: chained
            rec("e", [1, 1], "ffffffffffffffff", same),
            rec("f", [1, 1], "5555555555555555", same),  # far, but the same bytes
        ]
        self.assertEqual([g["records"] for g in fp.cluster(records)], [["a", "c", "d"], ["e", "f"], ["b"]])
        self.assertEqual([g["records"] for g in fp.cluster(records, 7)], [["c", "d"], ["e", "f"], ["a"], ["b"]])

    def test_hamming(self):
        self.assertEqual(fp.hamming("0", "ffffffffffffffff"), 64)
        self.assertEqual(fp.hamming("00ff", "00fe"), 1)


class FingerprintTest(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)

    def save(self, name, image):
        image.save(self.root / name)
        return self.root / name

    def ramp(self, width, height, step):
        image = Image.new("L", (width, height))
        image.putdata([(x * step) % 256 for _y in range(height) for x in range(width)])
        return image

    def test_describes_the_picture(self):
        got = fp.fingerprint(self.save("black.png", Image.new("RGB", (3, 2))))
        self.assertEqual(got["size"], [3, 2])
        self.assertEqual(got["sha256"], hashlib.sha256((self.root / "black.png").read_bytes()).hexdigest())
        self.assertEqual(got["dhash"], "0000000000000000")  # nothing is brighter than its neighbour

    def test_alike_pictures_and_others(self):
        darker = self.ramp(90, 80, 2)  # brighter to the right: no bit set
        brighter = darker.point(lambda v: min(255, v + 20))
        flipped = darker.transpose(getattr(Image, "Transpose", Image).FLIP_LEFT_RIGHT)  # every bit set
        a, b, c = (fp.fingerprint(self.save(n, i)) for n, i in
                   (("a.png", darker), ("b.png", brighter), ("c.png", flipped)))
        self.assertLessEqual(fp.hamming(a["dhash"], b["dhash"]), fp.HAMMING_MAX)
        self.assertNotEqual(a["sha256"], b["sha256"])
        self.assertEqual(fp.hamming(a["dhash"], c["dhash"]), 64)

    def test_cli(self):
        paths = [str(self.save(n, Image.new("RGB", (4, 4), c))) for n, c in
                 (("x.png", (0, 0, 0)), ("y.png", (0, 0, 0)), ("z.png", (9, 9, 9)))]
        paths.append(str(self.save("w.png", Image.new("RGB", (5, 4)))))
        with contextlib.redirect_stdout(io.StringIO()) as printed:
            self.assertEqual(fp.main(paths), 0)
        groups = [json.loads(line) for line in printed.getvalue().splitlines()]
        self.assertEqual([g["records"] for g in groups], [paths[:3], paths[3:]])
        with contextlib.redirect_stderr(io.StringIO()), self.assertRaises(SystemExit):
            fp.main(paths + ["--max-distance", "65"])
        (self.root / "not.png").write_bytes(b"text")
        with contextlib.redirect_stderr(io.StringIO()) as said, self.assertRaises(SystemExit):
            fp.main([str(self.root / "not.png")])
        self.assertIn("not.png", said.getvalue())


if __name__ == "__main__":
    unittest.main()
