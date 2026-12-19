#!/usr/bin/env python3
"""audit/ stays small and searchable: every file is in audit/README.md, links between the documents work, and the main
files do not point at line numbers of documents (2026-12-19: 24 of 60 records were in no index, so old trials were
proposed again, and most line numbers written six days before named other lines).

    python -m unittest discover tools/tests
"""
import re
import unittest
from pathlib import Path
from urllib.parse import unquote

ROOT = Path(__file__).resolve().parents[2]
AUDIT = ROOT / "audit"
LIVING = sorted(p.name for p in AUDIT.glob("*.md"))


def links(path):
    """(line number, target) of the relative Markdown links of a file"""
    for n, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
        for target in re.findall(r"\]\(([^)\s]+)\)", line):
            if not re.match(r"(https?:|mailto:|#)", target):
                yield n, unquote(target.split("#")[0])


class AuditIndexTest(unittest.TestCase):
    def test_every_record_is_in_the_index(self):
        listed = {(AUDIT / t).resolve() for _n, t in links(AUDIT / "README.md")}
        missing = [f.relative_to(AUDIT).as_posix() for f in sorted(AUDIT.rglob("*"))
                   if f.is_file() and f != AUDIT / "README.md" and f.resolve() not in listed]
        self.assertEqual(missing, [], "not in audit/README.md")

    def test_links_work(self):
        broken = []
        files = sorted(AUDIT.rglob("*.md")) + sorted((ROOT / "docs").glob("*.md")) + [ROOT / "README.md", ROOT / "AGENTS.md"]
        for f in files:
            for n, target in links(f):
                path = (f.parent / target).resolve()
                # another project's folder (../flixel-3ds) is not on every computer
                if (path == ROOT or ROOT in path.parents) and not path.exists():
                    broken.append("%s:%d -> %s" % (f.relative_to(ROOT).as_posix(), n, target))
        self.assertEqual(broken, [])

    def test_living_files_name_no_document_lines(self):
        bad = []
        for name in LIVING:
            for n, line in enumerate((AUDIT / name).read_text(encoding="utf-8").splitlines(), 1):
                bad += ["%s:%d: %s" % (name, n, m) for m in re.findall(r"[\w./-]+\.md:\d+", line)]
        self.assertEqual(bad, [], "name a heading, a mistake number or a function instead")


if __name__ == "__main__":
    unittest.main()
