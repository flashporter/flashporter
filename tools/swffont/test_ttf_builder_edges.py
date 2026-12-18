"""Tests of ttf.py's table builders: checksums, the table directory, cmap 4, name, contours and glyph
data (2026-12-18). The expected values are what the code does today.

    python tools/swffont/test_ttf_builder_edges.py
"""
import struct
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import ttf  # noqa: E402


class ChecksumTests(unittest.TestCase):
    def test_checksum_pads_to_four_byte_words(self):
        self.assertEqual(ttf.checksum(b''), 0)
        self.assertEqual(ttf.checksum(bytes.fromhex('01')), 0x01000000)
        self.assertEqual(ttf.checksum(bytes.fromhex('010203')), 0x01020300)

    def test_checksum_wraps_modulo_2_to_32(self):
        self.assertEqual(ttf.checksum(bytes.fromhex('ffffffff00000001')), 0)
        self.assertEqual(ttf.checksum(bytes.fromhex('ffffffffffffffff')), 0xFFFFFFFE)


class AssembleTests(unittest.TestCase):
    def test_assemble_sorts_directory_and_sets_head_adjustment(self):
        font = ttf.assemble({'name': b'AB', 'head': bytes(12), 'cmap': bytes.fromhex('01020304')})
        self.assertEqual(font[:12], struct.pack('>IHHHH', 0x00010000, 3, 32, 1, 16))
        records = []
        for i in range(3):
            records.append(struct.unpack('>4sIII', font[12 + 16 * i:28 + 16 * i]))
        self.assertEqual([r[0] for r in records], [b'cmap', b'head', b'name'])
        self.assertEqual([r[2] for r in records], [60, 64, 76])
        self.assertEqual([r[3] for r in records], [4, 12, 2])
        for tag, check, offset, length in records:
            data = font[offset:offset + length]
            if tag == b'head':
                data = data[:8] + bytes(4) + data[12:]
            self.assertEqual(ttf.checksum(data), check)
        self.assertEqual(font[60:64], bytes.fromhex('01020304'))
        self.assertEqual(font[64:72], bytes(8))
        self.assertEqual(font[72:76], struct.pack('>I', 0xF2EF786F))
        self.assertEqual(font[76:78], b'AB')
        self.assertEqual(font[78:], bytes(2))
        self.assertEqual(ttf.checksum(font), 0xB1B0AFBA)


class CmapTests(unittest.TestCase):
    def test_cmap4_sorts_segments_and_sets_search_fields(self):
        cmap = ttf.cmap4({0x42: 3, 0x41: 2})
        self.assertEqual(cmap, bytes.fromhex(
            '00000001000300010000000C'
            '0004002800000006000400010002'
            '00410042FFFF'
            '0000'
            '00410042FFFF'
            'FFC1FFC10001'
            '000000000000'))


class NameTableTests(unittest.TestCase):
    def _records(self, table):
        count, string_offset = struct.unpack('>HH', table[2:6])
        records = []
        for i in range(count):
            _platform, _encoding, _language, nid, length, offset = struct.unpack(
                '>HHHHHH', table[6 + 12 * i:18 + 12 * i])
            text = table[string_offset + offset:string_offset + offset + length]
            records.append((nid, text.decode('utf-16-be')))
        return records

    def test_name_table_writes_utf16be_records_and_sanitizes_postscript_name(self):
        table = ttf.name_table('My Font!', 'Bold')
        self.assertEqual(struct.unpack('>HHH', table[:6]), (0, 5, 66))
        self.assertEqual(self._records(table), [
            (1, 'My Font!'),
            (2, 'Bold'),
            (3, 'My Font! Bold'),
            (4, 'My Font! Bold'),
            (6, 'MyFont'),
        ])
        self.assertEqual(table[66 + 76:66 + 88], 'MyFont'.encode('utf-16-be'))

    def test_name_table_falls_back_to_font_for_empty_postscript_name(self):
        records = dict(self._records(ttf.name_table('!!!', 'Regular')))
        self.assertEqual(records[4], '!!!')
        self.assertEqual(records[6], 'font')


class ContourTests(unittest.TestCase):
    def test_to_contours_reverses_contours_and_points_ceilings_and_flips_y(self):
        commands = [
            ('M', 1.25, 2.25),
            ('L', 3.25, 4.25),
            ('Z',),
            ('M', 5.25, 6.25),
            ('Q', 7.25, 8.25, 9.25, 10.25),
            ('Z',),
        ]
        self.assertEqual(ttf.to_contours(commands, 10), [
            [(93, -103, True), (73, -83, False), (53, -63, True)],
            [(33, -43, True), (13, -23, True)],
        ])


class GlyphDataTests(unittest.TestCase):
    def test_glyph_data_computes_box_clamps_deltas_and_pads(self):
        out, box = ttf.glyph_data([
            [(30000, 30000, True), (-30000, -30000, False)],
            [(30000, 30000, True)],
        ])
        self.assertEqual(box, (-30000, -30000, 30000, 30000))
        self.assertEqual(out, (
            struct.pack('>hhhhhHHH', 2, -30000, -30000, 30000, 30000, 1, 2, 0)
            + bytes.fromhex('010001')
            + struct.pack('>hhh', 30000, -32768, 32767)
            + struct.pack('>hhh', 30000, -32768, 32767)
            + bytes(1)
        ))
        self.assertEqual(len(out), 32)
        self.assertEqual(out[-1], 0)

    def test_glyph_data_empty(self):
        self.assertEqual(ttf.glyph_data([]), (b'', (0, 0, 0, 0)))


if __name__ == "__main__":
    unittest.main()
