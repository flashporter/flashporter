# abcdump - an ABC (AVM2) inspector

Reads the ABC bytecode of a SWF (or a raw `.abc` file) and prints its constant
pools, classes, methods and P-code. Stdlib only; the SWF tag stream comes from
`tools/avm1/swf.py`.

```
python tools/abcdump/abcdump.py INPUT.swf [--abc N] [--strings] [--classes] [--methods] [--pcode] [--json]
python tools/abcdump/abcdump.py INPUT.swf --extract OUTDIR
```

```
python tools/abcdump/abcdump.py game.swf                     summary of every DoABC block
python tools/abcdump/abcdump.py game.swf --abc 0 --classes  one block: classes and traits
python tools/abcdump/abcdump.py game.swf --pcode --methods   signatures and disassembly
python tools/abcdump/abcdump.py game.swf --strings           the string pool
python tools/abcdump/abcdump.py game.swf --json --pcode      all of it, machine readable
python tools/abcdump/abcdump.py game.swf --extract build/abc  each DoABC block as .abc
```

`--abc N` (0-based) selects one DoABC block; without it every block is shown.
`--extract` writes `<index>_<name>.abc` for the selected blocks.

## What it reads

* **SWF**: FWS, CWS and ZWS (LZMA), the root tag stream and every `DefineSprite` inside it
  (through `tools/avm1/swf.py`). `DoABC` (82) is
  `u32 flags`, a NUL-terminated name and the ABC bytes; the older `DoAbc` (72)
  is the ABC bytes only. A raw `.abc` file is read as one block.
* **ABC**: the version, then the seven constant pools (ints, uints, doubles,
  strings, namespaces, namespace sets, multinames, index 0 being the implicit
  default entry), method infos (parameters, return type, flags, optional
  values, parameter names), metadata, instance and class infos (name, base,
  flags, interfaces, constructor, traits), scripts, method bodies (max stack,
  locals, scope depths, code, exceptions, traits) and every trait kind
  (slot, method, getter, setter, class, function, const) with its method /
  slot / class indices and metadata.

## Output

* no section flag: a summary per block (pools, table counts, first classes)
* `--strings`: the string pool with indices, escaped
* `--classes`: instance and static class names, base class, interfaces, traits
* `--methods`: method signatures (name, parameters with types and defaults,
  return type, flags, body index)
* `--pcode`: each method body's header, exception table, traits and
  disassembly; operands are resolved against the pools (multiname names,
  string values, int/uint/double values, namespaces, methods, classes, catch
  types) and branches show their target offset
* `--json`: the whole parse of each block (pools, methods, metadata, classes,
  scripts, bodies); with `--pcode` also the code as hex and the instruction
  list

## P-code coverage

`avm2_ops.py` has a table of 167 AVM2 opcodes with their operand shapes (the
instruction set of Adobe's AVM2 overview; cross-checked with Ruffle's
`swf/src/avm2/opcode.rs` and `read.rs`), including `lookupswitch` and the
debug opcodes. An opcode not in the table, or an operand cut off by the end of
the code, ends that method's disassembly with a reported error; the raw bytes
stay on the instruction, so nothing is silently misread. The tool does not
execute or verify the code and does not simulate the stack.

## Robustness

Bad data is reported, not raised: a truncated pool or table stops that ABC
block at the bad item (`ERROR <where>: <why>`), the blocks before it stay
readable, and the other DoABC blocks are still parsed. The same holds for a
SWF that is not FWS/CWS or an unreadable file: one message, no traceback.

## Limitations

* Strings are UTF-8 decoded with replacement; the original bytes are not kept.
* No index checking: a bad pool index prints as an empty name or `?#N`.
* The `debugline` / `debugfile` opcodes are shown as opcodes; source lines are
  not mapped onto the listing.
* `--json` holds a block's whole parse in memory; a large SWF makes a large
  document.
* Only `DoABC` / `DoAbc` tags are read; everything else in the SWF is skipped.

## Tests

```
python tools/abcdump/test_abcdump.py
```

28 tests: a hand-built ABC read field by field (pools, methods, metadata,
class and traits, scripts, bodies), the P-code reader (operands, branches,
switch, unknown opcode, cut-off operand), every truncation and random
mutations of the built ABC (no crash, errors reported), SWF tags
(`DoABC` flags/name, sprite nesting, CWS, legacy `DoAbc`) and, when
`LavaRiver.swf` is present, every block of it (all parse, all methods
disassemble).

## Files

```
abcdump.py      the command: SWF reading, text and JSON output
abcfile.py      the ABC container: pools, methods, classes, scripts, bodies, traits
avm2_ops.py     the AVM2 opcode table and the disassembler
test_abcdump.py the tests
```
