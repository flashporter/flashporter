"""The port.py entry point for a source-only AVM1 project."""
import json
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

PORT = Path(__file__).resolve().parents[1] / "port.py"


def movie(block):
    body = bytes(1) + struct.pack("<HH", 24 << 8, 1)
    body += struct.pack("<H", (12 << 6) + len(block)) + block + bytes([64, 0, 0, 0])
    return b"FWS" + struct.pack("<BI", 8, 8 + len(body)) + body


class Project(unittest.TestCase):
    def test_inspect(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            (root / "port.json").write_text(json.dumps({"name": "test", "avm1": {"source": "movie.swf"}}))
            source = root / "movie.swf"
            command = [sys.executable, str(PORT), "--game", tmp, "inspect-swf"]

            def run(*args):
                return subprocess.run(command + list(args), cwd=PORT.parent.parent, text=True, capture_output=True)

            source.write_bytes(movie(bytes([7, 0])))
            good = run()
            self.assertEqual(good.returncode, 0, good.stderr)
            self.assertIn("verified in memory", good.stdout)
            self.assertIn("without a VM case", good.stdout)
            bad = root / "bad.swf"
            bad.write_bytes(movie(bytes([0x96, 9, 0, 7])))
            self.assertNotEqual(run("--swf", str(bad)).returncode, 0)
            self.assertFalse((root / "build").exists())


if __name__ == "__main__":
    unittest.main()
