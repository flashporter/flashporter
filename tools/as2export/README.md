# as2export

Readable AS2 text out of a SWF's AVM1 action blocks. This is an inspection
tool for the AS2 / AVM1 line, not a decompiler: it shows what the bytecode
does in AS2-like statements, but it does not rebuild the original source.

## Usage

```
python tools/as2export/export_as2.py INPUT.swf OUTDIR [--id N] [--frame N]
```

* One `.as` file per action block (DoAction, DoInitAction, button actions,
  clip actions), named after its place: `root_frame3.as`,
  `sprite12_frame1.as`, `root_init12.as`, `button5.as`,
  `sprite12_frame3_depth2_name_clip0x1.as`. A repeated place gets `_2`, `_3`.
* `--id N` keeps only character `N` (0 is the root; a DoInitAction counts for
  the character it initializes). `--frame N` keeps only that frame; blocks
  with no frame (buttons, DoInitAction) are dropped then.
* The summary line is `blocks, files, errors`; the exit code is 0 without
  errors, 1 with them, 2 when the SWF cannot be read.

Every file starts with a header comment (SWF name, place, block size). A
block that cannot be decoded is still written with the actions read so far
and `// ERROR` lines, and the export goes on with the next block.

## What is reconstructed

The emitter follows the AVM1 stack symbolically and maps the common actions:

* `Push` literals: strings (quoted and escaped), numbers, booleans, `null`,
  `undefined`, registers; `ConstantPool` constants are resolved.
* `GetVariable` / `SetVariable` / `DefineLocal` / `DefineLocal2`:
  `x = value;`, `var x = value;`.
* `GetMember` / `SetMember`: `obj.prop`, `obj["name"]`, `obj.prop = value;`.
* `CallFunction`, `CallMethod`, `NewObject`, `NewMethod`: `foo(a, b)`,
  `obj.foo(a)`, `new Foo(a)`; a discarded result becomes a statement.
* Arithmetic, comparison, logic, bit and string actions (`Add2`, `Equals2`,
  `Less2`, `And`, `Or`, `Not`, `Modulo`, `ToNumber`, `ToString`, ...).
* `InitArray` / `InitObject`: `[...]`, `{key: value}`.
* `If`, `Jump`: a simple forward if/else is indented; other branches stay
  flat as `if (cond) goto Lx;` / `goto Lx;` with `Lx:` labels.
* `GotoFrame`, `GotoFrame2`, `GotoLabel`, `Play`, `Stop`, `NextFrame`,
  `PreviousFrame`.
* `DefineFunction` / `DefineFunction2`: `function name(params) { ... }`
  (an anonymous function stays a value and is shown when assigned).
* `With`, `Try` / catch / finally, `Return`, `Throw`, `SetTarget`
  (`tellTarget`), `GetURL` / `GetURL2`, `CloneSprite`, `RemoveSprite`,
  `StartDrag`, `EndDrag`, `Trace`, `GetProperty` / `SetProperty`, `Extends`,
  `Enumerate`, `Delete`, ...

Anything unknown is a comment, never an error:
`// action Unknown(0x98) 0102`.

## Limitations

* Control flow is only partly structured. Function, `with`, `try` and simple
  forward `if` bodies are indented; loops and unusual branches stay flat with
  labels and `goto`; a loop whose only jump back is its last line is a `while`.
* The stack is followed symbolically. Where the bytecode uses the stack in a
  way the emitter does not model, the output can be plausible but not exact;
  a `/*stack empty*/` or an unknown action comment marks the gap.
* Registers are shown as `rN`, and what is put in one as `rN = ...;`. DefineFunction2's parameters and the registers the
  player fills (`this`, `arguments`, `super`, `_root`, `_parent`, `_global`) have their names. A call or a function that the
  bytecode duplicates on the stack gets a name `tN`.
* Frame values in `GotoFrame` / `GotoFrame2` are written 1-based (`+ 1`) as
  AS2 frame numbers. A frame taken from the stack is printed as it is (the
  SWF's 0-based index).
* Some actions are printed as pseudo-AS2 because AS2 has no exact equivalent:
  `cast(a, b)`, `mbLength`, `chr` / `ord`, `substr` / `mbSubstr`, `random`.
* `Add` and `Add2` both print as `+`; the numeric-only `Add` is not
  distinguished.
* The exported text is not meant to be compiled again: it is for reading and
  for checking what a block does.
* Only action code is exported. Shapes, text, sounds, symbols and the
  timeline placement are not; `tools/avm1/swf.py` reads only what the AVM1
  line needs.

## Tests

```
python tools/as2export/test_export_as2.py
python -m unittest discover tools/as2export
```

The tests build small SWF/action fixtures with `tools/avm1/assemble.py` and
cover literal escaping, constant pools, assignments, member access, calls,
function definitions, if/else, goto labels, unknown actions and malformed
blocks.

## Smoke test

On `lume-3ds/tools/detail/Lume.swf` (2026-12-09): 282 blocks, 282 files,
0 errors. JPEXS `ffdec-cli -export script` exports 282 scripts from the same
SWF, so the block count agrees; the text itself differs (FFDec rebuilds AS2
source, this tool shows the bytecode as statements).
