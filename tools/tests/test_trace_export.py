"""The controlled Azahar run ends at FROZEN, before the normal exit path."""
from pathlib import Path
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
from azahar import azahar_farm


class TraceExport(unittest.TestCase):
    def test_scripted_freeze_drains_before_completion_marker(self):
        src = (ROOT / "platform/flash/main_3ds.c").read_text(encoding="utf-8")
        freeze = src[src.index("if (frozen && step == LEAD_OFF && ++frozenFrames"):src.index('"FROZEN at frame')]
        self.assertIn("trace_finish(isNew3ds)", freeze)
        finish = src.split("static void trace_finish(bool isNew3ds)", 1)[1].split("\n}", 1)[0]
        self.assertLess(finish.index("aheadExit()"), finish.index("Ft_export(&Ft_worker"))
        self.assertIn("Ft_main.clock = NULL", finish)

    def test_collect_sidecars_only_if_present(self):
        with tempfile.TemporaryDirectory() as name:
            root = Path(name)
            out = root / "out"
            out.mkdir()
            (root / "runtime.log").write_bytes(b"old")
            (root / "other.bin").write_bytes(b"unrelated")
            azahar_farm.collect_logs(root, out)
            self.assertEqual([f.name for f in out.iterdir()], ["runtime.log"])
            for path in ("frame_trace.bin", "frame_worker.bin"):
                (root / path).write_bytes(b"\x00\xff")
            azahar_farm.collect_logs(root, out)
            for path in ("frame_trace.bin", "frame_worker.bin"):
                self.assertEqual((out / path).read_bytes(), b"\x00\xff")
