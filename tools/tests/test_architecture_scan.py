"""Focused checks for the architecture inventory. Never run or import scanned files."""
import csv
import json
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from architecture_scan import scan  # noqa: E402


def rows(folder, name):
    with (folder / name).open(encoding="utf-8-sig", newline="") as f:
        return list(csv.DictReader(f, delimiter=";"))


class Inventory(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.home = Path(tmp.name)
        self.root = self.home / "root"
        self.root.mkdir()
        self.out = self.home / "scan"
        self.paths = {}
        listing = patch.object(scan, "snapshot", side_effect=lambda root: ("abc", self.paths.copy()))
        listing.start()
        self.addCleanup(listing.stop)

    def add(self, name, body, state="tracked"):
        self.paths[name] = state
        path = self.root / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(body, encoding="utf-8")

    def test_locations_include_unmatched_symbols_and_skip_comments(self):
        self.add("flash/çizim.c", "/* heap\n worker */\nstatic void paint(void) {\n    upload();\n}\n")
        self.add("tools/helper.py", "# alloc\ndef square(x):\n    return x*x\nraise Exception()\n", "untracked")
        self.add("demo.as", "public class Example {\n public function get bounds():Number { return 1; }\n}")
        self.add("fixture.png", "not code")
        info = scan.run(self.root, self.out)
        self.assertEqual((info["source_files"], info["python_ast"]), (3, 1))
        self.assertEqual(info["no_keyword_match"], 1)
        symbols = {(s["name"], s["line"]) for s in rows(self.out, "symbols.csv")}
        self.assertTrue({("paint", "3"), ("square", "2"), ("bounds", "2")} <= symbols)
        matches = {(s["file"], s["topic"], s["candidate_lines"]) for s in rows(self.out, "matches.csv")}
        self.assertEqual(matches, {("flash/çizim.c", "4.6", "4"), ("demo.as", "4.8", "2")})
        self.assertEqual(len(rows(self.out, "inventory.csv")), 4)

    def test_baseline_detects_changes_even_with_no_topic_hit(self):
        self.add("gone.c", "int a;")
        self.add("same.h", "")
        self.add("new.py", "x = 1")
        self.add("note.md", "A")
        scan.run(self.root, self.out)
        self.assertEqual(scan.run(self.root, self.home / "same", self.out)["changed_sources"], 0)
        del self.paths["gone.c"]
        self.add("new.py", "x = 2")
        self.add("note.md", "B")
        self.add("extra.as", "", "untracked")
        after = self.home / "after"
        with patch.object(scan, "git", return_value=str(self.root)), patch("builtins.print"):
            self.assertEqual(scan.main([str(self.root), str(after), "--baseline", str(self.out)]), 2)
        changed = {r["file"]: r for r in rows(after, "changed.csv")}
        self.assertEqual(set(changed), {"gone.c", "extra.as", "new.py"})
        self.assertEqual(changed["gone.c"]["current_sha256"], "")
        self.assertEqual(changed["extra.as"]["previous_sha256"], "")

    def test_bad_baseline_cannot_claim_a_match(self):
        self.add("demo.as", "")
        scan.run(self.root, self.out)
        (self.out / "inventory.csv").write_text("file;group;sha256\n", encoding="utf-8")
        with self.assertRaises(ValueError):
            scan.run(self.root, self.home / "after", self.out)

    def test_reject_unsafe_output_and_incomplete_source(self):
        self.add("demo.py", "def broken(")
        with self.assertRaises(ValueError):
            scan.run(self.root, self.root / "generated")
        self.out.mkdir()
        with self.assertRaises(FileExistsError):
            scan.run(self.root, self.out)
        with self.assertRaises(SyntaxError):
            scan.run(self.root, self.home / "invalid")
        self.assertFalse((self.home / "invalid/summary.json").exists())

    def test_source_added_during_scan_invalidates_result(self):
        self.add("first.h", "int x;")
        with patch.object(scan, "snapshot", side_effect=[("abc", self.paths), ("abc", {**self.paths, "b.c": "tracked"})]):
            with self.assertRaises(RuntimeError):
                scan.run(self.root, self.out)
        self.assertFalse((self.out / "summary.json").exists())

    def test_checkout_includes_new_code_but_excludes_build_artifacts(self):
        answers = ["abc\n", "code.c\0removed.h\0", "work in progress.py\0", "extra.h\0sub/build/x.c\0out/y.c\0"]
        for name in ("code.c", "work in progress.py", "extra.h", "sub/build/x.c", "out/y.c"):
            self.add(name, "")
        with patch.object(scan, "snapshot", self.original_snapshot), patch.object(scan, "git", side_effect=answers):
            head, files = scan.snapshot(self.root)
        self.assertEqual(head, "abc")
        self.assertEqual(files, {"code.c": "tracked", "work in progress.py": "untracked", "extra.h": "ignored-source"})

    original_snapshot = staticmethod(scan.snapshot)

    def test_file_changed_during_scan_invalidates_result(self):
        self.add("demo.as", "public class Demo {}")

        def change(name, text, symbols):
            (self.root / name).write_text("public class Changed {}", encoding="utf-8")
            return text

        with patch.object(scan, "index_file", side_effect=change):
            with self.assertRaises(RuntimeError):
                scan.run(self.root, self.out)
        self.assertFalse(self.out.exists())

    def test_no_output_reuse(self):
        self.add("sample.py", "print('a')")
        scan.run(self.root, self.out)
        before = json.loads((self.out / "summary.json").read_text(encoding="utf8"))
        with self.assertRaises(FileExistsError):
            scan.run(self.root, self.out)
        self.assertEqual(before["source_files"], 1)


if __name__ == "__main__":
    unittest.main()
