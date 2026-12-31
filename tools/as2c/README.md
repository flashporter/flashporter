# as2c: ActionScript 3 -> C translator

It writes C (`As3Class`, `SUPER()`, `Class_method(self, ...)`, virtual calls through `GameVT`)
plus the dynamic parts of ActionScript 3 through the runtime `as3/as3rt.h` (`Any`, `As3List`, `As3Dict`,
`As3Xml`, `dyn_get`...). Every class the document class reaches is translated, with the framework the
game brings (Flixel of any version, Away3D, another library or none); `flash.*` is the AS3 library in
`lib/` plus the C in `flash/`. How a game is ported: docs/PORTING_GUIDE.md.

An ActionScript 1 or 2 movie is not translated from source: `tools/avm1` compiles its actions, with this
tool's C writer, and `as3/avm1.c` plays them. Its document class and `flash.*` are translated here.

## The one rule

**Never edit a file in `generated/game/gen/`.** It is written again on every run. When the output is
wrong, fix the tool, runtime or shared Flash library and run it again.

## Tests: run them after EVERY change of the tool or the runtime

```
python tools/as2c/tests/run_tests.py --all    all (each test several times: the checks below; several minutes)
python tools/as2c/tests/run_tests.py T_Xml    one
python tools/as2c/tests/run_tests.py --check tile_thrift    C check prefix (PowerShell drops unquoted @name)
python tools/as2c/tests/run_tests.py --all --3ds    the same tests built with devkitARM and run in Azahar
python tools/as2c/tests/gen_fuzz.py           writes the generated T_Fuzz* / T_FuzzStr* tests again
```

`PORT_TEST_TIMEOUT` (seconds) overrides the limit of one test run: 300 s for the stress runs (they
collect at every allocation; 120 s was not enough while other builds ran), 60 s otherwise.

The default run also runs `roots` (what `--roots` keeps) and "3ds compile" (engine and generated
C checked with devkitARM GCC). This check is compile-time evidence. `--3ds` runs the unit tests in
Azahar. Dated test records: `../flixel-3ds/audit/AUDIT_VERDICT.md` (the repository it was split from). Test
pictures (`cases/pics`) are converted as a translated game's are (palette files) and the tests run
with bitmap packing on.

`tests/cases/T_*.as` are small ActionScript classes; `T_*.expected` is what Flash Player prints
for them (`trace`). The script translates them, compiles them with the engine for the PC,
runs each one and shows the lines that differ. The tests are translated with Flixel 2.55
(`tools/flixel_src`) as a game's own; `FlxTestSetUp.as` sets up FlxG without a FlxGame, and
`TF_Object` / `TF_Group` add what a game adds to its own Flixel (`tag`, `sfx`, `move_to_front`).

When you find a translation bug in a game, FIRST write the smallest AS3 that shows it as a new
test (or a few lines in an existing one), see it fail, then fix the tool and see it pass. Every
row of the table "Problems found so far" below that has a test is covered in `tests/cases`.
Never change an `.expected` file to make a test pass unless you know Flash prints that.

A test passes only when it is clean in EVERY check (the right output alone is not enough):

| check | finds | how |
|---|---|---|
| output | wrong translation | lines compared with `T_*.expected` |
| PC address sanitizer (default; `--no-asan` = off) | a read/write past a block or into freed memory, with the C line | MSVC `/fsanitize=address` (its DLL is copied next to the .exe), gcc `-fsanitize=address` |
| PC collector stress (`T_X [collector stress]`) | an object C code keeps where the collector does not look (malloc memory): it is freed while in use | the same test again with the collector ON, collecting at EVERY allocation (`as3_gc_stress = 1`); a stress run that never collected fails too |
| PC pool (`pool`, one line) | a bug of the collector's small-block pool or its lazy sweep: ASan builds have no pool, so the runs above never see one | a second build WITHOUT the sanitizer runs C scenarios of the runtime (`@pack_dead`: dead bitmaps in flash.c's pack list after a collection) |
| PC incremental (`T_X [incremental]`) | a pointer stored into a block without the write barrier | the incremental collector takes a step at every allocation, then AS3_GC_VERIFY marks everything again: a marked block pointing to an unmarked one is reported by name |
| PC nursery (`T_X [nursery]`) | a pointer stored into a block without the write barrier, found by a minor collection | the nursery on: a minor collection at every allocation, each checked against a full marking; one more after the test |
| PC nursery + marking (`T_X [nursery+marking]`) | a store not noted while a major marking goes on | the same, with a step of a major (incremental) marking every 97th allocation |
| 3DS: Azahar's log (`--3ds`) | a NULL pointer / write past an array: Azahar only logs "unmapped Read/Write" and goes on, a REAL 3DS crashes | after the run the log is read; if there is such a line, the tests run one by one to name the guilty test, with the C function (addr2line) |

Each check was proven by planting a bug on purpose (2026-11-14): a 1-byte heap overflow in
`as3_strdup` (sanitizer: T_Strings fails), list items kept in `calloc` memory (only the stress
run of T_Xml fails; the normal runs pass), a 3DS-only NULL write in `As3Bytes_writeObject`
(only T_Bytes fails: "Write32 @ 0xC ... in As3Bytes_writeObject"). If you change the runner,
plant such a bug again and see the test fail.

A game in Azahar: `python tools/port.py --game ../<game> azahar`, then read its runtime.log and
Azahar's own log. [Porting guide](../../docs/PORTING_GUIDE.md#5-build-for-the-3ds-and-test-in-the-emulator)

ALSO ON THE 3DS: `python tools/as2c/tests/run_tests.py --all --3ds` builds the same tests with
devkitARM (`tests/main_3ds.c`), runs them in Azahar and reads their output from the SD card. It
runs Azahar without its speed limit and stops as soon as the program writes its last line
(`azahar_shot.ps1 -Unthrottled -DoneText ... -StallSeconds ...`): about 15 s with the build.

## Memory

Translated code allocates all the time and never frees (as Flash relies on its garbage
collector). The engine's collector (`as3/as3gc.c`, conservative mark and sweep) does it. It is on
and INCREMENTAL: the marking is spread over the frames, so every pointer stored into a collector
block goes through the write barrier (emit.py `wb()`, `AS3_WB`, `as3_wb_ptr`, `as3_wb_any`,
LIST_PUT). The tool must never make C code that keeps a pointer to an `as3_alloc` block in `malloc`
memory.

How memory is kept small on the 3DS (all automatic, for every translated game): Array items are
8 bytes (NaN-boxed `AnyBox`), small whole numbers 2 bytes (`As3List.compact`), small rectangles
inside the item; small blocks come from a pool with an 8-byte header; a bitmap's pixels are made
when first used, idle bitmaps of <= 256 colours are PACKED (palette + a byte a pixel), and
pictures of <= 256 colours are converted to palette files by tools/port.py and loaded packed.
Sounds are DSP-ADPCM `.dsp` files (tools/dspadpcm, 32728 Hz, stereo kept): the 3DS's DSP decodes
them, 3.5 times smaller than PCM16 (docs/AS2C_GENERAL_PLAN.md, "Sounds as DSP-ADPCM").

Diagnosis (PC unless said): `FLASH_CENSUS=1` (what the live memory is, by kind; the 3DS writes
census.txt when an autotest freezes), `FLASH_BITMAPS=1` (live bitmaps by size),
`FLASH_BITMAP_PATH=WxH` (what keeps a bitmap of that size), `FLASH_REFERRERS=<Class>`,
`AS3_BIG_ALLOC=<bytes>` [`AS3_BIG_ONLY=<bytes>`] (stacks of large allocations),
`FLASH_NO_REFERENCE=1` (no PC pictures: measure memory with it, look at pictures without it),
`FLASH_NO_PACK=1` (packing off, to compare), `as3_gc_why_alive`, `-DAS3_ALLOC_STATS`. The 3DS
runtime.log has a `memory:` line every ~10 s and before OUT OF MEMORY, with the free GPU (linear)
memory and the largest textures.

## Files

| file | what it does |
| --- | --- |
| `parse.py` | AS3 text -> syntax tree (`Node`) |
| `model.py` | class table of the game + what the engine has in C (prototypes, struct fields from the headers) + Flash built-ins |
| `names.py` | classes by their full name (packages) |
| `emit.py` | syntax tree -> C. Every expression becomes `E(c text, AS3 type, C type)`; `conv()` inserts conversions; `split_numbers` reads an Array of `text.split(...)` as numbers |
| `emit_types.py` | the type system of the emitter: an AS3 type -> its C type, and the conversions (`E` carries both) |
| `emit_expressions.py` | the AS3 expressions (`x_*`): literals, operators, member access, XML / E4X, filters |
| `emit_calls.py` | the calls: argument order and conversions, method resolution, callbacks, default arguments |
| `emit_stmt.py` | the AS3 statements (`s_*`): blocks, loops, switch, try/catch, labels |
| `emit_classes.py` | one class's C and H: fields, statics, the virtual table (GVT), interface checks |
| `emit_opt.py` | the optimisations of the emitted C (dynamic site caches, XML lists, Rectangle items...) |
| `emit_base.py` | what those groups share: `E`, the C control stack, small helpers |
| `emit_config.py` | `CONFIG::` compile constants, from port.json `"config"` (false when undefined) |
| `lazy_fill.py` | a list of scratch objects filled at once and read one by one: each is made when it is read |
| `lang.py` | `port/lang`: the game's texts by id, the console's wording and other languages (guide 7.4) |
| `players.py` | the sound-module players a game carries (a song computed once on the PC) |
| `flash_api.py` | the Flash API registry (`tools/api_registry/flash_api.json`) for the reports |
| `reflect.py` | tables for access by name (`game/gen/reflect.c`) and the class list (`classes.c`) |
| `faults.py` | what will be slow, missing or unlike Flash on the 3DS (below, "Faults"); the command for a SWF, a zip, many games |
| `fault_facts.py` | for it: the code as facts, and what Flash runs in every frame |
| `fault_rules.py` | for it: the rules |
| `fault_drawing.py` | for it: what the SWF itself shows (filters, masks, outlines), of either language |
| `fault_movies.py` | for it: a SWF or a zip, its code written out (kept in `out/swf_code/`) |
| `as2c.py` | the command; writes `game/gen/*.c`, `gen.h`, `gen_report.txt` |

## Faults: slow, missing or unlike Flash, told by the translator

The translator knows the types, the slow C it had to write and the names nobody has, so it tells a game's faults before anything is built:

```
python tools/port.py --game ../<game> gen              tells the sure ones at its end; all of them: gen_report.txt
python tools/port.py --game ../<game> faults           the report alone, nothing is written into the game (--all, --level 1|2|3)
python tools/as2c/faults.py THE.swf THE.zip            a SWF or a Flashpoint zip, without a game folder
python tools/as2c/faults.py --table D:/zips/*.zip      one line a cause: how many games have it, which
```

`script` adds up the C of what runs in every frame: a look-up by name, a text or an object made counts more than a plain step, a loop of
unknown length counts as 8 rounds, a condition holds in 6 of 10 cases. It is an order, not a time (its limit and what it was
compared with stand beside `SCRIPT_MUCH`). `tools/speed_check.py` counts the drawing of a real run on the PC.

`fault_drawing.py` plays the timelines of the SWF without a picture and counts what a frame shows: filters over something that moves, outlines,
masks, drawings that come newly in every frame. Its limits (`LIMITS`) come from 23 games beside their speed in Azahar; what the code puts on
the stage itself is not counted. `python tools/as2c/fault_drawing.py THE.swf` prints the numbers. It also names what the SWF holds and nothing
here plays or draws (`left_out`: scaling grids, imports, streams that are not MP3, ...), once each: a kind that the engine learns goes from there.

Every fault met in a game becomes three things, in this order:

1. closed in the engine or the translator for all games, with a test that failed before;
2. a rule for what cannot be closed (a function in `RULES` of `fault_rules.py`: `ctx.facts(...)`, `ctx.hot`, `ctx.noted`, `ctx.say(...)`),
   with a case in `tools/tests/test_faults.py` that has the fault and one that does not. First look whether a rule or a report has it already;
3. when the engine closes it later, the rule goes, or it narrows to what is left. A rule that warns about what works hides the others.

ActionScript 1 and 2: `tools/avm1/avm1_faults.py`, by the words of the text that `tools/as2export` writes. It takes the player's functions
from the strings in `as3/avm1*.c`: a function added there is no longer reported.

## Running it

`python tools/port.py --game ../<game> gen` (in the flashporter folder) runs as2c with the settings
from port.json and writes `generated/game/gen`; `generated/game/gen/gen_report.txt` lists the
classes not linked, names no source defines and run-time class lookups. By hand:

```
python tools/as2c/as2c.py --src <AS3 root> --library <an AS3 library of the game, e.g. org/flixel or away3d> --out <folder> \
    [--roots <document class> ...] [--only <class> ...] [--skip <regex of files not to translate> ...] [--strict]
```

`--only X` keeps X and everything it reaches (as `--roots` does for a document class), so the output is a
whole program that links; it does not filter the written files alone.

Then run `python tools/port.py --game ../<game> debug`. In `as3:` diagnostics, distinguish an
untranslated operation from a thrown AS3 exception. For example, null member access can throw
`#1009`; an uncaught listener exception skips the rest of that listener.

## What the output means

* `as3_undefined_name("x")`: a name nothing declares, as in the original program. Flash throws `#1065` when the code
  reaches it, unless the program has assigned it before (it is a property of the global object then) or the class is
  `dynamic` and the object has it. A name of Flash's that `lib/` lacks stays an `AS2C_TODO`.
* `AS2C_TODO("...")` in the C: the tool could not translate this (list in `gen_report.txt`).
  It compiles, prints `as3: untranslated: ...` once when it runs, and gives `undefined`.
  Use the report to tell whether the active port reached a missing language feature or Flash API.
* `dyn_get(obj, "name")`, `dyn_set`, `dyn_callv`: member access on an untyped value (`*`,
  `Object`). It needs the member in the reflection table; the tool adds every name used this
  way. For `obj[expr]`, `hasOwnProperty(expr)` and `describeType(Class)` on a known class it
  adds **all** fields of that class (`reflect_all` in emit.py).
* `V_Root_method(obj, ...)`: a virtual call of a translated method (table `GameVT`).

## History: compared with a translation made by hand (2026-11-14 .. 19)

The paths and commands below are from that time (the hand ports are in `../_native_backup/` since
2026-12-05). Kingdom was translated by hand (kingdom-3ds, flixel-3ds) before this tool existed. Translating it
again with the tool (then on the hand-written C Flixel) and comparing the two, function by function,
showed what the tool did differently. First run, 2026-11-14: 3 parse errors, 38 untranslated places, 169 compiler errors. After
the fixes in the table below (each with a test): 0 parse errors, 0 compiler errors, 15 untranslated
places, all Flash-only (filters, Mochi ads/scores, JSON, Shape: the hand version has ADAPTATIONs
there). 210 functions on both sides, 86.5 % alike on average. What the remaining differences are:

* representation, not behaviour: the hand version uses C arrays and structs where the tool keeps AS3
  Arrays / objects (`Utils_getRGB` returns a struct by hand, a dictionary from the tool);
* the hand version is LESS faithful in places: `Castle_morph` makes new FlxPoints where AS3's
  `slice()` shares them; the tool does it right (through a slower dynamic call);
* RUNNING it (2026-11-18): `kingdom` is a game folder with the tool's Kingdom on this engine
  (`sh gen.sh`, `python tools/port.py host`). `python tests/compare_kingdom.py` there runs it and the
  hand port with the same inputs and the same random numbers and compares the game state of every
  frame (player x, coins, phase, day, beggars, characters, trolls, bunnies, camera, FlxG's random
  seed). Result: ride_village 3000 frames, long_autoplay 12000, night_click 12000: **the same in every
  column**, except one difference that is the HAND port's: its MochiDigits (the anti-cheat number for
  the day) is a plain int, the original's re-encodes with Math.random() on every change, so after
  the first new day the two Math.random sequences differ (with that call taken out of the tool's
  build as an experiment, night_click was the same for all 12000 frames too). The tool is the more
  faithful one there. What running it found in the tool, the runtime and the engine is in the table
  below (try/catch, getDefinitionByName, embeds by name, Array methods on untyped values, C arrays +
  counts, Shape / filters, the water of the GPU path, fonts, static init order).
* PICTURES (2026-11-18, same runs): the state matches, the pictures differ in 1-3 % of the pixels.
  Traced with the GPU command lists of one frame of both: the hand port draws everything at a
  negative position 1 px further left (its `copyPixels` FLOORS the point; Flixel's -0.0000001 nudge
  then makes -1658 into -1659). This engine cuts toward zero, as Flash does (flash/flash.c; the
  same bug had moved tilemapdemo's map, PORTING_GUIDE mistake 12). So that difference is the hand port's
  too. The camera is the same to the last bit (port.c now writes player_x / camera_x with 17
  digits). The night colour (Weather's ColorMatrix on the camera picture) was not drawn on the
  3DS: now `GPUCMD_MATRIX` (PORTING_GUIDE mistake 17); Azahar against the PC: 2-4 of 255 apart.
* NPCS (2026-11-19): `python tests/compare_npcs.py` in kingdom compares every NPC of both
  builds (beggars, characters, archers, trolls, bunnies: position, speed, occupation, action, goal,
  coins, hunger, timers) for 30000 frames. Four scripts (long_autoplay, npc_check, night_click,
  ride_village; up to 51 NPCs at once): **every NPC the same in every frame**, after two fixes:
  the hand port's MochiDigits now makes the original's Math.random() calls (one per digit on
  every change; its plain int had left them out), and the tool reads `FlxSprite.framePixels`
  through `FlxSprite_gpuFramePixels` (a C Flixel function). Not covered by these scripts: the two "SWF FIX"
  places, where the hand port follows the published game on purpose.
* "SWF FIX": the published Kingdom differs from its source in two places (`Wall.needsWork`
  `t < HURT_COOLDOWN` is `t >` in the shipped SWF; `spawnTrolls` `while(amount)` is `while(amount > 0)`).
  The tool translates the source as it is. A source snapshot is not always the released game.

## Problems found so far and where they were fixed

Use this list as examples of "fix the tool, not the output". (Until 2026-11-27 the tool also translated
games onto a hand-written C Flixel; the fixes that lived only there stayed in flixel-3ds and are not
listed here.)

| symptom | cause | fix |
| --- | --- | --- |
| `no such member (write): SoundData.BEDROOM` | `Registry.sound_data[title] = ...`: name only known at run time | emit.py `note_computed_member` -> all fields of the class in reflect.c |
| dialogue table empty | `describeType(NPC_Data_EN)..variable` not translated | `as3_describeType` in as3rt.c (built from the reflection table) |
| `ByteArray.writeObject/readObject` | used by the game only to deep-copy an Object | `As3Bytes_writeObject/readObject` = `any_deep_copy` |
| wrong characters in bitmap fonts | `currentX += w` came out as another expression | emit.py `expr()`: the memo was keyed by `id(node)` of temporary nodes; now the node is checked too |
| digits shifted in bitmap fonts | font string contains `’` (3 bytes in UTF-8) | as3rt: `as3_strlen`, `charAt`, `charCodeAt`, `indexOf`, `substr` count characters, not bytes |
| `rect.topLeft` missing | Flash getter not in the model | model.py Rectangle fields + `Rectangle_get_topLeft` in flash.h |
| `"text" + null` crashed | AS3 gives `"textnull"` | `as3_cat_n` in as3.h |
| crash in `List_splice` (broom draw order) | `group.members` is an engine `As3Array`; the game splices it in place | `List_fromArray` keeps `source`; every change of the list is written back (`list_sync`); reflection code `A`/`B` |
| `_tileObjects[i]`, `anim.frames[i]` read nothing | C keeps `T **` / `int32_t *` + a count field | `model.count_field` (`Count`, `_length`...) -> `List_ofPointers` / `List_ofInts`; reflection codes `C`, `I`, `U` |
| default argument `AutoTile = OFF` untranslated | the name belongs to the called class, not the caller | emit.py `default_expr` translates it in the declaring class |
| `char *` results (FlxTilemap.arrayToCSV) | treated as an object | model.py: a `char *` result is a String |
| `tile.x` etc. on BitmapData/FlxAnim crashed `find_field` | reflection gave every pointer field code `o` (object with class) | reflection codes by box: `o` object, `p` point, `q` rect, `r` opaque, `P`/`R`/`v` in place |

| console start-up took 59 s (PC: instant) | `Xml_parse` copied names with `substr_bytes`, which counts UTF-8 characters from the given pointer to the END of the 292 KB text: quadratic | as3rt.c `bytes_dup` for every copy whose length the C code measured itself |
| console hung at the first mosaic fade | the GPU target for the effect was made while a frame was drawn | made once in `Gpu3ds_init` (PORTING_GUIDE mistake 4) |
| Sage boss: `off` untranslated (test T_Control) | AS3 `var` belongs to the whole function; it was used above its declaration | emit.py `hoist_vars` declares every var of a function first |
| `1 / 0` did not compile (T_Numbers) | C refuses a constant division by zero | `as3_div` for a literal 0 divisor |
| `arr[i++] += 5` changed i twice (T_Arrays) | `a op= b` was written as `a = a op b` | `stable_target`: object / index with side effects go into temporaries first (also for `++`) |
| `Array.NUMERIC` missing, `parseInt("0x1F")` was 0 (T_Arrays, T_Numbers) | not in the model / runtime | model.py Array constants, as3.h parseInt with hex |
| E4X filter `list.(@id == "y")` (T_Xml) | not translated | emit.py `x_Filter`: a loop before the statement |
| `<map name="m">` became `<mapname="m">` (T_Xml) | XML literals were rebuilt from tokens without spaces | the literal is the source's own text (parse.py `scan_xml`, T_XmlLiteralText) |
| NO enemies, chests or doors in any room (T_Xml2) | `map.*` / `child("*")` returned nothing | as3rt.c `Xml_child` treats `*` as every element |
| conveyor/thin-floor tiles crashed (T_Callbacks) | a STATIC function (or one with `*` parameters) given to the engine as a callback was called as `fn(self, a, b)`: arguments shifted | callbacks go through trampolines (`as3_to_callback`) unless the method's C signature is exactly the callback's (`callback_fits`) |
| `send_property_to(light, "base_x_scale", ...)` did nothing (T_Classes: Box) | the member name only exists as a string | a string literal equal to a member name of any class is added to the reflection names |
| dialogue showed "undefined" (T_Arrays) | `new Array("text")` was translated as an array of LENGTH "text" | one non-number argument = one item; `List_new1` decides for `*` |
| Sage crashed in `loadGraphic` (T_Embeds) | an embedded picture (a path in C) was boxed as an object | `any_classref` / `any_to_classref`; embeds are now one global array each (so `==` works) |
| `new k()` with `k:Class` gave null (T_Embeds) | no constructor thunk | reflect.py: every game class gets a `$new` thunk |
| MSVC: string literal too long | one literal > 16 KB | emit.py `cstr` splits into adjacent literals |
| BEDROOM had 0 rooms on the console only (T_Embeds) | `[Embed(source="csv/Bedroom_BG.csv")]`, the file is `BEDROOM_BG.csv`: Windows ignores the letter case, the 3DS does not | emit.py `real_case` writes the real name; `gen_report.txt` lists every corrected name |
| console only: crash or hang deep in `malloc` / `mallinfo` (Azahar log "unmapped Read32 @ 0x4") after 10-30 rooms; PC + ASAN clean | (1) C code indexed an array without a range check (the C Flixel's tile map: REDSEA sets tiles 49..128 of a smaller tile set) and WROTE into malloc's bookkeeping (Flash: null -> TypeError, nothing written). (2) `as3_free` gave back blocks that something could still point to (a disposed BitmapData the game still holds, a finished SoundChannel) | (1) range checks. (2) as3gc.c: with the collector on, `as3_free` leaves the block to the collection; `BitmapData_dispose` empties the bitmap instead of freeing it. Also: the block header is now 8-aligned on 32-bit, a magic number catches a wrong `as3_free` |
| 3 demo games: Windows "heap corruption" (0xC0000374) after the collector came in | engine C code took memory with `as3_alloc` and grew or freed it with plain `realloc` / `free` (String.match groups among others); as3 strings were kept in a malloc array the collector cannot see | every such pair uses `as3_realloc` / `as3_free`; TextField text is an as3 string (the game may still hold the old one). Rule: memory from `as3_alloc` is ONLY given to `as3_realloc` / `as3_free` |
| minimap empty, then a division by zero in `arrayToCSV` (test T_Embeds) | `new CSV_Data.minimap_csv[name]`: an embedded TEXT file made with `new` from a class known only at run time; the runtime took every embed for a picture | as3rt.c `Embed_object`: a picture gives a Bitmap, any other file a ByteArray (its String() is the text); `arrayToCSV` with width 0 gives "" as Flash |
| 64-bit PC: crash in the collector (`find`) | the collector's page index counted 4 KB pages over the whole address range; Windows puts blocks gigabytes apart, the count overflowed | as3gc.c: the page size grows until there are at most about 2 pages per block |
| Kingdom (run): `try { getDefinitionByName(objType) ... } catch (e:ReferenceError) { ... }` stopped the program (test T_Try) | try/catch was not translated: the try body ran, the catch blocks were dropped, `as3_throw` always stopped | emit.py `s_Try`: setjmp/longjmp (as3rt.h `As3Try`); a catch runs when the error's type matches (errors are "Type: message" texts), else it goes on after `finally`; return / break / continue out of a try body call `as3_try_leave()`; the locals of such a function are `volatile`. `getDefinitionByName` -> `as3_getDefinitionByName` (ReferenceError when there is no such class) |
| Kingdom (run): `no such member (read): PlayState.SkylineHillsImg` (test T_Embeds) | `this[objType + "Img"]`: [Embed] fields were not in the table of members reached by name | reflect.py: every [Embed] field of a game class (read as its path, like `any_classref`) |
| Kingdom (run): `no such method: Array.slice` (test T_Kingdom) | an Array method called on an untyped value (`ARCHER_POSITIONS[i].slice()`) | as3rt.c dyn_callv: slice, concat, reverse, unshift, lastIndexOf for lists |
| Kingdom: water without ripple offsets, silently (test T_Flash) | `perlinNoise(..., [perlinOffset])` -> `(const Point *)LIST(...), 0`: an AS3 Array cast to a C array, count 0 | call_args: an Array for a C array parameter (int / uint / Number / Point) becomes a C array (`(const Point[]){...}` for a literal, `List_c_points(list)` else) and the next integer C parameter its count; model.py hides those count parameters from the AS3 side |
| kingdom: 884 "unknown name" TODOs, no error | `--flixel` pointed at a folder without .as files (the game's org/ folder had not been copied) | as2c.py stops: "no Flixel sources under --flixel" |
| Kingdom: `Reed;Castle;Treeline;...;` in a class body did not parse; a `{ block }` there was parsed and then silently left out of the C (test T_ClassBody) | statements outside any function are the class's static initialiser | parse.py `static_statement` (all of them in one `$static`), emit.py writes it as `X_static_block()`, called at the end of `X_static_init`; a value alone as a statement gets `(void)` |
| Kingdom: `Vector.<Vector.<Number>>` did not parse (test T_ClassBody) | the tokenizer reads the closing `>>` as one token | parse.py `close_angle()` takes one `>` of `>>` / `>>>` |
| Kingdom: `Workable_needsWork` undeclared, `(c as Workable)` did not compile (test T_Interfaces) | interfaces had no translation at all: a call through an interface type went to the interface itself, `is`/`as` used a class object that does not exist | interface methods are GameVT slots, each implementing class fills them (model.py `implements`, `is_subclass` knows interfaces); `as3_is_I` / `as3_as_I` per interface in gen.h |
| Kingdom's king.as: the document class has `static const VERSION` and a statement after super (test T_Game) | the plain-document-class form took only a constructor | statics are translated as in any class. Only a PLAIN document class (constructor + static constants) gets the FlxGame_new form: Anodyne's Intra (fields, methods) stays a normal class |
| Kingdom: `called object 'cos' is not a function` (test T_Kingdom) | `var cos:Number = Math.cos(a)`: the local hid the C function | emit.py C_KEYWORDS has the C math names: the variable becomes `cos_` |
| Kingdom: `as3_str_match` undeclared (test T_Kingdom) | `s.match(/X(\d+)/)` with a RegExp literal | as3rt.c `as3_str_match` (the patterns As3String_match knows) |
| Kingdom: `(As3Array)List_new()` (test T_Kingdom) | `_animations = new Array()` into an array field of an engine class | emit.py conv: `AS3_ARRAY()` |
| Kingdom: `Error_new` undeclared (test T_Kingdom) | `throw new Error("...")` | an Error is its text (`as3_throw` prints it and stops) |
| a test that draws an embedded picture got an empty one ("missing embedded image ... .argb") | the runner pointed Embed_root at cases/, where pictures are .png only; the engine reads .png.argb (port.py assets) | run_tests.py `embed_files()`: cases/pics -> build/files/pics with every .png converted |
| tilemapdemo: corner tiles looked cut, the whole map 1 px up-left (PC and 3DS alike) (test T_Pixels) | `BitmapData.copyPixels` floored the destination point; Flash cuts it toward zero, and Flixel adds +-0.0000001 away from zero expecting that: a map at 0 (-0.0000001) went to -1 | flash.c and flash/gpu.c: `trunc()` for the destination point. Found with an independent reference (Flixel autoTile in Python), not by PC = 3DS |
| labelled `break outer` / `continue outer` did the wrong loop (test T_Labels) | the parser kept the label but `s_Break`/`s_Continue` ignored it, so the C got a plain `break`/`continue` for the nearest loop | emit.py `begin_label`/`end_label`/`loop_labels`: a labelled loop gets `_lblN_cont` at the end of its body and `_lblN_end` after it; labelled jumps use `goto` and leave only the try blocks above the target loop. T_Labels passes on PC (ASAN + collector stress) and 3DS |
| int.MAX + 1 was -2147483648, `uint > -1` false, `-int.MIN` overflowed (test T_IntMath; found by the three-way comparison with ax3 and as3-js) | int + int was C `int32_t` arithmetic (undefined behaviour on overflow, and the wrong Number); C turned the -1 into 0xFFFFFFFF | emit.py: + and - in `int64_t` (exact), * as a double (int64 only by a small constant), cut on store; mixed-sign compares in int64; gcc builds get `-fwrapv` |
| web only: `int(3000000000 * n - m)` 1024 off (test T_Fuzz16, `run_tests.py --all --web`) | clang joined the product and the difference into one rounding | `-ffp-contract=off` in the web and gcc/clang builds (port.py, run_tests.py) |
| `"1" === 1` true, `switch ("7") { case 7: }` matched (test T_Equality) | strict equality compared as strings | `any_strict_eq`; switch cases use ===; String == number compares numbers |
| `Vector.<int>.push(1.7)` stored 1.7, `String(null)` gave NULL (test T_Vector) | the element type was dropped; String() was a plain store | element type applied on store and read (as as3-js's analyzer does); `as3_String` / `any_String` |
| `throw new Error("x")` threw the text, `e.message` was undefined (test T_Errors) | Error was special-cased as a string | tools/as2c/lib/Error.as and subclasses (AS3 sources); catch by the value's type; runtime errors are objects |
| anonymous / local functions were AS2C_TODO, `f.apply` missing (test T_Closures) | no closure conversion | emit.py setup_env / emit_nested: heap environment, typed C function + thunk |
| a class's static initialiser read another class's statics before they were set (test T_Statics) | As3_gameTablesInit ran all initialisers in name order | X_inited guards: parent first, run on first use from other code |
| `/[]/` matched a `]`, `[\b]` was the letter b, `\s` missed U+2003, `\cA` was "cA", `\012` was NUL + "12", `/[É]/i` missed `é`, `/[Ğ]/i` missed `ğ` (test T_RegExp) | the class parser read a first `]` as a member; `\b` had no in-class form; `\s` had only the basic ES3 set; `\c` had no control form; `\0` took no octal digits; the class's `ignoreCase` mapped only ASCII to upper case; Latin Extended-A had no folding | RegExp.as `parseClass` / `parseEscape` / `classEscape` / `inClass`: an empty class, backspace in a class, every Unicode space separator, ControlLetter and octal escapes, full BMP simple folding (a generated `FOLD` range table) |
| `trace` of a null Array printed nothing (T_RegExp, first line) | `List_toString(NULL)` joined an empty list | as3rt.c `List_toString`: "null", as `String(null)` |
| `"abc".match("x")` was `[]`, `"a1b".search("\\d")` was -1 (T_RegExp) | a String pattern was not made a RegExp; no match gave an empty Array; `replace` did not call a function replacement | as3rt.c `as3_str_match` / `as3_str_search` / `as3_str_replace`: `RegExp(pattern)` through the linked RegExp.as (now always linked), `null` on no match, function replacement; `split` stays literal as in Flash |
| URLStream read a file as text (a NUL byte ended it, other bytes changed) | `NativeFile.read` returns a C string | `NativeFile_readBytes` (as3rt.c) returns a ByteArray with every byte; URLStream uses it (`@file_bytes` reads 00 01 80 FF back) |
| `ApplicationDomain.getQualifiedDefinitionNames` returned an empty Vector (T_ApplicationDomain) | it was a stub | `NativeClasses.names` (as3rt.c) walks the class and interface tables; ApplicationDomain.as builds the Vector |
| a turned `BitmapData.draw` with a clip on a GPU picture lost the clip (`@gfx_turned_clip`) | a GPU IMAGE command had no clip, and the source part is not an upright rectangle for a turned matrix | `GpuCmd.clipped` + the clip rectangle: the PC player passes it to `BitmapData.draw`, the 3DS player sets `C3D_SetScissor` |
| a Rectangle written into a Point field (and the reverse) was stored as it was (T_FieldWrite) | `field_write` stored the value without its class | `As3FieldInfo.as3type` from reflect.c; `field_write` checks Point / Rectangle (and the struct size) and throws #1034 as Flash |
| an INPUT TextField took no typed text (T_TextField) | no key path and no selection; `maxChars` / `restrict` were only fields | TextField.as edits on the key events the platform sends to `stage.focus`: insert / delete / caret, `maxChars`, `restrict`, `TEXT_INPUT` (cancelable), `CHANGE`; a click focuses an INPUT field, puts the caret there (`indexAt`), opens the console keyboard (`SoftKeyboard` -> `NativeKeyboard.open` -> `swkbd` on the 3DS), and a drag selects from the anchor; HOME / END go to the caret's line in a multiline field, UP / DOWN keep the x on the line above or below |
| `"".split("")` was `[]` (T_Strings) | the empty string made no character | Flash gives `[""]` (Ruffle's `String.split`: one empty item); as3rt.c as3_str_split pushes it when the limit allows |
| a bitmap fill with `repeat=false` repeated anyway (T_BitmapFill) | the fill record kept `repeat`, but raster.c read only the matrix | `Fill.repeat` from the record; `fill_color` and the aligned span give transparent pixels outside the bitmap (raster.c) |
| a null Array's item read as undefined (T_NullAsLocal) | `List_get(NULL, i)` went to `List_getMiss` | `List_get`: `as3_null_error()` for a NULL list (TypeError #1009, as Flash); out of range on a real list is unchanged |
| `toDateString` / `toTimeString` of an invalid Date printed the year-0 form (T_Date) | only `toString` / `toUTCString` guarded `isNaN` | both return "Invalid Date" too (Date.as) |
| `toLowerCase` / `toUpperCase` changed only ASCII (T_Strings) | the C library's byte functions | as3rt.c `map_case`: UTF-8 decoded, Unicode's lower / upper range tables for the BMP (generated), ASCII as before |
| `Date.parse("1970-01-01T00:00:00Z")` was NaN (T_Date) | only the toString forms were read | ISO 8601: date, optional time with a fraction, `Z` / `+hh:mm` / `-hh:mm` zone (Date.as `parse`) |
| `computeSpectrum` left the ByteArray as it was (T_Spectrum) | an empty body | SoundMixer.as fills 512 zero floats (256 per channel, 2048 bytes) as Flash does when no sound plays; a real spectrum needs a software mixer |
| `new RegExp("").source` was "" (T_RegExp) | the source was the pattern as it came | ECMA-262 15.10.4.1: an empty source is "(?:)" (RegExp.as `init`) |
| `\x1` was the character 1 and `\c` only "c" (T_RegExp) | an incomplete hex escape consumed what it found; `\c` without a letter dropped the backslash | Ruffle/regress: an incomplete `\x`/`\u` is an identity escape; `\c` without a control letter is the two characters `\` and `c` (RegExp.as `parseEscape`) |
| a backreference under `i` did not fold beyond ASCII (T_RegExp) | it compared with `toLowerCase` | RegExp.as `sameFolded`: each character through `fold` (Latin-1 and Latin Extended-A) |
| a finalizer that asked for a collection started one inside the sweep (`@final_reenter`) | no guard: a collection could run while the sweep rebuilt its lists | `inFinalizer` around every finalizer call; `as3_gc_collect` / `minor_collect` do not start inside one (as3gc.c); a finalizer must not allocate |
| `exec`'s Array had no `index`/`input`, and `"/a/"` as a String pattern was read as a RegExp (T_RegExp) | `result()` made a plain Array; `as3_str_replace` stripped `/.../` from String patterns | RegExp.as `result` sets `index` and `input`; as3rt.c `as3_str_replace` keeps a String pattern literal (a RegExp object goes through the engine) |

## How to find a slow or hanging start-up on the console

`runtime.log` has a `startup (ms):` line (the console's start-up steps and the game's). To see the
lines of one function: port.json `"translated": {"trace": ["Intra_ctor"]}` (C function names; as2c
`--trace`), build, run in Azahar, read `runtime.log` (each line: `file.as line N`, written BEFORE that
statement runs; platform/flash points `As3_stepHook` at `Port_note`). Take the setting out afterwards.

## How to find memory corruption on the console

Symptoms: a crash or hang inside `malloc`/`free`/`mallinfo` (find the function with
`arm-none-eabi-addr2line -f -e build/translated/3ds/<game>.elf <PC from the Azahar log>`), often only after
many rooms, and the PC build (also with ASAN) shows nothing.

1. Build a CHECK build and run the same test again:
   `PORT_CFLAGS="-DAS3_GC_CHECK -DAS3_ALLOC_STATS" python tools/port.py --game ../<game> build` then `deploy`.
   (port.py compiles everything again when the flags change.)
2. Read `runtime.log` for `GC ERROR` lines. They name the block (its class, or its size and the
   source line that made it) and what happened to it: written past its end, header overwritten,
   written after it was given back, or `as3_free` of a pointer that is not an as3 block (with the
   caller's address for addr2line).
3. If the check build shows no error, the bad write is into memory that is NOT an as3 block:
   look for a C array indexed without a range check (Anodyne: `_tileObjects[Tile + i]` past the
   end). Azahar's log shows such accesses as "unmapped Read/Write ... at PC x" (the emulator
   goes on, a real console stops): `arm-none-eabi-addr2line -f -e build/translated/3ds/<game>.elf x`
   names the function. Fix the FIRST one in the log; the rest are often its consequences.
4. Build again WITHOUT the flags before measuring speed (the checks are slow).

## How to find the cause of a "nothing happens" bug

1. `python tools/port.py --game ../<game> debug` and read the `as3:` lines first.
2. If there is none: add a TEMPORARY `fprintf(stderr, ...)` to the generated file with a small
   Python script (never by hand; the next `gen` writes the file again), print the values the AS3
   code depends on, compare with what the `.as` source expects. Anodyne's walking bug was found
   this way: the 10x10 room buffer printed as all zeros.
3. Fix the tool, regenerate, check that the print is gone.

## Library written in AS3 (tools/as2c/lib)

Parts of the language and of flash.* that need no C are AS3 sources here, translated like the
game's classes, only when the program names them (as2c.py keep_used_library); a game's own class
of the same name wins. Classes are found by their full name (names.py), so flash.ui.Keyboard and
a Flixel Keyboard can both be used. What is there, roughly:

* Error and its subclasses, flash.errors, flash.events (EventDispatcher with capture / target /
  bubbling, weak listeners, the event classes);
* flash.display: DisplayObject (bounds, transforms, masks, scrollRect; broadcast listeners with only weak
  references stay in the weak table, strong listeners in the strong list), Sprite, MovieClip (the
  frame count of a loaded SWF), Stage, Bitmap, Shape, Graphics (filled in C, flash/raster.c),
  Loader (PNG decoding);
* flash.text (TextField / TextFormat measured and drawn by flash/text.c), flash.media (over
  flash/sound_backend.c), flash.net (URLRequest, URLLoader for the game's own files, SharedObject
  as a file in the data folder: XML and ByteArray kept), flash.utils (Timer, setTimeout),
  flash.ui, flash.system, JSON, filters as library classes (ColorMatrixFilter and
  DisplacementMapFilter go through flash/filters.c, as does perlinNoise with its stitch option),
  AIR classes that report "not supported" as AIR does.

## Known limits

* The collector is conservative (the C stack is scanned for anything that looks like a pointer).
  Translated builds use incremental collection. An allocation can trigger a collection within
  the frame.
* `dyn_get` on an untyped value finds the member by name; each call site remembers the last class
  and slot (`As3DynSite`), so a loop over objects of one class is fast, mixed classes are slower.
* What the translator cannot do is reported as `AS2C_TODO` (`gen_report.txt`). Function expressions and local functions are closures (emit.py setup_env /
  emit_nested, test T_Closures); `this` inside one is the thisArg of `call` / `apply`
  (as3_take_this), undefined on a plain call, as in AVM2; names without `this.` still find the
  method's object. `arguments` counts the values actually passed in the method and tested
  translated-constructor paths. `T_Functions` covers method calls and `T_AuditInit` covers
  `new` and `super()` with omitted defaults. E4X filters (`xml.(@a == b)`) and labelled
  `break`/`continue` are supported and covered by `T_Xml` and `T_Labels`.
* Strings are UTF-8 inside; positions count UTF-16 units as AS3 does (a character outside the
  Basic Multilingual Plane is two, T_Utf16).
* ADAPTATIONs of the library (Flash cannot be matched there): the clip of a rotated mask is its
  bounding box; a SWF through Loader plays only when port.json names it (`embedded`, `movies`: it is
  translated with the game); a Pixel Bender shader runs as a program (ShaderJob, flash/pbj.c), not as a
  blend mode; a Date in AMF is its time in milliseconds; on the 3DS GPU subtract and difference are exact
  only on an opaque place.
* A class reached only by a name built at run time ("Lev" + "el1") is left out, as mxmlc does;
  `gen_report.txt` lists such lookups and port.json `"translated": {"keep": [...]}` adds it.
