'''Regression tests for avm1.swf placement and clip-action parsing.

    python tools/tests/test_avm1_placement_parser.py
'''

import struct
import sys
import unittest
from pathlib import Path
from unittest.mock import MagicMock

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "avm1"))
from swf import Filter, Reader, Tag, Timeline, _clip_actions, _placement  # noqa: E402


class _Bits:
    '''MSB-first bit writer for synthetic SWF records.'''

    def __init__(self):
        self.bits = []

    def write(self, value, n):
        for i in range(n - 1, -1, -1):
            self.bits.append((value >> i) & 1)

    def signed(self, value, n):
        self.write(value & ((1 << n) - 1), n)

    def data(self):
        bits = list(self.bits)
        bits.extend([0] * ((8 - len(bits) % 8) % 8))
        out = bytearray()
        for i in range(0, len(bits), 8):
            byte = 0
            for bit in bits[i:i + 8]:
                byte = (byte << 1) | bit
            out.append(byte)
        return bytes(out)


def _matrix(a=1.0, d=1.0, tx=0.0, ty=0.0):
    w = _Bits()
    w.write(1, 1)
    w.write(18, 5)
    w.signed(int(a * 65536), 18)
    w.signed(int(d * 65536), 18)
    w.write(0, 1)
    w.write(9, 5)
    w.signed(int(tx * 20), 9)
    w.signed(int(ty * 20), 9)
    return w.data()


def _cxform(alpha):
    w = _Bits()
    w.write(0, 1)
    w.write(1, 1)
    w.write(10, 4)
    for value in (0, 0, 0, alpha):
        w.signed(value, 10)
    return w.data()


def _cxform_rgb(mult, add):
    w = _Bits()
    w.write(1, 1)
    w.write(1, 1)
    w.write(10, 4)
    for value in mult + add:
        w.signed(value, 10)
    return w.data()


def _blur_filter():
    return bytes([1, 1]) + struct.pack('<i', 0) + struct.pack('<i', 0) + bytes([0])


def _clip_actions_v5(records):
    out = bytearray(struct.pack('<H', 0))
    out += struct.pack('<H', 0)
    for flags, actions in records:
        out += struct.pack('<H', flags)
        out += struct.pack('<I', len(actions))
        out += actions
    out += struct.pack('<H', 0)
    return bytes(out)


def _clip_actions_v6(records):
    out = bytearray(struct.pack('<H', 0))
    out += struct.pack('<I', 0)
    for flags, key, actions in records:
        payload = (bytes([key]) if flags & 0x20000 else b'') + actions
        out += struct.pack('<I', flags)
        out += struct.pack('<I', len(payload))
        out += payload
    out += struct.pack('<I', 0)
    return bytes(out)


class _MovieStub:
    '''Permissive Movie stand-in: unknown fields are cached mocks.'''

    def __init__(self, version=6):
        self.__dict__['_fields'] = {'version': version}

    def __getattr__(self, name):
        fields = self.__dict__.setdefault('_fields', {})
        if name not in fields:
            fields[name] = MagicMock(name=name)
        return fields[name]

    def __setattr__(self, name, value):
        self.__dict__.setdefault('_fields', {})[name] = value


IDENTITY = (1.0, 0.0, 0.0, 1.0, 0.0, 0.0)
BLUR = Filter(1, (0.0, 0.0))
LABEL_ACTIONS = bytes([0x96, 0]) + b'label' + bytes([0, 0, 0])
STOP = bytes([0x07])


class PlacementParserTests(unittest.TestCase):

    def test_place_object2_character_matrix_ratio_name_clip_depth(self):
        body = bytes([0x76])
        body += struct.pack('<HH', 1, 42)
        body += bytes([0])
        body += struct.pack('<H', 0)
        body += b'hero' + bytes([0])
        body += struct.pack('<H', 3)
        tl = Timeline()
        _placement(Tag(26, 0, body), _MovieStub(), tl, 0, 6)
        self.assertEqual(tl.places, [(1, 1, 42, 'hero', IDENTITY)])
        self.assertEqual(tl.ratios, {0: 0})
        self.assertEqual(tl.clips, {0: 3})
        self.assertEqual(tl.moves, set())
        self.assertEqual(tl.opacity, {})
        self.assertEqual(tl.blends, {})
        self.assertEqual(tl.filters, {})
        self.assertEqual(tl.events, {})

    def test_place_object2_move_without_character_keeps_cxform_opacity(self):
        body = bytes([0x09]) + struct.pack('<H', 2) + _cxform(128)
        tl = Timeline()
        _placement(Tag(26, 0, body), _MovieStub(), tl, 0, 6)
        self.assertEqual(tl.places, [(1, 2, -1, None, None)])
        self.assertEqual(tl.moves, {0})
        self.assertEqual(tl.opacity, {0: 128})
        self.assertEqual(tl.ratios, {})
        self.assertEqual(tl.clips, {})
        self.assertEqual(tl.blends, {})
        self.assertEqual(tl.filters, {})
        self.assertEqual(tl.events, {})

    def test_place_object3_filters_blend_cache_visible_background_and_key_record(self):
        body = struct.pack('<HH', 0x6FEE, 4)
        body += b'com.example.Clip' + bytes([0])
        body += struct.pack('<H', 7)
        body += _matrix(1.0, 1.0, 10.0, -5.0)
        body += _cxform(192)
        body += b'clip' + bytes([0])
        body += struct.pack('<H', 9)
        body += _blur_filter()
        body += bytes([5, 1, 0])
        body += bytes([0x11, 0x22, 0x33, 0x44])
        body += _clip_actions_v6([(0x00020001, 65, LABEL_ACTIONS)])
        tl = Timeline()
        _placement(Tag(70, 0, body), _MovieStub(6), tl, 0, 6)
        self.assertEqual(tl.places, [(1, 4, 7, 'clip', (1.0, 0.0, 0.0, 1.0, 10.0, -5.0))])
        self.assertEqual(tl.filters, {0: (BLUR,)})
        self.assertEqual(tl.blends, {0: 5})
        self.assertEqual(tl.clips, {0: 9})
        self.assertEqual(tl.opacity, {0: 192})
        self.assertEqual(tl.events, {0: [(0x00020001, 65, LABEL_ACTIONS)]})
        self.assertEqual(tl.ratios, {})
        self.assertEqual(tl.moves, set())

    def test_place_object3_image_class_name_move_visible_and_blend_one(self):
        body = struct.pack('<HH', 0x3601, 5)
        body += b'img' + bytes([0])
        body += bytes([1, 1, 1])
        tl = Timeline()
        _placement(Tag(70, 0, body), _MovieStub(6), tl, 0, 6)
        self.assertEqual(tl.places, [(1, 5, -1, None, None)])
        self.assertEqual(tl.moves, {0})
        self.assertEqual(tl.blends, {0: 1})  # normal again: the move ends the mode before
        self.assertEqual(tl.filters, {})
        self.assertEqual(tl.opacity, {})
        self.assertEqual(tl.clips, {})
        self.assertEqual(tl.ratios, {})
        self.assertEqual(tl.events, {})

    def test_place_object2_actions_version_five_uses_u16_records(self):
        body = bytes([0x82]) + struct.pack('<HH', 6, 8) + _clip_actions_v5([(1, STOP)])
        tl = Timeline()
        _placement(Tag(26, 0, body), _MovieStub(5), tl, 0, 5)
        self.assertEqual(tl.places, [(1, 6, 8, None, None)])
        self.assertEqual(tl.events, {0: [(1, 0, STOP)]})
        self.assertEqual(tl.moves, set())
        self.assertEqual(tl.ratios, {})
        self.assertEqual(tl.opacity, {})
        self.assertEqual(tl.clips, {})
        self.assertEqual(tl.blends, {})
        self.assertEqual(tl.filters, {})

    def test_clip_actions_version_gate_and_key_code(self):
        self.assertEqual(_clip_actions(Reader(_clip_actions_v5([(1, STOP)])), 5),
                         [(1, 0, STOP)])
        self.assertEqual(
            _clip_actions(Reader(_clip_actions_v6([(0x00020001, 65, LABEL_ACTIONS)])), 6),
            [(0x00020001, 65, LABEL_ACTIONS)])

    def test_place_object2_parses_rgb_cxform_multipliers_and_offsets(self):
        body = bytes([0x0A]) + struct.pack('<HH', 1, 11) + _cxform_rgb((128, 256, 64, 256), (10, 20, 30, 5))
        tl = Timeline()
        _placement(Tag(26, 0, body), _MovieStub(), tl, 0, 6)
        self.assertEqual(tl.opacity, {0: 256})
        self.assertEqual(tl.cxforms, {0: (0.5, 1.0, 0.25, 1.0, 10.0, 20.0, 30.0, 5.0)})

    def test_places_and_metadata_are_indexed_by_place(self):
        first = bytes([0x02]) + struct.pack('<HH', 3, 11)
        second = bytes([0x09]) + struct.pack('<H', 4) + _cxform(64)
        tl = Timeline()
        _placement(Tag(26, 0, first), _MovieStub(), tl, 0, 6)
        _placement(Tag(26, 0, second), _MovieStub(), tl, 1, 6)
        self.assertEqual([p[1:] for p in tl.places],
                         [(3, 11, None, None), (4, -1, None, None)])
        self.assertEqual(tl.moves, {1})
        self.assertEqual(tl.opacity, {1: 64})
        self.assertEqual(tl.ratios, {})
        self.assertEqual(tl.clips, {})
        self.assertEqual(tl.blends, {})
        self.assertEqual(tl.filters, {})
        self.assertEqual(tl.events, {})


if __name__ == '__main__':
    unittest.main()
