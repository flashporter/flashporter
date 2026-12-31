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
The matrix of a place is kept whole, skew included, until a script writes a scale or a rotation.
The VM finds the first record of a frame by binary search. Frame scripts, initializers, button scripts
and clip events share identical byte arrays. The event flags, key and instance scope remain separate.

A script's filters (`clip.filters`, `flash.filters.*`) are the display object's own (`as3/avm1_flash.inc`). A clip action record includes the key byte in its length for KeyPress. A DefineButton2
action offset starts at the offset field itself.

The VM dispatches Load, EnterFrame and mouse press and release actions. Button conditions
and named mouse handlers also use the AS3 listener bridge. Frame jumps can use frame numbers,
labels or stack values. The interpreter rebuilds placements across skipped frames without
executing each skipped frame script.
GetURL and GetURL2 pass FSCommand through to the host and leave external URLs closed.

## The player

`python tools/swf2game.py movie.swf ../<name>` writes a game folder with all of this. By hand: set `avm1.player` to true, and point both `avm1.source` and `timeline` at the same local SWF.
Use a translated Sprite document with the original dimensions and frame rate. The document
exposes picture(id:int) through SwfTimeline.create(id)
so that the interpreter can own playback and reuse the display library. See the adjacent
sm63 project for the minimal document and scripted input.

Run `tools/port.py --game ../project` with gen, assets, host, run and build in that order.
The optional `avm1.compact` flag defaults to false. It disables supersampling for shapes
and exports large pictures as 256-pixel pages. The exporter limits exceptionally
large shapes to 3,072 pixels per side and approximately two million pixels in total.
Static text uses its own rendering path. Regenerate assets after
changing the flag. Expect visual differences at high magnification. An AS2 API that is not there yet and
the console's 64 MB can still keep a title from running: `python tools/port.py --game ../<name> faults` names
both from the code alone.

## Rules worth knowing

- **Depths.** `@depth` is what `getDepth` gives. The timeline's places are 16384 below the SWF's numbers, so what a script
  attaches at 0 and above is above all of them and takes nobody's place. `swapDepths(n)` to an empty depth moves the clip;
  `removeMovieClip` leaves clips of the timeline (check_avm1_depths in `checks_avm1_places.c`).
- **Mouse.** A clip with a mouse handler acts as a button; `enabled = false` turns it off. A handler's clip event and its
  `onPress` member both run.
- **Text fields with a variable** make the variable with the field's own first text; an empty field leaves it undefined.
- **Classes of clips.** `Object.registerClass(name, class)`: a clip of that symbol, attached or placed, gets the class's
  prototype, its first frame's children, then the constructor, then `onLoad` and the frame's scripts. A frame's
  DoInitAction runs before what the frame places. `super()` of such a class leaves the clip as it is.
- **The world outside** is `as3/avm1_host.inc`: `Key` and `Mouse` listeners, `on(keyPress)`, `onClipEvent(keyDown)`,
  `Stage`, `System`, timers, `escape`, `LoadVars`, `LocalConnection`. There is no network: a load ends in `onLoad(false)`.
- **Loaded SWFs** (`as3/avm1_load.inc`): `loadMovie`, `unloadMovie`, `loadMovieNum(url, 0)` and `MovieClipLoader` put a SWF that
  port.json `translated.movies` names into a clip. `avm1c.py --load` writes its tables, `vm->from` says whose ids and names count
  while a clip runs, its pictures and sounds are in `_swf/movies/<name>/`. Its code is interpreted. Not there: levels other than
  `_level0`, pictures (`loadMovie("a.jpg")`), and the older conversions of a SWF 6 loaded by a SWF 7 (the game's version counts).
- **`Function.call` and `apply`** are found last, after a member of that name (`function_method`).
- **Saves** are written every 300 frames and at the end (`SharedObject.keep`); functions and the engine's own members are left out.

## Looking into a movie

On the PC program: `FLASH_BUTTONS=<n>` lists the clips that take the mouse, `FLASH_MOUSE_LOG=1` says what a touch reached,
`FLASH_AVM1_PROF=1` the cost of each body, `FLASH_AVM1_INTERP=1` runs the interpreter only (the pictures must be the same).
`FLASH_PLAY=<file>` plays by the names of the clips and writes an ordinary script (`platform/host/movieplay.c`: `click`,
`until`, `loop`; `say <clip> <var>` prints a value).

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

The regular player generation step passes `--native` to avm1c. Functions, frame scripts and handlers
are compiled whole; what cannot be compiled whole stays with the interpreter, which uses
up to 255 frequently repeated action sequences per movie. AS2C emits C
temporaries and shares dynamic addition and equality with AS3. Property and
variable resolution still use AVM1 scope and prototype rules. Each original
byte has a one-byte dispatch index. Zero selects the interpreter.

A compiled sequence checks block length, remaining steps, registers and
input stack depth before changing state. Unmarked offsets (including branch
targets inside a sequence) still execute from the original bytes. Running
avm1c without the flag produces interpreter tables for comparison. Regenerate
player sources before linking after updating the engine.

See the [AVM1 plan](../../audit/plans/AVM1.md) for the measured limits of sequence dispatch and the next AS2C milestone.
