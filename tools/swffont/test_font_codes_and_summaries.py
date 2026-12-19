"""Tests of export_fonts.py's character codes (narrow, wide, DefineFont3), DefineFont4, the tag table,
layout_summary, summary_entry and font_json (2026-12-19). The expected values are what the code does today.

    python tools/swffont/test_font_codes_and_summaries.py
"""
import struct
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

from export_fonts import (  # noqa: E402
    Font,
    FontError,
    Glyph,
    font_json,
    layout_summary,
    parse_define_font2,
    parse_define_font4,
    parse_font_tag,
    summary_entry,
)


def font2_body(codes, wide_codes=False, flags=None):
    if flags is None:
        flags = 0x04 if wide_codes else 0
    name = b'F2'
    num = len(codes)
    shapes = [b'\x00\x00'] * num
    at = num * 4 + 4 if flags & 0x08 else num * 2 + 2
    offsets = []
    for shape in shapes:
        offsets.append(at)
        at += len(shape)
    code_offset = at
    if flags & 0x08:
        offset_bytes = b''.join(struct.pack('<I', value) for value in offsets)
        code_offset_bytes = struct.pack('<I', code_offset)
    else:
        offset_bytes = b''.join(struct.pack('<H', value) for value in offsets)
        code_offset_bytes = struct.pack('<H', code_offset)
    out = [
        struct.pack('<H', 7),
        bytes([flags]),
        bytes([0]),
        bytes([len(name)]),
        name,
        struct.pack('<H', num),
        offset_bytes,
        code_offset_bytes,
    ]
    out.extend(shapes)
    if wide_codes:
        out.extend(struct.pack('<H', code) for code in codes)
    else:
        out.append(bytes(codes))
    return b''.join(out)


def font4_body(font_id, bits, rest):
    return struct.pack('<H', font_id) + bytes([bits]) + rest


class Font2Codes(unittest.TestCase):
    def test_narrow_codes(self):
        font = parse_define_font2(font2_body([65, 66]), 48)
        self.assertEqual(font.errors, [])
        self.assertFalse(font.flags['wideCodes'])
        self.assertEqual([glyph.code for glyph in font.glyphs], [65, 66])

    def test_wide_codes_flag(self):
        font = parse_define_font2(font2_body([0x1234, 0xABCD], wide_codes=True), 48)
        self.assertEqual(font.errors, [])
        self.assertTrue(font.flags['wideCodes'])
        self.assertEqual([glyph.code for glyph in font.glyphs], [0x1234, 0xABCD])

    def test_tag_75_forces_wide_codes(self):
        font = parse_define_font2(font2_body([0x0102], wide_codes=True, flags=0), 75)
        self.assertEqual(font.errors, [])
        self.assertFalse(font.flags['wideCodes'])
        self.assertEqual([glyph.code for glyph in font.glyphs], [0x0102])


class Font4Data(unittest.TestCase):
    def test_name_flags_and_cff(self):
        body = font4_body(7, 0x0F, b'CFFFont' + bytes([0]) + bytes([1, 2, 3]))
        font = parse_define_font4(body)
        self.assertEqual(font.id, 7)
        self.assertEqual(font.tag, 91)
        self.assertEqual(font.name, 'CFFFont')
        self.assertEqual(font.flags, {'reserved': 1, 'hasFontData': True, 'italic': True, 'bold': True})
        self.assertEqual(font.cff, bytes([1, 2, 3]))
        self.assertEqual(font.errors, [])

    def test_missing_nul_leaves_cff_none(self):
        font = parse_define_font4(font4_body(8, 0x04, b'NoNul'))
        self.assertEqual(font.id, 8)
        self.assertEqual(font.name, 'NoNul')
        self.assertTrue(font.flags['hasFontData'])
        self.assertIsNone(font.cff)

    def test_empty_cff_becomes_none(self):
        font = parse_define_font4(font4_body(9, 0x04, b'Empty' + bytes([0])))
        self.assertEqual(font.name, 'Empty')
        self.assertIsNone(font.cff)


class FontTagDispatch(unittest.TestCase):
    def test_known_tags(self):
        font4 = parse_font_tag(91, font4_body(3, 0, b'CFF' + bytes([0])))
        self.assertEqual((font4.tag, font4.name), (91, 'CFF'))
        font2 = parse_font_tag(48, font2_body([65]))
        self.assertEqual((font2.tag, [glyph.code for glyph in font2.glyphs]), (48, [65]))
        font3 = parse_font_tag(75, font2_body([0x1234], wide_codes=True, flags=0))
        self.assertEqual((font3.tag, [glyph.code for glyph in font3.glyphs]), (75, [0x1234]))

    def test_unknown_tag(self):
        with self.assertRaisesRegex(FontError, 'tag 99 is not a font'):
            parse_font_tag(99, b'')


class Summaries(unittest.TestCase):
    def test_layout_summary(self):
        layout = {'ascent': 800, 'descent': -200, 'leading': 100, 'advances': [10], 'bounds': [{'xmin': 0}], 'kerning': [(1, 2, 3)]}
        font = Font(1, 48, layout=layout)
        self.assertEqual(layout_summary(font), {'ascent': 800, 'descent': -200, 'leading': 100, 'kerning_count': 1})
        self.assertIsNone(layout_summary(Font(2, 48)))

    def test_summary_entry_font2_with_layout(self):
        layout = {'ascent': 700, 'descent': -300, 'leading': 50, 'advances': [1, 2], 'bounds': [{}, {}], 'kerning': [(1, 2, 4)]}
        font = Font(5, 48, name='Body', em=1024, glyphs=[Glyph(0, code=65), Glyph(1)], layout=layout)
        self.assertEqual(summary_entry(font), {
            'id': 5,
            'tag': 48,
            'tag_name': 'DefineFont2',
            'name': 'Body',
            'em': 1024,
            'glyph_count': 2,
            'code_table': [65],
            'layout': {'ascent': 700, 'descent': -300, 'leading': 50, 'kerning_count': 1},
        })

    def test_summary_entry_font2_with_errors(self):
        font = Font(6, 48, name='Broken', glyphs=[Glyph(0, code=67)], errors=['header: bad'])
        self.assertEqual(summary_entry(font), {
            'id': 6,
            'tag': 48,
            'tag_name': 'DefineFont2',
            'name': 'Broken',
            'em': None,
            'glyph_count': 1,
            'code_table': [67],
            'layout': None,
            'errors': ['header: bad'],
        })

    def test_summary_entry_font4(self):
        font = Font(9, 91, name='CFF', cff=bytes([1, 2]), errors=['code table: bad'])
        self.assertEqual(summary_entry(font), {
            'id': 9,
            'tag': 91,
            'tag_name': 'DefineFont4',
            'name': 'CFF',
            'em': None,
            'glyph_count': 0,
            'code_table': [],
            'cff_bytes': 2,
            'note': 'raw CFF data dumped, not parsed',
            'errors': ['code table: bad'],
        })


class FontJson(unittest.TestCase):
    def test_font_json_with_layout(self):
        layout = {'ascent': 500, 'descent': -100, 'leading': 0, 'advances': [], 'bounds': [], 'kerning': []}
        font = Font(11, 48, name='Json', em=2048, flags={'layout': True}, language=1, layout=layout)
        self.assertEqual(font_json(font), {
            'id': 11,
            'tag': 48,
            'tag_name': 'DefineFont2',
            'name': 'Json',
            'em': 2048,
            'flags': {'layout': True},
            'language': 1,
            'glyph_count': 0,
            'code_table': [],
            'layout': layout,
            'glyphs': [],
            'errors': [],
        })

    def test_font_json_with_errors(self):
        font = Font(12, 48, name='Bad', flags={}, language=0, errors=['offset table: short'])
        self.assertEqual(font_json(font), {
            'id': 12,
            'tag': 48,
            'tag_name': 'DefineFont2',
            'name': 'Bad',
            'em': None,
            'flags': {},
            'language': 0,
            'glyph_count': 0,
            'code_table': [],
            'layout': None,
            'glyphs': [],
            'errors': ['offset table: short'],
        })


if __name__ == '__main__':
    unittest.main()
