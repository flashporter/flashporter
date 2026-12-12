# AVM1 timelines

The AVM1 tools read ActionScript 1/2 SWFs. Run these commands from the FlashPorter folder.

```
python tools/avm1/swf_survey.py --vm movie.swf
python tools/avm1/avm1c.py movie.swf --symbols --verify
python tools/avm1/avm1c.py movie.swf --symbols --out movie.c
```

For a project with `"avm1": {"source": "original/movie.swf"}` in port.json, run
`python tools/port.py --game ../project inspect-swf`. The optional `--swf FILE` overrides that
path for one run. This command requires a complete AS2-only action stream and runs both checks
without generating a game. Missing VM handlers are reported separately.

The survey decodes action blocks. With `--vm` it compares every opcode, including those in nested
functions, with the case labels in the interpreter in `as3/avm1.c`. It lists the number of occurrences
and the first location of each missing opcode. The scan cannot determine whether a branch runs or
whether an opcode handles its arguments correctly.

The packer builds the C tables and compares the multiset of action
payloads it emitted with the reader's inventory, including repeated blocks. A reader error or a missing
or extra block fails the command. With `--verify` the tables stay in memory. A successful check says
nothing about the VM's support for a particular opcode, display object or API.

Each timeline has a 1-based frame number and a sorted array of placements. Positive character IDs
place an instance, zero removes it and -1 updates an existing depth. Moves keep the instance's state.
The bridge represents the matrix as position, scales and rotation. Independent skew is lost.
The VM finds the first record of a frame by binary search. Frame scripts, initializers, button scripts
and clip events share identical byte arrays. The event flags, key and instance scope remain separate.

The reader skips the eight SWF filter formats to find the fields that follow them. Filters themselves
are not rendered. A clip action record includes the key byte in its length for KeyPress. A DefineButton2
action offset starts at the offset field itself.

The VM dispatches Load, EnterFrame and mouse press and release actions. Button conditions
and named mouse handlers also use the AS3 listener bridge. Frame jumps can use frame numbers,
labels or stack values. The interpreter rebuilds placements across skipped frames without
executing each skipped frame script. Clip paths, scope chains and event handling remain partial.
GetURL and GetURL2 pass FSCommand through to the host and leave external URLs closed.

## Experimental player

Set `avm1.player` to true, and point both `avm1.source` and `timeline` at the same local SWF.
Use a translated Sprite document with the original dimensions and frame rate. The document
sets SwfTimeline.deferTimelines and exposes picture(id:int) through SwfTimeline.create(id)
so that the interpreter can own playback and reuse the display library. See the adjacent
sm63 project for the minimal document and scripted input.

Run `tools/port.py --game ../project` with gen, assets, host, run and build in that order.
The optional `avm1.compact` flag defaults to false. It disables supersampling for shapes
and exports large pictures as 256-pixel pages. The exporter limits exceptionally
large shapes to 3,072 pixels per side and approximately two million pixels in total.
Static text uses its own rendering path. Regenerate assets after
changing the flag. Expect visual differences at high magnification. Missing morphs, audio,
incomplete AS2 APIs and resource limits can still prevent a title from running.

## Tests

```
python -m unittest discover tools/tests
python tools/avm1/avm1c.py --check
python tools/swfdraw/test_draw.py
python tools/swftimeline/test_export_timeline.py
python tools/as2c/tests/run_tests.py T_SwfFilters T_SwfTimeline pool
```

The pool tests include `@avm1_places`. It constructs an SWF with the fixture writer, packs it with
the command above, compiles the resulting tables into the host runner and checks initial placement,
multiple scripts on one frame, movement, rotation, stopped clips and removal over 128 loops.
`@avm1_control` and `@avm1_extra` exercise the VM directly, including frame number conventions,
changing the target clip, object construction, key enumeration and host commands.

## Compiled actions

The regular player generation step passes `--native` to avm1c. It selects
up to 255 frequently repeated action sequences per movie. AS2C emits C
temporaries and shares dynamic addition and equality with AS3. Property and
variable resolution still use AVM1 scope and prototype rules. Each original
byte has a one-byte dispatch index. Zero selects the interpreter.

A compiled sequence checks block length, remaining steps, registers and
input stack depth before changing state. Unmarked offsets (including branch
targets inside a sequence) still execute from the original bytes. Running
avm1c without the flag produces interpreter tables for comparison. Regenerate
player sources before linking after updating the engine.

See the [AVM1 AOT decision record](../../audit/plans/AVM1_AOT_2026-12-13.md) for the measured limits of sequence dispatch and the next AS2C milestone.
