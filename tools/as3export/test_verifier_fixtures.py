'''Fixtures for MethodEmitter._compute_depths, the stack depth worklist (2026-12-18): underflow,
a join mismatch, an exception handler's depth 1, an undecoded instruction and unreachable code. The
expected values are what the code does today.

    python tools/as3export/test_verifier_fixtures.py
'''
import sys
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(HERE.parent / "abcdump"))
sys.path.insert(0, str(HERE.parent / "avm1"))

from decompile import MethodEmitter  # noqa: E402


class _Ins:
    '''The Instruction fields read by the verifiers.'''

    def __init__(self, offset, name, operands=(), size=1):
        self.offset = offset
        self.name = name
        self.operands = list(operands)
        self.size = size


class _Body:
    '''A MethodBody stand-in with only the fields the verifiers read.'''

    def __init__(self, code, exceptions=(), local_count=0):
        self.code = code
        self.exceptions = list(exceptions)
        self.local_count = local_count


class _Emitter(MethodEmitter):
    '''MethodEmitter whose opcode shapes are fixed by the fixture.

    shape() normally comes from the AVM2 opcode tables; the verifier
    diagnostics only depend on the returned (pops, pushes), so the fixture
    makes that contract explicit and keeps the expected depths readable.
    '''

    SHAPES = {
        'nop': (0, 0),
        'pop': (1, 0),
        'push': (0, 1),
        'returnvoid': (0, 0),
        'jump': (0, 0),
    }

    def shape(self, ins):
        return self.SHAPES.get(ins.name)


def _emitter(ins, body, targets=None, handler_targets=()):
    emitter = object.__new__(_Emitter)
    emitter.ins = ins
    emitter.body = body
    emitter.index_of = {item.offset: k for k, item in enumerate(ins)}
    emitter.targets = {k: set(v) for k, v in (targets or {}).items()}
    emitter.edges = []
    emitter.exception_targets = set(handler_targets)
    emitter.exception_notes = []
    return emitter


class VerifierFixtureTests(unittest.TestCase):
    def test_stack_underflow(self):
        emitter = _emitter([_Ins(0, 'pop')], _Body(b'\x00'))
        depths, notes = emitter._compute_depths()
        self.assertEqual(depths, {0: 0})
        self.assertEqual(notes, ['negative stack depth at +0'])

    def test_join_mismatch(self):
        ins = [_Ins(0, 'nop'), _Ins(1, 'jump', [('branch', 1)]), _Ins(2, 'nop')]
        emitter = _emitter(ins, _Body(b'\x00\x00\x00'),
                           targets={1: {2}}, handler_targets={2})
        depths, notes = emitter._compute_depths()
        self.assertEqual(depths, {0: 0, 1: 0, 2: 1})
        self.assertEqual(notes, ['stack depth 1 vs 0 at +2'])

    def test_handler_depth(self):
        ins = [_Ins(0, 'returnvoid'), _Ins(1, 'pop'), _Ins(2, 'nop')]
        emitter = _emitter(ins, _Body(b'\x00\x00\x00'), handler_targets={1})
        depths, notes = emitter._compute_depths()
        self.assertEqual(depths, {0: 0, 1: 1, 2: 0})
        self.assertEqual(notes, [])

    def test_bad_operand(self):
        ins = [_Ins(0, None), _Ins(1, 'nop')]
        emitter = _emitter(ins, _Body(b'\x00\x00'))
        depths, notes = emitter._compute_depths()
        self.assertEqual(depths, {0: 0})
        self.assertEqual(notes, [])

    def test_unreachable_code(self):
        ins = [_Ins(0, 'returnvoid'), _Ins(1, 'nop')]
        emitter = _emitter(ins, _Body(b'\x00\x00'))
        depths, notes = emitter._compute_depths()
        self.assertEqual(depths, {0: 0})
        self.assertEqual(notes, [])
        self.assertNotIn(1, depths)


if __name__ == '__main__':
    unittest.main()
