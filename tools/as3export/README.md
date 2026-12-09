# as3export

Readable AS3 text out of a SWF's AVM2 (AS3) ABC blocks. It is an inspection
tool, not a decompiler: the class and member declarations are exact (they come
from the ABC tables), the method bodies are reconstructed with a symbolic
stack, and what cannot be rebuilt is kept as a `// pcode:` comment.

Built on `tools/abcdump` (`abcfile.py` for the ABC container, `avm2_ops.py` for
the disassembler), which reads the SWF through `tools/avm1/swf.py`.

## Usage

```
python tools/as3export/export_as3.py INPUT.swf OUTDIR [--abc N] [--class Name] [--max-method-lines N]
```

* `INPUT` is a SWF (FWS/CWS) or a raw `.abc` file.
* `--abc N` keeps one DoABC block (0-based, like `abcdump.py`).
* `--class Name` keeps one class: its short name (`Starling`), dotted
  (`starling.core.Starling`) or `pkg::Name`.
* `--max-method-lines N` cuts a method body after N lines (default 400, `0` =
  no cut). A cut body counts as partial.

The exit code is 0 after an export (partial methods are not an error), 2 when
the input cannot be read or `--abc N` does not exist.

One `.as` file per class, in its package directory:

```
OUTDIR/starling/core/Starling.as
OUTDIR/Main.as
```

A DoABC block with no classes gets one script file named after the block
(`OUTDIR/starling/utils/formatString.as`). `OUTDIR/summary.json` holds the same
counts as the printed summary, per file.

## What is reconstructed

* **Declarations**: `package`, imports (best effort; a name clash is a
  comment), class or interface with `extends` / `implements`, `final` /
  `dynamic`, fields and constants with type and default value, metadata,
  getters, setters, constructors, static members and the static initializer
  (`$cinit`, only when it does something).
* **Signatures**: parameter names, types, optional defaults and the rest
  parameter from the ABC's method info; the debug opcodes give the local names
  the signature does not carry.
* **Statements**: a symbolic stack turns the common AVM2 instructions into
  expressions and statements: push/pop/dup/swap, coerce and convert,
  get/set property (including runtime `MultinameL` indexes), get/set local,
  `findpropstrict` + `callproperty`, `new` / `constructprop`, arithmetic and
  comparisons, `return` / `throw`, `applytype`, `newarray` / `newobject`.
* **Control flow**: an `if` whose range is stack-balanced and has no other
  entry becomes an `if` / `if ... else` block; a `cond ? a : b` pattern becomes
  a ternary; `dup` / `convertb` / `iftrue` (or `iffalse`) chains become `a || b`
  / `a && b`. `for ... in` / `for each ... in` loops (jump to `hasnext2`,
  `nextname` / `nextvalue` in the body, `iftrue` back) become a `for` header.
  A clean loop becomes `while (...)` or `for (; cond; inc)` (an initial jump to
  the condition plus a back edge), or `do { ... } while (...)` (a conditional
  back edge). Irreducible flow stays `L<offset>:` labels with `goto`.
* **Closures**: `newfunction` of a trait method prints the method name;
  an anonymous nested method is emitted as a local `function name(...) { ... }`
  (named after the field or local it is stored into), with its own body
  reconstructed.
* **Switch**: `lookupswitch` becomes `switch (expr) { case 0: goto L..; ... }`.
* **Exceptions**: a single try/catch entry becomes `try { ... } catch (e:Type)
  { ... }` when its layout is the usual one (try range, jump over the handler,
  handler with `newcatch`); anything else keeps a `// exception:` header and
  flat handler code.
* **Activation objects** (`newactivation` plus the scope's slot reads and
  writes) print the captured variable names from the body traits, e.g.
  `if (stage == null)` instead of `if (scope.slot2 != null)`.
* **Static initializers**: when the class initializer is only
  `findproperty F; <expr>; initproperty F` assignments, each value moves to the
  field declaration and `$cinit` is dropped; a more complex initializer stays
  `$cinit`.
* **Everything else**: one `// pcode: <offset> <opcode> <operands>` comment per
  instruction that was not rebuilt, with the raw disassembly. Stack merges
  print as `(a or b)` and a method-level `// note:` explains them.

## Method counts

Each method entry ends as:

* `full`: every instruction rebuilt, no stack merge.
* `partial`: a `// pcode:` fallback, a stack merge or repair, a cut body, or
  an exception handler.
* `failed`: nothing could be emitted (e.g. an empty or undecodable body).
* `declared`: no body in the ABC (interface and abstract methods).

`percent fully reconstructed = full / (full + partial + failed)`. Declared
methods are counted apart. The same counts are printed per class and written
to `summary.json`.

## Known gaps

* Not source text: expressions are verbose (fully qualified names even when
  imported, `Boolean(...)` wrappers) and locals are plain assignments, not
  `var` declarations.
* Loops that are not a clean single loop (breaks and continues into other
  blocks, nested loops inside a structured loop, irreducible flow) stay labels
  and `goto`; a `for` loop without a recognisable trailing increment is shown
  as `while`.
* Closures are inlined as local function declarations; a closure's captures
  are shown through the activation slot names, not as a real closure scope.
* Interface methods are declarations only; the accessor stubs in the ABC are
  not exported.
* The script initializer is shown as `$init` only when it does more than set
  up and return.
* FFDec writes one file per DoABC block; this writes one file per class plus
  one per classless block.
* A method that hits the `--max-method-lines` cut loses its tail.

## Tests

```
python tools/as3export/test_export_as3.py
python -m unittest discover -s tools/as3export
```

26 tests: small ABCs built in memory (one class, a constructor, a property
set, an `if` branch, a ternary vector type, package imports, `||` / `&&`
chains including a nested one, `for each` / `for in` loops, a `while`, a
`for` with its increment, a `do ... while`, try/catch, a nested closure, an
activation object), the P-code fallback, the branch offset base, the summary
counts, a package-level script function, a truncated SWF and an out-of-range
`--abc`.

## Real SWF check

On `lava-river-3ds/original/v0/bin/LavaRiver.swf` (2026-12-09, 92 DoABC
blocks):

```
92 ABC blocks, 89 classes, 96 files, 1016 methods:
1016 full, 0 partial, 0 failed, 135 declared (100.0% fully reconstructed)
```

The method total is lower than the 1055 of the round before because 39 class
initializers (`$cinit`) were folded into field initializers, not because code
was dropped. The 1016 methods are the bodies the class and script members
reach; the other bodies are script initializers (linking code, not exported)
and interface accessor stubs. Samples: `Main` 2/2 full, `LavaRiver` 3/3,
`DisplayObject` 57/57, `Slider` 54/54, `Starling` 55/55.

No method is partial or failed. Four classes keep a `$cinit` (their
initializer has a nested function, an exception or a non-assignment), and
irregular loops keep labels and `goto`.

### Against FFDec

`ffdec-cli -export script <dir> LavaRiver.swf` writes 92 files (one per DoABC
block) with 89 class/interface declarations. Our 89 class files have exactly
the same class names (checked by comparing the sorted lists); the extra 7 files
are the classless script blocks, which FFDec also writes.

* `Main.as`: same member and method names (field `_starling`, `Main()`,
  `init(e:Event = null)`).
* `LavaRiver.as`: same 3 fields and 3 functions; FFDec additionally shows
  method locals as `var` fields, which this tool does not.
* `EventDispatcher`, `Starling`: every function FFDec declares is also here;
  this tool adds the nested function declarations it inlines for `newfunction`
  (FFDec names some of them after the field they are assigned to), and a
  `$cinit` only where the static initializer is not a plain assignment.

FFDec rebuilds the expressions (`hAlign == LEFT || hAlign == CENTER || ...`,
ternaries, `for` loops, `try`/`catch`); this tool rebuilds the `||` / `&&`
chains, ternaries, `for ... in`, `while` / `for` / `do ... while` loops, simple
`try`/`catch`, closures and field initializers too, but keeps labels with
`goto` for irregular loops and P-code comments where it cannot follow. The
text is not meant to be identical, and it is not meant to be compiled again as
is.
