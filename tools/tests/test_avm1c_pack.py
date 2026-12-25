'''Regression tests for the shared AVM1 C backend helpers.

    python tools/tests/test_avm1c_pack.py
'''
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "avm1"))

import avm1c
import swf
from swf import Tag, Timeline


class FramesOfTests(unittest.TestCase):
    def test_frames_of_drops_trailing_end_only_pseudo_frame(self):
        timeline = Timeline(frames=[
            [Tag(12, 0, b'a')],
            [Tag(0, 0, b'')],
        ])
        self.assertEqual([[t.code for t in frame] for frame in avm1c.frames_of(timeline)], [[12]])

        kept = Timeline(frames=[
            [Tag(0, 0, b'')],
            [Tag(0, 0, b''), Tag(12, 0, b'x')],
        ])
        self.assertEqual([[t.code for t in frame] for frame in avm1c.frames_of(kept)], [[0], [0, 12]])
        self.assertEqual(avm1c.frames_of(Timeline()), [])


class PackTests(unittest.TestCase):
    def test_pack_collects_doaction_blocks_lengths_frame_first_and_labels(self):
        timeline = Timeline(
            frames=[
                [Tag(12, 0, b'ab'), Tag(1, 0, b'show')],
                [Tag(12, 0, b'c'), Tag(12, 0, b'de')],
                [Tag(0, 0, b'')],
            ],
            labels={1: 'first', 2: 'second', 3: 'ignored'},
        )
        blocks, lengths, first, labels = avm1c.pack(timeline)
        self.assertEqual(blocks, [b'ab', b'c', b'de'])
        self.assertEqual(lengths, [2, 1, 2])
        self.assertEqual(first, [0, 1, 3])
        self.assertEqual(labels, ['first', 'second'])


class SpellingTests(unittest.TestCase):
    @staticmethod
    def movie(version, *words):
        pool = len(words).to_bytes(2, "little") + b"".join(w.encode() + b"\0" for w in words)
        return swf.Movie("m.swf", version, 1, 1, 30.0, 1, Timeline(), action_blocks=[("root", b"\x88" + len(pool).to_bytes(2, "little") + pool + b"\0")])

    def test_a_name_in_two_cases_of_two_movies(self):
        rows = avm1c.spellings([self.movie(6, "tileWidth", "onenterframe", "alike"), self.movie(7, "a.tilewidth")], {"onEnterFrame", "other"})
        self.assertEqual(rows, [("onEnterFrame", "onenterframe", True, False), ("onenterframe", "onEnterFrame", False, True),
                                ("tileWidth", "tilewidth", False, False), ("tilewidth", "tileWidth", False, False)])

    def test_the_case_counts_from_swf_7_on(self):
        self.assertEqual(avm1c.spellings([self.movie(7, "tileWidth", "tilewidth")], set()), [])

    def test_the_player_knows_its_own_names(self):
        self.assertLessEqual({"onEnterFrame", "_x", "attachMovie", "getBytesLoaded"}, avm1c.player_names())


class CStrTests(unittest.TestCase):
    def test_cstr_encodes_none_ascii_nul_quotes_and_utf8(self):
        cases = [
            (None, 'NULL'),
            ('Hello, world!', '"Hello, world!"'),
            ('A\x00B', '"A\\000B"'),
            ('"\\?', '"\\042\\134\\077"'),
            ('café', '"caf\\303\\251"'),
            ('中', '"\\344\\270\\255"'),
        ]
        for value, expected in cases:
            with self.subTest(value=value):
                self.assertEqual(avm1c.cstr(value), expected)


class CFloatTests(unittest.TestCase):
    def test_cfloat_formats_zero_nan_inf_and_adds_float_suffix(self):
        cases = [
            (0.0, '0.0f'),
            (-0.0, '0.0f'),
            (float('nan'), '0.0f'),
            (float('inf'), '0.0f'),
            (float('-inf'), '0.0f'),
            (1.0, '1.0f'),
            (1.5, '1.5f'),
            (-2.25, '-2.25f'),
            (1e20, '1e+20f'),
        ]
        for value, expected in cases:
            with self.subTest(value=value):
                self.assertEqual(avm1c._cfloat(value), expected)


class BytesArrayTests(unittest.TestCase):
    def test_bytes_array_uses_sixteen_byte_rows_and_handles_empty(self):
        self.assertEqual(avm1c.bytes_array('blob', bytes(range(16))), [
            'static const unsigned char blob[] = {',
            '\t0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15',
            '};',
        ])
        self.assertEqual(avm1c.bytes_array('blob', bytes(range(17))), [
            'static const unsigned char blob[] = {',
            '\t0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15,',
            '\t16',
            '};',
        ])
        self.assertEqual(avm1c.bytes_array('empty', b''), [
            'static const unsigned char empty[] = {',
            '\t0',
            '};',
        ])


class PlaceTextTests(unittest.TestCase):
    def test_place_text_emits_events_filters_and_placement_fields(self):
        calls = []

        def emit(name, block):
            calls.append((name, block))
            return 'code_' + name

        out = []
        records = [(1, 7, b'act'), (0, 0, b'')]
        self.assertEqual(
            avm1c.place_text((2, 5, 7, 'txt', None), records, 'ev', emit, out, 200, blend=3, clip_depth=4),
            '{2, 5, 7, "txt", 0, 0, 1, 1, 0, 0, ev, 2, 201, 3, 4, 0, 1, 0, 0, 1, NULL, 0, 0, NULL}',
        )
        self.assertEqual(calls, [('ev_0', b'act'), ('ev_1', b'')])
        self.assertEqual(out, [
            'static const Avm1Event ev[] = {{1, 7, code_ev_0, 3}, {0, 0, code_ev_1, 0}};',
        ])

        out = []
        filters = [
              swf.Filter(1, (0.5, 1.0), quality=3),
            swf.Filter(3, (4.0, 45.0, 5.0, 6.0, 1.0), ((0xFFFFFF, 1.0, 0), (0x123456, 0.5, 0)), 1, 2),
        ]
        self.assertEqual(
            avm1c.place_text((0, 0, 0, None, (1, 1, 1, 2, 0, 0)), [], 'ev', emit, out, None, filters=filters),
            '{0, 0, 0, NULL, 0, 0, 1.41421356237, 2.2360679775, 45, 1, NULL, 0, 0, 0, 0, 1, 1, 1, 1, 2, flt_ev, 2, 0, NULL}',
        )
        self.assertEqual(out, [
            'static const float flt_ev_0[] = {0.5f, 1.0f};',
            'static const float flt_ev_1[] = {16777215.0f, 1.0f, 0.0f, 1193046.0f, 0.5f, 0.0f, 4.0f, 45.0f, 5.0f, 6.0f, 1.0f};',
            'static const Avm1Filter flt_ev[] = {{1, 3, 0, 0, 2, flt_ev_0}, {3, 1, 2, 2, 5, flt_ev_1}};',
        ])


    def test_colour_transform_back_to_plain(self):
        # 2026-12-21: the last key of a colour tween (no colour) was left out, the clip stayed tinted
        red, plain = (1, 0, 0, 1, 0, 0, 0, 0), (1, 1, 1, 0.5, 0, 0, 0, 0)
        places = [(1, 5, 2, None, None), (2, 5, -1, None, None), (3, 5, -1, None, None), (3, 6, 2, None, None)]
        self.assertEqual(avm1c.coloured_places(places, {0: red, 1: plain, 2: plain, 3: plain}), {0, 1})

    def test_place_text_emits_cxform_and_picture_id(self):
        out = []
        row = avm1c.place_text((1, 1, 2, None, None), [], 'ev', lambda n, b: 'x', out, None,
                               cxform="cx_ev", picture=9)
        self.assertEqual(
            row,
            '{1, 1, 2, NULL, 0, 0, 1, 1, 0, 0, NULL, 0, 0, 0, 0, 0, 1, 0, 0, 1, NULL, 0, 9, cx_ev}',
        )


if __name__ == '__main__':
    unittest.main()
