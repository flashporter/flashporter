#!/usr/bin/env python3
"""Tests of tools/port.py swf_roots / swf_document: the document class of a decompiled SWF.

    python -m unittest discover tools/tests
"""
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import port  # noqa: E402


def sources(files):
    """a temporary source folder with the given {relative path: text} files"""
    tmp = tempfile.TemporaryDirectory()
    root = Path(tmp.name)
    for name, text in files.items():
        (root / name).write_text(text, encoding="utf-8")
    return tmp, root


class SwfRootsTest(unittest.TestCase):
    def test_plain_names(self):
        tmp, src = sources({"Main.as": 'package { [SWF(width="320", height="240")] '
                                       '[Frame(factoryClass="Preloader")] public class Main {} }'})
        with tmp:
            self.assertEqual(port.swf_roots(src), ["Main", "Preloader"])
            self.assertEqual(port.swf_document(src)[:3], ("Preloader", 320, 240))

    def test_a_name_ffdec_wrote_between_section_signs(self):
        # an obfuscated SWF (Microputt): FFDec writes the name the program keeps between section signs
        tmp, src = sources({"§_-c§.as": 'package { [SWF(width="494", height="300")] '
                                        'public dynamic class §_-c§ {} }'})
        with tmp:
            self.assertEqual(port.swf_roots(src), ["__c"])
            self.assertEqual(port.swf_document(src)[0], "__c")


if __name__ == "__main__":
    unittest.main()
