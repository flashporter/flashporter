"""Tests of as2c/emit_avm1.py's helpers: push values, stack effects, straight-line runs, C values,
single entry points and op bodies (2026-12-18). The expected values are what the code does today.

    python tools/tests/test_as2c_emit_avm1_helpers.py
"""
import sys
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "as2c"))

import emit_avm1 as avm1


def _sized(op, payload):
    return bytes([op]) + len(payload).to_bytes(2, 'little') + payload


def _push_string(text=b'x'):
    return _sized(0x96, b'\x00' + text + b'\x00')


def _c(lines):
    return '\n'.join('\t' + line for line in lines)


def _all_kind_payload():
    payload = bytearray()
    fields = []
    for kind in range(10):
        payload.append(kind)
        fields.append((kind, len(payload)))
        if kind == 0:
            payload.extend(b'x\x00')
        else:
            payload.extend(b'\x00' * avm1.SIZES[kind])
    return bytes(payload), tuple(fields)


class EmitAvm1HelpersTest(unittest.TestCase):
    def test_pushes_all_kinds_with_offsets(self):
        payload, expected = _all_kind_payload()
        self.assertEqual(avm1.pushes(payload, 0, len(payload)), expected)
        code = b'ab' + payload
        shifted = tuple((kind, offset + 2) for kind, offset in expected)
        self.assertEqual(avm1.pushes(code, 2, len(code)), shifted)

    def test_pushes_rejects_unknown_truncated_and_unterminated(self):
        self.assertEqual(avm1.pushes(b'\xff', 0, 1), ())
        self.assertEqual(avm1.pushes(b'\x00abc', 0, 4), ())
        kind = next(k for k, size in avm1.SIZES.items() if k and size)
        short = bytes([kind]) + b'\x00' * (avm1.SIZES[kind] - 1)
        self.assertEqual(avm1.pushes(short, 0, len(short)), ())

    def test_stack_effect_push_fields_and_opcodes(self):
        self.assertEqual(avm1.stack_effect(0x96, ((1, 1), (4, 2))), (0, 2))
        needs = {0x10: 2, 0x23: 3, 0x1d: 4, 0x4f: 5, 0x17: 6, 0x4c: 7, 0x4d: 8}
        with mock.patch.dict(avm1.NEEDS, needs, clear=False):
            self.assertEqual(avm1.stack_effect(0x10, ()), (2, 1))
            self.assertEqual(avm1.stack_effect(0x23, ()), (3, 0))
            self.assertEqual(avm1.stack_effect(0x1d, ()), (4, 0))
            self.assertEqual(avm1.stack_effect(0x4f, ()), (5, 0))
            self.assertEqual(avm1.stack_effect(0x17, ()), (6, 0))
            self.assertEqual(avm1.stack_effect(0x4c, ()), (7, 2))
            self.assertEqual(avm1.stack_effect(0x4d, ()), (8, 2))

    def test_value_all_kinds(self):
        expected = {
            0: 'any_str((const char *)(p + 3))',
            1: 'Avm1_pushNumber(p + 3, false)',
            2: 'ANY_NULL',
            3: 'ANY_UNDEF',
            4: 'vm->registers[p[3]]',
            5: 'any_bool(p[3] != 0)',
            6: 'Avm1_pushNumber(p + 3, true)',
            7: 'any_num((int32_t)Avm1_u32(p + 3))',
            8: 'Avm1_constant(vm, p[3])',
            9: 'Avm1_constant(vm, (p[3] | ((unsigned)p[4] << 8)))',
        }
        for kind, text in expected.items():
            with self.subTest(kind=kind):
                self.assertEqual(avm1.value(kind, 3), text)

    def test_runs_straight_line(self):
        code = _push_string() + b'\x10\x11'
        with mock.patch.dict(avm1.NEEDS, {0x96: 0, 0x10: 0, 0x11: 0}, clear=True):
            self.assertEqual(list(avm1.runs(code)), [
                (0, ((0x96, 6, ((0, 4),)), (0x10, 7, ()), (0x11, 8, ()))),
            ])

    def test_runs_resets_after_depth_reaches_zero(self):
        code = _push_string() + b'\x17' + _push_string() + b'\x10\x11'
        with mock.patch.dict(avm1.NEEDS, {0x96: 0, 0x17: 1, 0x10: 0, 0x11: 0}, clear=True):
            self.assertEqual(list(avm1.runs(code)), [
                (0, ((0x96, 6, ((0, 4),)), (0x17, 7, ()))),
                (7, ((0x96, 6, ((0, 4),)), (0x10, 7, ()), (0x11, 8, ()))),
            ])

    def test_runs_stops_at_twelve_opcodes(self):
        code = _push_string() + b'\x10' * 12
        expected_ops = ((0x96, 6, ((0, 4),)),) + tuple((0x10, 7 + i, ()) for i in range(11))
        with mock.patch.dict(avm1.NEEDS, {0x96: 0, 0x10: 1}, clear=True):
            self.assertEqual(list(avm1.runs(code)), [(0, expected_ops)])

    def test_runs_keeps_push_fields_relative_to_group(self):
        code = _push_string() + _push_string() + b'\x10'
        with mock.patch.dict(avm1.NEEDS, {0x96: 0, 0x10: 0}, clear=True):
            self.assertEqual(list(avm1.runs(code)), [
                (0, ((0x96, 6, ((0, 4),)), (0x96, 12, ((0, 10),)), (0x10, 13, ()))),
            ])

    def test_singles_validates_push_register_and_jumps(self):
        code = (
            b'\x7f' + b'\x52' + b'\x10' + _sized(0x96, b'') + _push_string()
            + _sized(0x87, b'\x00\x00') + _sized(0x87, b'\x05')
            + _sized(0x9d, b'\x00\x00\x00') + _sized(0x99, b'\x00\x00')
            + _sized(0x9d, b'\x00\x00')
        )
        expected = [
            (1, ((0x52, 1, ()),)),
            (2, ((0x10, 1, ()),)),
            (6, ((0x96, 6, ((0, 4),)),)),
            (17, ((0x87, 4, ()),)),
            (27, ((0x99, 5, ()),)),
            (32, ((0x9d, 5, ()),)),
        ]
        with mock.patch.dict(avm1.NEEDS, {0x10: 0}, clear=True):
            self.assertEqual(list(avm1.singles(code)), expected)

    def test_body_call_templates(self):
        for op, name in ((0x52, 'Avm1_callMethod'), (0x3d, 'Avm1_callFunction')):
            with self.subTest(op=op):
                self.assertEqual(avm1.body(((op, 1, ()),)), _c([
                    'if (!room || !budget) {',
                    '\treturn false;',
                    '}',
                    'vm->at++;',
                    'vm->steps++;',
                    'vm->compiledSteps++;',
                    'return %s(vm);' % name,
                ]))

    def test_body_jump_templates(self):
        for op, dest in (
            (0x99, 'target'),
            (0x9d, 'any_to_bool(Avm1_takeOperand(vm)) ? target : vm->at + 5'),
        ):
            with self.subTest(op=op):
                self.assertEqual(avm1.body(((op, 5, ()),)), _c([
                    'if (room < 5 || !budget) {',
                    '\treturn false;',
                    '}',
                    'uint32_t target = vm->at + 5 + (int16_t)(p[3] | (p[4] << 8));',
                    'if (target > vm->length) {',
                    '\treturn false;',
                    '}',
                    'vm->at = %s;' % dest,
                    'vm->steps++;',
                    'vm->compiledSteps++;',
                    'return true;',
                ]))

    def test_body_stack_sequence_from_pushes(self):
        ops = ((0x96, 4, ((1, 2),)), (0x96, 8, ((4, 6),)))
        self.assertEqual(avm1.body(ops), _c([
            'if (room < 8 || budget < 2 || p[6] >= vm->registerCount) {',
            '\treturn false;',
            '}',
            'Any v3 = Avm1_pushNumber(p + 2, false);',
            'Any v4 = vm->registers[p[6]];',
            'List_push(vm->stack, v3);',
            'List_push(vm->stack, v4);',
            'vm->at += 8;',
            'vm->steps += 2;',
            'vm->compiledSteps += 2;',
            'return true;',
        ]))

    def test_body_stack_sequence_with_take_operand_register_store_dup_and_pop(self):
        ops = ((0x4c, 1, ()), (0x96, 6, ((4, 5),)), (0x87, 10, ()), (0x17, 11, ()))
        with mock.patch.dict(avm1.NEEDS, {0x87: 1, 0x4c: 1, 0x17: 1}, clear=True):
            self.assertEqual(avm1.body(ops), _c([
                'if (room < 11 || budget < 4 || (vm->stack->length - vm->stackBase) < 1 || p[5] >= vm->registerCount || p[9] >= vm->registerCount) {',
                '\treturn false;',
                '}',
                'Any v3 = Avm1_takeOperand(vm);',
                'Any v4 = vm->registers[p[5]];',
                'AS3_STORE_WB_ANY(vm->registers[p[9]], v4);',
                '(void)v4;',
                'List_push(vm->stack, v3);',
                'List_push(vm->stack, v3);',
                'vm->at += 11;',
                'vm->steps += 4;',
                'vm->compiledSteps += 4;',
                'return true;',
            ]))


if __name__ == "__main__":
    unittest.main()
