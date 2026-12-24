"""flash.c bitmapRefs names every pointer of flash.h BITMAPDATA_FIELDS: one left out is a block the collector frees while a picture has it"""
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]


class BitmapRefs(unittest.TestCase):
    def test_every_pointer(self):
        header = (ROOT / "flash/flash.h").read_text(encoding="utf-8")
        fields = header.split("#define BITMAPDATA_FIELDS", 1)[1].split("typedef struct BitmapData {", 1)[0]
        fields = re.sub(r"/\*.*?\*/", "", fields.replace("\\\n", "\n"), flags=re.S)
        outer = re.sub(r"struct \{(.*?)\} pack;", "", fields, flags=re.S)
        inner = re.search(r"struct \{(.*?)\} pack;", fields, flags=re.S).group(1)
        want = set(re.findall(r"\*(\w+)\s*[;,]", outer)) | {"pack." + n for n in re.findall(r"\*(\w+)\s*[;,]", inner)}
        self.assertIn("pixels", want)
        self.assertIn("pack.old", want)
        code = (ROOT / "flash/flash.c").read_text(encoding="utf-8")
        have = set(re.findall(r"BITMAP_REF\(([\w.]+)\)[,}]", code))
        self.assertEqual(have, want)


if __name__ == "__main__":
    unittest.main()
