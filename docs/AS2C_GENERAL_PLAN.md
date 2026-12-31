# FlashPorter: history

This is a HISTORY: what was done and found, by date, from 2026-11-19 to 2026-11-27. For today:

| You want | Read |
|---|---|
| what FlashPorter is and which games it plays | [README](../README.md) |
| how to port a game | [PORTING_GUIDE.md](PORTING_GUIDE.md) |
| what is open | [audit/OPEN_WORK.md](../audit/OPEN_WORK.md) |
| what was tried, kept or taken back | [audit/DENENENLER.md](../audit/DENENENLER.md): read it before you propose a memory or speed change |
| where the architecture goes | [MIMARI_HEDEFLER.md](MIMARI_HEDEFLER.md) |

The goal of 2026-11-19 was that as2c translates **any ActionScript 3 code, its framework included**, with only `flash.*` (the
Flash Player API) as native C or as the AS3 library in tools/as2c/lib: no game-specific code, no special Flixel version. That
is how it works now. What came after these pages:

* games without Flixel and games built on the SWF's timeline (Naya's Quest, Microputt, Big Pixel Racing, Grow Cube);
* ActionScript 1 and 2: their actions compiled to C, a player in `as3/avm1.c` (Super Mario 63, Flashpoint games);
* Stage3D on the 3DS's GPU: 28 Away3D demos ([plan](../audit/plans/STAGE3D.md)); Starling is put off;
* a new game from one SWF or zip (`tools/swf2game.py`), with a scan for what will be slow or missing;
* a web build, 3D depth, languages, recorded plays, runs on a real 3DS over Wi-Fi (Dev Loop).

FlashPorter (first named as2c) was split out of flixel-3ds on 2026-11-27 (last section). The pages before that describe the
shared folder, where the same tool also had a "native" mode onto a hand-written C Flixel (flixel/, game/port.c, sync-engine,
FlixelExt...): none of that is in FlashPorter.

## How it stood on 2026-11-23

* All 23 Flixel games of the folder (Flixel 1.x, 1.37, 2.35, 2.55, the flixel.org demos with the
  official 2.55 in tools/flixel_src) are translated with their own Flixel: 0 AS2C_TODO, no hand
  code, each passes `all_games.py --mode translated check` (also with AS3_GC_VERIFY=1
  AS3_GC_STRESS=10), builds for the 3DS and runs in Azahar.
* Verification records (2026-11-23): 398/398 PC-suite runs, including the devkitARM GCC syntax
  check. The 121/121 Azahar unit-test run predates the audit fixes. The later 23-game
  check/build/deploy and emulator picture comparison are separate game-level evidence.
  [Audit verification](../../flixel-3ds/audit/AUDIT_VERDICT.md#verification) · [Test logs](../../flixel-3ds/audit/README.md)
* Speed in Azahar (round 5, 2026-11-21, real clock; min / avg fps): most games 29+ (30-fps games
  read 29.x), Canabalt 40 / 53, KingdomGen 20.5 / 34, LevelUp 12.4 / 44.7 (one level-start frame),
  RWK 25 / 41, Mode 23 / 47, Anodyne 8.8 / 28.4 (a load frame), Fearless 16.8 / 29.7 (load).
  Kingdom against its hand port (2026-11-23, same input): game update 13.8 ms vs 10.7 ms, 39.9 vs
  36.7 fps (our GPU playback is cheaper).
* Snailiad, the heaviest in memory: the recorded play (snailiad-3ds/tests/recorded) runs to frame
  2400 in Azahar at ~58 fps, no OUT OF MEMORY; ~43 MB live on the PC (was 90+); lowest free linear
  (GPU) memory 3.7 MB. Saves load (LOAD GAME on the title).
* Hardware: earlier New 3DS start-up and unit-test observations are in the
  [porting guide](PORTING_GUIDE.md) (mistakes 6, 9, 13). This verification record does not include a
  translated-game gameplay and performance run on real hardware.

## What was open on 2026-11-23 (not today's list: that is audit/OPEN_WORK.md)

Memory
1. Headerless small blocks: the 8-byte header of ~600 000-1 000 000 small blocks (~3-5 MB on the
   3DS); a change of the collector's core (mark / class / finalizer bits into per-chunk tables).
2. Pictures of more than 256 colours stay 32-bit: Snailiad's 529-colour 256x2960 tile sheet is 3 MB
   of pixels and a 3 MB texture. A 2-byte index (or a 16-bit texture form) would halve both.
3. Snailiad's MiniMap: 151 000 one-item Arrays and 144 000 FlxAnim (~10 MB), Flash's object model
   kept 1:1.
4. Small leaks seen on the PC (live KB at 2000 vs 5000 frames): Mode ~0.6 MB per 1000 frames;
   FlxTeroids, Snailiad, FlxCollisions grow a little. Tool: FLASH_REFERRERS=<Class>.

Speed
5. Kingdom 13.8 ms vs the hand port's 10.7: sprite frames are colour-transformed on the CPU
   (FlxSprite.calcFrame) where the hand port draws from the sheet with a GPU tint; CPU fillRect /
   gradient polygons (Haze); quadtree allocation (the collector's cost).
6. Load frames: Anodyne 2.5 s, LevelUp's level start 3.5 s, Fearless's level load, Snailiad's save
   frame 3.6 s (zlib + MD5 + Base64 in translated code). Profile with tools/azahar/azahar_profile.py
   (shares only: it slows the game's clock, PORTING_GUIDE mistake 15).
7. Collector pauses in Snailiad's Mare Carelina: 57-117 ms (~870 000 blocks to mark, 2026-11-23).
8. Pathfinding / SplitScreen were 28 fps with 6-8 ms of CPU fill / copy (2026-11-20): not measured
   again since the GPU surface and packing changes.

Drawing
9. The audit records a fix for the PC renderer's REPLACE tint path (AUD-038).
   Rechecking Snailiad's actual "GAME SAVED." frame remains outstanding.
   [Audit verification](../../flixel-3ds/audit/AUDIT_VERDICT.md#verification)
10. FlxBloom GPU vs CPU ~2 % at square edges (the glow samples half a pixel apart); KingdomGen's
    water reflection a little lighter on the 3DS; difference is an approximation on
    the 3DS GPU (hardlight and overlay are exact since 2026-12-25).

Converter
11. A binary operator's operands with effects: Number operands keep AS3's order (2026-11-21);
    String chains (`"a" + f() + g()`) are still in C's order.
12. FIXED in the tested constructor and `super()` cases (AUD-004): `T_AuditInit` checks that
    `arguments.length` counts only passed arguments. [Audit result](../../flixel-3ds/audit/AUDIT_VERDICT.md)

Tools
13. `all_games.py --mode translated check` takes ~36 minutes, ~25 of them serial PC compiles (cl,
    no incremental build): compile in parallel, reuse unchanged objects.

Assets: what else to convert at build time (survey of the 23 games' romfs, 2026-11-23; the palette
images were the first)
14. DONE 2026-11-23 (history: "Sounds as DSP-ADPCM"): sounds were raw PCM16 mono 22050 Hz, 294 MB of
    the 374 MB of romfs, every sound under 512 KB kept in the 16 MB linear heap once played.
15. DONE 2026-11-23 (history: "Textures cut into power-of-two pieces"): 179 MB of textures held
    107 MB of pictures over all games; now 112 MB.
16. Exact smaller texel forms: 325 of 1411 pictures are one colour with alpha (A8: a quarter),
    115 grey + alpha (LA8: half); RGB565 / RGBA5551 / RGBA4 are almost never exact (6 pictures).
17. Files copied into romfs that the code never names: 19.7 MB (KingdomGen 15.6: a source .aiff of
    8.8 MB, .wav twins of its .mp3 sounds). Pruning must keep files loaded by a URL at run time.
18. DONE 2026-12-09 (`.font` format 2 holds the characters the game's texts use, test T_TextChars). Was: fonts (.font, TextField) hold ASCII 32-126 only. NOT a visible bug today (checked 2026-11-23):
    Anodyne's other languages are drawn with its own PNG fonts (FlxBitmapFont: jp_white.png ...;
    Japanese dialogue checked on the PC), and no other game's code or data has non-ASCII text.
    A future game with accents in a TextField would draw nothing for them.
19. DONE 2026-11-23 (history: "Picture files deflated"): palette files 23.7 -> 1.4 MB.
21. MOSTLY DONE 2026-12-04 (PORTING_GUIDE 8, 56; what is left is spread over many things): Snailiad: one frame of ~14.6 s in the recorded play (frame ~860, the world is set up: MiniMap, the
    tile maps); not picture loading (the same with deflated pictures). Profile it with
    tools/azahar/azahar_profile.py.
20. Smaller texel forms (LA8 for grey / white pictures) save GPU memory, but do not raise fps here:
    the frames measured are CPU-bound (Snailiad frame 1800: game 13.3 ms, drawing commands 2 ms,
    upload 1 KB a frame). Azahar does not time the GPU like the console, so a GPU-bound frame on
    hardware is not ruled out.

## How others did it

* innogames/ax3 (AS3 -> Haxe, MIT): own parser, a typed tree (every expression gets a type),
  then rewrite passes and a printer. The Flash API types come from **SWC declarations**
  (playerglobal.swc); all AS3 code, libraries included, is translated.
* johnbrandle/as3-js (AS3 -> JS, MIT): the same split: lexer, parser, analyzer, translator;
  the Flash API is a **runtime library** plus a declaration SWC; XML/E4X, Proxy, Dictionary in
  the runtime.

Both: translate every .as file; declarations + runtime only for the player API. That is the
model here: the declarations are AS3 files (tools/as2c/lib/flash/...), the runtime is flash/.
Why it mattered for Anodyne: it changed its Flixel (AnoSprite, FlxSprite.sfx, play_sfx...); the
native mode needed ext_fields / FlixelExt for every such change, the translated mode takes it line
by line.

# History (oldest first)

Each section is what was done and found on its date. "Next" and "open" lines inside it are what
was open THEN; the current list is audit/OPEN_WORK.md.

## The start (2026-11-19)

Kingdom with ALL of its Flixel 2.5 translated (`--game-flixel ".*"`, nothing else changed):
86 classes, 0 parse errors, 2 tool crashes (FlxG.as; FlxTilemap computePathDistance used as an
Array), 337 AS2C_TODO, of them 289 "unknown name", almost all Flash API: Sprite, Stage,
addEventListener / Event / KeyboardEvent / MouseEvent, TextField / TextFormat, URLRequest,
SoundTransform, FileReference, ConvolutionFilter. The language part already works.

Flixel-specific code in the tool (to remove or make general): emit.py VALUE_STRUCTS / C_CLASS,
FlxG statics (flxg_ext), fields and methods the game adds to Flixel (ext_fields, FlixelExt.c,
flixel_ext.h, FLIXEL_OWN_NAMES, EXT_INIT_CLASSES), READ_HOOKS (framePixels), the vtable shaped
like FlxBasic's As3VTable, the document class that must extend FlxGame, setAll/callAll by name,
ARRAY_RESULT_COUNT; as2c.py --flixel / --game-flixel; model.py engine prototypes.

### First steps (2026-11-19)

* 2026-11-19: the language gaps of the three-way comparison with ax3 and as3-js fixed with tests (int arithmetic,
  ===/switch, Vector element types, String(null), Error objects, closures, apply/call).
* Step 1 started in a different form than first written: flash.* classes that need no C are
  **AS3 sources** in tools/as2c/lib (as as3-js writes parts of playerglobal in AS3), translated
  only when the program names them (as2c.py keep_used_library). Done: Error and subclasses,
  flash.errors.*, flash.events (Event, EventDispatcher, IEventDispatcher, KeyboardEvent,
  MouseEvent, TimerEvent, IOErrorEvent, EventPhase); tests T_Errors, T_Events.
* 2026-11-19 (second part): flash.display in lib (DisplayObject, InteractiveObject,
  DisplayObjectContainer, Sprite, MovieClip, Stage: tree, transforms, bounds, the added / removed
  events, capture and bubbling in EventDispatcher, ENTER_FRAME as a broadcast); the constant
  classes of flash.display / flash.text, Capabilities, System, Security, Multitouch, more event
  classes; language: `arguments`, Function.length, `this` of function expressions, `as` with the
  basic types. Tests T_Display, T_FlashLib, T_Functions.
* (Its next steps were all done in the sections below.)


## Translated Flixel for every game (goal set 2026-11-19)

One converter for every Flixel game, every Flixel version (1.x com.adamatomic, 2.35, 2.55, the
games' own changed copies): no game-specific code, no skipped source file, no AS2C_TODO. Each game
is translated from its untouched original code together with its own Flixel (`as2c --flixel-mode
translated`); the engine's C Flixel (flixel/) is then not used. The original code: the published
sources (Anodyne), or the SWF decompiled again with FFDec into `<game>-3ds/original_swf/scripts`
(the other folders under original/ were changed by hand for the native port).

Measure: `python tools/as2c/tests/translated_survey.py` (TODO kinds over all games).
2026-11-19 start: 1375 TODOs in 8 games. Work list, largest first:

1. flash.text: TextField / TextFormat as DisplayObjects in lib, measured and drawn by C (text.c).
2. Classes by full name (flash.ui.Mouse / Keyboard next to Flixel's Mouse / Keyboard).
3. flash.net and friends in lib: URLRequest, URLLoader, URLVariables, navigateToURL, SharedObject
   (a file on the SD card), LocalConnection, Loader / LoaderInfo / LoaderContext, FileReference,
   ExternalInterface, registerClassAlias; offline: requests fail with IOErrorEvent, as Flash does
   without a network.
4. Globals: encodeURIComponent, escape, unescape, setInterval / setTimeout / clearInterval,
   flash.utils.Timer; DisplayObject.mouseX / mouseY; flash.ui.Mouse / Keyboard.
5. SWF symbol classes (Library.level_data, embedded fonts / sounds / binary data): exported by
   FFDec with the scripts, mapped to romfs files.
6. Flex (mx.*) preloaders and styles: translated from the decompiled mx sources like any code.
7. The stage loop: the platform makes the Stage, adds the document class, sends ENTER_FRAME,
   keyboard / mouse (touch) events, and draws the display list (Bitmap / Shape / TextField) with
   the GPU path of BitmapData; the 3DS extras (lower screen, stereo depth) from the display list.
8. Each game: PC check, pictures, Azahar, speed; then the native port and its compat code go away.


### Progress of the translated mode (2026-11-19)

* Done: `as2c --flixel-mode translated`; classes by full name (names.py) and package functions;
  lib: display list with drawing (renderTree / drawOnto, Bitmap, Shape, Graphics, TextField over
  flash/text.c TextRender), flash.events, flash.media over flash/sound_backend.c, flash.net
  (URLRequest, URLLoader for the game's own files, URLVariables, SharedObject in the data folder,
  navigateToURL), flash.utils (Timer, setTimeout / setInterval), flash.ui (Mouse, Keyboard),
  flash.system, Date, RegExp, escape / encodeURI*, dynamic classes; static initialisers on first
  use only; platform/flash (Stage, input as KeyboardEvent / MouseEvent, ENTER_FRAME, SHOW_ALL
  drawing to 400x240); tests/translated_survey.py, translated_check.py, translated_run.py.
* Engine C names that were Flash names moved aside: NativeTextField / NativeTextFormat,
  NativeBitmap, NativeShape / NativeGraphics, NativeBlendMode.
* Kingdom (Flixel 2.55) runs translated on the PC: title, click, PlayState, riding (frames in
  tools/as2c/tests/build/translated/run_kingdomgen/out). 25 TODOs left there (Loader, FileReference,
  LocalConnection, filters, Matrix3D, JSON, MochiAds).
* The 1.x games (canabalt, levelup, robotwantskitty, snailiad) and blockscometh / fearless: their
  untouched code decompiled again into <game>/original_swf/scripts (FFDec).
* Next: ByteArray complete (C), Loader / LoaderInfo content, filters (Blur, Glow, Convolution),
  JSON, then each game through translated_run.py; the 3DS main for platform/flash (GPU path,
  speed); port.py "flixel_mode": "translated"; then the native ports and their compat code go.
* Known gaps: a static and an instance member of the same name in one class; `arguments` with a
  left-out default.


### Translated mode on the 3DS, the same workflow as every port (2026-11-19, evening)

* `python tools/port.py --mode translated gen | check | build | deploy | azahar` in a game folder, or
  from the engine for any game: `python tools/port.py --game ../<game>-3ds --mode translated ...`
  (the game's own engine copy is neither read nor changed). All games:
  `python tools/all_games.py --mode translated check build deploy`.
  Everything goes to `<game>/translated/` (game/gen, game/game.h, game/flash_game.c, romfs, out),
  `build/translated/` and `release/<name>-tr.3dsx` (own SD folder `sdmc:/3ds/<name>-tr`), so the
  native port and the translated one run side by side. `"flixel_mode": "translated"` in port.json
  makes the translated one the game's main build.
* Sources: port.json `"translated": {"src", "flixel", "document", "keys", "skip"}`, all optional:
  src = original_swf/scripts (decompiled SWF) or asset_root; flixel = the folder of the game's own
  FlxG.as, else the official Flixel 2.55 in tools/flixel_src/2.55 (the flixel.org demos); the stage
  from [SWF] / [Frame(factoryClass)]. A game with a `"timeline"` SWF that links no document class
  (no SymbolClass entry for character 0) and sources with no [SWF] gets the class SwfRoot, a plain
  MovieClip with the header's stage size, frame rate and background colour, as Flash Player plays
  such a root timeline (tools/swftimeline/symbols.py root_source). Default test script
  tests/play_translated.txt.
* platform/flash/main_3ds.c: the stage drawn on the CPU (Flash_render) into one texture on the top
  screen, the same picture at 4/5 on the lower screen (the stylus is the mouse there); SWF frame
  rate; runtime.log speed line every 60 frames with the time of the drawing calls (flash.h
  FLASH_PROF), each collection, stderr.txt (uncaught AS3 errors, out of memory).
* Found on the way (all general): the collector was never switched on in translated mode (Kingdom
  ran out of memory on the 3DS); Graphics.fillColor inverted a matrix per pixel (43 000 Arrays a
  frame); the AS3 Graphics fill moved to C (flash/raster.c, same formulas, gradients through a
  256-entry ramp as the Flash Player: at most 1 colour step of difference); AS3 argument order
  (`f(a(i), i++)`: test T_ArgOrder); interface getters / setters a class has as plain variables;
  memory profile (-DAS3_ALLOC_STATS) no longer needs the C Flixel and names an Array's own line;
  PC sampling profiler (`--profile 1`, platform/host/sampler.c); sync-engine keeps every replaced
  file that differed from the engine in build/engine_before_sync/.
* Kingdom translated, compared with the native port (same AS3, C Flixel + GPU): PC 500 frames
  1.1 s (native 2.3 s); Azahar 4 fps (native 19-25 fps). The time on the 3DS is the CPU drawing
  (copyPixels, draw, filters, gradient: ~200 ms a frame); the AS3 logic is small now.
* Next: the GPU path for translated mode (record the BitmapData calls into flash/gpu.c's list as the
  native port does, and draw the stage's Bitmaps of recorded buffers as GPU views), then 3D depth.

### State at the pause (2026-11-19, later)

* Running translated on the PC (tools/as2c/tests/translated_run.py <game> [--script FILE]):
  Kingdom (2.55: title, click, PlayState, riding), Canabalt (1.x: title, run, game over),
  Robot Wants Kitty (1.37: title). Scripts in tools/as2c/tests/scripts.
* TODOs left (translated_survey.py): kingdomgen 25, fearless 3, blockscometh 7, canabalt 3,
  robotwantskitty 3; anodyne, levelup, snailiad not surveyed again since the last batch.
* Added since the first note: namespaces (as public), FFDec section-sign names, package-level
  variables, Array / ByteArray subclasses, class-level [Embed] (picture, sound, binary, swf, font),
  fields shadowing a parent field (Class__field), static fields named like a class (field_),
  virtual getters / setters, super setters, `length` = the class's constructor parameter count,
  flash.geom methods (flash/geom.c), ByteArray in C (as3/bytes.c, inflate), Loader /
  LoaderInfo / ApplicationDomain / SecurityDomain / ExternalInterface, flash.net (URLLoader,
  URLStream, SharedObject, LocalConnection, FileReference), filters (Blur, Glow, DropShadow, Bevel,
  Convolution through BitmapData.applyFilter), Transform / colour transforms in the drawing,
  MovieClip.addFrameScript, Timer, Date, RegExp; FlxState_ctor no longer sets FlxG.state.
* Assets of the decompiled games: FFDec export into <game>/original_swf/scripts/_assets; the
  runner converts them into build/translated/romfs_<game>.
* Next, in order:
  1. A class extending BitmapData (fearless DefaultMedalIcon): BitmapData needs AS3_OBJECT_FIELDS
     (a class pointer) and a BITMAPDATA_FIELDS macro in flash.h.
  2. Blocks Cometh translated crash (ASan: tools/as2c/tests/translated_run.py blockscometh --asan 1).
  3. anodyne, levelup, snailiad through survey + run; Flixel 2.55 demos (they need a Flixel 2.55
     source: kingdomgen's org/flixel).
  4. platform/flash for the 3DS (main loop, GPU path, speed) and port.py "flixel_mode": "translated";
     then each game's native port and compat code are retired.
  5. Native mode stays as it was (flash.media / flash.net / Bitmap / Shape not taken from the
     library there); all native as2c games pass their PC check (blockscometh's own Point helpers in
     game/compat.c were removed: the engine has them in flash/geom.c).

### State at the pause (2026-11-20, night)

* All 23 Flixel games of the folder (Flixel 1.x, 1.37, 2.35, 2.55 and the flixel.org demos with the
  official 2.55 in tools/flixel_src) pass `python tools/all_games.py --mode translated check`: each
  translated with its own Flixel, no C Flixel, no hand code; picture of every game:
  out/translated_all.png. All 23 build for the 3DS (`... build deploy`): release/<name>-tr.3dsx in
  each game folder, copied to the Azahar SD card.
* Azahar: only Kingdom was run so far (plays, 4 fps). Next: `python tools/all_games.py --mode translated
  azahar` (each game frozen at frame 300, screens saved as translated/out/azahar_screen_top.png,
  speed lines printed), then fix what fails, then the GPU path for speed.
* as2c tests 86/86 (new: T_ArgOrder, T_Holes, T_DictKeys, T_XmlSet, T_PreSuper; more lines in
  T_Functions). General fixes found by the games: argument order, Array holes in for each / for in,
  postfix ++ on an Array item / dynamic property gives the old value, Dictionary with object keys,
  `new int(x)`, `is Class` / `is XMLList` / `is Dictionary`, a method compared with null, Math.floor as a
  value, `return;` in a typed function, E4X `xml.child = value`, XMLList methods, static and instance
  members of one name (Class_name_static), interfaces as class values, classes named like C functions
  (main -> main_, AS3 name kept), library classes' fields set before any constructor (addChild before
  super()), the document class adopted by class (not the first display object), mouse events to the
  object under the stylus with bubbling and CLICK only on the same object, classes extending
  BitmapData (with [Embed] pictures), Point / Rectangle (POINT_FIELDS / RECTANGLE_FIELDS),
  ColorMatrixFilter / DisplacementMapFilter as library classes (C structs renamed Native*), Shader /
  ShaderFilter (no Pixel Bender: the picture is kept), BitmapData readable by name, long constant
  literals as C tables (a 20 000-number literal made GCC run for 30+ minutes), PC crash reports with
  the stack (platform/host/sampler.c).

### Translated mode: the GPU path, controls, comparison with the native ports (2026-11-20)

Why: the first translated 3DS builds drew everything on the CPU. Azahar runtime.log: 7-20 fps (Kingdom 4),
~23 ms per frame only to scale the stage and upload it, collector pauses of 2-7 SECONDS, and small text
unreadable (400x300 / 640x480 stages shrunk with nearest sampling). The native ports run 55-60 fps
because their draws are recorded (flash/gpu.c) and played by the GPU (platform/3ds/gpu.c).

* GPU path for every translated game (platform/flash/flash_port.c, Flash_gpu):
  - the stage is drawn at scale 1 into the stage picture (Gpu_screen) while the draws are recorded; the
    GPU scales the result to both screens (smooth: text stays readable);
  - Gpu_autoSurfaces (flash/gpu.c): a bitmap drawn onto the stage with new pixels twice in a row is a
    canvas (Flixel's camera buffer, any version) and becomes a GPU surface; its CPU pixels seed the
    surface (BitmapData.gpuSeed); a draw from a surface into a CPU bitmap makes that bitmap a surface;
  - text and vector shapes (DisplayObject.pixelContent) are drawn into small layer bitmaps first and
    copied into the stage picture as one command (DisplayObject.drawContent, lib);
  - PC: Flash_gpuReference plays the list on the CPU, so PC pictures show what the console draws
    (host --cpu 1: the old CPU drawing). collisionsdemo: GPU reference == CPU pictures (difference 0).
  - platform/common/gpuview.h: the GPU player's interface without Flixel types (both builds use it);
    the right-eye scene texture is only made when 3D is wanted (video memory).
* Collector: the blocks were sorted with qsort before marking: 0.2-2.2 s for 150 000 blocks on the
  3DS. A radix sort (as3gc.c sort_by_address) takes ~15-50 ms.
* stage.frameRate is read every frame (Flash_frameRate): Flixel sets it at run time (FlxG.flashFramerate),
  the SWF header's 24 fps was used before. PC and console clocks advance 1000 / frameRate per frame.
* Controls: the native port's control table (game/port.c PortKey keys[]) is read by port.py
  (native_keys) into Flash_game.keys: key names -> Flash key codes, "MOUSE" -> the mouse button at the
  pointer, "BUTTON:<label>" -> the mouse button on the Flixel button with that label (found by its
  label text), state-only lines checked against FlxG.state's class. One test script then means the
  same in both ports. The lower screen shows the stage fitted to 320x240 (as PORT_BOTTOM_MIRROR).
* tools/compare_ports.py: both ports' traces (FlxG.state timeline, FlxG.score; translated trace.csv got
  these columns) and pictures side by side.
* Measured, collisionsdemo in Azahar: before 7-13 fps of 24, collector up to 7 s; after 30-59 fps of 60,
  collector 50-175 ms (native: 59.8 fps).
* The scene is recorded at the size the top screen shows the stage (view scale = Flash_fit, at most 1):
  anodyne's 480x540 stage needed a 512x1024 scene texture and both screens stayed black on the 3DS;
  now its scene is 214x240. A canvas drawn at a non-whole scale is sampled smoothly (readable text).
* as2c: ARRAY_RESULT_COUNT (the C Flixel's FlxTilemap_getData returns int32_t *) was applied to a
  translated Flixel too, whose getData returns an Array: the Array object was read as numbers
  (tilemapdemo's ALT map differed on the PC, under collector stress and on the 3DS; ASan found it).
  Now only for engine classes.
* port.py check (translated): a second run with --gc-stress 500 must give the same last picture
  (gc_stress_check): memory reads that depend on where things lie are found on the PC.

### Anodyne translated: dialogue, crawl test (2026-11-20)

* "undefined C undefined" on the title: two causes, both general.
  - lib: flash.events.SampleDataEvent, flash.desktop.NativeApplication / SystemIdleMode were missing.
    SoundData's `null.SAMPLE_DATA` threw (as in Flash), Intra caught it and never loaded the dialogue.
    Sound: a Sound without data whose SAMPLE_DATA listener extract()s another sound plays that sound,
    looped (ADAPTATION: the loop point is not kept).
  - reflection: Class[name] read a static without running the class's static initialiser (translated
    mode initialises classes lazily). As3ClassInfo.staticInit (reflect.py), called by class_of in as3rt.c.
* as2c: unqualified hasOwnProperty(...) in a class = this.hasOwnProperty; translated FlxPoint/FlxRect are
  boxed as objects, not as engine Point/Rectangle structs (box_fn: a write to .x went over the class
  pointer, Frog crashes in the crawl); Any -> XML through any_to_xml (checked; a String is parsed);
  `</` after `<` is never a regex (nested XML literals); dyn_get on an XMLList gives the children of
  every element.
* SharedObject (lib) stores XML ("x<len>:<text>") and gives it back as XML (Anodyne's save file).
* Test scripts got `<frame> do <command>` (platform/common/script.h): set / call / ifis / ifnot / log on
  AS3 names (flash_port.h Flash_command). anodyne-3ds/tests/crawl_translated.py is the room crawl of
  the native port (game/Crawler.c) without any code in the game: it writes such scripts.
* AS3_TRACE_THROWS=1 (PC): every thrown error is printed, also the caught ones.

### Flash Player error behaviour (2026-11-20, late) and state at the pause

* Null access as in Flash: TypeError #1009, not a crash.
  - as2c translated mode: obj->field through AS3_NN(T, obj) (emit.py null_checked), AS3_SELF(self) at the
    top of every instance method and every V_ dispatcher (as3rt.h as3_nn / as3_null_error).
  - runtime: a member read / write / call on null or undefined through the dynamic path throws too
    (as3rt.c missing()).
  - lib EventDispatcher.fireListeners: a listener's uncaught error is caught (NativeErrorLog_uncaught: one
    stderr line per distinct message) and the dispatch goes on: Flash Player's release behaviour.
* Array.sort / sortOn: undefined items last without calling the compare function; stable merge sort
  (was an O(n^2) insertion sort; FlxGroup.sort runs every frame in Anodyne).
* Tests: as2c 95 runs pass (new T_NullThrow, T_XmlCoerce, T_OwnProps, T_DescribeType, T_SortHoles).
  Anodyne crawl: FIELDS, GO, REDSEA (the 3 crashing rooms) now 0 crashes; the full crawl of all maps
  was not re-run after the null checks.
* Paused (PC restart) in the middle of `all_games.py --mode translated check build deploy azahar`:
  14 of 23 games done and ok up to levelup; mode .. tilemapdemo not run. Full rebuilds are slow
  (every gen file changed: helloworld check 193 s, kingdomgen build 582 s, levelup build 2090 s);
  measure how much AS3_NN adds to compile time and to fps (compare with the previous Azahar run:
  out/translated_azahar_all.png and the fps table of the GPU-path run).
* Next: rerun all_games for the rest, compare fps with the run before the null checks, rerun
  `python tests/crawl_translated.py` (anodyne-3ds) on all maps, rebuild anodyne for the 3DS.

### After the restart (2026-11-20, evening)

* The slow builds were the PC, not AS3_NN: after the restart mode check 26 s (20 s before the null
  checks), the 9 remaining games all ok with their old times. fps unchanged by the null checks.
* Members by name as Flash finds them (as3rt.h dyn_get_in, AS3_SCOPE_*): the reflection table marks
  private / non-public members (As3FieldInfo/As3MethodInfo.access, reflect.py, model.py Member.access);
  as2c writes dyn_*_in(scope, ...) with scope = &Class_class for a class with private members (else
  NULL: no private member reached); hasOwnProperty / `in` see public members only
  (AS3_SCOPE_PUBLIC); the plain dyn_* (the engine's C code) reach everything. Found by the full
  Anodyne crawl: every map went black after the first room with a save point: Anodyne's
  FlxSprite.destroy does `if (hasOwnProperty("parent")) this["parent"] = null`, which in Flash does not
  reach Checkpoint's `private var parent`; here it did, and Checkpoint.destroy then threw on
  parent.autosave_icon in the middle of the room change. Test: T_PrivateByName (as2c 98 runs pass).
* AS3_TRACE_THROWS=2 with `port.py debug` (address sanitizer build): the stack of every throw.
* 3DS GPU path, same pixels: a CPU bitmap whose generation changed but whose pixels hash the same as at
  its last upload is not converted / uploaded again (platform/3ds/gpu.c same_pixels). Flixel 2.5's
  FlxButton redraws framePixels and its label every frame: SaveDemo uploaded 232 KB a frame (7.6 ms),
  missed every vblank: 28 -> 53-60 fps. runtime.log now splits "gpu play" into prepare / wait /
  render / present and the uploaded KB per frame.
* Full run after both changes: 23 games, 0 failures. Anodyne crawl: 1283 rooms, 0 crashes, 0 blank
  (was: every map black after its first save point); 3 rooms (FIELDS 7,3, GO, REDSEA) keep one
  caught TypeError that Flash has too (Door.destroy destroys its preview sprite without removing it
  from its group; the next update reads its null velocity).
  Azahar fps: collisionsdemo 28 -> 37, savedemo 28 -> 54; the others as before. fearless shows 11.7
  only because its 60-frame window holds the 3.9 s level load (59.8 before it).
* Zero AS2C_TODO in every Flixel game (2026-11-20, night; was anodyne 129, snailiad 114, levelup 61,
  kingdomgen 3, canabalt / fearless / blockscometh 1), each gap closed as Flash does it, no game rule:
  - only what the compiler links (as2c.py keep_linked, port.py --roots = the [SWF] class and its
    [Frame] factoryClass): mxmlc puts only the classes the document classes reach into the SWF, so the
    unused photonstorm plugins, Flex parts and online APIs are left out (listed in gen_report.txt,
    "classes not linked"); a file that does not parse counts only when a linked class names it.
  - names.py: a local, parameter or member comes before a package name (Anodyne's `data.push` beside
    its package `data` lost its `data.`).
  - AVM2 scope of a static method: the class object, not an instance (`length` = constructor
    parameters; Canabalt's FlxArray.getRandom).
  - E4X: `x..*`, `x..@a`, a child name inside a filter (LevelUp's npc_list.(ID == n)), XML == number
    compares the text.
  - class objects and prototypes are dynamic objects (as3rt.c class_extra, as3_builtin_class):
    Haxe's Boot (Math.NaN = ..., Array.prototype.copy = function...), String.prototype.charCodeAt as a
    value; Object's own methods on a plain object (setPropertyIsEnumerable...).
  - FFDec's §§push / §§pop (operand stack across statements), §§newclass, file-level code after the
    package (the script initialiser: the class's static code), `global`.
  - `namespace ns = "uri"` as a value (Flex's mx_internal), `x as c` with a Class value,
    Vector.<T>(array), getQualifiedSuperclassName, the implicit super() through the same rules as a
    written one (an Array subclass has no Array_ctor).
  - a class no source defines (Kingdom's MochiWrapper, kept out of its repository): ReferenceError
    #1065 when reached, as Flash Player; listed in gen_report.txt ("names no source defines").
  - lib: JSON, QName, flash.filesystem (File / FileStream in the data folder, FileMode), AIR
    NativeProcess (isSupported false, start throws #3219), ExtensionContext (no ANE: null),
    StageOrientationEvent, TransformGestureEvent, NativeProcessExitEvent, AudioPlaybackMode, Event /
    IOErrorEvent AIR constants, Video, Matrix3D, Vector3D, PerspectiveProjection, Utils3D, BlendMode,
    Font, FontStyle, FontType, the FTE text classes (TextBlock / TextLine measured with TextField),
    Accessibility, ContextMenu (+ Item, BuiltInItems, Event), XMLNode, DisplayObject.blendShader,
    Transform.matrix3D / perspectiveProjection, InteractiveObject.contextMenu, TextField.insertXMLText.
  - Found by the full run after it: `x is Object` (every value but null / undefined),
    getDefinitionByName("mx.core::FlexVersion") (a full name, `::` or `.`), the XMLList methods on an
    untyped list (child, children, elements, descendants, text, length, toXMLString: Snailiad's
    SaveData), stdout flushed before an uncaught error aborts.
  - Test: T_LangGaps (as2c 100 runs pass). Full run: 23 games ok (check, gc stress, build, Azahar);
    anodyne, blockscometh, canabalt, fearless, kingdomgen, levelup, snailiad: no as3: warning in 900
    frames of their play scripts.
* State at the pause (2026-11-20, night, before a compact): everything above done and verified;
  nothing committed (flixel-3ds is not a git repo). Open: pathfinding / splitscreen speed (see Next),
  canabalt / levelup / kingdomgen game logic speed; the Starling games (hungryhero, lava-river,
  dynamic-lighting) are not Flixel games and keep their TODOs (starling-3ds is not touched).
  Debug aids: AS3_TRACE_THROWS=2 with `port.py debug` prints the stack of every throw.
* Anodyne room pictures checked (2026-11-20, late): new tests in anodyne-3ds/tests:
  crawl_translated_3ds.py (the translated crawl in Azahar: crashes, bad memory accesses, speed per
  room, each room's top screen) and crawl_compare.py (native against translated, every room, no
  moves, action key now and then; Anodyne: native frames = 2 x Flash frames, FlxGame 60 updates on
  30 Flash frames). LESSON: "0 crashes" hid two drawing bugs that only pictures showed:
  - flash/gpu.c Gpu_copyPixels: a one-colour source became a FILL (which replaces) even with
    mergeAlpha. FlxTilemapBuffer.draw copies an empty layer (all transparent) with mergeAlpha: the
    fill wiped the room drawn before it (STREET caves, many rooms in every map; PC and 3DS). Now a
    transparent merged source draws nothing, a translucent one is drawn as an image.
  - platform/3ds/gpu.c OVERLAY (2 * s * d) ignored the source alpha: Anodyne's HOTEL, CROWD,
    APARTMENT, BEDROOM, CIRCUS overlays are fully transparent images, whole maps black on the 3DS
    only (the PC reference uses Flash's exact formula). Overlay sources are now uploaded as
    s*a + (1-a)/2 (overlay_px), which gives a * 2sd + (1 - a) * d. BEACH (partly transparent
    hardlight) was too dark for the same reason.
  - as2c `+` with a String operand: AVM2's add concatenates only when an operand IS a string at
    run time; null String + number adds numbers (null -> 0). Flixel's arrayToCSV (`var csv:String;
    csv += index`) gave "null41": the first tile of every Anodyne room was empty, a 16x16 square in
    the top left corner (seen by the user). emit.py cat_parts: as3_str_or_empty() on a String
    operand whose other operand is a number. Test: T_LangGaps.
  - Flixel's FlxPath.drawDebug (Pathfinding demo: the path lines were missing): a vector Sprite drawn
    into a camera buffer that is a GPU surface wrote its pixels straight into the CPU copy, which is
    never shown. lib DisplayObject.drawContent now goes through a layer bitmap when
    NativePicture.recorded(target) (flash.h); layersBegin moved to the start of the frame (the
    stage drawn later must not reuse the layers the game's own draws took).
  - Same family, found by reading the GPU path (fixed although no game uses them yet): Gpu_draw
    ignored clipRect and colour offsets (now drawn into a layer bitmap on the CPU first and recorded
    as one copy), copyPixels without mergeAlpha was drawn over instead of replacing
    (GPUBLEND_REPLACE), and only normal/multiply/screen/add/overlay existed: the CPU blend now has
    lighten, darken, difference, subtract, invert, alpha, erase (layer = normal); the GPU records
    every mode; the 3DS does lighten (MAX), darken (MIN + white-under texels), subtract, invert
    (alpha-white texels), alpha, erase and replace exactly; difference =
    d - s stays an approximation there (needs the picture below in a shader). hardlight is exact in two
    draws (what darkens, what lightens), overlay is hardlight with the two pictures exchanged, over a copy
    of the picture below (platform/3ds/gpu.c, overlay_now; turned ones and strips stay 2 * s * d). getPixel32 of an alpha 0
    pixel is 0 (Flash keeps pixels premultiplied). Test: T_BlendModes.
  - Same family in as2c (null Strings): `null == 0` was true (null is only == undefined): now
    as3_str_eq_num; `<` `>` on Strings used strcmp, which crashed on null: as3_str_compare (numbers
    when one is not a string); `s.length` and String methods of a null String gave "" instead of
    TypeError #1009 (translated mode). The test suite now runs with `as2c --null-checks`, so the
    #1009 checks (AS3_NN, AS3_SELF), which only translated mode emits, are tested too. T_LangGaps.
  - Found by compare_pictures.py gpu: a ColorMatrixFilter on a GPU surface (KingdomGen's weather:
    applyFilter on FlxG.camera.buffer, a surface in translated mode) was dropped
    (Gpu_colorMatrix took views only, Gpu_screenFilter then said "done"): now surfaces too, on the
    PC players and the 3DS (color_matrix_into on any render target, copyT as large as the surface).
    The CPU draw ignored smoothing on rotated and clipped draws (nearest): bilinear now
    (sample_bilinear). FlxBloom: GPU and CPU still differ ~2 % at square edges (the glow's
    down/up-scale samples half a pixel apart): left as it is.
  - No mouse pointer (AGENTS.md rule 4): translated games drew Flixel's cursor (FlxG.mouse.show)
    where the stylus last touched (and at 0,0 before). A touch screen has no pointer between
    touches: DisplayObject.pointerX/Y start off the stage and go back there after mouseUp/click
    (flash_port.c FLASH_POINTER_AWAY). Generic, not Flixel-specific.
  - The PC runner seeds Math.random with 1 like the 3DS under a test script (host_main.c), so PC
    and Azahar pictures of one script show the same game.
  - Dynamic Lighting is a Starling extension (Stage3D/AGAL): its translated build draws nothing;
    like the other Starling games it is outside the Flixel work.
  - Found by compare_pictures.py azahar (PC vs Azahar, same script):
    - Number.MIN_VALUE is a denormal; the 3DS FPU flushes it to 0: Flixel's FlxCamera.fade
      (_fxFadeAlpha = MIN_VALUE, waits for > 0) never ran, Mode stayed on its menu. as3.h
      AS3_NUMBER_MIN_VALUE = DBL_MIN on ARM (the native C Flixel already had this ADAPTATION).
    - Call arguments were ordered only around ++/assignments: calls are effects too
      (new FlxSprite(FlxG.random()*40, FlxG.random()*30): MSVC and GCC evaluate the two calls in
      different orders, FlxCollisions' blocks differed). call_args now puts every argument up to
      the last effectful one into temporaries, in a comma expression around the call
      (with_seq / seq_stack; not self.pre, so calls in conditions stay in place). T_ArgOrder.
    - Script commands read indexes: {FlxG.state.members.0.members.5.x} (flash_port.c path_value).
* State at the pause (2026-11-20, late night, before a compact): as2c tests 102/102. NOT DONE YET:
  1. regenerate + check + build + deploy all 23 games with the newest as2c/runtime (MIN_VALUE,
     argument order, pointer off stage) and rerun `compare_pictures.py gpu|azahar` and Anodyne's
     tests/crawl_translated_3ds.py; the last full run (all ok, crawl 1253 rooms clean) was before
     those three changes.
  2. Binary operands / string parts with effects (f() + g(), "a" + f() + g()) are still evaluated
     in C's order: the temporary in x_Binary is SWITCHED OFF (emit.py) because it broke string
     chains (garbage text) and T_Date/T_DictKeys/T_Globals; find why (likely the temporary's type
     or the memo entry for n.a) before switching it on.
  3. FlxBloom GPU/CPU 2 % (glow half a pixel apart), KingdomGen water reflection on the 3DS lighter.
  - tools/pictures/compare_pictures.py (engine): gpu (GPU path vs --cpu 1), native (translated vs the native
    port's pictures, side by side) and azahar (PC top screen vs Azahar at a frozen frame) for every
    translated game.
  After both: 25 maps, 1253 rooms in Azahar, 0 crashes, 0 bad accesses, 0 as3: warnings; PC and
  Azahar pictures of the same script agree. Remaining native/translated differences are the crawl
  (doors stepped on, dialogue timing, deaths in SUBURB/TRAIN) or the native port (DRAWER: native
  light ~40 px above the player; translated follows Light.as).
* as2c rules that name Flixel classes (C_CLASS, VT_SLOTS, READ_HOOKS, EXT_INIT_CLASSES,
  is_document_game) act only in the native mode (the hand-written C Flixel); translated mode has none.
* Next (speed): pathfinding / splitscreen 28 fps with nothing uploaded: game 12-14 ms of which 6-8 ms
  is CPU fill/copy (a bitmap drawn on the CPU every frame that did not become a GPU surface) plus
  5.5 ms GPU render: find that bitmap. canabalt, levelup, kingdomgen: game logic 26-56 ms.

### KingdomGen: speed, water, day text (2026-11-21)

* Measured first (Azahar, tests/ride_long.txt: ride to the village and back, 6000 frames): 7-16 fps,
  game 47-105 ms, upload 200-320 KB/frame. The game folder's own engine copy (2026-11-19) gave 4 fps on
  the same ride: not a regression, the work was never on the GPU. FLASH_CPU_CALLS=1 (PC, flash.c
  cpu_call) prints every drawing call the GPU did not take during the game's frame: PlayState.darkness
  (288x160: fillRect, one stamp per torch, calcFrame copy, drawn with multiply) was all CPU plus an
  upload every frame.
* flash/gpu.c shown(): automatic GPU surfaces also for bitmaps drawn into a camera buffer or another
  surface (before: only the stage picture, which translated programs never draw sprites into). There
  the rule is stricter: new pixels twice in a row made ONLY by recordable calls (BitmapData.recGen: fill,
  copy, draw; not colorTransform, setPixel, noise, shape, text), at least AUTO_MIN_PIXELS (16384), and
  no blend that needs another texel form. Every CPU pixel write goes through BITMAP_WRITTEN (flash.h):
  an automatic surface written on the CPU during a frame goes back to the CPU (Gpu_cpuWrote,
  back_to_cpu), and so does one the platform could not make (gpuLost: no slot, no VRAM).
  Without the size limit Kingdom's 32x32 sprite frames and the 288x36 day text took all 8 surface
  slots (platform/3ds/gpu.c MAX_SURFACES); the 3DS then showed their first picture for ever (day text
  "I" opaque white).
* GPU list in collector memory (as3_realloc): Water's Utils.gradientOverlay makes a new small bitmap
  every draw; the list still pointed at it after the collector freed it (ASan, --gc-stress 3000: crash
  in the PC's reference player; on the 3DS a collection later in the same frame). Cleared each frame.
* platform/3ds/gpu.c begin(): citro3d's GX queue holds 32 commands per frame, each target switch is one
  (the darkness surface between the torches' draws): libctru stopped the program (svcBreak in
  gxCmdQueueAdd, "PANIC" in Azahar's log) at frame ~330. After SPLIT_BUDGET (16) switches the GPU frame
  is ended and begun again (nothing linked to a screen is drawn yet). runtime.log: "queue restarts".
* After: 18-23 fps over 3060 frames (village), upload 13-80 KB/frame, no crash. Left: shape 11.5 ms
  (Sky and Haze redraw a full-screen gradient every second frame on the CPU), colour 5 ms, game logic,
  the collector (350 ms every ~150 frames, 290 000 blocks).
* Second pass, from the hand port's CODE (kingdom-3ds/platform/3ds/gpu.c, flash/gpu.c, 38 fps, game
  11 ms, upload 4 KB in its last runtime.log):
  - Ripple: the hand port applies Water's captured DisplacementMapFilter as strips in Gpu_drawSprite,
    which only its C Flixel calls. A translated Flixel copies Water.pixels into framePixels and that into
    the camera buffer: Gpu_skipDisplacement skipped the CPU filter and nothing applied it on the GPU, the
    translated water had NO ripple. flash/gpu.c ripple_strips: a copy or draw of a surface with a
    captured filter becomes those strips (GPU vs CPU 0.52 % -> 0.22 %). The strips of the last frame are
    reused while the map has not changed (stripCache): 4.5 -> ~1 ms recording.
  - Gradients: the translated Utils.gradientOverlay goes through the library's Graphics
    (flash/raster.c GraphicsRaster_fillPolygon), which computed the ratio per pixel with a division;
    the hand port's drawShape knew "same index at both ends = one colour for the row". raster.c
    gradient_span has that now: shape 11.5 -> 2.7 ms.
  - Narrow textures (hand port rows_uniform): a bitmap whose every row is one colour (Sky, Haze) is
    uploaded as an 8 px column and stretched (platform/3ds/gpu.c).
  - Surfaces composed when read (hand port compose_surface): platform/3ds/gpu.c play() lazy_flush keeps
    the order that matters (a reader plays its source's earlier commands, a writer first plays the
    waiting readers of its target, a command reading the scene plays at once). 17 target switches a frame;
    the GX queue budget (SPLIT_BUDGET 24, only inside Gpu3ds_render, SPLIT_LEFT 20 for presenting) no
    longer restarts. runtime.log: "target switches".
  - Result (Azahar, ride_long): 20-26 fps, game 23 ms (fill 1.1, copy 3.8, colour 5.0, shape 2.7,
    noise 0.6, the rest logic), gpu play 15 ms of which ~8 ms waiting for the vblank.
  - Still different from the hand port: it draws sprite frames straight from the sheet with a GPU tint
    (Gpu_drawSprite), a translated Flixel copies them into framePixels and colour-transforms them on the
    CPU (FlxSprite.calcFrame): the copy and colour above. A deferred colour transform (kept as a tint for
    GPU draws, applied before any CPU read: ~57 pixel access sites) is the next step; then the logic.
* Water: PC and Azahar agree at frames 480 and 1350 (3-7 %: ripple timing). Against the hand port the
  light streaks above the ground are Fog sprites (scrollFactor.y 1.2, camera scroll.y 32.5, random
  height 112-162): the original places them there too; the two runs differ only in their random numbers.

### Every game: screen wait, shapes, noise, collector (2026-11-21, night)

* The user's runtime.logs: "wait" 6-15 ms a frame in EVERY translated game. platform/flash/main_3ds.c
  began each GPU frame with C3D_FRAME_SYNCDRAW, which always waits for the NEXT vblank: a loop of
  18 ms took 33 (CollisionsDemo 11 ms game + 6 ms drawing: 28 fps). end_frame() now waits only when no
  vblank came since C3D_FrameBegin (the frame was faster than the screen); still at most 60 a second.
  Kingdom: wait 7-14 -> ~1 ms, 20-25 -> 25-31 fps.
* LevelUp "shape" 27 ms: a 320x240 drawRect (240 row fills) and a 172x69 bitmap fill (fill_color with two
  matrices per pixel) every frame. flash/raster.c rect_fill: one axis-aligned rectangle with an opaque
  colour is ONE fillRect, a bitmap fill that is only moved is read straight from the bitmap. A/B with
  the old path (LevelUp 600 frames, Kingdom 900 frames): every picture and the trace identical.
* BitmapData.noise: 8 software divisions a pixel on the ARM11 (190 ms for Kingdom's 288x160 noise at
  PlayState start). Park-Miller step without dividing ((p & M) + (p >> 31)), a mask for 0..255: the same
  numbers (checked over 2 million steps).
* Collector (as3/as3gc.c): the sweep gives the dead blocks to a list, as3_gc_safe_point frees them over
  ~32 frames (240 -> 40 ms); the radix sort skips the shared low address bits and uses 12-bit digits
  (2 passes on the 3DS, 96 -> 71 ms). Kingdom's pause every ~160 frames: 355 -> 131 ms.
* Kingdom's start: the first PlayState frame takes ~1.6 s on the 3DS (title stays on screen), then the
  scene is complete from the next frame on (Azahar frames 34-50 = PC); the water has no reflection for
  the first 2 frames on both (the reflection is the previous frame).

### Long runs: games that closed or never started (2026-11-21, night)

The user played the games in Azahar: two closed by themselves. The short test scripts never went past
a minute or past the menus. tools/azahar/soak_script.py writes a long script (the game's play script, then
mixed input to frame 6000, the game's own way to start: STARTS); runs on the PC and in Azahar.
* Robot Wants Kitty: OUT OF MEMORY on the 3DS with 75 MB free. Flixel's FlxTilemap.arrayToCSV builds a
  level with `csv += ", " + index`: 65 000 ever longer copies, ~940 MB in ONE frame; the collector only
  ran between frames, then could not even get memory for itself. Fixed three ways:
  - as2c (emit.py owned_string): `s += ...` on a local String that only `=`, `+=` and `return` use is
    AS3_CAT_OWN (as3/as3.h): grown in place in a block of twice the size. Test T_StringBuild (also the
    case where the old string is kept elsewhere: copied as before).
  - as3/as3gc.c: past 24 MB (and twice the live size) of new bytes a collection runs inside the
    allocation (the stack is scanned, as --gc-stress does); a 4 MB reserve is given up for the
    collection when malloc fails.
  PC peak 950 -> 110 MB.
* as2c: a function with a return type whose code runs off the end returned whatever was in the
  register (C). AS3 returns undefined: emit.py end_return. The Blocks Cometh's blockCollidePlayer():*
  crashed FlxQuadTree on the first collision. Test T_ReturnEnd.
* The Blocks Cometh never left its title: it switches state at frame 12 of a transition SWF
  (Loader.loadBytes); the library's MovieClip had currentFrame 1 for ever. MovieClip now has the frame
  count of a loaded SWF (Loader.swfFrames reads the header, CWS inflated) and its playhead moves one
  frame per stage frame (Stage.enterFrame -> MovieClip.advanceAll), stopping at the last frame (frame
  scripts do not run; looping restarted the game screen every 30 frames).
* Level Up! stopped on a black screen after READY!: its splash state reads the Kongregate API loaded
  from kongregate.com (undefined offline: TypeError, the listener stops). ADAPTATION in the library:
  Loader.load of the Kongregate API URL completes with KongregateOffline (a guest, nothing sent).
  String toLocaleUpperCase / toLocaleLowerCase added (as3rt.c).
* Snailiad drew no text at all: a decompiled SWF's fonts are files named "134_Fonts_normalFont_Snailplanes.ttf",
  the game asks for "Snailplanes". tools/port.py assets_translated also writes each font under the family
  name inside the TTF; flash/text.c falls back to the nearest size, then to the system font, instead of
  drawing nothing (Level Up!'s system_18). The assets step is not part of gen/check: all_games needs
  `gen assets check build deploy`.
* Fear Less! started without its tutorial (the user, then the original SWF in Ruffle in the browser pane:
  host uploads.ungrounded.net.localhost for its site lock). FFDec printed MenuBtn.Set as
  `frame = this.list = param1 ? 0 : 2`; the bytecode (abc_dump) is `frame = (list = param1) ? 0 : 2`.
  as2c emit.py ffdec_flag_ternary reads that shape (Boolean target inside, number target outside, two
  number literals) as the bytecode means it.
* Collector and the 3DS heap: "collect after as many new bytes as were live" let Fear Less! (42 MB live)
  go down to 1 MB free. as3_gc_free_kb (platform: free_memory_kb): collect between frames below 24 MB
  free, inside a frame below 8 MB.
* Member access by name (untyped code; Flixel 1's FlxLayer reads exists/active/visible and calls
  update/render by name for every object every frame): as3rt.c remembers find_field/find_method results
  (FindCache, keyed by the name's text), and as2c gives every dyn_get_in / dyn_callv_in of a function a
  `static As3DynSite` (dyn_get_site / dyn_callv_site: the same class again goes straight to the field or
  method). Robot Wants Kitty's game frame on the PC: 10.7 -> 6.8 % of the run before the site caches.
  PC profile of the game frame only: FLASH_PROFILE_UNDER=Stage_enterFrame (platform/host/sampler.c,
  --profile 1), and FLASH_PROFILE_CALLERS=<function>.
* Titles that ask for Space: tools/port.py maps START to Space and Enter when the game's map leaves
  START free (The Blocks Cometh had Space on SELECT only).
* Goal set by the user (2026-11-21): no game below 30 fps in any situation. Azahar long-run table,
  round 1 (scratchpad soak_az_round1.txt; before the items below): LevelUp min 3 / avg 28, Fearless 12/57
  (load), RWK 15/32, Kingdom 17/26, FlxTeroids 21/55 (end), Mode 21/48 (start), Canabalt 21/28,
  Anodyne 23/41 (start), Snailiad 27/56, SplitScreen 38/43; the other 13 games 30+ min.
  Fixed after round 1, NOT measured on Azahar yet:
  - flash/gpu.c shown(): once a frame (a bitmap shown twice in a frame reset its count): LevelUp's two
    Flixel 1 320x240 buffers now become GPU surfaces (were 12 ms copy + 300 KB upload a frame).
  - Gpu_wantCollect: no GPU surface / no VRAM -> forced collection at the next safe point (main_3ds.c,
    at most every 2 s); "no GPU surface could be made" no longer demotes for good. FlxTeroids filled VRAM
    with dead 640x480 camera surfaces after restarts (60 -> 21 fps).
  - Deferred colour transform (flash.h ctPending/ctMul, BITMAP_SETTLE; gpu.c defer_tint, Gpu_settleTint):
    BitmapData.colorTransform of a whole CPU bitmap, multipliers 0..1, while recording -> a tint on its GPU
    draws; any CPU use applies it first (and takes it out of this frame's commands); a full CPU copy over
    it drops it (Flixel calcFrame). Snailiad's fading story pictures cost 18 ms a frame. as2c tests pass.
    compare_pictures gpu found a double tint: Gpu_settleTint ran only while recording, but the stage
    tree (gpu_stage) and the PC reference player (play_one -> CPU copyPixels/draw) settle bitmaps after
    recording, with this frame's tinted commands still in the list (Snailiad's Newgrounds splash 22.9 %,
    Anodyne 5.4 %, Mode 3.7 %, FlxInvaders 1.8 %). Now it runs whenever ctFrame == frameNo: all 0 %.
    FLASH_NO_CT_DEFER=1 turns the deferral off, to compare. FlxBloom 1.8 % and KingdomGen 0.2 % are the
    same without it (older).
  - tools/azahar/soak_script.py: the pattern loop reused the name `start` (the game's start events): every
    script failed with IndexError; fixed.
  Azahar round 2 (scratchpad soak_az_round2.txt), min/avg: LevelUp 3/29, Fearless 12/57 (load),
  RWK 15/33, KingdomGen 17/32, Mode 21/48, Canabalt 23/31, Anodyne 23/43 (first second: one 829 ms
  load frame), CollisionsDemo 29.5/53; FlxTeroids 33 (was 21), Snailiad 42 (was 27); the rest 33+.
  Made after round 2, PC-checked only (pictures identical), NOT built for / measured on Azahar except
  Canabalt's deploy:
  - gpu.c copy_record: copies wholly outside the target are dropped (OFF_TARGET_MARGIN 64 px sideways
    for stereo). Canabalt PC: 797 -> 412 commands a frame, pictures identical.
  - gpu.c shown(): AUTO_MIN_PIXELS for stage pictures too; lost() a third time -> CPU for good;
    main_3ds.c forced collection backs off (2 s doubling to 60 s). Level Up!: 70x70 icons held all
    surface slots, its 320x240 buffers uploaded 300 KB a frame, a 210 ms collection every 2 s.
  - raster.c rect_fill: axis-aligned SCALED and colour-transformed bitmap fills (Level Up!'s splash
    wipe, 280 ms a frame "shape" on the 3DS). LevelUp 60 PC pictures identical.
  - host_main.c prints "gpu commands a frame: avg, max".
  Round 3 (2026-11-21 evening), the user's own Azahar sessions (runtime.log of each game, Azahar's
  log): Snailiad OUT OF MEMORY in play, four silent exits, flicker, slow everywhere. Made since:
  - as3gc.c small-block POOL: blocks up to 4 KB in 64 KB chunks of one size class, chunks from 1 MB
    superblocks (one chunk per malloc fragmented the heap: Canabalt OUT OF MEMORY with 34 MB free).
    A word -> its block without sorting (chunk table + slot arithmetic), dead slots straight back to
    free lists, empty superblocks back to the system. Off under AS3_GC_CHECK / ASan / AS3_GC_NO_POOL.
    Collections on Azahar: RWK 233 -> ~110 ms, Kingdom 135 -> 56, Fearless/LevelUp menus ~30.
  - AS3_GC_ANYS: an Array's items are followed by tag (numbers skipped): Level Up! keeps 11 MB of them.
  - Embedded images: kept decoded when small and asked again (RWK: an image read per new Alien), large
    ones decoded straight into the BitmapData; .argb run-length coded by port.py (bit 31 of the width):
    Fear Less! romfs 47 -> 21 MB, its 4 s level-start frame was reading 20 MB raw.
  - Strings: the length and "all ASCII" of the last 8 long strings are kept (as3rt.c str_info), so a
    position is a byte offset: Anodyne parsed its 365 KB save with charAt/indexOf quadratically and
    stood still for minutes after frame 1 (found with tools/azahar/azahar_profile.py).
  - ByteArray members by name (length, position, bytesAvailable, endian, b[i]) for untyped code
    (Snailiad's save: "no such member (read): ByteArray.length").
  - GPU surfaces: promoted only while two slots are free (Gpu_surfaceRoom), 16 slots instead of 8:
    a surface that could not be made showed its CPU pixels a frame old, then was promoted again: flicker.
  - The drawing profile (FLASH_PROF) reads the system tick only every 6th frame (2 SVCs per call).
  - getTimer() on the 3DS without the fixed clock: svcGetSystemTick (clock() does not advance there).
  - Scripts: "realtime 1" in autotest.txt runs the game on the real clock (as a person plays);
    tools/azahar/soak_script.py fixed (every script failed: a loop variable shadowed the start events).
  - tools/azahar/azahar_profile.py: samples the game in Azahar through its GDB server (pc + return address,
    named from the ELF), or --catch: waits for abort/exit/crash and prints the stack's return
    addresses. tools/azahar/azahar_shot.ps1 -GdbStub.
  - as2c tests: T_LongString, T_ByteArrayDynamic, T_ArrayRefs, T_BlockSizes; the 3DS run now has the
    collector on (every 1000 allocations): 57/57 on Azahar, 114/114 on the PC (with and without ASan).
  Sound (the user: "Anodyne has no sound; Mode plays an effect once, then never; other games' effects
  stop after a while"):
  - tools/as2c/lib/flash/media/SoundChannel.as poll: a sound that ended now gives its voice back
    (SoundBackend.stop). Before, the voice stayed busy: after 24 sounds nothing played.
  - platform/host/media.c models the 3DS: 24 voices, lengths from the .pcm files, sounds end on the
    game clock; "SOUND: no free voice: N of 24 voices kept after their sound ended" and port.py check
    fails on it. Mode, 3000 frames: 19 of 24 kept without the fix, none with it. The PC run prints
    "sounds played: N".
  - Embeds above the sources ([Embed(source="../../sfx/x.mp3")]): as2c names them "_up/../x" and
    port.py assets packs them (from the names in the generated code). Anodyne had 1 of 147 sounds packed.
  - platform/3ds/media.c MAX_SOUNDS 48 -> 512 (distinct sound files; Anodyne has 147).
  Fear Less! after the tutorial only the fallback skulls came (the user). as2c emit.py x_Assign: an
  assignment used as a VALUE gives the value before the target's int/uint coercion (the SWF's bytecode:
  subtract, dup, convert_u, setlocal; the dup is compared). Gen.Determine's `0 >= (_loc7_ = _loc7_ - p)`
  on a uint wrapped to 4 billion: no obstacle was ever picked. Now foxes, mushrooms etc. come (PC
  pictures). Test T_AssignValue. as2c tests 116/116 (PC, with and without ASan).
  Later the same evening:
  - Canabalt leaked ~4.6 MB per 1000 frames (OUT OF MEMORY in a few minutes): Flixel 1's FlxButton
    adds stage.addEventListener(MOUSE_UP, onMouseUp) and never removes it; every finished PlayState
    stayed alive with all its sprites. Weak references: as3gc.c AS3_GC_WEAK cells (cleared after mark),
    as3rt.c NativeWeak_* (a method closure's object held weakly), EventDispatcher useWeakReference is
    real now, and the Stage holds its METHOD listeners' objects weakly (ADAPTATION, function expressions
    stay strong). Canabalt: live memory flat at ~15.5 MB through 11000 frames (was 20 -> 34 MB by 4000).
    All 23 games' PC pictures identical. Test T_WeakListeners.
  - Diagnosis: as3_gc_referrers (what kinds of blocks point to a class's objects) and as3_gc_root_path
    (shortest chain from a global), on the PC run with FLASH_REFERRERS=<Class>. Leak scan (live KB at
    2000 vs 5000 frames): stable except small growth in FlxTeroids, Mode, Snailiad, FlxCollisions (open).
  - Vector content cache (DisplayObject.drawContent): a small Sprite/Shape keeps its rasterized content
    while Graphics.contentKey (a version + bitmap fill gens) and the matrix stay; colour multipliers are
    applied when drawn (a GPU tint). Invisible strokes (alpha 0) skipped. Level Up!'s splash wipe on
    Azahar: 12.5 -> 51 fps.
  - copyPixels: the very same whole copy again (same source serial + gen, same rect, target unchanged)
    is skipped: Flixel's calcFrame no longer makes the 3DS hash/upload every sprite every frame.
    Gpu_beginFrame clears only the command pointers. clock_us without a 64-bit division.
  - as3gc.c lazy sweep: a collection only marks; pool chunks are swept when a class runs out of free
    slots and 48 a frame at the safe point; all before the next mark. Live bytes counted in mark().
  - tools/azahar/azahar_profile.py: callers guessed from the stack when LR is a scratch register.
  Tests: as2c 118/118 PC (with and without ASan), 59/59 on the 3DS. Round 5 on Azahar: running.
  - GENERATED TESTS: tools/as2c/tests/gen_fuzz.py writes T_Fuzz<k> (int/uint/Number arithmetic, bit
    operations, comparisons, conversions, assignments used as values, op=, ++/--) and T_FuzzStr<k>
    (charAt, charCodeAt, indexOf, lastIndexOf, substring, substr, slice, split, long strings) with the
    expected output from a model of the ECMA rules in Python; --debug prints every variable after each
    statement. 24 + 12 files of 80 statements. They found, all fixed in as2c / as3rt:
      * & | ^ with a uint operand gave a uint (AVM2: always int): 13 > (-7 | x) was false;
      * C's unspecified operand order: `Number(v) / (x >> (v = 18))` read v after the assignment. The
        temporary for a when b has an effect (x_Binary) is on again for NUMBER operands (it was switched
        off for everything on 2026-11-20), the memo of the shared node restored afterwards (`v += e`
        assigned to the temporary);
      * an assignment used as a value between int and uint (the coerced value was used);
      * int % 0 gave 0 (NaN); -int and int * k in int64_t lost -0 (1 / -0 is -Infinity);
      * trace(-0) printed "-0"; exponents printed "1e-07" (Number.toString: "1e-7"): as3_num_str rewritten.
    FlxBlur / FlxCollisions PC pictures changed by these: their texts were cut before ("press space to t",
    "collis"), now whole. as2c tests: 83 + 12 files, 190 runs, all pass.
  Round 5 on Azahar (real clock, before the gen_fuzz fixes), min / avg fps: Canabalt 40 / 53 (was 23 / 31,
  gc 95 -> 27 ms, free min 1.2 -> 34.5 MB), KingdomGen 20.5 / 34 (intervals under 30: 18 -> 2), LevelUp
  12.4 / 44.7 (one 3.5 s frame at the level start; gc 161 -> 99 ms), RWK 25 / 41, Mode 23 / 47, Anodyne
  8.8 / 28.4 (27-28 of 30 in play, a 2.5 s load frame), Fearless 16.8 / 29.7 (load), CollisionsDemo
  25.6 / 54.6; the rest 29+ (30-target games read 29.x). Collections now 7-27 ms in most games.
  OPEN (2026-11-22, next session):
  - the user: texts look wrong on the 3DS (FlxBlur "press space to t" cut and off-centre: fixed by the
    gen_fuzz converter fixes on the PC, deployed in rebuild 11, NOT yet looked at in Azahar); suspected
    second cause: a 400x300 stage shown at 0.8 (CollisionsDemo) / 640x480 at 0.5 (FlxBlur) with nearest
    sampling drops pixel rows of the pixel font. Look at Azahar screenshots of both, top and bottom.
  - DONE 2026-11-22: TileMapDemo's ALT corner tiles. The ALT map itself was right (an independent Python
    autoTile matched every cell of the PC picture); the translated port showed the 400x300 stage at 0.8
    on the top screen, which drops rows and columns of 16 px tiles. The native port shows a 1:1 400x240
    window that keeps the player in view (game/port.c focus). Now the translated port does the same:
    FlashGame.focus (flash_port.h), taken by port.py from the native focus() or port.json
    "translated": {"focus": {"state", "object", "dy"}}; flash_port.c window_update / Flash_fit; the GPU
    player's Port_windowed. TileMapDemo, Pathfinding, ReplayDemo get it. Test: port.py check (translated)
    runs tests/scenarios/<name>.txt to its `# freeze N` and compares the top picture with the native
    port's approved tests/golden/<name>_top.png (at most 6% may differ; the old 0.8 picture: 32.5%).
  - 2026-11-22, four reports from another agent, checked:
    * copyPixels' alphaBitmapData was dropped by emit.py (TRUE): now BitmapData_copyPixelsMasked (flash.c,
      CPU) when the 4th argument is not a literal null. Test T_CopyMask.
    * String positions vs UTF-16 (TRUE): an emoji counted as one unit, every later position was one off.
      as3rt.c UNITS_OF / byte_of_half: a 4-byte character is two units; a cut in a pair gives the lone
      surrogate (WTF-8) and as3.h as3_surrogate_join joins a high + low again on +. Test T_Utf16.
    * Loader.isPicture took a 3-letter name with no extension ("abc") as a .png (TRUE: -1 == -1).
      Test T_LoaderNames.
    * "--roots drops dynamic classes": a `dynamic class` and a class named in a string literal stay
      (FALSE for those); a class reached only by a name made at run time ("Lev" + "el1") is left out,
      as mxmlc does. Now the report lists such lookups and port.json "translated": {"keep": [...]}
      adds roots. No game is affected today. Test: run_tests.py roots_check (tests/roots_case).
    * the new scenario check found a NATIVE port bug: pathfinding's game/PlayState.c loadMap passes
      StartingIndex 0, the original 1: its walls are drawn with the grey tile instead of the blue one
      (the legend says "Blue: Wall"); its approved goldens are of that wrong picture.
  - 2026-11-22, five more reports, all TRUE, fixed:
    * applyFilter -> filter.applyTo ran the bitmap / source / rect twice: a VIRTUAL method call made its
      argument list twice (args, then rargs for V_Root_m): every virtual call with effectful arguments.
      method_call now makes it once; emit.py in_order keeps AS3's order when a rewrite moves an argument.
    * a call's object was evaluated after its arguments (`next().copyPixels(src(), ...)`, masked or not):
      the object goes into a temporary first when both have effects. Test T_EvalOnce.
    * arguments.length counted left-out parameters: as3_argc (as3rt.h) is set by each call of a method
      whose name reads `arguments` (and by the thunks), read and reset on entry (arguments_lines).
    * U+0000 was lost: the parser knew only \n \t \r \0 (\uHHHH and \xHH stayed as text: "ç" was
      "u00E7"); now all AS3 escapes, a surrogate pair is one character. U+0000 is kept as C0 80 (cstr,
      as3_fromCharCode). Tests T_ArgsNul, T_Utf16 (escapes).
    * addEventListener(type, null) throws TypeError #2007 as Flash does. Test T_ArgsNul.
  - 2026-11-22, three more reports, all TRUE, fixed:
    * ByteArray.writeObject / readObject: AMF3 now (bytes.c): markers, U29 integers, string / object /
      traits reference tables (shared and cyclic objects), Array, anonymous Object, XML (a copy, read
      with Xml_parse), ByteArray, an object of a class as its public variables (read back as an Object,
      as Flash without registerClassAlias). Not: externalizable objects, Date (read as its time), the
      associative part of an Array. Test T_AmfVector (bytes checked against the AMF3 specification).
    * Vector: As3List.vector (1 Vector, 2 fixed): a read past the end and a write past the next index
      throw RangeError #1125, a fixed Vector's push / pop / shift / unshift / splice / length= #1126.
      The check is on the slow path only (List_getMiss). new Vector.<T>(n, fixed), `.fixed`. T_AmfVector.
    * Loader.loadBytes of a PNG gives a Bitmap: Loader.decodePng (AS3, the library: chunks, zlib through
      ByteArray.uncompress, the 5 row filters, depths 1-16, grey / RGB / palette+tRNS / grey+alpha /
      RGBA; not interlaced). JPEG / GIF: still an empty MovieClip. Test T_LoadPng (PIL's pixels).
  - 2026-11-22, three more reports, all TRUE, fixed (test T_SortSaveMask):
    * SharedObject.flush ignored a failed write: now Error #2130 (lib SharedObject.as). The tests' data
      folder holds a FOLDER as2c_flushfail.sol (run_tests.py data_dir); as2c --keep-lib SharedObject
      puts the class in the native-mode test build.
    * Array.sort: the settings were globals (a sort inside a compare function broke the outer one): kept
      and put back per sort (SortSaved); a compare result was cut to int (0.5 = equal): its sign now;
      RETURNINDEXEDARRAY returns the indices and leaves the Array; UNIQUESORT with equals leaves it
      (returns null, AS3: 0); CASEINSENSITIVE.
    * mask and scrollRect: DisplayObject.renderClipped (layers, the masked copyPixels); the mask object
      is not drawn itself. ADAPTATION: the clip of a rotated object is a bounding box; a mask's alpha is
      used as it is. Only ad / medal components of the games use them.
    Also: pathfinding's native port fixed (StartingIndex 1 as the original), goldens approved again,
    its translated port.json "like_native": true.
  - DONE 2026-11-22: `return` / `break` / `continue` out of a try or catch body left without running the
    finally block. emit.py leave_tries emits the finally block at each such jump (CtlTry on self.ctl); a
    catch body of a try with finally has its own As3Try, so an error thrown in it runs finally first.
    Test T_Finally (15 paths: return value taken before finally, return in finally wins, nested,
    labelled break/continue across two trys, switch break, throw in catch / in finally).
  - 2026-11-22, Snailiad translated: OUT OF MEMORY entering the game on the 3DS (the person playing saw
    a blue screen). Measured with the new diagnostics: the OOM line now gives free memory, the pool, and
    malloc's own view (arena, in use, free inside, untouched top) plus the return addresses on the stack
    (addr2line); crash.txt is written through the FS service (the old handler faulted in newlib's
    _close_r and wrote nothing); runtime.log shows the free linear memory and its lowest value;
    FLASH_BITMAPS=1 (PC) lists the live bitmaps by size; AS3_BIG_ALLOC=<bytes> (PC) prints big
    allocations with their call stacks. Engine changes, for every game:
    * Array / Vector items are 8 bytes (as3rt.h AnyBox: NaN-boxing, all zero bits = undefined), not 16:
      Snailiad's PC live memory 113 -> 90 MB. LIST_AT / LIST_PUT; the collector scans boxed items
      (AS3_GC_ANYS). Test T_ArrayBox (special numbers, every kind of value, a 20 000-item Array grown
      through collections).
    * a list's items grow in place when large (as3_gc_grow, realloc: no 2+1+0.5 MB holes behind each
      growing list); a new list of a known size gets exactly that room (a literal [x] took 4).
    * GC header: 8 bytes before every payload (size, flags); a large block has GcBig (finalizer, index,
      magic) before it; pool blocks keep their finalizer in a table (GC_FINAL). It was 24 bytes on the
      3DS for every block (~700 000 in Snailiad's game: ~16 MB). Pool size classes 8 bytes apart up to
      128.
    * an allocation that fails: the pool is swept at once, every empty chunk and superblock goes back
      (give_back_all), the decoded embedded images go (as3_gc_squeeze_hook, embedCacheOff), and the
      pool takes a lone 64 KB chunk when no 1 MB superblock fits.
    * linear heap 16 MB (was 32, 30 free): the heap is 102 MB. A 10 MB try left 2.5 MB of linear
      memory in Snailiad's menu: too little; back to 16.
    Converter: Number.MAX_VALUE was 1.79769313486231e+308; Math.E had no C definition, LN2 LN10 LOG2E
    LOG10E SQRT1_2 SQRT2 were missing; 010 was octal in C (AS3: ten), 08 did not compile, hex past 32
    bits became uint; Math.max() / min() with 0 or 1 argument did not compile; Math.round used
    floor(x + 0.5) (0.49999999999999994 -> 1); Math.pow(1, NaN) gave 1. Test T_NumConst.
    3DS test runner: the SharedObject folder was made before azahar() emptied the folder (T_SortSaveMask
    crashed on the 3DS only).
    STILL OPEN: Snailiad still runs out of memory on the 3DS, now in PlayState_setup -> MiniMap_ctor
    (the world map loads): ~82 MB live, ~93 MB of the 102 MB heap in use, 8-10 MB free only in holes
    under 128 KB. The game's own data is ~90 MB on the PC: 43 MB of bitmaps (tile sheet 3 MB plus its
    bounding-box copy 3 MB, 17 full-screen 400x240 sprites, 3 stage-size bitmaps), 248 000 tile
    Rectangles, 137 000 FlxAnim objects in the mini map (240 animations per cell). Also seen: Snailiad
    writes named members on an Array for its save ("no such member (write): Array.savex"): Array
    dynamic members are not kept, so its save is lost.
  - DONE 2026-11-22 (later): Snailiad runs on the 3DS (Azahar): no out of memory, the real game (Snail
    Town, dialogue) on both screens, ~18 MB free. PC live 85.8 -> 70 MB in play.
    * Bitmap pixels made when first used (flash.h BitmapData_lazyPixels / BITMAP_PIXELS, on for translated
      games only: a native game's code reads bd->pixels itself, lava-river's make_strip). Flixel's _bbb
      bounds bitmap of every FlxSprite / FlxText and FlxConsole's 800x480 one are never touched: 10 MB.
      A bitmap of one colour stays without pixels through a whole fillRect, a whole colorTransform and a
      copyPixels from another one-colour bitmap (lazy_whole / lazy_recolour; it is `solid`, which the GPU
      already draws as a fill): Flixel's createGraphic boxes, fades and flashes, 7 MB more. getPixel of
      one reads its colour. BitmapData.fromEmbed takes the decoded image's pixels instead of copying.
      FLASH_NO_LAZY=1 (PC) turns it off to compare: Snailiad's pictures are the same except a fade, by at
      most 1 step per channel (the fade colour is computed like the CPU colorTransform, not the GPU tint).
    * as3_num_str: a whole number is printed directly (no shortest-digits search), 0..1023 are shared
      strings (MiniMap's 137 000 animation names).
    * THE REASON THE GAME NEVER STARTED (it showed the control help over black, the snail fell out of the
      world): E4X. saveData.xml.vars is an XMLList; `vars.savex = start` was a member write on an Array
      (lost), so the player started at 0, 0. Now: list.name reads the children of that name of every
      element (XmlList_child), list.name = v sets it in the list's element (Xml_setChild(Xml_first())),
      XML methods called on an XMLList go to its element (appendChild, name, parent, childIndex...),
      Number(xml) / int(list) read the text (the pointer was taken for the number), and {expression}s in
      XML literals are put in (<savex>{param1}</savex> kept "{param1}"; Xml_value escapes text and quotes
      attribute values). Test T_E4xList.
    * FLASH_BITMAPS=1 (PC) also prints the pixels never used and the sizes held many times over.
    20 fps in play on the 3DS was the collector's trigger, not the game's allocation: below 24 MB free
    (LOW_FREE_KB) it collected after every 1 MB at the safe point, and Snailiad plays with ~18 MB free
    (73 KB a frame: a full 536 ms collection every ~14 frames). Now, with little free memory, it collects
    once the new bytes are half of what is free (as3gc.c as3_gc_safe_point). Rectangle_alloc and
    Point_alloc are atomic (numbers only, not scanned). Azahar: ~58 fps between collections, one every
    ~190 frames, 433 ms (mark; 1 000 000 blocks, 64 MB live), 8 MB freed each.
    The 3 GB / 148 000 BitmapData in 2300 frames on the PC were the PC's reference player
    (flash/gpu.c play_one makes a bitmap for every image command; not on the 3DS):
    FLASH_NO_REFERENCE=1 measures without it (the game itself: 73 KB a frame, FlxQuadTree and FlxList).
    Then: a short list of a known size (at most 4 items: [x], new Array(3)) is one block with its items
    (as3rt.c list_new_with; as3gc.c scan reads a boxed pointer in a word-scanned block on the 64-bit PC;
    test T_ShortList): Snailiad's live blocks 759 000 -> 614 000 (PC). as3_class_named looks up a hash
    table (the walk of ~800 classes with strcmp was ~10 % of a play frame on the 3DS, Flash_input /
    the platform ask for FlxG, DisplayObject every frame). New diagnostics: FLASH_GC_BENCH=N (PC, N timed
    collections at the end, with a profile), "kept by the last collection, the most blocks" (allocstats).
    Azahar now: 58-59 fps, game 7.4 ms a frame; a collection every ~200 frames: 413 ms (was 433).
    THEN (2026-11-22, the user's choice): the INCREMENTAL collection, for every translated game (as3.h,
    as3gc.c): mark_begin (finish the last sweep, the address index, the roots) at a safe point; a part of
    the marking at each following safe point (incremental_step: the last collection's work / 80 + 16 K
    words); mark_end (globals, stack and as3_gc_rescan_at_end blocks again, the rest, the sweep as before).
    Dijkstra insertion barrier: while as3_gc_marking, a pointer stored into a block is shaded first
    (as3_gc_shade: AS3_WB / as3_wb_ptr / as3_wb_any). Where: emit.py wb() around every store into a
    field (`->`: objects, closure environments, field initialisers, interface setter thunks); as3rt.h
    LIST_PUT; as3rt.c Dict values/keys, dynamic field writes (field_write), XML attributes and parentNode,
    ByteArray.endian, list_sync; flash/text.c setTextFormat; flash/media.c completeSelf. The GPU's command
    list and flash.c's disposed list are written every frame without it: as3_gc_rescan_at_end scans them
    whole at the end. Blocks made during the marking are born marked and grey (what memcpy puts into them
    needs nothing). as3_gc_grow does not move a block while marking (the index). Native ports keep the
    collection in one piece (their own C has no barrier): as3_gc_incremental is set by platform/flash only.
    AS3_GC_VERIFY (tests' [incremental] run; PC env): after the incremental marking a full one with its own
    bit (GC_VMARK); a MARKED block pointing to an unmarked one is a missed store: reported by name, abort.
    (Blocks reached only through the stack are not counted: stale words on the conservative stack.) Checked
    that it finds them: with the barrier taken out of LIST_PUT or out of emit.py, T_GcMove's [incremental]
    run fails naming the holder. Tests: a third run per test ([incremental]: a step at every allocation,
    verified); T_GcMove moves existing objects between holders (Array, fields, Object, closure).
    PC env: FLASH_GC_FULL=1 (one piece), AS3_GC_VERIFY=1, AS3_GC_STRESS=N (a step every N allocations).
    The pause that remained before: 0.41 s every ~3.4 s in Snailiad.
    Tuned in Azahar (Snailiad, 67 MB live, ~45 KB allocated a frame, ~9 MB won per collection):
    * blocks made while marking are "fresh": marked, scanned at the next safe point or the end, not by a
      step inside a frame (Dict_sets filled its new keys array after making the values array: a stress step
      scanned it empty; blockscometh, AS3_GC_VERIFY);
    * blocks over 32 KB are scanned a slice at a time (SLICE_BYTES; a 2 MB world-map Array was a 50 ms step);
    * the GPU's "collect, video memory is short" (Gpu_wantCollect) calls as3_gc_request (begins one, or lets
      it go on) instead of as3_gc_collect (that finished the marking at once: 132 ms);
    * LOW_FREE_IN_FRAME_KB 3 MB when incremental (8 MB forced the end inside a frame every other time);
      the low-memory start at sinceLast >= free / 4;
    * PACED steps (as3_gc_safe_point): frames left = (free - LOW_FREE_IN_FRAME) / bytes a frame allocates
      (running average); step = the work left / those frames x 1.5, at least lastWork / 120 + 16 K words.
      (Fixed shares: either the end forced, 100-300 ms frames, or 18 ms steps, 35-45 fps while marking.)
    * Any has no stale bytes: an explicit pad_ field and Number first in the union (every initializer
      zeroes all 8 bytes), constructors clear the union: stale pointer bytes in a bool Any kept dead blocks
      and made AS3_GC_VERIFY report a false miss (blockscometh titleScreen.waitforload).
    Result (Azahar, Snailiad play, frames 2800-3900): longest pause 14 ms (begin 7, step 14, end 6-7),
    no forced end, 53-59 fps, worst frame 57 ms (was: a 413 ms freeze every ~3.4 s). Game frame 7.5-8.5 ms
    (the barrier costs no visible time). runtime.log prints each collection's begin/step/end and its end's
    parts. Native ports: unchanged (full collections). robotwantskitty's native check fails to compile
    (_particle defined twice in its own game/gen/gen.h + flixel_ext.h, files from 2026-11-19; not from this
    work, not touched: native ports are left alone). Azahar's time is its instruction count (the GDB profile
    hardly sees the collector: the JIT runs its loops fast), spread over ~9 M scanned words and 850 000
    blocks: no single hot spot. Fewer blocks barely helped. The fix is structural: marking spread over
    frames (incremental, with a write barrier on every pointer store into the heap: translated code,
    as3rt.c, flash/, platform/), or generations (also a barrier). Other costs seen in the profile: the
    AS3 library's DisplayObject matrices as Arrays (List_of from concatMatrix, ~7 % of a frame).
  - Mode leaks ~0.6 MB per 1000 frames (PC: 6.9 / 9.4 / 14.3 MB at 4000 / 8000 / 14000 frames): find it
    with FLASH_REFERRERS=<Class> on the PC (as3_gc_referrers / as3_gc_root_path).
  - Anodyne 27-28 fps in play and a 2.5 s load frame; LevelUp's 3.5 s level start; Fearless load frame:
    profile with tools/azahar/azahar_profile.py.
  - LevelUp collections still ~99 ms (mark of 31 MB live).
  (Embed_bitmapData reading the file on every call: done above, decoded images kept.) RWK GC: 233 ms every ~180 frames (80 KB allocated a frame).
  RWK/Canabalt/Kingdom game logic 11-17 ms a frame. Next: all_games check build deploy, compare_pictures
  gpu, Azahar round 3, then these. Old next list:
  Canabalt (2169 copy commands: 10.7 ms recording + 15.6 ms GPU play), RWK, Kingdom, load-time spikes.
* Dynamic Lighting translated draws nothing (a Starling game: Stage3D is not there); its native port
  is the one that works. Not changed.

### Snailiad out of memory in Mare Carelina: what it was and what changed (2026-11-22, night)

  Played on Azahar: the 3DS froze ~420 ms every second in Mare Carelina, then OUT OF MEMORY. Found with
  a RECORDED PLAY, not by playing again:
  - platform/flash/main_3ds.c: without autotest.txt every frame's clock, the buttons, the stylus and
    Math.random's seed go to sdmc:/3ds/<game>/play_record.txt (script format, platform/common/script.h:
    new `random N` and `<frame> clock MS` lines; the event table grows), the save files to *.sol.start.
    Renamed to autotest.txt (with the .sol back) it plays the same game on the 3DS; with --script on the
    PC. Snailiad's is snailiad-3ds/tests/recorded/mare_carelina_oom.txt (+ .sol, + the runtime.log).
    START + SELECT must now be held ~1 s to quit (a press of both closed Snailiad in play).
  - Diagnosis added: runtime.log `memory:` line every ~10 s (big blocks, dead waiting, pool superblocks,
    used/free chunks, free slots, small blocks, collector tables, reserve) and before OUT OF MEMORY; each
    collection that pauses 30 ms or more, with why it ended at once (as3_gc_cause); in -DAS3_ALLOC_STATS
    builds the large blocks there at OUT OF MEMORY by source line. PC: FLASH_BITMAP_PATH=WxH (what keeps a
    bitmap of that size), FLASH_ROOT_OF_DATA=bytes, FLASH_VIEW_TRACE (who makes a bitmap's pixels, with
    the call stack), AS3_BIG_ALLOC=bytes [AS3_BIG_ONLY=bytes] (stacks of large allocations). The root path
    now also follows boxed pointers (Array items on the PC), the engine's end-slot arrays and the stack,
    and names the field.
  - THE CAUSE: Snailiad saves when the snail touches a save point. The runtime's XML writer appended each
    child with `s = AS3_CAT(s, ...)` (everything so far copied again), and String.fromCharCode(a, b, ...)
    the same per code (Base64Encoder.drain: fromCharCode.apply(null, codes)): ~2200 strings of ~5 KB in
    one frame, 11 MB. as3rt.c StrBuf (one block that doubles) now builds XML output, XML escapes,
    fromCharCode, replace-all and XMLList output: 540 allocations of 4-8 KB in the recorded play -> 7. The
    save file written is byte for byte the same. Test T_StrBuild.
  - VIEWS (flash.h): a whole-bitmap copyPixels from a part of another bitmap (Flixel's calcFrame into
    _framePixels) into a bitmap without pixels copies nothing; copy on write (BITMAP_WRITTEN of the source
    first gives it its own block). Pooled objects never drawn (boss bullets, bubbles, explosions) held a
    frame bitmap each. PC: 70.9 -> 66.3 MB live at the end of the recorded play, pictures the same. A
    view drawn gets its pixels. Drawing it from the bitmap it looks at instead showed no tiles and no water
    on the 3DS (the PC pictures were right): removed. Test T_BitmapView.
  - The GPU stage picture gets no CPU pixels for a recorded fill or draw (800x480 made for nothing).
  - Pool: 16 KB chunks (were 64 KB: no 64 KB-aligned hole although 8 MB were free), a two-level chunk
    table on 32-bit, new chunks from the fullest superblock, free slots of sparse chunks used last (they
    empty and go back), sweep 192 chunks a frame. The collector's reserve is 16 pieces of 256 KB (one
    4 MB block could not be had again); when memory runs short during play the reserve goes back and the
    collection is paced to end within 6 frames (RUSH) instead of at once.
  - Result (Azahar, the recorded play to frame 2400): no OUT OF MEMORY (was at frame ~2220), the save
    point passes, the picture is the PC's. Still: pauses of 60-150 ms every few seconds in Mare Carelina
    (live 61-71 MB of the 99 MB heap, ~1 M small blocks), 27-48 fps there, and the save frame takes 3.6 s
    (zlib + MD5 + Base64 in translated code).
  Next for memory: the 8-byte header of every small block (~1 M of them: ~8 MB), FlxTilemap's 248 000
  Rectangles + their Array (17 MB), MiniMap's 240 animations per cell (8 MB).

### The root cause, and the three structural changes (2026-11-22, late night)

  Heap census (as3gc.c as3_gc_census; PC FLASH_CENSUS=1, the 3DS writes census.txt when an autotest
  freezes) at frame 2200 of the recorded play, 3DS: ~70 MB live of a 99 MB heap = pixels 22.7 MB, Array
  items 17.5 MB (FlxTilemap._rects 7.5), 248 000 tile Rectangles 11.6, 151 000 Array objects (MiniMap's
  `[i]` per animation) 7.1, 144 000 FlxAnim 5.6, headers/rounding ~5-10 (the census ran in a stats build:
  its header is 16 bytes, not 8). Not a leak: Flash's object model kept 1:1, too big for the 3DS. Plan
  agreed with the user: all three, in order.
  1. PACKED PIXELS (flash.h/flash.c, done, not yet on the 3DS): idle bitmaps (no change for 30 frames,
     longer after each needless unpack) with <= 256 colours keep a palette + a byte a pixel
     (BitmapData_packIdle once a frame; platform/flash main_3ds.c + host_main.c; FLASH_NO_PACK=1 off on the
     PC). Views of a packed bitmap look at the packed block (viewPacked); packing a bitmap with views moves
     them onto the packed block (viewList). A packed bitmap re-packs from its old block if unchanged
     (packedOld). GPU copies/draws of a packed source do not unpack; the 3DS texture upload unpacks only
     when the texture must be (re)uploaded. PC pictures of the recorded play: the same. First measure
     (before views could be packed): 5.8 MB packed into 1.5. Not measured yet after the views change.
     Remaining unpacked: GPU surfaces' CPU pixels, the 800x480 preloader picture (idle 0; later found: a hidden bitmap kept in a static, and
     its texture freed after 300 undrawn frames since 2026-11-23).
  2. RECTANGLE IN THE ITEM (as3rt.h ANYBOX_T_RECT_IN, done on the PC, test T_RectInArray passes):
     `a[i] = new Rectangle(...)` as a statement (emit.py x_Assign -> List_setNewRect) keeps small whole
     rectangles in the 8-byte item; LIST_AT/List_get make the object and put it back (same object after).
     Limit: tiles that get drawn are read, so they become objects again; measure how many stay packed.
     Needs: regenerate the games (port.py gen), check all games.
  3. HEADERLESS SMALL BLOCKS: not started (~5 MB: 615 000 blocks x 8 bytes; Open item 1).
  State of the checks: as2c tests 340/340 and the 23 games with verify + stress passed BEFORE 1 and 2.
  The last all_games check/build/deploy ran while 1 was being written: snailiad, splitscreen and
  tilemapdemo failed to BUILD (a locked .obj during a parallel build, and code mid-edit): re-run it.
  RESULT of 1 + 2 (2026-11-23): Snailiad regenerated (FlxTilemap.c uses List_setNewRect). PC, the
  recorded play to frame 2400 (FLASH_NO_REFERENCE=1 makes no pictures: measure with it, look without
  it): live 66.3 -> 49.0 MB; the tile Rectangles are gone from the census; 69 bitmaps packed (14.4 MB of
  pixels in 3.6 MB), 2361 views; the 12 pictures are the same as before. Azahar, the same play: no OUT
  OF MEMORY, frame 2400's picture is the PC's (tiles, water, GAME SAVED); census 49 MB taken (was ~70),
  53 MB live at the last collection (was 61-71), 26 MB free at the end; the tightest point was frame
  ~1600 (pool 52 MB, no free chunks, reserve given up). Pauses still 57-117 ms (~870 000 blocks to mark).
  as3rt.h needed `struct As3List;` before list_item_rect: GCC takes a struct first named in a parameter
  list for another type (MSVC does not).
  WHAT IS LEFT, by size (3DS census): Array items 17.5 MB (FlxTilemap _data and _rects: ~7.5 MB each,
  8 bytes per tile; ~1 M tiles in all layers), pixels + strings 16.3 MB, Array objects 5.9 MB (151 000,
  MiniMap), FlxAnim 4.5 MB (144 000), headers ~3 MB. So 3 (headers) is worth ~3 MB and is a change of the
  collector's core (mark/live/class/finalizer bits into per-chunk tables); Arrays of small integers kept
  as 2-4 bytes an item (FlxTilemap._data) would be worth ~4-6 MB.
  The user's own save is in the scratchpad (user_save_backup.sol); put it back after every replay.
  SMALL WHOLE NUMBERS (2026-11-23, done): as3rt.h As3List.compact: an empty Array given a whole number in
  -32767..32767 keeps int16 items (INT16_MIN = undefined); anything else, or splice/shift/unshift, turns it
  into AnyBox items once (list_widen). Test T_ShortArray. Snailiad, recorded play, PC, after a collection:
  live 49.0 -> 42.8 MB (Array items 17.4 -> 9.2 MB), pictures and trace.csv the same. FLASH_CENSUS now
  collects first (it counted the garbage since the last collection: two runs differed by 9 MB of old
  quadtrees). Literal -0 is now the Number -0 (emit.py: C's (-0) is the int 0; found by T_ShortArray).

### Kingdom: the hand port against the translated one (2026-11-23)

  Measured with the same input on Azahar (kingdom-3ds tests/long_autoplay.txt, its first 250 events, both
  formats in the scratchpad; 5000 frames, NO profiler): hand port 10.7 ms game update, 36.7 fps; translated
  14.4 ms, 39.1 fps (its GPU playback is cheaper). tools/azahar/azahar_profile.py stops the console ~100 times a
  second and the game's clock counts it: the frames inside the sampling window look 5-10 times slower in
  runtime.log (both ports); use the profile for shares only, the speed from a run without it. New option
  --data-dir (a hand port keeps its files in another folder than its .3dsx name).
  The hand port's marked changes (ADAPTATION / GPU adapter): quadtree + FlxList nodes reused; FlxText
  fades as a GPU tint (no re-render); sprite frames drawn straight from the sheet with a GPU tint (no CPU
  colorTransform); water reflection without the ripple and an approximate weather matrix (speed over
  exactness, by request); darkness / water marked as GPU surfaces by hand (ours finds them itself).
  Taken into the converter / runtime (all translated games):
  - lib/flash/display: bounds (width, height, getBounds) and globalToLocal / localToGlobal without Arrays
    (Flixel reads _soundTray.height and mouseX every frame); Graphics.bounds kept until the next change.
    Same arithmetic in the same order: Kingdom's 33 pictures and trace.csv the same.
  - As3DynSite.at: a plain Object's key place remembered per site, and dyn_set_in gets a site too (emit.py
    site_caches): Flixel's Input.update reads/writes {name, current, last} for every key every frame.
  Result: 14.4 -> 13.8 ms game update. Left (profile shares): CPU fillRect / gradient polygons (Haze, also
  in the hand port), event dispatch, allocation of the quadtree (no pooling: the collector's cost).
  Converter bug seen: a private method of a library class (DisplayObject.measure) was taken as overridden
  by a game method of that name (Flex UIComponent.measure): AS2C_TODO "missing argument". Fixed in
  model.py (root_owner / overridden_below: an ancestor's private member is not seen from a subclass).
  TESTS ADDED so these do not come back (user's request, 2026-11-23):
  - T_PrivateMethod (+ PrivBase, PrivChild): a private method / getter and a subclass member of its name.
  - T_NegZero: the literal -0 in every place (Number, *, Array, Object, default argument; int stays 0), and
    a division by a constant zero in parentheses (`1 / (-0.0)`: MSVC refused it; emit.py as3_div rule).
  - T_ShortArray: the int16 Array items (above).
  - run_tests.py "3ds compile": every engine and generated .c through devkitARM GCC, syntax only, in the
    default run (MSVC let as3rt.h's `struct As3List` in a parameter list pass, GCC refused it: every 3DS
    build failed while the PC tests passed). Checked: with that line removed it reports the error.
  353 of 353 test runs pass.

### Snailiad: dying looped, and no save could ever be continued (2026-11-23)

  The user died in Snailiad; the game came back at (0, 0), died, came back... (found by replaying the
  user's play_record.txt on the PC). Three general bugs, each with a test:
  - `new XML(x)` with an XML x was Xml_parse(String(x)); String() of an element without children is its
    text "", so Snailiad's `new XML(<vars/>)` lost its name, the save data's <vars>.savex was 0. Now
    as3rt.c Xml_new: a copy (T_XmlNew).
  - SharedObject wrote a ByteArray as an empty Object; Snailiad keeps its whole save in data.z, so the
    title never offered LOAD GAME. Now kept as hex ("b<length>:<hex>") (T_SharedObjectBytes).
  - parseInt(s, radix) dropped the radix (as3.h parseIntRadix; T_ParseInt). Found by the test above.
  Checked: the user's recording respawns at the save point; a save written by the fixed build is read
  back and the title shows LOAD GAME. Saves written before are empty of progress (they always were).
  Also: .claude/hooks/no_heredoc_backslash.py (project .claude/settings.json) blocks a Bash command
  whose here-document holds a backslash (AGENTS.md rule 9); tested on six commands and live.
  362 of 362 test runs pass. Not yet re-run: all_games (the XML / SharedObject / parseInt changes reach
  every translated game).
  Then OUT OF MEMORY at frame ~1800 of the user's next play (25 MB free, no 1.25 MB block): the player's
  1280x256 sheet was packed when idle and UNPACKED WHOLE for every animation frame copied from it
  (FlxSprite.calcFrame -> copyPixels -> pixelsNow), packed again, ... (AS3_BIG_ALLOC=1310720
  AS3_BIG_ONLY=1310720 now prints the stack of an allocation of that size, any size). flash.c copyPixels:
  from a packed source only the rectangle asked for is unpacked, into a bitmap of its own. 1.25 MB
  allocations in the play: 14 -> 1; the PC pictures the same as before the change; Azahar, the user's
  recording to frame 1831: no OUT OF MEMORY (pool 47 + big 32 MB there, 1.05 M small blocks: still tight).
  PALETTE IMAGES FROM THE CONVERTER (user's idea, 2026-11-23): tools/port.py writes a picture of <= 256
  colours as its colours + a byte a pixel (ARGB_PALETTE; ARGB_CHECKED marks files of this converter, older
  ones are made again); flash.c embed_packed loads it as a PACKED bitmap (flash.h) when packing is on (a
  translated game), so its 32-bit pixels are made only if the game writes into it or reads it whole;
  BitmapData.fromEmbed keeps it packed; platform/3ds/gpu.c uploads a packed bitmap's texture straight from
  its palette (rows_uniform_packed: one colour a row -> the 8 px narrow texture as before). Snailiad 167 of
  168 pictures (15.4 -> 3.9 MB), Kingdom 62/66 (4.5 -> 1.1), Anodyne 447/463 (27.2 -> 6.8). Test
  T_PaletteImage (pics/pal.png 5 colours, pics/many.png 400): its output is the same as with the plain
  32-bit files; run_tests.py now converts with the palette and runs with packing on (as a translated game).
  Snailiad: recorded play pictures and trace.csv the same; Azahar to frame 2401, no OUT OF MEMORY, big
  blocks 25-31 MB (were 31-39), 58 fps at the end. -DFLASH_NO_PALETTE_LOAD (diagnosis) loads them 32-bit.
  LINEAR (GPU) MEMORY: runtime.log's memory line now lists the live textures by size (Gpu3ds_textureReport).
  Snailiad has ~100 KB of linear memory left around frame 1200, palette loading on or off alike: the
  textures there are the 800x480 preloader picture (2 MB, kept all game), a 736x512 (2 MB) and the
  529-colour 256x2960 tile sheet (3 MB). WHY the 800x480 one stayed: the game keeps it in a static
  (Preloader.bg) and only sets visible = false, and a texture lived as long as its bitmap.
  DONE (platform/3ds/gpu.c, texList / sweep_idle): a texture not drawn for 300 game frames is freed; the
  bitmap keeps its pixels or palette image and is uploaded again when drawn. Snailiad on Azahar, the
  same recorded play: lowest linear memory 3.7 MB (was ~100 KB), 10 MB free at frame 2400, picture normal.
  OPEN (older, from packing): with packing on, the fading "GAME SAVED." text of frame 1600 is drawn opaque
  in the PC picture (FLASH_NO_PACK=1: faded): a packed view with a pending tint (ctPending); not looked
  at on the 3DS yet.

### Dead bitmaps in the pack list; the documents tidied (2026-11-23, evening)

  The first full all_games run since packing, palette images and the save fixes: 20 of 23 ok;
  SplitScreen, Kingdom and Anodyne crashed in the PC runner in flash.c pack_now (also without
  AS3_GC_VERIFY / AS3_GC_STRESS), and ran clean under the address sanitizer. Cause: the pool is swept
  lazily; after a collection a dead BitmapData stays in its unswept chunk with its finalizer (pack_forget)
  not run yet, while the dead large blocks it pointed to (its pixels) are given back over the next frames.
  BitmapData_packIdle walked packList (malloc memory) and read the freed pixels. Fix: as3gc.c
  as3_gc_doomed (dead, waiting for the sweep); packIdle skips such bitmaps. FLASH_PACK_CHECK=1 checks
  every listed bitmap and its pixels each frame (found it). Test: run_tests.py "pool", a second build
  without ASan (ASan has no pool) running C scenarios; @pack_dead fails with the fix taken out and
  passes with it. Other C lists of collector objects were looked at: gpu.c texList and flash.c viewList
  only write into a dead object whose memory is still there (harmless).
  Documents: PORTING_GUIDE mistakes in number order, 31-35 added, section 10 rewritten for the
  translated build; README (games, the two ways), AGENTS.md (rule 10, translated commands),
  tools/as2c/README.md (modes, tests, memory, library, limits) brought up to date; this file got the
  State and Open lists at the top.

### Sounds as DSP-ADPCM, at the console's best quality (2026-11-23, night)

  The user liked converting assets at build time (the palette images) and asked for more; the survey of
  the 23 games' romfs (Open 14-18) found sounds the largest: raw PCM16 mono 22050 Hz. Other 3DS projects
  either encode DSP-ADPCM ahead of time with a separate tool (Nintendo's own; homebrew: gc-dspadpcm-encode,
  MIT; VGAudio, C#) or decode Ogg / MP3 on the CPU (ctrmus...). ADPCM is decoded by the DSP: no CPU time.
  Done, for translated games (hand ports keep .pcm):
  - tools/dspadpcm: grok.c is gc-dspadpcm-encode (MIT, LICENSE kept; two marked changes: C11 initialiser,
    NaN coefficients of pure silence); dspenc.c writes the .dsp file (format at its top): per channel 16
    coefficients, the decoder state saved every 64 frames, the frames. tools/port.py builds it once
    (build/tools/dspenc.exe) and convert_audio_dsp encodes every sound in parallel.
  - Quality (the user: "as high as possible"): the DSP's own output rate 32728 Hz (played 1:1; a higher
    rate would only be resampled down on the console), ffmpeg's soxr resampler at 28 bits, stereo kept
    whenever the source's two channels differ; polyphase interpolation on the DSP.
  - platform/3ds/media.c rewritten: every voice has two wave buffer slots per channel, refilled as the
    DSP finishes them; each ADPCM buffer starts at a saved decoder state (ndspAdpcmData), so streaming
    chunks (2304 frames, ~1 s) and loops never depend on state kept by the DSP; a loop queues the sound
    again in the other slot (no gap); a stereo sound takes two NDSP channels started together (paused,
    queued, unpaused); in linear memory up to 256 KB of ADPCM (~16 s mono). ADAPTATION: Sound.play with a
    start time starts at the saved state before it (at most 27 ms early). .pcm files play as before.
  - platform/host/media.c: lengths from the .dsp header; a stereo sound counts as two of the 24 channels.
  - runtime.log (every ~10 s): "sound: N plays, N failed, N files missing; playing: name(adpcm stereo
    32728 Hz on <position>)" (Media3ds_report).
  - Test: tools/dspadpcm/test_dspenc.py (also the "dspadpcm" line of run_tests.py): sine, stereo, sweep,
    noise, full-scale square, silence, 5 samples encoded and decoded with the DSP's formula; SNR 76.6 /
    60.3 / 45.6 / 24.5 / 25.7 dB, silence exact; every saved decoder state equals the decoder's state.
  - Azahar: KingdomGen's ambience (one mono, two stereo streams) plays, positions advance with real time;
    Mode: 100 plays, 0 failed, its stereo music (283 053 samples) looped twice without stopping. NOT
    heard by a person yet, NOT checked on a real 3DS.

### Textures cut into power-of-two pieces (2026-11-23, night)

  The 3DS GPU wants power-of-two texture sides: an 800x480 picture took 1024x512. Over the 23 games'
  pictures 179 MB of textures held 107 MB of pixels. platform/3ds/gpu.c now cuts a side into pages of
  power-of-two sizes (axis_pieces: whole 1024 pages, then up to 4 pieces, the last rounded up, the
  smallest sum: 800 = 512 + 256 + 32, 736 = 512 + 128 + 64 + 32) when the texture is 64 KB or more and
  the cut saves an eighth or more; Tex.colX / rowY say where each page starts, quad_tex draws one quad
  per page a command touches (as it did for pictures over 1024). Computed over every picture: 178.9 ->
  112.3 MB (Anodyne 58.6 -> 32.3, Fearless 50.4 -> 34.5, Snailiad 28.4 -> 18.4), 311 pictures cut,
  ~6 pages each.
  - A bitmap drawn SMOOTHED once is never cut (BitmapData.gpuWhole): bilinear sampling at a cut would
    read its page's clamped edge, not the next page (a seam). Its cut texture is made again whole.
  - A texture replaced in the middle of a frame (another size, cut -> whole) is retired, not deleted:
    this frame's GPU commands may still read it; freed two game frames later (free_retired).
  - Past the bitmap's edge a draw reads the last page's own padding (transparent) and no further: a
    page filled to its edge would repeat its last pixels (clamped).
  Snailiad, the recorded play in Azahar: live textures at frame 1200 10.2 -> 8.3 MB, lowest free
  linear memory 3.7 -> 5.6 MB (the large live ones are the 256x2960 tile sheet, already nearly full,
  and small sprites); frame 2400's top and bottom screens are the same pixels as before the change.

### Frame pacing: a slow frame no longer waits for the next screen picture (2026-11-23, night)

  Snailiad's runtime.log, frame 1800: game 13.7 ms + drawing 2.1 + present 0.4, then "wait" 12.7 ms:
  29 fps. end_frame waited whenever no screen picture had begun since C3D_FrameBegin, which comes after
  the game's update: almost every frame waited for a picture after its drawing, a 17-30 ms frame took 33.
  From citro3d's renderqueue.c: the screen swap is asked for when the GPU queue finishes (onQueueFinish ->
  gfxScreenSwapBuffers) and the GSP shows it at the next picture; only until then would a new frame's
  transfer write into the picture on the screen. platform/flash/main_3ds.c end_frame now waits only while
  that swap is pending (gspIsPresentPending, top or bottom; at most two pictures). Still at most 60 a
  second, no tearing. Moving C3D_FrameBegin before the update instead was not possible: the collector's
  finalizers free GPU render targets during the update, which citro3d does not allow inside a frame.
  Snailiad, the recorded play in Azahar: frame 1800 29.4 -> 47.4 fps (wait 12.7 -> 0.0 ms); frames
  960-2400 average 44.0 -> 48.7 fps, intervals under 40 fps 10 -> 5 of 24; frame 2401's top screen the
  same pixels. NOT checked on a real 3DS (its vblank and GPU timing are the console's, not Azahar's).

### The full check after sounds, texture pieces and pacing; saves kept away from test runs (2026-11-23)

  as2c tests 367 of 367; all_games --mode translated check build deploy: 23 games, 0 failures;
  compare_pictures azahar (PC top screen against Azahar at frame 300): 0-3 % in most games, SplitScreen
  6.3 % and CollisionsDemo 5.5 % only at edges (their 400x300 stage is scaled smoothly on the 3DS: the
  same content), Anodyne 53.2 %: Azahar was 210 frames ahead because a save on the SD card skips the
  first-start screen; without it 0.0 %. That run had also rewritten the save. tools/port.py azahar now puts
  the game's saves (*.sol, *.sol.start) aside in build/azahar_saves_kept for the run and back afterwards
  (also after an error), so a test starts clean like the PC runner and never writes over a player's
  save; --keep-saves runs with them. Checked: Anodyne 0.0 % with its save on the card, the save the same
  bytes afterwards.

### Picture files deflated, and a faster inflate (2026-11-23, night)

  tools/port.py writes the translated games' pictures with ARGB_DEFLATE (0x10000000 in the width word;
  the width mask is 0x0FFFFFFF now): after the header and the palette, [u32 deflated bytes][u32 bytes]
  [raw deflate] of the index bytes (palette pictures) or of the run-length codes (the others). Files
  without it are read as before (hand ports, older files; is_current_argb makes them again).
  as3/bytes.c inflate was rewritten table-driven (a code of up to 10 bits is one look-up, a 32-bit bit
  buffer, output straight into a buffer of known size: as3_inflate_into); the first one read one bit per
  step of the code tree and grew its output a byte at a time. ByteArray.uncompress / inflate use it too.
  Tests: run_tests.py "pool" also runs @inflate (56 streams from Python's zlib: stored, fixed, dynamic,
  Huffman-only, RLE strategy, long codes, long distances, runs; a cut stream and a wrong length must
  fail) in the pool build and under ASan; checked that a planted distance error fails it (a missing
  fast-table entry does not: the canonical path decodes it, by design). T_ByteArray, T_LoadPng,
  T_PaletteImage, T_Embeds, T_Path pass with the deflated test pictures.
  Snailiad: picture files 4.8 MB -> 213 KB; its 54 PC pictures the same as before; Azahar, the recorded
  play: startup 464 -> 427 ms, frame 2401's top screen the same pixels, no missing or cut picture. The
  gain is on a real SD card (Azahar's is the PC's disk): not measured on a console.

### The code audit checked: what was true and what changed (2026-11-23, night)

  Another agent's audit (../flixel-3ds/audit/CODE_AUDIT_REPORT.md, MODULE_FINDINGS.md) was checked claim by
  claim; the verdict, finding by finding, is ../flixel-3ds/audit/AUDIT_VERDICT.md. Each true finding got a test that
  prints what Flash prints (cases/T_Audit*.as) before the fix. The ones that change translated games:
  * Converter: constant field initializers are the slots' values from X_new (AVM2), so a subclass's
    initializer sees the parent's constants and the parent's constructor no longer sets them again;
    Object / Function default to null; new / super() set as3_argc; `delete x.@a`; `pkg.f()`; Array /
    Object literal items and trace arguments in order; a loop condition that needs statements (an E4X
    filter) runs them before every test (do / for read an uninitialised list before); XML literal text
    keeps its spaces; parameters of a function with try are volatile; indexOf / lastIndexOf fromIndex,
    concat of every argument.
  * Runtime: E4X delete; Xml_setChild / appendChild with non-XML values; null String arguments;
    match("/a"); ByteArray sizes (1 GB, ADAPTATION); Number.toString(radix) of Infinity; pool_grow and
    the quarantine keep their table when realloc fails.
  * Library: File.moveTo / deleteFile (IOError, a real delete), Stage FRAME_CONSTRUCTED / RENDER,
    SharedObject writes public variables (NativeReflect.publicVars), JSON strict numbers / escapes and
    cycles, URI surrogate pairs, URLVariables UTF-8, dispatchEvent(null), XMLNode.toString.
  * flash/gpu.c: the PC players apply the tint on a REPLACE copy (the 3DS did already).
  The audit's AUD-029 (field initializers before super) was a wrong diagnosis: AS3 runs them before
  super(), as T_PreSuper shows; its test found the constant-slot bug above instead. The remaining true
  P3 items are listed in AUDIT_VERDICT.md.

### Fear Less!: the results screen's buttons; method values bound to the override (2026-11-25)

  The player's recording (fearless-3ds/tests/recorded/death_buttons.txt with its .sol) replayed on the
  PC gave the same "uncaught error in an event listener": Core.closeScores read Core.MCscore, null,
  because Core.create (the document class's override of FlxGame.create, which makes MCscore) never ran.
  FlxGame registers `create` with addEventListener; the translator wrote any_fn(self, FlxGame_create).
  A method taken as a value is now the object's own override when a subclass overrides it (gen.h
  VF_<slot>, from the GameVT table; super.f as a value stays the parent's and now compiles). It also
  changes Blocks Cometh (FlxPreloader.onEnterFrame), LevelUp (GathSprite.anim_callback of GathPlayer
  and GathOiler) and Fear Less!'s loader handlers. Test T_MethodValue. port.py check fails when the
  PC run has an uncaught listener error (all 23 games pass it); port.py debug --opt builds the
  sanitizer build optimized.

## The split from flixel-3ds (2026-11-27)

  The translator, the runtime (as3/, flash/, platform/, vendor/, tools/, docs/) and the audit records
  were copied into this folder; flixel-3ds keeps its hand ports and is not changed from here. as2c has
  the translated mode only:
  * tools/port.py, all_games.py: no native mode, no sync-engine; a game is a folder next to as2c with a
    port.json and a Flixel game's ActionScript. port.py still reads a hand port's control table,
    top-screen window and approved pictures as data when port.json has none.
  * The translator lost what only the C Flixel needed: C_CLASS / C_STRUCT, VT_SLOTS and CALL / CALL0,
    READ_HOOKS, ARRAY_RESULT_COUNT, setAll / callAll by name, FlixelExt.c / flixel_ext.h / FlxGExt,
    --hand, --game-flixel, --keep-lib, --null-checks, the C Flixel's Shape / filter declarations.
    Checked by translating the tests and all 23 games before and after: the same C, byte for byte
    (one step reordered lines inside a few files only).
  * The runtime lost the C Flixel's As3VTable in As3Class, As3_classLookup, FlxGroup_setAllByName,
    flash/media.c (its Sound / SoundChannel API), NativeShape / NativeGraphics, the Native*Filter
    objects, platform/3ds/writer.c.
  * The tests translate Flixel 2.55 as a game's own (FlxTestSetUp.as sets FlxG up without a FlxGame;
    TF_Object / TF_Group add what a game adds); class statics are lazy, so each test calls its
    X_static_init; the nursery stress is every 41st allocation plus one minor collection after each test.
  * Tools that only served the hand ports went: azahar_scan.py, azahar_frames.py, compare_ports.py,
    tools/as2c/compare.py, compare_pictures.py's native mode. docs/PORTING_GUIDE.md was rewritten for
    the translated build.
