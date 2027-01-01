# Porting a Flash game to the Nintendo 3DS with FlashPorter

Read this file from top to bottom before you touch anything. Follow the steps in order.

The method is **translation, not rewriting**. What a game is made of decides the way:

| The game | The way | More |
|---|---|---|
| ActionScript 3 | `tools/as2c` translates its untouched code line by line into C, TOGETHER WITH THE FRAMEWORK IT BRINGS: Flixel (any version, also a changed copy), Away3D, another library, or none | section 2 |
| ActionScript 1 or 2 | the SWF's own actions are compiled to C and played by the AVM1 player (`as3/avm1.c`); there is no source to translate | section 2, [tools/avm1/README.md](../tools/avm1/README.md) |
| Built on the Flash timeline, in any ActionScript | the SWF's sprites, buttons, texts and sounds are carried over as well (`"timeline"`) | section 2, [tools/swftimeline/README.md](../tools/swftimeline/README.md) |
| Stage3D (Away3D) | the code as above; its AGAL programs and textures go to the 3DS's GPU | [audit/plans/STAGE3D.md](../audit/plans/STAGE3D.md) |

`flash.*` (the Flash Player API) comes from `tools/as2c/lib` (AS3) and `flash/` (C). No game code is
written by hand: a wrong result is fixed in the translator, the runtime or the Flash layer, for every
game at once. Where a step below names Flixel (`FlxG`, a Flixel button), it is about games that use it.

**Contents:** [1. The folders](#1-the-folders) · [2. A new game](#2-a-new-game) ·
[3. Controls and screens](#3-controls-and-screens) ·
[4. Test on the PC](#4-test-on-the-pc-every-time-you-change-something) ·
[5. Build for the 3DS](#5-build-for-the-3ds-and-test-in-the-emulator)
([5.0 icon, banner, .cia](#50-the-icon-the-banner-and-the-cia) ·
[5.1 recordings](#51-what-a-person-played-recordings-problems-tests) ·
[5.2 the game's repository](#52-the-games-own-repository) ·
[5.3 for a web browser](#53-for-a-web-browser-webassembly)) ·
[6. Record how far you got](#6-record-how-far-you-got) ·
[7. When the output is wrong](#7-when-the-output-is-wrong)
([7.1 port/ overrides](#71-replacing-a-generated-function-for-one-game-port-overrides) ·
[7.2 lower screen and 3D](#72-a-lower-screen-and-3d-depth-of-the-games-own) ·
[7.3 relief depth](#73-3d-for-a-game-seen-from-above-and-for-one-picture) ·
[7.4 texts and languages](#74-a-games-texts-and-languages-portlang)) ·
[8. Mistakes that already happened](#8-mistakes-that-already-happened-do-not-repeat-them)

---

## 1. The folders

```
flashporter/           THE TRANSLATOR AND ITS RUNTIME. The only place where engine files are edited.
  tools/as2c/          the ActionScript 3 -> C translator (README.md there), its tests (tests/)
  tools/avm1/          the reader and compiler of ActionScript 1/2 movies; tools/swftimeline/ carries a timeline over
  tools/as2c/lib/      flash.* written in AS3 (display list, events, text, sound, filters)
  tools/as2c/lib_native/  AS3 declarations of C functions that the library calls
  tools/flixel_src/    the official Flixel 2.55, for games written against it without a copy of their own
  as3/                 the language runtime (Array, String, Object, XML, the memory collector) and the AS1/AS2 player (avm1.c)
  flash/               flash.* in C (BitmapData, Matrix, text, sound) + the GPU display list
  platform/flash/      the Flash Player's part: stage, input, frames (flash_port.c), PC and 3DS main
  platform/3ds/        the 3DS player of the display list (gpu.c) and of Stage3D (stage3d_pica.inc), sound (media.c)
  platform/host/       the PC runner's sound, profiler and stack roots
  tools/               port.py (one game), all_games.py (every game), swf2game.py (a new game), Azahar and Dev Loop helpers
  docs/                this guide, frame traces (FRAME_TRACE.md), architecture goals, history (AS2C_GENERAL_PLAN.md)
  audit/               open work, trials and plans (in Turkish)

<game>/                ONE GAME, next to flashporter, and a repository of its own (section 5.2).
  original/            the original .as files and assets, or the published SWF (never edit)
  original_swf/        the published AS3 SWF decompiled, when there is one: scripts/ is what gets translated
  src/                 AS1/AS2 games: the small document class around the player (Movie.as)
  port.json            name, title, settings (section 2); what belongs to one console is in its section ("3ds")
  port/                functions replaced by hand: common/, 3ds/, pc/ (section 7.1)
  home/3ds/            the icon and the banner of the HOME menu and their art.json (section 5.0)
  tests/               test scripts (play.txt, scenarios/), recorded plays, approved pictures (golden/)
  generated/           WRITTEN BY FLASHPORTER: the C of the game (game/gen)
  assets/              WRITTEN BY FLASHPORTER: the converted pictures, sounds, fonts and data
  engine/              WRITTEN BY FLASHPORTER (sync): the runtime and the tools that build the game; no translator
  flashporter.lock     WRITTEN BY FLASHPORTER (sync): its version and the checksums of these three folders
  build/translated/    object files, the PC runner, out/ (pictures); not in the repository
  release/<name>.3dsx  the 3DS program (its saves: sdmc:/3ds/<name>/); <name>.cia for the HOME menu; not in the repository
```

The translated program is the game's main and only version since 2026-12-05. The hand ports of 22 games (`game/`, their
engine copies, their last .3dsx) were taken out of the folders then; they are in `../_native_backup/`. The folders lost
their `-3ds` ending, because another console can follow (a Wii port gets `port/wii`,
`home/wii`, a "wii" section in port.json and a `platform/wii` here). Kingdom's hand port followed the same day
(`../_native_backup/kingdom_hand_2026-12-05.zip`): no game folder holds a hand port any more. What is left of them is
data: the approved pictures in `tests/golden` (section 4); controls and the top-screen window are in port.json.

---

## 2. A new game

When all there is is one published SWF (or a Flashpoint zip), `python tools/swf2game.py THE.swf ../<name>` writes the folder: the SWF in
`original/`, and a `port.json` for its kind. An AS3 movie has its code exported with `tools/as3export` into
`original_swf/scripts`; an AS1/AS2 movie is played by the AVM1 player from a small document class (`src/Movie.as`)
that holds the stage of the SWF. `port.py gen`, `assets`, `host` and `run` then build and run it as below. The
steps that follow are for a game with sources, or for filling in what that port.json leaves out (hooks, the 3DS
section).

1. Make the folder `../<name>` with the original in `original/` (sources and assets) and, when the
   published SWF differs from the sources, the SWF decompiled with FFDec into `original_swf/`
   (mistake 8): `ffdec-cli -exportembed -export script ../<name>/original_swf <the.swf>` writes `scripts/` and
   `scripts/_assets/`. Our own `tools/as3export`, which `swf2game.py` uses, writes the same layout and translated as well on
   six games; a game that already has FFDec's text keeps it (AGENTS.md section 8.1).
2. Write `port.json`:

```json
{
  "name": "mygame",
  "title": "My Game",
  "description": "My Game for Nintendo 3DS",
  "author": "...",
  "original_repo": "author/mygame",
  "asset_root": "original/src",
  "hooks": {
    "state": {"class": "FlxG", "member": "state", "game": "_game"},
    "camera": {"class": "FlxG", "member": "camera"},
    "mouse": {"class": "FlxG", "member": "mouse"},
    "stageWidth": {"class": "FlxG", "member": "width"},
    "score": {"class": "FlxG", "member": "score"}
  },
  "translated": {},
  "3ds": {}
}
```

The keys of `port.json` (the schema is `tools/game_schema.py`; an unknown key is a WARNING, not an
error, so an old game's file stays valid):

| key | meaning |
|---|---|
| `name` | the program's name: `release/<name>.3dsx`, the SD folder `sdmc:/3ds/<name>` and the .cia's title number (do not change it after a release, section 5.0) |
| `title` | the name on the HOME menu |
| `description`, `author` | the HOME menu's texts |
| `original_repo`, `original_commit` | where the source came from (the README and the provenance) |
| `asset_root` | the folder the `[Embed(source="...")]` paths start from |
| `data_root` | the game's folder on the SD card (default `sdmc:/3ds/<name>`) |
| `font_sizes` | extra font sizes to embed (the defaults are 8, 10, 12, 16, 20, 24, 32, 40, 48, 50, 64) |
| `typed_letters` | `false` leaves out the accented Latin letters (ş ğ İ ő č ...) the fonts get when the game's code has an input `TextField` (`TextFieldType.INPUT`), for a player to type; they are about 100 more glyphs in every font size |
| `hooks` | the framework members the platform asks for: `state` (`PortHooks_state`, the current screen object; `"game"` is the member that holds it in older Flixel), `camera`, `mouse`, `stageWidth`, `score` (section 7.2) |
| `layers` | the generated draw functions to wrap for `PortHooks_layer` (section 7.2) |
| `translated` | how the game is translated (below) |
| `3ds` | what belongs to this console (below) |
| `azahar_sdmc` | the emulator's SD folder (default `%APPDATA%/Azahar/sdmc`) |
| `devkitpro`, `azahar_exe` | tool paths when they are not where `doctor` expects them |

Settings of `"translated"` (all optional):

| key | meaning |
|---|---|
| `src` | the ActionScript to translate (default `original_swf/scripts`, else `asset_root`) |
| `libraries` | the game's own framework folder(s): a list, one folder for each library (default: the folder of its `FlxG.as`, else `tools/flixel_src/2.55`). The old single `flixel` key is still read |
| `document` | `{"class", "width", "height", "color", "frameRate"}` when the sources have no `[SWF(...)]` |
| `skip` | regular expressions of source files to leave out |
| `keep` | classes reached only by a name made at run time (`gen_report.txt` lists such lookups) |
| `allow_undefined` | names the code calls but no source defines (`gen_report.txt`: "names no source defines"), reached only where Flash Player throws ReferenceError too (Naya's Quest: `init`); `gen` fails on any other |
| `embedded` | `true`, or a list of names: the SWFs inside the game's code that it plays with `Loader.loadBytes` are translated with the game, their classes, pictures and sounds too (Don't Escape's intro). `swf2game.py` writes `true` for an AS3 game; AVM1 ones are left out |
| `movies` | `{"address": "path/to/child.swf"}`: the SWFs the game loads with `Loader.load`, or in an AS2 game with `loadMovie` or `MovieClipLoader` (`tools/avm1/README.md`); `swf2game.py` writes those that a zip holds and the code names |
| `trace` | C function names that log every top-level statement to runtime.log (a slow or hanging line; take it out afterwards) |
| `like_native` | the scenario pictures must match `tests/golden` (section 4) |

Settings of `"3ds"`, what belongs to this console (all optional):

| key | meaning |
|---|---|
| `keys` | the controls (section 3) |
| `focus` | the top-screen window for a stage larger than 400x240 (section 3) |
| `touch`, `screens` | the stylus and a portrait game (section 3) |
| `cia` | the .cia's numbers (section 5.0) |

The program is `release/<name>.3dsx`, its SD folder `sdmc:/3ds/<name>` (saves, runtime.log, recorded plays).

3. Run, in the flashporter folder:

```
python tools/port.py --game ../mygame doctor     (compilers and tools)
python tools/port.py --game ../mygame check      (translate, convert assets, PC build, scripted run)
```

`gen` writes `generated/game/gen/gen_report.txt`: every `AS2C_TODO` (a place the tool could not
translate), every class left out and every run-time class lookup. 0 TODOs is the goal.

**A game without Flixel** (plain `flash.*`, for example `../nayasquest`) works the same way, with these differences:

* `port.json` has no `hooks`. The keys come from the key codes the game's code reads (`port.py controls`).
* Only SWF: put it in `original/`, decompile it into `original_swf/`, and set `"asset_root": "original_swf/scripts"`.
* A game built on the SWF's timeline (levels, buttons and named instances placed in the Flash editor; for example
  `../microputt`): add `"timeline": "original/<game>.swf"` to port.json. `assets` then writes `assets/_swf/`
  (`tools/swftimeline`, its README says what is carried over) and `gen` the class table `SwfSymbols`. Shapes are
  pictures there: they blur when scaled far beyond their placed size. A game whose pointer acts on a click usually
  wants `"3ds": {"touch": {"click_on_release": ["*"]}}`: drag to aim, lift to click.

**An ActionScript 1 or 2 game** (for example `../sm63`): `swf2game.py` writes all of it. `port.json` has
`"avm1": {"player": true, "source": "original/<game>.swf"}` and the same file as `"timeline"`. `gen` compiles the actions,
`tools/avm1/README.md` says how to look into a running movie. The hooks of section 7.2 work for it too (`PortHooks_movieDepth`).

**An Away3D game** (the `../away3d*` demos): nothing special in `port.json` but its libraries (`"libraries"`). What the 3DS's GPU
cannot do as the PC does, and which demos are slow or run out of 64 MB, is in the Stage3D plan and in OPEN_WORK.

6. Make it part of the set: add the folder name to `games.txt`, write `home/3ds/art.json` from the game's own art, then
   `port.py icon` and `port.py sync`. Creating its GitHub repository is the user's job; ask whether the game's rights allow
   publishing it.

---

## 3. Controls and screens

The game is a Flash program on a 400x240 top screen (the stage scaled to fit, or a 1:1 window of it).
The console buttons become Flash key events; the stylus on the lower screen is the mouse.

**A game that waits by the clock.** `"clock": "frames"` in port.json's `3ds`: getTimer goes on by one frame's time a frame, also
when the frames are late (the game is slower then, instead of its timers running ahead of its clips). Infectonator's doors
wait 500 ms for 20 frames at 40 a second: one late frame, and they stayed shut (2026-12-23).

**Sockets, cameras, the microphone.** Off: a `Socket` gets an IOErrorEvent, `Camera.getCamera()` and `Microphone.getMicrophone()` are
null, as on a computer without them. The servers old games name are gone and their addresses can be anybody's by now. A game that needs
them says `"network": true` or `"capture": true` in port.json's `3ds`.

**A film.** `"film": true` in port.json's `3ds` (`swf2game.py` writes it for what Flashpoint keeps under "theatre"): made to be
watched, its buttons (play, a scene, pause) do the same whenever they are pressed. Its frames are made ahead of the screen beside those
buttons too, so a slow frame is not seen (`platform/3ds/framelead.h`). Without it only the scenes in which the program listens to nothing
are made ahead. Never for a game: there it matters when something is pressed, and the player would press at a picture that is up to
a second old. `FLASH_HEARS=1` on the PC tells what a program listens to, and from which frame on.

**Smooth edges.** `"smooth": true` in port.json's `3ds`: the upper screen's picture is drawn at twice its size and each pixel shown is
the mean of four (`platform/common/smoothscene.h`). Flash smooths the edges of what it draws, the 3DS's GPU does not: this is for a game
that draws filled shapes, 3D faces or turned pictures while it runs, on a stage of about the screen's size. Not for pixel art. It takes
2 MB of video memory and four times the pixels, so look at the speed on a console first. Off by itself while the 3D slider is up, in a 1:1
window, on a "tall" stage and with Stage3D; for good when a canvas of the game finds no room (runtime.log says so). The PC's pictures do
not show it.

**A portrait game over both screens.** `"screens": "tall"` in port.json's `3ds`: the stage (at most 400x480) is shown 1:1,
its last 240 rows on the lower screen and the rest above (The Blocks Cometh, 320x480: half its size before). The stylus is the
mouse in the lower part; a button in the upper part needs a key. 3D is only in the upper part: keep what moves between the
screens at depth 0.

**No mouse pointer.** A console has no mouse: never make the player steer a pointer with the Circle Pad.

* The lower screen shows the stage again; the stylus points at what it shows (MouseEvent). A game that
  is played with the mouse (drag, draw, aim, click buttons) is played there.
* **The stylus as a mouse** (`platform/common/pen.h`): a touch first moves the mouse there for one frame (over, with Flash's
  mouseOver / rollOver events), then presses it. Between touches the mouse stays where the stylus was, so a tool tip can still
  be read. `"touch": {"click_on_release": ["EscapeState"]}` in port.json's `3ds`: while FlxG.state is one of these
  classes (`"*"`: always) a touch is only OVER things and the click comes when it ends; slide off to change your mind. For
  menus that show a price or a tip under the mouse and act on `justPressed` (Fear Less!'s upgrades were bought before the
  price could be read). Not where the player draws, drags or holds the button.
* The mouse arrow is never drawn (the game goes on believing that it is: FlxButton needs `FlxG.mouse.visible`). A cursor
  picture of the game's own is shown while something touches the screen; `"touch": {"cursor": false}` hides it too.
* `"keys"` in port.json's `3ds`: a list of `[button, key code, state, label]`. Buttons: A B X Y L R UP DOWN LEFT
  RIGHT START SELECT, TOUCH (a touch of a lower screen the game draws itself) (the D-pad and the Circle Pad are the same),
  and on a New 3DS only ZL ZR and the C-stick CSTICK_UP CSTICK_DOWN CSTICK_LEFT CSTICK_RIGHT. The key code is a Flash key code
  (`flash.ui.Keyboard`), or 65536 for the mouse button at the pointer. `state` (or null): the line only
  counts while `FlxG.state` is of that class. `label` with 65536: the mouse is put on the middle of the
  Flixel button with that text while the console button is down ("click to start", menu buttons).
* Without `"keys"`: the default (D-pad ->
  arrows, A -> X, B -> C, X -> Z, Y -> SPACE, L -> SHIFT, R -> CONTROL, SELECT -> ESCAPE, START -> ENTER).
  When a game gives its own `keys` table and it has no START, START is added as SPACE and ENTER (a title
  screen's "press space").
* The mapping can be proposed from the game's own code: `python tools/port.py --game ../<name> controls`
  reads the sources for `Key.isDown`, `FlxG.keys`, key constants, mouse handlers and visible texts
  ("press X") and writes `build/controls.json`: the keys found, where, the suggested `keys` rows, a
  confidence level and the reasons. `--apply` writes them into `port.json` (`--dry-run` only shows the
  change; state rows already there are kept). It is a static reading: a key drawn as a picture or
  built at run time is not seen, so check the mapping in the game.
* `"focus": {"state": "PlayState", "object": "player", "dy": 0}`: a stage larger than 400x240 is shown
  1:1 (sharp pixels) through a window that keeps `FlxG.state.player` in view while the state is a
  `PlayState`; `dy` moves the point down. Without it the whole stage is scaled down.

---

## 4. Test on the PC (every time you change something)

```
python tools/port.py --game ../mygame check
```

It translates the game, converts the assets, builds the PC runner, plays the test script and writes
pictures to `build/translated/out/`. **Open the pictures and look at them.** "CHECK OK" only means it did
not crash. `check` also fails on "uncaught error in an event listener" (mistake 20), runs the game under
collector stress, and runs every scenario.

* The test script is `tests/play_translated.txt`, else `tests/play.txt`, or `--script`. Lines:
  `<frame> btn A down`, `<frame> btn A up`, `<frame> touch X Y`, `<frame> touch up`; the full list is in
  `platform/common/script.h`. Make the script start the game and press every important button.
* `check` plays the game WITHOUT its `port/` overrides. For menus that `port/` moved to the lower screen write
  `tests/plays/<name>/play.txt` (the same lines, `random 1` first): `check` plays those with the overrides.
* Scenarios: `tests/scenarios/<name>.txt`, a test script with `# freeze N` (the frame to check). With an
  approved picture `tests/golden/<name>_top.png` the top picture is compared with it; a difference fails
  `check` only with `"like_native": true` (the golden pictures were approved on the old hand ports, which may
  frame the screen differently). A difference a person looked at and explained goes in `tests/golden/known.json`,
  `{"<name>": {"max": <percent>, "why": "<the reason>"}}`: check names it as known instead of warning, and warns again
  when the difference grows past max (Kingdom's night: its golden is of the old letterboxed screen).
* Crash or strange behaviour: `python tools/port.py --game ../mygame debug` (address sanitizer: the
  file and line of the bad memory access; read the first stack lines in `generated/game/gen`).
* The PC runner itself: `build/translated/<name>_host.exe --assets assets --out <folder>
  --frames N` with `--cpu 1` (the CPU drawing instead of the GPU path), `--tree N` (the display list at
  frame N), `--profile 1`, `--gc-stress N`, `--screen-hz 60` (getTimer() as on the 3DS, which runs at most 60 game
  frames a second: a game that asks for more gets 1000 / 60 ms a frame; checked 2026-12-10 that Canabalt (90), Robot
  Wants Kitty (90) and Snailiad (120) are then where they are at their own rate at the same moment, Snailiad's clock
  too, because their Flixel moves by the time passed, capped at 1/30 s).
* A long play past the menu, `tests/long.txt` (the same lines): `tools/azahar/azahar_farm.py` plays it on the console's side,
  at 64 MB too. Write it once and LOOK at its pictures: a play that stays in the menu proves nothing (Fear Less!, LevelUp).
  Without a speed limit the emulator's file and sound waits show false seconds: a long frame counts only with `--speed 100`.
* A play by names, not by points: `FLASH_PLAY=<file>` with the PC runner (`click startButton`, `until Global level 2`; the
  commands are at the top of `platform/host/movieplay.c`). It writes `<out>/play.txt`, an ordinary script.
* Environment of the PC runner for one question: `FLASH_CLOCK=<seconds since 1970>` (the wall clock at the start), `FLASH_MEMORY=<bytes>` (what `System.totalMemory` says),
  `STAGE3D_TRACE=<first draw>:<count>` (what each Stage3D draw gets), `FLASH_BITMAPS=1` (the live bitmaps at the end),
  `FLASH_DUMP_BITMAPS=<w>x<h>` (those of one size as pictures in the out folder).

---

## 5. Build for the 3DS and test in the emulator

```
python tools/port.py --game ../mygame build
python tools/port.py --game ../mygame deploy
python tools/port.py --game ../mygame azahar
```

The emulator picture goes to `build/translated/out/azahar.png`, the log to
`%APPDATA%/Azahar/sdmc/3ds/<name>/runtime.log`. `azahar` uses the same test script as `check`
(or `--script`); `--freeze N` stops at that frame, `--stall S` stops a hang. It sets aside the game's
`*.sol*` save files and restores them afterwards; with `--keep-saves` the run uses them.

For gameplay speed, measure normal play or set `realtime 1` in a test script: a standard test advances
one Flash frame per screen frame with a fixed game clock (reproducible pictures, not speed). Compare
`flash fps` with the stage's frame rate, read `screen fps` separately, and look at the frame peaks even
when the average is near the target. Record start-up and in-game windows separately.

For playback stalls, measure the time between submissions of new Flash frames. Use a real-time
replay without intermediate screenshots. With `freeze 2400`, run
`python tools/runtime_log.py summary runtime.log --check-gaps 2400 100`.
This example expects 2,400 intervals from frames 0 through 2,400 and fails if any lasts at least
100 ms. Choose a threshold appropriate to the animation. The summary also counts gaps of 200 ms
or longer and consecutive gaps of 100 ms or longer. Use the frame number at the end of each gap
to look up the work that preceded submission. Repeated refreshes of the same Flash frame do not
end a gap. The measurement stops at submission, so the display's physical scanout is outside it.
Startup, capture, suspend and clock discontinuities leave zero markers. Only the initial zero is
accepted by the continuity check. After 20 slow-frame lines per window, the detailed log
still reports work periods of at least 100 ms. That period starts at the safe point, so it can
differ from the interval between submissions. The two measurements overlap.

For a scene cut, compare the same frame and its neighbours in both runs. Look at file time
within the stage, the draw and uploaded bytes, and any urgent collection. The drawing profile
samples only some frames by default. A diagnostic build with `PORT_CFLAGS=-DPROF_EVERY=1`
can separate software drawing from filtering. Use the ordinary build for the timing comparison.

On New hardware a helper on core two shares large software draws, blur passes and texture
conversion. It reads immutable inputs and writes disjoint rows. Blur bands use a snapshot at
their join, and each conversion band begins at a whole eight-row PICA tile. Allocation and GPU
submission stay on the rendering thread. The single-thread fallback uses the same kernels.
Run `python tools/as2c/tests/run_tests.py --check transition_` to check reduced-grid priority,
the row boundary and the resulting pixels with the lower band processed first.

`python tools/runtime_log.py summary <runtime.log>` lists the speed lines by game state, the slow frames
with their largest part and the problem lines; `compare <before> <after>` puts two runs side by side by the same frames.
Use `python tools/runtime_log.py compare before/runtime.log after/runtime.log --check-peaks` with the same
script, capture length, emulator speed and memory settings. It checks each interval's maximum game time,
maximum draw time and count of new frames over 8 ms. Exit status 1 also flags missing or mismatched windows
and increases in runtime problems, pictures written to the card, CPU fallbacks or video memory refusals.
Repeat close results to distinguish timing noise from a reproducible regression.

Check the absolute budget separately with `python tools/runtime_log.py summary after/runtime.log --check-8ms 2400`.
Replace 2400 with the scripted length, a positive multiple of 60. The first window reports 59 draws, then 60
per window. A single over-budget draw fails even when the printed maximum rounds to 8.00 ms. Game peaks
have whole-millisecond precision. Keep draw and game frame numbers separate when locating a stall.

For saved top screens, run
`python tools/pictures/compare_pictures.py sequence --pc PC --before before/frames --after after/frames --frames 2400 --every 100`.
Use the same script and interval for all three captures. This example checks frames 0 through 2300 in steps of
100 against one fixed PC reference. Exit status 1 flags any increase in the share of pixels differing by more
than 16 in any RGB channel. Exit status 2 flags invalid or missing samples. Use `--max-increase-pp` to specify
a tolerance in percentage points. Verify parity with Flash separately and inspect the scene around each peak.

A large `gpu play` / `render`: the line `gpu play ms/screen frame` shows how much of `render` is the CPU
waiting for the GPU (queue restarts: only a frame that nearly fills the vertex or command buffer, normally 0); the rest is the CPU writing the draws. `gpu_prof 1` in the test script
adds a line `gpu play CPU` with that CPU time by eye (left, right with 3D) and kind (`strips`: images with
a DisplacementMapFilter's strips, `surface`: draws into GPU surfaces, `upload`, `switch`: render target
changes); it costs about 1 ms a frame itself. `slider V` runs the same script with the 3D slider at V.
[Timing fields and limits](../audit/RUNTIME_LOG.md)

| the log says | meaning | fix |
|---|---|---|
| `game` is large | the game's own logic is slow | profile it (mistake 15), look for a loop that runs too often |
| `gpu` is large, `cmds` in the thousands | too many separate draws | in the Flash layer: merge draws, keep static pictures |
| `surfaces: missing` or `not made` is not 0 | video memory is full | read the `linear N KB free` line (mistake 16) |
| `upload` is more than 0 KB every frame | a picture is changed on the CPU every frame | find who writes it; the GPU path should record it |
| no `fps` lines at all | the program hangs or crashed | compare with `port.py debug` on the PC |
| `startup (ms):` has a large step | that start-up step is slow (mistake 6) | e.g. `game`: the game loads too much in `create` |
| `OUT OF MEMORY` | the heap (~100 MB) is full or too broken up | read the `memory:` lines before it and `census.txt` (section 7) |
| `application region 65536 KB` in the start lines | the console gave the game only 64 MB (~44 MB heap, 12 MB linear): often so, even for a .cia (mistake 81) | try it in Azahar with `PORT_CFLAGS=-DPORT_SIM_LEFT_KB=56328` |
| the console closes the game at once, no `runtime.log` at all, a Luma dump with `ifsr` 2 and the pc in `svcBreak` | the heaps did not fit: the console gives at most 96 MB to the heap, Azahar more (2026-12-04) | `__wrap___system_allocateHeaps` in `platform/flash/main_3ds.c`: what does not fit goes to the linear heap |
| `SLOW CARD` | the card needs seconds for every new file (12.6 s on a person's console; probably nearly full): no play is recorded, the log is written rarely | free room on the card, or format it again |
| `sound: ... failed` grows, or a sound is `off` | no free voice / NDSP channel (a stereo sound takes two of 24), or a missing file | the `sound:` line names what plays |
| `linear N KB free` is low (under ~1 MB) | GPU memory (textures, surfaces) is nearly full | the same line lists the largest textures (mistake 16) |

### 5.0 The icon, the banner and the .cia

```
python tools/port.py --game ../mygame icon       home/3ds/art.json -> icon.png (48x48) and banner.png (256x128) there
python tools/port.py --game ../mygame build      (the icon is in the .3dsx too)
python tools/port.py --game ../mygame cia        release/<name>.cia from the last build
python tools/all_games.py build cia deploy           every game
python tools/home/home_art.py --sheet sheet.png ../anodyne ../mode  the icons and banners of several games on one picture
```

`home/3ds/art.json` describes both pictures in layers made from the game's own art: the format is at the top of
[tools/home/home_art.py](../tools/home/home_art.py). Pictures that are not in `original/` go into `home/3ds/` too. Without an
`art.json` the icon is cut out of a picture of `check` (often a poor one) and there is no banner, so no .cia.

A .cia is installed on the console (FBI) and starts from the HOME menu. It holds the same program and data as the
.3dsx and uses the same SD folder: saves go from one to the other. On a New 3DS it asks for 124 MB, 804 MHz and the L2
cache, on an Old 3DS for 64 MB ([tools/home/cia.rsf](../tools/home/cia.rsf)). The sound uses `dspfirm.cdc`
on the card when it is there, else [OpenDSP](../vendor/opendsp/README.md), in Azahar too. LLE audio in Azahar without the dumped
file has not been tried with OpenDSP.
Its title number is made from `name` in port.json: do not change that name after a release (`"3ds": {"cia": {"unique_id",
"product_code"}` set them by hand; the tests look for two games with one number).

It needs two programs that devkitPro does not bring, makerom (3DSGuy/Project_CTR) and bannertool: on PATH, in
`MAKEROM` / `BANNERTOOL`, or below `%LOCALAPPDATA%/Programs/ctr-tools`. `doctor` says whether they are there.

To test the .cia's program in the emulator without installing it: `port.py cia --cxi`, then `port.py azahar --cxi`.

A .cia's RomFS is packed by makerom, which on Linux mangles file names with non-ASCII bytes; `port.py cia` stages the
assets under ASCII names for it (`safe_romfs` in port.py, mistake 83). The `.3dsx` is not affected.

### 5.1 What a person played: recordings, problems, tests

A play leaves in `plays/<number>/`: `play.txt` (the recording), the `.sol` files it began with, the log files (moved
there when the game starts the next time; until then they are in the data folder) and, when something went wrong,
`problem.txt` with a line for each thing and its frame: `crash`, `error` (an AS3 error nobody caught), `memory`, `stuck`
(no new frame for 6 s) or `marked`: the player pressed L + R + SELECT because something looked or sounded wrong.
Nothing is deleted, however many plays there are; who needs the room deletes old folders by hand. The logs of a run without a folder (a test
script's) go to `logs/<number>_runtime.log` beside it, also before `port.py azahar` starts the next one.

```
python tools/plays.py --game ../mygame list                    (--sd E:\ for a console's card)
python tools/plays.py --game ../mygame replay 12               on the PC
python tools/plays.py --game ../mygame replay 12 --until 4310  the picture the player marked
python tools/plays.py --game ../mygame replay 12 --azahar      in the emulator
python tools/plays.py --game ../mygame keep 12 death_loop      -> tests/plays/death_loop
```

`replay` says whether each problem happened again, and whether the game went the same way: once a second the recording
has a number for the state (the random numbers taken, in a Flixel game its state class), and the first frame where it differs is
told. A build with other game code may go another way; the PC does not have the console's memory, sound or GPU, so a
problem of those may need `--azahar` or the console. `check` plays everything in `tests/plays` again: no crash and no
error nobody caught (`# expect-uncaught <text>` in its play.txt names one that Flash throws too).

Recording and logging cost the game nothing it can notice: they are copied into memory, and a thread of their own
writes them to the card (`platform/3ds/asynclog.c`). When a person plays, the speed lines come every 600 frames instead
of 60 and every slow frame still has its own. To test the recording itself: `record 1` in a test script records that
run, `PORT_CFLAGS="-DPORT_FAIL_AT=400 -DPORT_FAIL=2"` ends it with an abort (1: an undefined instruction, 3: a hang, 4: left as with START + SELECT).

Never close an Azahar window that you did not start.

```
python tools/all_games.py check build deploy
```

does the same for every game next to flashporter (those of `games.txt`).
Run it after every change here: every game must pass.

Four games at a time (`--jobs N`), the biggest first: 8 minutes for 23 games after an engine change (2026-12-04; one after the
other, with the PC program compiled file by file, the checks alone were 24). Both programs are compiled in parallel, and only the
files whose content, headers or flags changed (`build/translated/*/objects.json`, port.py `compile_changed`).

---

### 5.2 The game's own repository

Every game is a repository of the organization (`github.com/flashporter/<name>`), and builds without FlashPorter beside it:

```
python tools/port.py --game ../mygame check        the C and the assets, tested on the PC
python tools/port.py --game ../mygame sync         engine/, the workflows, .gitignore, .gitattributes and flashporter.lock
python tools/port.py --game ../mygame verify       engine/, generated/ and assets/ are what FlashPorter wrote
python tools/all_games.py check sync               the same for every game
```

In the game's own folder: `python engine/tools/port.py build` (or `cia`, `icon`, `host`, `run`, `verify`, `deploy`), without
`--game`. `gen`, `assets`, `check` and `sync` work in FlashPorter only.

* `engine/`, `generated/`, `assets/` and `flashporter.lock` are never edited by hand. `flashporter.lock` holds the checksum of each:
  `verify`, which is also the first step of the game's workflows, FAILS after a change there. `uncommitted_changes: true` in it says
  that FlashPorter had changes outside of its commit: commit FlashPorter, then sync again, before a release.
* To send a new FlashPorter to every game from this computer: commit FlashPorter, then
  `python tools/all_games.py --jobs 1 sync verify`, then `python tools/all_games.py publish`. publish commits in each game only
  what sync writes (`engine/`, `generated/`, `assets/`, `flashporter.lock`, the workflows, the bug form, `.gitignore`, `.gitattributes`) as
  "FlashPorter <commit>" and pushes it; a changed file of the game's own (`port/`, `home/`, `README.md`, ...) stays out and is
  named. It refuses while FlashPorter has uncommitted changes or the lock names another commit (sync again). `--no-push` (port.py)
  commits only. The workflow **Sync games** below does the same on GitHub.
* `README.md` and `BUILD.cmd` are written once, when the game has none. The workflows and the rules for AI agents
  (`AGENTS.md`, `CLAUDE.md`, written at every sync) come from `tools/game_repo/`: change them there, not in a game.
* The players' bug form (`.github/ISSUE_TEMPLATE/bug_report.yml`, from `tools/game_repo/ISSUE_TEMPLATE/`) asks for the release,
  the console, what happened and the zipped folder of that play from the SD card (`plays/<number>/`, see 5.1) with its logs, so the
  play can be replayed (`plays.py replay`) instead of guessed at.
* A game's workflow: **Build 3DSX and CIA** (`build-3dsx.yml`, every push). The `.3dsx` is built in devkitPro's container; the
  `.cia` is made from the same program on Ubuntu 24.04, because the Linux makerom and bannertool need a newer glibc than the
  container has. The release (`latest`, or one of its own for a tag) gets the `.3dsx`, the `.cia` and a QR code of the `.cia`'s
  address for FBI's Remote Install (Scan QR Code). When the `.cia` fails the `.3dsx` is still released. The old separate
  `build-cia.yml` is removed by the next sync.
* FlashPorter's workflow **Sync games** (`.github/workflows/sync-games.yml`; a tag `v*`, or by hand, also for one game): translates
  every game of `games.txt` with the new version, tests it on the PC and pushes the result to the game's repository; that push starts the
  game's Build 3DSX. A game that fails keeps its old version and gets an issue. It needs the secret `GAMES_TOKEN` in FlashPorter's
  repository: a token with Contents, Workflows and Issues "write" on the games' repositories.
* A new game: add its name to `games.txt` (a test compares the list with the folders beside FlashPorter).
* `assets` converts a file again when the CONTENT of its source changed (`assets/.sources_manifest`), so a fresh checkout converts
  nothing. A data file next to the sources goes in only when the game's code names it.
* `original/` must not hold a `.git` (git takes it for a submodule) nor a `.gitignore` that hides source files.

### 5.3 For a web browser (WebAssembly)

The same translated game also builds for a web browser, with [Emscripten](https://emscripten.org) (`emcc` on the PATH, or
`EMSDK` set by its `emsdk_env` script):

```
python tools/port.py --game ../mygame check        generate the C files and convert the assets first
python tools/port.py --game ../mygame web          build/translated/web/index.html (+ index.js, index.wasm, index.data)
python -m http.server -d ../mygame/build/translated/web     then open http://localhost:8000
python tools/as2c/tests/run_tests.py --all --web    the tests as WebAssembly, run by Node.js
```

The folder is the whole game: a web server serves it as it is (a page opened as a file cannot read `index.data`).
`platform/web/web_main.c` plays the Flash Player's part as `host_main.c` does on the PC: the GPU path played on the CPU,
the stage picture on the page's canvas at each screen refresh, the frames due on the real clock.

* **Keys and mouse:** the page's own (`Flash_hostKeys`, `Flash_hostPointer`): the browser's key codes are Flash's, the mouse
  (or one finger) is the mouse in stage pixels. A key press also brings the character it types (`Flash_hostChar`: Shift,
  the keyboard's layout, the repeats of a held key), so an input `TextField` takes text; after a touch, a tap on one asks for
  its text in the browser's text box (`NativeKeyboard_openHook`, as the 3DS keyboard). A character the field's font lacks is
  kept but not drawn. The 3DS key map (`port.json` `"keys"`) does not count here.
* **Texts:** the game's own English (`Flash_consoleWording` false): `port/lang/en.json` and its pictures (7.4) are the
  console's wording ("Press A" where the game says "Press X") and are left out, since the page has the keys and the mouse
  the game names. Another language is its table's, with its `"keyboard"` texts first (7.4), and so are the port's own
  texts (`PORT_TEXT`): a game names its keys and the mouse there for the web.
* **Sound:** `platform/web/web_audio.c` plays the game's `.dsp` and `.pcm` with Web Audio; `platform/host/media.c` stays its
  clock and has the 3DS's 24 voices. A browser lets a page make sound only after its first key, click or touch.
* **Saves:** the browser's storage for the page's site (IndexedDB, `platform/web/web_saves.c`), read before the game starts.
  A private window may keep them in memory only.
* **The lower screen:** a game that draws its own (`PortHooks_drawBottom`, 7.2) has it on a second canvas under the stage,
  as high as the stage is shown; a click or a touch there is the stylus's (its touch areas and buttons). A game without one
  shows only the stage, and 3D is not shown. The C uses the PC's `port/` overrides (`port/pc`).
* **Speed:** `index.html?stats` shows at the top left, and writes to the browser's console, every 2 seconds: the game
  frames run a second against the frame rate asked, the time of a game frame (its average and its longest), the time to
  put the pictures on the page, how often the page fell behind (more than 4 frames late: the time is skipped, the game
  slows down), and the program's memory. `port.py web` prints the sizes of the program and the assets, and what a web
  server that compresses sends.
* The memory collector reads the C stack; only pointer-sized locals (i32 on wasm32) are spilled there before calls (Binaryen's
  `--spill-pointers`, in the link line of `port.py web`). Do not take it out: a collection inside a frame would free what a
  function still holds. Never keep the only reference in an i64 (boxed AnyBox) local across an allocation.

## 6. Record how far you got

`port.json` -> `status.level`, one of (in this order): `translated`, `host_built`,
`host_pictures_checked`, `3ds_built`, `emulator_booted`, `emulator_played`, `hardware_checked`. Only
write a level you really reached. Put what is not verified into `status.notes`.

---

## 7. When the output is wrong

* Never edit `generated/` (the generated C): fix the translator (`tools/as2c`), the runtime (`as3/`),
  the Flash layer (`flash/`, `tools/as2c/lib`, `lib_native`) or the platform (`platform/`), and run it
  again. Never a rule for one game.
* A translator bug gets a new small test in `tools/as2c/tests/cases` FIRST (it fails before the fix);
  then `python tools/as2c/tests/run_tests.py --all` (all must pass) and `tools/all_games.py check build deploy`.
* A deviation from Flash needs an `ADAPTATION:` comment with the reason.
* Run the same tests in Azahar, not only on the PC (`run_tests.py --all --3ds`): the PC has gigabytes of
  memory, the 3DS about 100 MB.
* `tools/azahar/azahar_shot.ps1` accepts `-Unthrottled`, `-DoneText "..."` (stop when the log has that line)
  and `-StallSeconds N` (stop when the log stops growing), for reproducible frame and trace tests.
* Memory: translated code runs on the collector (as3/as3gc.c), INCREMENTAL (the marking is spread over
  frames). Any C code that stores a pointer into a collector block goes through the write barrier
  (`AS3_WB`, `as3_wb_ptr`, `as3_wb_any`, LIST_PUT); `tools/all_games.py` with `AS3_GC_VERIFY=1
  AS3_GC_STRESS=10` checks the barrier in every game. A pointer to an `as3_alloc` block is kept only in
  another such block, a global or a local variable (never in `malloc` memory); a reference that must
  not keep a block alive is stored with `AS3_HIDE`. To find what keeps memory alive:
  `as3_gc_why_alive(&SomeClass_class, NULL)`; bytes per source line: `PORT_CFLAGS=-DAS3_ALLOC_STATS`
  (`as3_alloc_report`). A crash or hang inside `malloc` on the console only (memory corruption): build
  with `PORT_CFLAGS="-DAS3_GC_CHECK -DAS3_ALLOC_STATS"` and read the `GC ERROR` lines in `runtime.log`
  (tools/as2c/README.md, "How to find memory corruption on the console").
* Assets are converted at build time (tools/port.py): pictures of up to 256 colours as palette files
  (loaded packed), every picture deflated (as3/bytes.c inflates it), sounds as DSP-ADPCM `.dsp` files at
  the DSP's own 32728 Hz, stereo kept (tools/dspadpcm; the console's DSP decodes them).
* A game that computes its music from sound modules (.mod data, a player class of its own): `port.py assets` lets that
  player compute each song once in the PC program (`--songs`) and keeps it as `romfs/_made/music/<CRC-32>.dsp`. as2c
  knows the players by their shape (`tools/as2c/players.py`; add another library there, never a game). Without a PC
  compiler or ffmpeg the game computes its songs on the console, which works but stands still meanwhile.
* `PORT_JOBS=4` limits how many compilers run at once (tests too), for work beside a build.

### 7.1 Replacing a generated function for one game (port/ overrides)

When a game needs a change that is not Flash behaviour and not a bug of the tools (3DS controls, the
lower screen, a menu that has no sense without a mouse, a performance shortcut for one game), it may
replace whole functions of its generated C, in its own folder. The fix belongs to the tools whenever it
would be right for every game: an override is the exception, and small.

    <game>/port/common/MenuState.c   in the 3DS build and the PC build
    <game>/port/3ds/MenuState.c      in the 3DS build only
    <game>/port/pc/MenuState.c       in the PC build only (port.py host / run / debug)

The file is matched to `generated/game/gen/MenuState.c` by name. Each function it defines replaces the
generated function of that name; every other function comes from the generated file. A function in
both port/common and port/3ds is taken from port/3ds. The file may also have `#include` lines and new
`static` helpers (functions, prototypes, variables); it is compiled inside the generated file, so it
sees that file's own static functions and closures. Write includes as `#include "game/game.h"` or with
a path next to the override file.

**Step by step** (the first override of a game):

1. Translate once: `python tools/port.py --game ../<game> gen`. Find the class in
   `generated/game/gen/` (`MenuState.c` for `MenuState.as`) and the function in it
   (`MenuState_create`, `MenuState_update`...). Read the C around it: the game's fields are
   `self->field`, the AS3 types have their C names (`FlxText *`, `int32_t`, `Any`).
2. Make `<game>/port/common/` and copy the WHOLE function, signature and body, into
   `<game>/port/common/MenuState.c`. Keep the generated signature exactly: same return type, same
   parameter types and names (the build compares them).
3. Change the body. Call the game's own C functions and the engine's helpers
   (`PortHooks_*` in `port_hooks.h`, `FlxG_*`). Do not rename or reorder parameters; a function that
   needs another value reads it from `self` or from a static of the generated file.
4. Put the hash of the generated function above it:
   `/* as2c-base: 9e036209acb0 */` (`port.py override-accept` writes it for you the first time; see
   below).
5. Test the override: `python tools/port.py --game ../<game> host` builds the PC program with the
   overrides, `run` runs it with the test script and writes the pictures to `build/translated/out/`.
   `check` still builds the plain generated C (it only checks that the overrides merge), so look at
   `host`/`run` pictures for the change itself. For a lower screen use `tests/plays/<name>/play.txt`
   (section 4) and both eyes on the PC: `<name>_host_port.exe ... --stereo 8`.
6. Build for the 3DS: `python tools/port.py --game ../<game> build` (the overrides are merged into
   `build/translated/port/<platform>/`), then `deploy` / `azahar`.

A full example:

    /* MenuState.c: one generated function replaced (port/common) */
    #include "game/game.h"

    /* as2c-base: 9e036209acb0 */
    void MenuState_create(MenuState *self)
    {
        AS3_SELF(self);
        FlxGroup_add((FlxGroup *)self, (FlxBasic *)FlxText_new(0, 0, 100, "Hello, 3DS!", true));
    }

The signature must be the generated one, exactly. `as2c-base` is the hash of the generated function the
override was written against: when as2c writes that function differently later (a fix of the
translator, a changed game), the build stops and names it. Look at the new generated function, carry its
change into the override, then `python tools/port.py --game ../<game> override-accept` (it writes the
current hashes; also the first time). A file without a generated file of its name, a function that is
not in it (and not static), a different signature, a function twice, an old hash, anything other than
functions / includes / static helpers: an error, also for a platform that is not being built.

`port/` is the game's own folder: it is committed in the game's repository, never written by `sync`
(the one exception is `override-accept`, which only writes the hashes). `port.py --base` builds
without any override, to compare the plain generated C.

A picture or data file can be replaced the same way: `<game>/port/assets/<path>` takes the place of the source file
`<path>` (relative to the sources, as `[Embed]` names it) when `port.py assets` makes the game's assets. Anodyne's
`port/assets/res/font/es_white.png` is its Spanish font with the Turkish letters drawn after the others. A file there that
replaces nothing is an error. `port/lang/` holds a translation of the game's own: its texts and the scripts that turn them
into C for an override (Anodyne's Turkish: `port/lang/make_tr.py` writes `port/common/tr_dialogue.h`).

A file the published game had NEXT TO its SWF, not in its sources, goes in `<game>/port/files/<path>` (port.py
port_files): it becomes the game's own file `<path>` (a picture `<path>.argb`; a text's letters go into the fonts). A game
reads such files by a relative URL, or by one of its own folder: its `loaderInfo.url` is `file:///game.swf`, so a game
that cuts its URL after the last `/` asks for `file:///<path>`, which URLLoader, URLStream and Loader read from the game's
files as Flash reads them from the SWF's folder (URLLoader.gameFile; test T_GameFolderUrl). Microputt is a game made to
carry a site's brand: its `port/files/MicroPuttContent.txt`, in Damp Gnat's own layout (www.dampgnat.com/microputtfaq),
gives it its name, its info page, the text of each hole's tab and no links (the console opens no web pages).

`check` and the translator tests build the plain generated C (the overrides are only checked there);
the merged files are written to `build/translated/port/<platform>/` with `#line` directives, so compiler
errors name the override's own lines. `generated/` and the AS3 sources stay as they are.

### 7.2 A lower screen and 3D depth of the game's own

`port/common/PortHooks.c` replaces the default hooks (`platform/flash/port_hooks.h`), with the game's types at hand:

* `PortHooks_drawBottom(dst)` draws the lower screen (320 x 240) with `PortHooks_rect / _text / _bar`; false = the stage as
  usual. `PortHooks_touchArea(x, y, w, h, label)`: a touch there is a click on the Flixel button with that text;
  `PortHooks_buttons(...)` makes every Flixel button of the state a big touch button. A touch elsewhere is the key `TOUCH`.
* No button and no menu stays on the upper screen: the drawings are to be seen there. Three ways to bring one down:
  1. own big buttons: `PortHooks_button` (or `_touchArea` with a label that begins with `#`), then call the game's own function or
     hold its key with `PortHooks_key(code)` (`snailiad`: every menu; `robotwantskitty`);
  2. the game's own sprites: while they are drawn, put `PortHooks_canvas(w, h)` in the place of the camera's buffer, show
     `PortHooks_canvasPicture()` below, and let the stylus be the mouse in it with `PortHooks_touchStage` (`anodyne`, `levelup`);
  3. `PortHooks_view(x, y, w, h)`: the upper screen shows only the part of the stage without the panel (`pathfinding`). The
     part may reach past the stage, when the game draws there too (a web page never showed it): 720 x 432 of `growcube`'s world fill the whole screen.
  Use the game's OWN look: its pictures, frames, fonts, colours and cursors (`FlxG_addBitmap` gives an embedded picture; look at the
  original menu first: the plain `<name>_host.exe` shows it). `PortHooks_button` is for demos that have no look of their own.
  A map is readable: it follows the player and can be pulled and made larger (`PortHooks_map`, `MapView_zoom`).
  A picture the game itself asks for MIRRORED (`loadGraphic(x, true, true ..)`) gets a key of your own: `FlxG_addBitmap(x, false, false,
  "port x")`. Some Flixel versions give null for the mirrored picture when only the plain one is in the cache: Snailiad fell at the start
  of its story, from empty saves only. So play the lower screen from empty saves too (`tests/plays/lower_screen`).
  No speed code here: what makes a game faster goes into the engine, for every game.
  Also: `PortHooks_picture`, `PortHooks_textBox` (lines split between words), `PortHooks_start` (a title that waits for a click),
  `PortHooks_embedPicture` (one of the game's pictures by its [Embed] name, read once: never `Embed_bitmapData` each frame, it
  makes a new copy every time) and `PortHooks_pictureFrame` (one frame of an animation strip; Kingdom's title: its campfire). An
  action that changes the menu is done after all of it is drawn, else one half picture is seen. At most 64 areas for one picture.
* `PortHooks_lens(dst, most, active)`: the lower screen as a lens over the stage, for games played with the mouse in one large
  scene (`samorost1`, `lume`: their whole `PortHooks_drawBottom`). Stylus: the mouse; X / B or the D-pad: closer, farther;
  Circle Pad, C-stick: move; L / R: the whole and back to the last close-up; Y: the whole. `most`: how many times larger at
  most. `active` false: a menu has the screen and the keys. `PortHooks_lensPart` says which part of the stage it shows. The
  part is drawn again from the stage's own draws (Stage3D too), so it is sharp, not an enlarged copy.
* `PortHooks_stage3dShape(field)`: a game that is ONE Stage3D picture (Starling) gets its depth from a grid of shifts
  (`Stereo_field`, `Relief_shifts` reads one from `port/depth/<name>@<rows>.png`): the right eye is the left picture bent.
* `PortHooks_layer(object, &depth)` is asked before each wrapped draw (a sprite, text, button, tile map): -1 out of the
  screen, 0 on it, +1 far away; return false for what the lower screen shows already. Nothing else is needed:
  `port.json` `"layers"` names the generated functions to wrap, e.g.
  `{"file": "FlxSprite.c", "function": "FlxSprite_draw", "stereo": true}` (`tools/port_layers.py` writes a small
  wrapper that asks the hook and calls the generated `__base`; `"stereo": false` keeps the depth out of the draw).
  Rules: the left eye is the original picture; what is drawn over another thing is never behind it.

Look at `ezplatformer/port/common/PortHooks.c` (short) and `flxteroids` (a radar). Other Flixel versions: wrap the draw
function in the game's `port/` (`fearless/port/common/FlxSprite.c`). Check both eyes on the PC:
`<name>_host_port.exe --assets romfs --out DIR --frames 1001 --png-every 100 --stereo 8 --script play.txt` writes
`frame_N_top.png`, `frame_N_right.png` and `frame_N_bottom.png`.

### 7.3 3D for a game seen from above, and for one picture

Layers are enough for a game seen from the side. Seen from above, floor, walls, trees and people are in one map or one layer:
with one depth for each layer a tree is a sticker on the floor. Two general parts of the engine, `anodyne/port` is the example:

* **The map in relief** (`platform/common/relief.h`, `Relief_draw`): every ROOM of the map has a depth map, one value 0 .. 255 for
  each pixel, and the whole room is drawn as one picture, so a wall or a cave goes over the edges of the tiles. It needs a callback
  for the tile at a place (give the tile that is SEEN: in Anodyne `_data` is not it for some doors) and the sheet. The depth maps
  are made by `tools/pictures/relief.py` from pictures of all rooms (iw3, Depth Anything V2; the PC only): `solve` finds the floor of each room and
  one scale for all of them, `room_heights` puts in what the game knows. The game's own script gives the rooms and says
  what is floor, wall, door, water and a hole (`anodyne/port/make_heights.py`).
* **Everything grows out of the floor.** The model knows that a tree is near, not where it stands: used alone, trees and walls float. Seen from
  above a thing is drawn upwards from its foot, so its foot is on the floor and each row above it is nearer by the same `rise`
  (3/16 of a pixel of shift). The sprites use the same number, so a tree, a wall, a villager and the player stand alike. An opening in a wall
  (a cave) is at the floor at its foot and goes in above it.
* **Where a thing ends** is in the tiles: a rock is painted over a floor tile, `painted_floor` finds that floor around it and `feet` the
  place where two things only touch (two rocks, a rock before a cliff), or the upper one floats. `repeated` finds the pieces of walls and
  hedges: they are as high as a tile, not as they are long.
* **What only the game's script can say** (look at `WALLS`, `SKY`, `SEA`, `ABYSS`, `ROOF` in Anodyne's): a sea that is a wall for the game's rules, the
  sky, the black around a platform (the model takes all three for something that stands), leaves that hang over everything (`roof`).
* **Look before you believe**, each of these was wrong in only one or two areas: `relief.rooms_sheet` (many rooms: picture | model | heights in
  colours) and `relief.tiles_sheet` (what each tile was taken for: floor, wall, below the floor, the floor painted in it). Anodyne's script
  has them as commands: `python port/make_heights.py look`, `tiles FOREST`, and `visit FOREST_04_07` or `visit doors`: those rooms in the
  game itself, both eyes.
* **What stands on it** (`Stereo_stand(ground, rise, nearest)` .. `Stereo_lie()` around the draw call, inside `Stereo_enter`): the
  feet have the depth of the ground (`Relief_at`), the head is nearer. `ground` is the row of the GROUND under the sprite, not of its
  feet: who jumps or flies comes nearer as a whole, the shadow stays on the floor. What lies flat needs nothing. From 32 rows up use
  `Relief_stand`: it leans without steps. A sprite that is a part of the map (a door, a lid) gets the map's own depth: `Relief_on`.

**One picture in relief** (`Relief_picture` in `platform/common/relief.h`, any kind of game): a large painted picture, or the
frames of an animation, has a depth 0 (far) .. 255 (near) for every pixel. Examples: `snailiad/port` (the story, the endings),
`fearless/port` (the title's forest and house, the good end), and the shortest ones: `blockscometh/port` (title, credits),
`levelup/port` (the story), `robotwantskitty/port` (the end), `kingdom/port` and `anodyne/port` (the titles).

1. `port/make_depth.py` gives iw3 the picture as the game shows it, with what lies behind it, and writes the depth map as a grey PNG:
   `port/depth/<name>@<height of a frame>.png`, the frames below each other. THE DEPTH MAP IS USED AS IT IS: no steps, no smaller
   size (until 2026-12-05 there were 8 steps, and one saw their edges). `port.py assets` packs it into `assets/_depth/`, the game reads it frame by
   frame (packing needs NumPy, `pip install numpy`; `port.py doctor` checks it when `port/depth/` has pictures). You may paint in the PNG. Look at `relief.show(...)` before you go on. For pictures that need nothing special
   `relief.picture_depths(...)` does all of it. Its `flat` is for signs and letters: one depth, or the letters bend. A drawing
   with smooth edges (not pixel art) needs `rim=2`, or its outlines stay behind.
2. In `port/common`, around the sprite's own draw: `Relief_picture(name, frame, w, h, farthest, nearest)`, the draw, `Stereo_lie()`.
   `farthest` and `nearest` are the shifts of 0 and 255 in pixels with the slider at its end, at most 8. Between them every
   pixel moves by its own part of a pixel.
3. The left eye is the game's own draw. The right eye gets a picture of its own, made once for each frame and kept (64,
   but not more pixels than twelve big ones): fades, colours and scale work. The sprite's frame must have the size w x h; another size is drawn flat.
4. What is drawn over the picture must be nearer than `nearest`, what is drawn under it farther than `farthest`.
5. A dark thing in a dark scene sinks into what is behind it (Fear Less!'s monster over the bed: only its head came out).
   Cut it out, show it to the model `relief.alone(frame, mask, tones)` in lighter greys, and give it a range of its own with
   `relief.things(frames, [(masks, depths, farthest, nearest), ...])`: walls, monster, bed.

**The game's geometry and the model together** (example: `microputt/port/make_depth.py` and `port/common/PortHooks.c`, a SWF timeline
game, 2026-12-18). Microputt's course is one rendered picture, but the game knows its shape: a plan of levels that it asks with
hitTestPoint, and the formula that turns the plan into the picture. So:

1. The game writes what it knows once, on the PC (`geometry_dump`: the formula's numbers and every level's plan pixels, asked with the
   game's own hitTestPoint). `make_depth.py` puts each level's top and its sides (down to the level below) into the picture with that
   formula, the nearest seen: the floors have exactly the ball's height. The model (iw3) then adds only its small differences (its depth
   less its own smoothed form, scaled to the shape by a straight line), so it brings the tubes and rims and cannot move a floor.
2. A timeline game's draws get depths through `port.json` `"layers"` on `SwfShape_renderContent` (and `TextField_renderContent`,
   `Bitmap_renderContent`); `PortHooks_layer` finds the child of the document the drawn object belongs to (its `_parent` chain). It may
   begin a picture in relief for that one draw (`Relief_picture`): the wrapper ends it. While 3D is on, a clip's still children are not
   made into one picture (`DisplayObject.bakeOff`), which would have one depth for all of them.
3. Pieces of the picture that the game draws again over what stands before them (Microputt's `var`: the walls in front of the ball) get
   the same depth map at their place: `Relief_part(name, frame, w, h, x, y, ...)`.
4. What stands on the picture (the ball, its shadow, the flags) gets the depth of the map at its foot, `Relief_shiftAt`, a little nearer;
   the texts and menus are before all.

It is for large pictures with painted depth. A sprite of 30 pixels has none that the model can see; flat silhouettes neither
(the strips of forest in Fear Less!'s run): their layers are enough.

Where the depth maps do not help (tried 2026-12-04 with two pictures of 12 games): seen from the side the model finds the layers
that `port/` has already (KingdomGen, LevelUp, Snailiad, Canabalt); flat colours and thin bricks on black give it nothing
(Mode, EZPlatformer, Pathfinding, Robot Wants Kitty). It sees large painted pictures well: Snailiad's story, Fear Less!'s title (one picture in relief).

**The shape of a body** (`Stereo_field(&field)` .. `Stereo_field(NULL)`, `flash/flash.h`; the example is `growcube/port/common/depth_of_cube.h`). For
flat drawings of solid things seen at an angle: a cube of blocks, an isometric room, a road. No model is needed, the game's own places
say where things are. Every place of the picture has its own shift, and each picture drawn under the field is bent by it:

1. One field for the whole body: a grid of shifts (static: read when the frame is drawn) with its lines on the edges of the blocks, found from what is
   drawn there now, made again only when a block changed. Neighbours share their edges, so no gap opens, and one picture of many blocks works too.
   Past the outline the faces go on in a straight line, or the outline bends.
2. What lies on it (water, a logo, a road sign's paint) is drawn under the same field.
3. What stands on it (a person, a tree) is one thing for itself: a plane (`grid` NULL) with the shift of the field under its foot, a little
   nearer upwards. So nothing floats. **In pixel art without "nearer upwards"**: one shift for the whole of it (`perX`, `perY` 0), or a trunk
   one pixel wide breaks where the shift goes on to the next pixel.
   What is fixed to a body (a roof on a wall, a window, a door) does not stand: it has the planes of that body.
4. Speed (measured in Azahar, the late game of GROW CUBE: 150 ms a frame for the right eye, then 25): change the field's `version` only when the
   grid changes, then the cut pieces are kept. And give a box its own field: `planes` 3 with the shift of its top and its two sides in
   `plane`. That is three pieces with sharp edges, where a grid has hundreds. So draw a ROW of equal blocks as one picture of one box.
5. Only upright pictures are bent, a turned one moves as a whole. Shifts are pixels of the stage at a slider of 8; mind the scale of the view.
6. The same draws with and without 3D (do not choose the pictures by the slider), or the left eye changes.
7. **Pixel art: `crisp = true` in every StereoField** (mistake 84). Without it the right eye is smoothed between pixels.

**Objects of a display list or a SWF timeline.** Any DisplayObject has `stereoDepth` (NaN: none; -1 out .. +1 behind), and its children go
with it. In an AS2 movie `PortHooks_movieDepth("BG", 1)` gives it to a clip of the root by its name; false: no such clip now, so say it every
frame (`sm63/port/common/PortHooks.c`: sky, far course, near course, course; texts and the score stay at 0). A textured triangle of a 3D scene
takes the shifts of its corners from `Stereo_face`. Set `Stereo_wanted = true` at the start of the game: the right eye's picture needs 375 KB
of video memory, and when it was asked for at the first depth, pictures had taken all of it (Super Mario 63: no 3D, one note in runtime.log).

Proof for all: the LEFT eye is the picture without 3D, pixel for pixel: `python tools/pictures/compare_pictures.py eyes [--only game] [--script file --frames N
--every N]`, after `port.py host`. It says too in how many frames there is 3D at all (it must be all of the play) and how many *mixed pixels* the
right eye has: colours that the left eye has nowhere. In pixel art that is next to none. Look at every KIND of room, not at one. It also makes `out/compare/eyes/<game>.png`: left eye | right eye | red/cyan. Look at it.

### 7.4 A game's texts and languages (port/lang)

A text is named by its PLACE in the code, never by what it says (2026-12-10; the old port/texts.json searched for the
words). One system does two jobs: the console's wording of the game's own English ("SPACE BAR TO START" names the
console's button), and other languages the player chooses on the lower screen. It is for games without a language
system of their own; one that has one (Anodyne) keeps it for its languages and uses this only for its key names.

`<game>/port/lang/`:

- `en.json`: the console's wording, always used. `<code>.json` (`fr.json`, `tr.json`...): a language, on top of en (a
  text a language does not name is en's, then the game's). `"name"`: the language's name in itself ("Français").
- `"code"`: `{"<Class>.<member>#<n>": "text"}`: the n-th string literal (from 1) of that function or variable, in the order
  of the code (`"a" + "b"` is one). A getter is `get_<name>`, a setter `set_<name>`. `{"whole": "text"}` replaces the whole
  `+` chain the literal starts (a text made at run time: Fear Less's `" Jump: " + key`). In it `{1}`, `{2}`... are the
  chain's parts that are not literals, in the code's order, each worked out once (as3rt.c NativeText_langParts): Snailiad's
  `"Hiya, " + name + "! ... press \"" + Player.JUMP_KEY + "\"!"` is `"Hiya, {1}! ... press \"A\"!"`, the name kept and
  the key name, which the game makes at run time, written out; a language puts `{1}` where its word order wants it.
  `{{` is a `{`. `port.<name>`: a text of the
  port's own lower screen, `PORT_TEXT("name", "text")` in port/common/*.c (platform/flash/port_hooks.h).
- `"keyboard"`: the same as `"code"`, for a machine with the keyboard and the mouse the game was written for (the web
  build, 5.3): it comes first there and is not used on the console. A language names its keys there as the game does
  (`"Appuie sur X"` where its `"code"` says `"Appuie sur A"`); en.json mostly names the port's own texts there
  (`port.<name>`: Canabalt's "A or a touch" on the console, "X, C or a click here" on the web), since the game's own
  English already names its keys.
- `"data"`: `{"<file under assets/>": {"<XML path>": "text"}}`: an element's text in a data file the game reads (LevelUp's
  dialogue), the path as `data/scenes[1]/scene[2]/event[1]/speak[3]` (the n-th child of that name, from 1).
- `source.json`: the code's text of every id the tables name. `port.py lang-scan` writes it, and
  `build/translated/lang_scan.json` with every text of the code and of the data files and its id (what a table can name).
  When the game's code changes, an id whose text is no longer the one in source.json stops `port.py gen`: look at the
  translations again, then lang-scan.

How it works: as2c turns each named literal into `NativeText.lang(id, text)` (tools/as2c/lang.py; as3rt.c NativeText_lang:
a sorted table, looked up once per place). `port.py assets` writes `assets/lang/<code>.txt` and, for "data", a copy of the
file with its texts replaced, `assets/lang/<code>/<file>`, which the engine reads in place of the game's (as3_embed_path).
Words drawn inside a picture (LevelUp's title and its "READY!" button) are not texts, and no search finds them:
`python tools/pictures/picture_sheets.py ../<game>` puts every picture of the game on a few sheets
(`build/picture_sheets/`) to look at. Put the language's own copy of the
picture at `port/lang/pictures/<code>/<the picture's path in the sources>` (the same path as in `port/assets/`); it becomes
`assets/lang/<code>/<path>.argb`, read the same way. A language without its own copy uses en's, then the game's. A copy
that replaces no picture of the game stops the build. LevelUp keeps the scripts that drew its copies next to them.
A picture of a SWF's timeline has no file name, only its character (`assets/_swf/249.argb`): its copy is
`port/lang/pictures/<code>/_swf/249.png`. `picture_sheets.py` does not find those yet; Microputt's course (249) was found on
sheets made from `assets/_swf/*.argb`. Its `port/lang/pictures/make_course.py` brands it the way Damp Gnat asks a site
to: it starts from Damp Gnat's own "two tone" course template (no logos; it lies exactly on the game's course), paints it
in the game's own pink and prints FlashPorter's logo and name on the two boxes, in the faces' light.
The fonts get the tables' letters; a letter a font has not got is made from its parts (port.py FontGlyphs: é from e and
´, ı from i, œ from o and e).
A game that draws its words from a picture of 256 letters, one cell for each character code (Naya's Quest:
`bfont[text.charCodeAt(i)]`), has no cell for Ş Ğ İ ı Œ (codes above 255). Draw them in free cells of the picture's
language copy and name the cells in the table: `"letters": {"Ş": 128, "İ": 132}`. port.py (lang_letters) writes that
code in the language's texts in the letter's place; the table itself stays readable. A port text (`PORT_TEXT`) gets the
same codes, so one the engine's own font draws (`PortHooks_text`) should not use those letters. Naya's
`port/lang/pictures/make_fonts.py` draws its accented letters from the game's own (an accented capital goes one row down
and loses a row where two are alike, the accent above it).

The language picker: `PortHooks_languagePicker(dst, x, y, w, h)` on a game's lower screen (port/common/PortHooks.c)
draws one row for any number of languages, `<`, a name, `>`, and returns the height it took. A game only calls it; the
rest is the engine's (platform/flash/flash_port.c), the same for every game:

- The arrows only step through the names; nothing changes yet. While the name shown is not the language in use, it is
  lit and the line under it says "touch the language to change to it" (in that language).
- A touch on the name chooses it: the choice is saved in the data folder (`flashporter_language`, read at every start)
  and the game STARTS AGAIN in the same program, between two frames (restart_game): the sounds stop, the language's
  table and its data files and pictures are read again (Embed_forget), every static variable of the game goes back to
  what it was before the game's first line (as3_statics_keep at the start, as3_statics_restore; as2c lists each class's
  `<inited>` guard in classes.c for it), a new Stage and document class are made, and the old start's objects are
  collected. The saves are files and stay.
- So the game's code needs nothing for it: no "reload texts" function, no second program start. A port's own C state
  (a static in port/common/*.c that remembers a screen or a choice) is NOT put back: keep such state small, or read it
  from the game's objects each frame.
- Measured 2026-12-10 (Azahar, 8 changes in a row): Snailiad's live memory after a restart stayed at 4.5 MB and its
  free heap at ~81.5 MB after the first change; LevelUp's live memory grew 1955 -> 2318 KB over the first four
  changes (each language's letters and texts, once) and then stayed. Not measured on a real 3DS.
- Test it with a script that touches the arrows and the name (the picker's place is in the game's PortHooks.c); a
  title that waits for a touch after each start needs that touch in the script too.

Keep a translated text as long as the English where the game lays it out by hand (a menu column, a padded table). A
literal the game compares (Snailiad's `addOption(...) == "LOAD GAME"`) must have the same words in both places, and a
word used as a key (LevelUp's level names, given to the codex) is not translated at all. LevelUp's said lines are
`Speaker:"text"`, split at ':': a translation has no ':'.

---

## 8. Mistakes that already happened (do not repeat them)

1. **Tiny numbers.** The 3DS CPU turns numbers smaller than 2.3e-308 into 0 (`Number.MIN_VALUE` is such
   a number). A fade never started because of it. Works on the PC, fails on the 3DS.
2. **Drawing with the CPU is far too slow on the 3DS.** Everything goes through the GPU display list
   (`flash/gpu.h`): a camera picture is recorded, not drawn pixel by pixel. A Flash layer change that
   reads a recorded picture back to the CPU costs a full copy.
3. **Shell scripts eat backslashes.** When you generate C code from a shell command, `\n` inside a C
   string can turn into a real line break. Write files with an editor/tool that does not interpret the
   text. A user-wide hook (`~/.claude/hooks/no_heredoc_backslash.py`, in the user settings) refuses such commands.
4. **Render targets.** In `platform/3ds/gpu.c`, textures the GPU draws into are created before
   `C3D_FrameBegin`, and the target is switched as rarely as possible. Switching it for every command
   hangs the console.
5. **Fast on the PC is not fast on the console.** The 3DS CPU is about 50 times slower. A loop that
   looks harmless (a string helper that measures the whole text each call) took 59 s at Anodyne's
   start-up and 0.1 s on the PC. Always read `runtime.log` after the first Azahar run.
6. **Start-up time on the console.** `runtime.log` has a `startup (ms):` line. Azahar reads the SD card
   much faster than a real 3DS, so compare with a log from the console (2026-11-14, real New 3DS:
   0.3-0.7 s from `main()` to the first picture; the rest of the wait is the Homebrew Launcher).
7. **Azahar does not crash where the console does.** A NULL pointer or a write past an array only gives
   a line "unmapped Read32/Write32 @ address at PC x" in Azahar's own log; the game goes on. On the
   real 3DS Luma3DS stops with a crash screen. Read Azahar's log before saying a game works. A Luma3DS
   `crash_dump_*.dmp` from a real console: the faulting address is the `far` register, the code around
   `pc` is in the dump (mistake 13 shows how it was read).
8. **The published game can differ from its source.** Kingdom's shipped SWF has `t > HURT_COOLDOWN`
   where the source says `t <` (farmers never finished walls). Translate the decompiled SWF
   (`original_swf/scripts`, the default) when it exists.
9. **Video memory is NOT empty on the real console.** Azahar starts with zeros. The Homebrew Launcher's
   "Loading..." list showed through the lower screen on the console: a depth buffer still held the
   launcher's values and threw our pixels away. Now the screens have no depth buffer, depth test off,
   and every screen starts black (platform/3ds/screen3ds.h). Azahar CANNOT show this kind of bug: it
   needs a check on a real 3DS. A surface falls back to linear memory when VRAM is full (runtime.log
   says so).
10. **A test that only checks crashes misses missing pictures.** The tiles of tilemapdemo and
    replaydemo were gone and a scan said "passed" (its log even said `not made 21300`). Compare
    pictures: the 3DS top screen with the PC's at the same frame (`tools/pictures/compare_pictures.py azahar`),
    and with approved ones (`tests/golden`).
11. **Test tools can be wrong too.** `azahar_shot.ps1 -DoneText` read the PREVIOUS run's runtime.log
    and stopped the next run at once: every second run looked like a hang. When a failure alternates
    exactly between runs, suspect what one run leaves for the next.
12. **The PC build is not proof of correctness, only of sameness.** tilemapdemo's map was drawn 1 px up
    and left on the PC AND the 3DS (`copyPixels` floored the destination point; Flash cuts it toward
    zero, and Flixel's +-0.0000001 nudge relies on that), so "3DS = PC" and the approved pictures both
    said "fine". It was found only against an independent reference (Flixel's autoTile written again in
    Python). Test T_Pixels now checks the rule. When a player says "this looks wrong", build such a
    reference instead of trusting PC = 3DS.
13. **A test program that crashes only on the real 3DS: check its files first.** The as2c tests crashed
    on a real console in T_Path (Luma crash dump: `pc` in `T_Path_show`, `far` 4, `r0` 0); in Azahar all
    passed. The test pictures were only on the emulator's SD card, so the tile map had no tiles,
    `findPath` returned null and `show(null)` read address 4. Now the test .3dsx carries its files in
    romfs. How the dump was read: header 0x28 bytes, then 23 registers (r0-r12, sp, lr, pc, cpsr, dfsr,
    ifsr, far, ...), then the code that ENDS at `pc`; the code bytes were found in the newest .elf.
14. **The MSVC build does not see a missing prototype.** `gpu.c` called
    `BitmapData_applyColorMatrixFilter` without including `filters.h`: the PC built, gcc for the 3DS
    stopped. `run_tests.py` also compiles every engine and generated file with devkitARM ("3ds compile").
15. **A profiler that stops the console changes the game's clock.** `tools/azahar/azahar_profile.py` stops
    Azahar ~100 times a second; the game counts that time, so the frames inside the sampling window look
    5-10 times slower in runtime.log. Use the profile for SHARES of the time only.
16. **GPU memory runs out separately from the heap.** A game has a 24 MB linear heap (40; 12 MB when the console gives
    64 MB, 81; it was 16 when this was written) (GPU-visible:
    textures, sounds up to 512 KB, stream buffers; platform/flash/main_3ds.c) beside the ~100 MB heap,
    and 6 MB of VRAM for render targets. Snailiad had 100 KB of it left although the heap was fine: a
    hidden 800x480 picture kept in a static held a 2 MB texture. Textures not drawn for 300 frames are
    freed (platform/3ds/gpu.c sweep_idle), and a large picture is cut into power-of-two pages.
    `python tools/texture_budget.py ../<name>` lists the game's pictures by the texture memory gpu.c would
    give each (an upper bound: idle textures are freed, bitmaps made at run time are not in it).
17. **Colour matrices on the 3DS GPU: DOT3 adds up r, g, b only.** Kingdom's night colour (a colour
    matrix on the camera picture) is a command, `GPUCMD_MATRIX`, at its place in the list; the PC plays
    it with the CPU filter, the 3DS with one DOT3 pass per colour channel (platform/3ds/gpu.c
    `color_matrix`). The matrix's offset put into the alpha of `GPU_DOT3_RGBA` was lost (that function
    sums r, g, b only): the night was brighter than the day.
18. **Do not try to reproduce a player's bug by playing again: replay their recording.** A translated game run
    without a test script keeps its last plays in `sdmc:/3ds/<game>/plays/<number>/`: the input and clock of
    every frame, the random seed, the time of day, the save files it began with, and `problem.txt` when
    something went wrong (section 5.1). `python tools/plays.py --game ../x list | replay N | keep N name`.
    Snailiad's death loop and its out-of-memory at frame ~1800 were both found this way in minutes.
19. **A save that is written is not yet a save that loads.** Snailiad's build wrote its save for days,
    but the save held a ByteArray that the runtime stored as an empty object: the title never offered
    LOAD GAME. Test the whole way: save, quit, start again, load. (`SharedObject.flush()` goes
    through NativeFile.writeData: the first write of each file happens at once and can fail with Error #2130; later ones wait in
    memory, the newest text per file, and a thread of their own writes them on the 3DS, so a game that saves 30 times in one frame
    does not stand still. Reading the file, sleep, HOME, the end and a crash all wait for what is not written yet.)
20. **"Buttons do nothing" can be an error in a listener, every frame.** In Fear Less! no button of the
    results screen worked: an uncaught TypeError stopped the frame's listener before the buttons ran,
    every frame; Flash Player goes on, so the only sign was one stderr line. The cause was in the
    translator (a method taken as a value was bound to the class's own function, not the override;
    T_MethodValue). `port.py check` now fails on "uncaught error in an event listener"; find the place
    with `AS3_TRACE_THROWS=2` and `port.py debug` (`--opt`: the optimized code).
21. **The address sanitizer build is not the game's memory system.** Under ASan the collector has no
    small-block pool and no lazy sweep. SplitScreen, Kingdom and Anodyne crashed in the normal PC build
    and ran clean under ASan: a dead BitmapData waited in its unswept pool chunk while the pixels it
    pointed to were already freed. C code that keeps its own list of collector objects asks
    `as3_gc_doomed(p)` before touching what `p` points to. run_tests.py has a `pool` line (a build
    without ASan) for such bugs.
22. **Free memory is not room: read the heap map.** Snailiad's NEW GAME during a loaded game ran out with
    17-34 MB free: no hole of 1-1.9 MB (a tilemap's `_rects`, a collector list). At an OUT OF MEMORY the
    3DS runtime.log now has the heap map (`platform/flash/main_3ds.c` heap_map): the holes by size, the
    largest ones with what is beside them (P pool, B large block, ? other C memory) and a picture of the
    heap. Since 2027-01-01 there is ONE HEAP OF PAGES (`platform/common/pages.h`, `pages_malloc.h`, test `@pages`):
    every block of 4 KB or more, the pool's chunks, the engine's and the libraries' `malloc` too, has addresses of its
    own and any free 4 KB pages under them, so there are no holes; malloc has the small blocks alone. The line
    `large blocks in pages:` says what is free there. A rule that looks for "one piece" in malloc's memory, or puts a block there
    when no page is free, is wrong since then: it only makes the holes again. WHO ONLY WANTS TO KNOW WHETHER THERE IS ROOM asks
    `as3_gc_room(bytes)` (`@gc_room`) and never takes a block to drop it again: while a marking goes on a dropped block stays, so the question
    used up the room it asked about (Battle Panic: 288 MB of questions in one frame).
    PICTURES NOBODY HAS LOOKED AT (`flash/bitmap_recipe.h`) keep the steps that made them, not the pixels. A new function that writes into a
    BitmapData from C is right without doing anything (it paints the picture first), but each picture made that way is painted even if it is
    never shown: give it a step there and a line in `@recipe_ways`. `painted only to be measured` in stderr.txt says that a game found one. The nursery
    does not help here: nothing moves, it only frees young blocks sooner. The collector's own lists grow
    through `gc_table_grow` (the reserve, then a 1 MB table reserve, then a logged OUT OF MEMORY),
    never a silent `abort()` (`@gc_table_reserve`).
23. **E4X `==` compares text, not numbers.** `<flag>true</flag> == true` is true in Flash (ECMA-357
    11.5.1: XML with simple content and any other value compare as strings; XML and XML, XMLList and
    XMLList by content). The runtime compared numbers, NaN == 1: Snailiad read every flag of its save as
    false (a picked-up weapon was gone after a restart) and Anodyne's `xml.@alive == true` too.
    `as3rt.c any_eq` / `e4x_eq`, attributes in `emit.py` (kind "attr"); tests T_XmlEqualsBool,
    T_XmlEqualsE4X. Identity is `===`.
24. **The GPU's two memories run short without an error.** Linear memory (24 MB, 12 in a 64 MB console; 40, 81: textures, short sounds,
    stream buffers): a texture without room was simply not drawn. `platform/3ds/gpu.c` linear_give now
    gives back idle textures, then sounds that are not playing, and tries again; room in holes is put
    together (linear_compact); what still fails is `LINEAR MEMORY FULL` in runtime.log. Video memory
    (6 MB, render targets): a surface not used for 30 frames is parked in linear memory when another one
    finds no room (surfaces_prepare). The memory lines of runtime.log count all of these. To try them:
    `PORT_CFLAGS=-DPORT_LINEAR_HEAP_KB=7168`, `-DPORT_VRAM_TAKE_KB=640`, `-DPARK_TEST=1` (parks all the
    time: the pictures must stay the same). Less memory than one frame draws cannot be helped.
25. **The collector scans its own variables.** A global that holds a block's address keeps the block alive:
    `largeLo`, the start of the lowest large block, pinned that block and all it pointed to for ever.
    Keep a header's address (never the payload's), or empty the entry, or keep the table out of the scan (`AS3_PLAIN`).
26. **One long frame: profile it whole.** (`--frames FROM-TO` samples only while runtime.log is in that stretch.) Sample Azahar until the frame has ENDED (`azahar_profile.py
    --skip 13 --seconds 45`): a window that stopped early blamed the tile map; the mini map's
    `FlxSprite.play` was 57 % of Snailiad's 11 s. `while (i < n) { if (list[i].name == key) ... i++; }` is
    one call now (`emit.py name_search`, `List_seek_site`), and `split` reads short numbers as it goes.
27. **A surface's texture is larger than its bitmap.** Draws past the bitmap's edge stayed in the padding,
    and a smoothed, scaled picture reads half of the next row: one row of KingdomGen had one of two shades
    from run to run. `platform/3ds/gpu.c surface_cmd` clips to the bitmap. When a picture differs between
    two runs of the SAME build, look for memory nobody clears before blaming the change under test.
28. **A picture a game's port/ makes again needs everything the original does after it.** KingdomGen's deep
    water had the scene but not the lights' stamps, the DisplacementMapFilter or PlayState.draw's colour
    matrix. A large rippled surface takes coarser strips (`flash/gpu.h Gpu_rippleStrip`), and a map that
    ends early makes the rest one piece.
29. **A frame is one command list.** Every render target switch ended the list (`C3D_FrameSplit`): one GX
    command each, started through a service call, 32 at most, then the frame had to be ended in the middle
    with the CPU waiting. citro3d writes the frame buffer change (and the write-back of what was drawn) into
    the list by itself: `platform/3ds/gpu.c begin()` only switches. The GPU runs nothing before
    `C3D_FrameEnd`, and that call writes the whole linear heap back: no `C3D_TexFlush` after an upload.
    KingdomGen with 3D: 38 -> 50 fps with the strips written straight into citro2d's vertex buffer
    (`strips_target`, checked against citro2d's own first quad). Not tried on a console yet: if a picture is
    wrong THERE and right in Azahar, build with `PORT_CFLAGS=-DPORT_SPLIT_TARGETS` first.
30. **A bitmap that is written by hand is not "one colour" any more.** `BitmapData_new` marks it `solid`;
    code that fills its pixels through `BitmapData_pixelsNow` must clear that (`pixels_to_replace`,
    `BITMAP_WRITTEN` + `solid = false`). The part unpacked from a palette image kept the mark: a light beam
    became one stretched column as soon as something trusted it (`flash.h BitmapData_rowsUniform`, tests
    `@pack_same`, `@rows_uniform`). Code that writes a whole picture itself takes its pixels from `BitmapData_rewrite`:
    a texture is told which part changed, and what is not told stays old on the console only (Anodyne's floor was the
    room before's). The PC says it: "its writer told ... only: its texture would stay old".
31. **An average of 60 fps can still stutter: read the `slow frame` lines.** Each one has its upload, and
    with `PORT_CFLAGS=-DPROF_EVERY=1` its drawing time by kind. KingdomGen's were the tile map buffer drawn
    anew and uploaded (240 KB), and the ripple map with its strips ten times a second.
32. **A canvas is a GPU surface only once the engine knows it is one.** Until then it is drawn on the CPU and
    uploaded whole, and Flixel makes a new camera buffer at every state (KingdomGen's start: 1.5 s, 0.8 now).
    `flash/gpu.c canvas_early`: a new bitmap that a `Bitmap` shows, of a size that was a canvas before, is one
    at its first draw. `shown`: a big buffer repainted every few frames (a tile map's) is one after two repaints
    (Snailiad: twenty 50 ms frames after each new room). Generated code must be made again for it
    (`port.py gen` or `check`; `build` alone keeps the old `Bitmap.c`).
33. **A minor collection's time is the old blocks and noted places, not the young bytes.** Pathfinding's lists:
    38 ms every 80 frames. `as3gc.c MINOR_WORK_MAX` does it before the work is long; a global table without
    pointers to blocks is taken out of the scan (`as3_gc_skip_root`).
34. **Cull before the work.** Canabalt copies ~1000 tiles a frame that are off the screen; `Gpu_copyOutside`
    drops them with six comparisons (the game part of a frame: 10.4 -> 6.5 ms in Azahar). A `draw()` whose
    picture lands wholly outside its target is dropped the same way (`flash/gpu.c` `draw_outside`, 2026-12-18; its
    gain not measured yet).
35. **`tools/azahar/azahar_profile.py` samples can stand on one function for a long time.** Azahar stops only between
    blocks of code and does not model the cache: use its shares to find candidates, then measure the frame itself.
    `--lines <function>` shows which lines of one function the samples stand on.
36. **Azahar's pictures depend on the desktop.** With its resolution on "auto" the window's size decides how large it
    draws: after a change of the Windows scale the same build gave other pictures in 19 of 22 games (other smoothing,
    the same content). Compare only pictures made in the same desktop, or run the old engine again (2026-12-03).
37. **What a picture costs the 3DS player is mostly its change of texture.** Small bitmaps lie together in shared
    textures, a wide low tile sheet is folded into one, and a quad like the last one is written straight into
    citro2d's buffer (`platform/3ds/gpu.c` SHARED, `folded`, `quad_again`): Mode with 3D 15 -> 5 ms a frame (Azahar,
    2026-12-03). `gpu_prof 1` in a test script tells the player's time by kind.
    Smoothed pictures up to 192 pixels have shared textures of their own, with their edge pixels once more around them, and a
    small one that does not change may lie in several (`edge_spot`): GROW CUBE with 3D 12.3 -> 7.7 ms a frame (Azahar,
    2026-12-18). A picture that is drawn both smoothed and not keeps a texture of its own.
38. **A canvas the game reads or writes pixel by pixel stays on the GPU.** What was recorded so far is played in the middle
    of the game's frame, the picture is read back once, and the game's pixels go into the surface as one picture
    (`flash/gpu.c canvas_now`): Anodyne's fade over its title 67 -> 14 ms a frame (Azahar, 2026-12-03). Only while nothing
    was drawn onto the stage picture or a camera view in that frame, and the pixel loop itself stays CPU work. Where that
    is not possible the canvas goes to the CPU for a while and comes back (`quiet_again`). `canvases played early` in
    runtime.log counts it; `is drawn on the CPU again` names a canvas that had to leave.
39. **Video memory (6 MB) that holds nothing.** A render target has no memory for its empty rows (`platform/3ds/gpu.c
    tex_rows`; 400x300 is 608 KB, not 1 MB; the width is still a power of two), the lower screen's picture and the right
    eye's screen are made when a game first uses them. Split Screen 1.0 -> 3.1 MB free. When memory is short a canvas is
    drawn on the CPU: with 2.3 MB taken away Split Screen never reached 55 fps. `PORT_CFLAGS=-DPORT_WHOLE_TARGETS` gives the
    empty rows their memory back, to compare on a console.
40. **The linear heap is 24 MB** (textures, sounds): Fear Less! had 1.8 of 16 left, and every game 38 MB or more of the
    ordinary heap (2026-12-03). A game with much larger objects may want less: `PORT_LINEAR_HEAP_KB`.
41. **3D: look at both edges of the right eye.** The shift of a layer uncovers the picture's edge; the engine fills it
    (`flash/gpu.c stereo_extend`), also in a game's canvas since 2026-12-03: a game's `port/` must not do it as well, a
    translucent layer is then drawn twice there (KingdomGen's haze). Not filled: a layer that is only a little wider than
    the screen and whose outer columns are empty (KingdomGen's water, its own `port/common/FlxSprite.c`). The PC shows the
    right eye: `<name>_host_port.exe ... --stereo 8 --png-every 300` writes `frame_N_right.png`. To add depth to a game:
    a depth for each layer around `FlxSprite_draw` (`fearless/port/common/FlxSprite.c`); what is drawn over another
    thing is never behind it.
42. **A bitmap of one colour never needs a canvas of its own.** `FlxCamera.fill` copies a helper bitmap over the camera
    picture; it became a surface (video memory, two changes of the render target and a whole picture a frame): Fear Less!
    13.9 -> 8.0 changes a frame with 3D (Azahar, 2026-12-03).
43. **A member read by name is only fast while its place sees one class.** Robot Wants Kitty's state walks 2200 objects twice a
    frame (219 enemies, each with an emitter and 8 particles) and asks each for `exists` by name; three of ten had another class
    than the one before, and each of those was a search by text: a quarter of the frame in Azahar. `as3rt.c siteWays` remembers
    the other classes of a place, `dyn_bool_site` reads a Boolean without an Any: 13.9 -> 10.2 ms of game a frame (2026-12-03).
44. **`x is T` of an untyped x: not everything has a class at its beginning.** A class, a Point and a Rectangle have not.
    `TweenMax.to(SomeClass, ...)` asks `target is TweenCore`: Fear Less!'s BACK buttons crashed (as3rt.h `any_to_inst`).
45. **Press every button of every menu once.** The fault of 44 stood in a game that scripts had played for 5000 frames many
    times: none of them ever went back from a menu.
46. **A picture the PC draws can be wrong where the console's is right.** The PC's player cut turned pictures to an upright box
    (FlxBloom's squares, FlxTeroids' shots): look at a PC picture of every game after a change of `play_image`.
47. **A whole pixel of the game must land on the same pixels of the screen in both directions.** Lines were ragged and small
    letters unreadable on a New 3DS (Canabalt, Hello World, Save Demo), not in Azahar: quads lay on half pixels, and the console's
    rounding is not the emulator's. `platform/3ds/gpu.c middle()` rounds the place of the picture.
48. **60 fps in Azahar is no proof for the console.** The log of a real New 3DS showed about 30 where Azahar had 60: a frame waited
    for a second screen refresh although its picture had been shown (`main_3ds.c end_frame`). Claim a speed only with the log of
    a console; the recordings in `sdmc:/3ds/<name>` bring both its times and the play itself (5.1).
49. **3D: a buffer on the way to the screen is never shifted inside.** A tile map that repaints its buffer now and then had the
    shift twice in those frames: Snailiad trembled while it scrolled (`flash/gpu.c shift_of`, test `@stereo_helper`). And beside the
    tile at the picture's edge comes the same tile, not the next one of the sheet (`tile_extend`, `@stereo_tiles`): the yellow
    and green column of Robot Wants Kitty.
50. **Two maps that make one wall have one depth.** Snailiad's front map hides secret ways and goes on in the back map: with a
    depth of its own a gap opened between them. Look for such pairs before you give a layer a depth.
51. **Much made in one frame fills the memory with dead small blocks.** LevelUp stopped on the console: two frames that compose
    its music made 900 000 small blocks, the pool grew over the place malloc needed, and 4 MB in one piece were not left with
    17 MB free. The collector now runs inside such a frame when little room is left in one piece (`as3/as3gc.c
    burst_without_room`).
52. **What is enlarged is asked from the target, not from the source.** An enlarged text had one dot for each pixel of its glyphs
    and holes between them (Fear Less!'s "loaded 100%" in a sprite of scale 2; `flash/text.c`, test `T_TextGrown`). Look at the
    loading screen too, not only at the game.
53. **A large piece of memory is the first thing that is missing.** LevelUp computes a song of 10 MB: the console stopped on
    "out of memory" with 49 MB free, the largest hole 1 MB. A ByteArray of 128 KB or more is in pages of 64 KB now
    (`as3/bytes.c reserve_pages`; its `data` is NULL then: read it with `As3Bytes_copyOut` / `As3Bytes_get`), and what finds no
    place in the heap goes to linear memory before a collection is forced (`as3/as3gc.c`). Free memory says little: look at the
    largest hole in runtime.log. A measurement on the PC proves nothing here, its memory never has holes.
54. **What takes the original a second may take the console half a minute.** First ask whether the result is always the same:
    then it is made on the PC, by the game's own code (the songs above: 88 ms instead of 16 s in eleven frames, Azahar 2026-12-04).
55. **An untyped local costs a look-up at each use.** as2c gives it a type when all its values show one (`emit.py
    type_null_locals`, `type_value_locals`). A hot loop in `generated/game/gen` that still has `dyn_...` or `Any` in it is work for
    the translator, not for a hand edit.
56. **A tile map's CSV is read as numbers, not as a million pieces.** `row.split(",")` whose pieces the program only reads as
    `uint(a[i])` (int, Number) gives the numbers at once (`emit.py split_numbers`, `as3rt.c as3_split_nums`), and the loop that pushes
    them onto `_data` is one copy (`push_numbers`, `List_pushShorts`): every Flixel's `loadMap`. A pattern that does not fit exactly
    stays as it was. Snailiad's world setup 11.1 -> 5.0 s (Azahar 2026-12-04, with the save: `azahar --keep-saves`; without one
    the new game does not set the world up in that script).
57. **A game opens all its sounds at the start.** One file opened for each costs more than what is read from it. `port.py assets`
    writes the header and coefficients of every .dsp into one list (`romfs/_made/sounds.idx`), and `platform/3ds/media.c` opens
    no file to load a sound. Short sounds (up to 256 KB) are then read ahead by the reader thread, one at a time; a longer one
    is read when it is played. A sound that is not in the list is read from its own file. `build` does not run `assets`: after a
    new sound run `assets` first. runtime.log's "sound:" line says how many were read ahead.
58. **An XML read by index needs no lists.** `x.child(n)[i]` and `x.child(n).length()` in a loop made a list of all children each
    time; they are `Xml_childAt` / `Xml_childCount` now (`emit.py xml_lists`, test `T_XmlLists`). With 57: Anodyne's start 1950 ->
    646 ms (Azahar 2026-12-04, frame 13).
59. **The same text is often read again and again.** LevelUp takes its 885 KB level out of the program and parses it eleven times
    at the start. From the second time on an embedded file and the tree of an XML text (4 KB to 1 MB) are kept weakly and copied
    (`as3rt.h AS3_AGAIN`, test `T_SameAgain`): the program gets its own copy, and the collector may drop the kept one.
60. **Look at the data when a fast path is not taken.** 56 did nothing for LevelUp because its rows begin with a space and a tab;
    `as3_split_nums` drops spaces around a number now, as `Number()` does (`T_SplitSpaces`). `a.push(new Rectangle(x, y, w, h))`
    keeps the four numbers in the item until it is read (`emit.py push_rect`, `T_PushRect`). With 57 to 60 LevelUp's level start
    went from 3274 to 1636 ms (Azahar 2026-12-04, frame 734); what is left is spread over many things.
61. **`left`, `top`, `right`, `bottom` of a Rectangle in an untyped variable** read as undefined until 2026-12-04 (`as3rt.c
    rect_edge`). A value computed by the engine struct's getter needs its own case in `dyn_get` and `dyn_set`.
62. **One frame of seconds in a console's log may be the Rosalina menu.** L + DOWN + SELECT opens Luma3DS's menu and the program
    stands still until it is closed; the time is then in any part of that frame (game, gpu play). Six recordings of 2026-12-04
    had one such frame of 4 to 6 s, each where play.txt has the three buttons down. Look there before looking for slow code.
63. **A method called on an untyped value must exist by name too.** `images[i].colorTransform(..)` and `letters[i].rect` on a
    BitmapData in an Array did nothing or crashed: the engine's classes had no members by name (`flash.c bitmapDataMethods`,
    test `T_DynBitmapData`). A silent no-op had even been recorded as a test's expected output (`T_NurseryBitmap`): when an
    expected value changes, work out by hand which one Flash gives.
64. **A game that draws everything itself is slow through its drawing calls, not its logic** (Naya's Quest, no Flixel:
    11 fps -> 57). Read "drawing by site" in runtime.log and take the line with the most ms or calls. Each of these was one:
    shape strokes written pixel by pixel kept the canvas on the CPU (`Graphics.strokeRuns`); a letter stamped into a small
    bitmap and painted with `ct.color` made a texture per letter (`flash.c paint_view`, `copy_as_stamp`); `draw()` with
    colour offsets baked a layer on the CPU each frame (a white copy of the source with the colour as the tint); a slanted
    line was a command every 2 px (`raster.c GraphicsRaster_strokeLine`: one repeating piece, drawn along it).
65. **A bitmap the engine keeps to draw from is packed while it is idle** (`BitmapData_packIdle`): its `pixels` are NULL then.
    Call `BITMAP_PIXELS` before using the block. The letters of a title vanished only after a while, and under collector stress.
66. **A scripted run does not reach the slow rooms.** The test script ran at 60 fps; the user's own play fell to 37 in later
    rooms. Copy their recording (`sdmc:/3ds/<name>/plays/N/play.txt`), put `realtime 1` first, run it with `azahar --script`
    and compare the two runtime.logs by the same frames (`python tools/runtime_log.py compare`). When the SAME game is open in another Azahar window the
    script refuses, and the log you read afterwards is the player's, not yours (other games' windows do not matter).
67. **A SWF's timeline shows Flash rules the code never exercised** (Microputt): a faded splash with
    `mouseEnabled = false` must let the tap through; a placement's blend mode ("screen" over a white panel) must be
    applied to the pictures in its sprite; `htmlText +=` starts a new paragraph; classes named like C or POSIX
    functions (`if`, `link`) must be renamed. Tap every button and open every panel on the PC before calling it done.
68. **A new class of the SWF is linked only when something names it** (sounds made by `getDefinitionByName("thud1")`):
    `SwfSymbols` names every SymbolClass entry, and the platform starts it before the document class.
69. **A vector rule broken in the picture tool is a game rule broken** (Microputt's walls are strokes): `swfdraw` closed
    every open line, so a wall that is not in the SWF held the ball in the first area. Flash closes fills, never lines.
    When a collision is wrong, draw the level's shapes with the ball's traced path on top and look.
70. **The PC pictures do not show what the 3DS GPU draws.** A skewed matrix (a turned child of a squashed clip: the
    aiming arrow) was right on the PC and wrong on the console: C2D_DrawImage only turns and scales. Compare the same
    frame with `python tools/pictures/compare_pictures.py azahar --only <game> --frame N` while the thing is on screen.
71. **A timeline that holds every placement of every frame is gigabytes** (GROW CUBE: one clip of 1029 frames with
    up to 820 placements each, 38 MB of file, 400 MB to 2.5 GB live). `timeline.bin` version 2 holds only what a frame
    changes (`tools/swftimeline/README.md`); `SwfClip` makes the next frame from the changes. Look at a new game with
    `FLASH_CENSUS=1` on the PC run (what the live heap is made of) before the console does it for you.
72. **A fill outline that comes in pieces is not closed by the file** (GROW CUBE's bevelled button tiles): the edges of
    one fill style can be several open pieces; `swfdraw/shape.py join_pieces` joins them end to start. Without it the tile
    was drawn as a grey triangle.
73. **A mask layer of the timeline (clipDepth) is never drawn, also when it masks nothing** (GROW CUBE's black slab in the
    first frame): `DisplayObject.setMaskLayer`.
74. **A strict translation stops at a call no class defines** (Naya's Quest calls an `init()` that nothing has): the
    game's `port.json` says `"translated": {"allow_undefined": ["init"]}`. Use it only after reading the call in the
    SWF's code; never to hide a missing engine function.
75. **A SWF's frames start sounds** (`StartSound`, GROW CUBE's effects): `swftimeline` carries the MP3 of every sound a
    frame starts, `tools/port.py assets` makes the `.dsp` as `_swf/sound<id>.mp3`, `SwfClip.show` starts it when the frame
    is entered. MP3 only; an envelope and in / out points are left out.
76. **A scene of hundreds of pictures costs the CPU, not the GPU** (GROW CUBE's cube: 790 bricks, each a clip: 66 ms a
    frame in Azahar, 10 fps of 21). `SwfClip.draw` cuts a big clip's children into runs of 8; a run that looks the same
    for four draws (`DisplayObject.sigOf`, a number made of places, frames, colours: Numbers, an `int()` is a `fmod` on
    the console) is drawn as ONE picture: 68 commands instead of 800. The runs keep their pictures when children are
    added or taken at the end (the game does it all the time: people, effects; a reset of every run at each change cost
    51 pictures made again, back to 10 fps). Only plain pictures and clips of them take part (text, bitmaps, vector
    drawing, filters keep the old path: `sigBad`). Measured by replaying a player's recording in real time (guide 5.1,
    66; the scripted test only touched the items): 9-10 fps -> 17.5-21 fps in Azahar, idle 40. Tried and worse: waiting
    longer before a picture is made (10, or doubling after a short-lived one: walking costs more than baking), runs
    of 4 (more GPU commands), runs of 16 (the whole run is made again for one brick). Azahar's times are a PC's: the
    console will be slower, so measure again on one.
77. **A game that came as a preloader plus a game class** (Big Pixel Racing: `PreloaderCPM` waits for ADDED_TO_STAGE in
    its constructor, `Main` the same): a document class gets ADDED and ADDED_TO_STAGE ONCE, after its constructor
    (`DisplayObjectContainer.documentReady`, called by `flash_port.c`); `stage` already works inside the constructor. Before,
    the game stayed black with no message: `AS3_TRACE=1` shows the `trace()` lines of a PC run (a quiet host prints none),
    `--tree N` the display list.
78. **An obfuscated SWF is exported with `-config autoDeobfuscate=1`** (`ffdec-cli -config autoDeobfuscate=1 -exportembed
    -export script <dir> <swf>`): Microputt and Big Pixel Racing had 11 parse errors and 42 TODO without it (`§§push`,
    loop labels), none with it. Read `gen_report.txt` after the first `gen`.
79. **Names**: two classes whose names differ only in case (Box2D's `b2ContactListener` and a game's `B2ContactListener`)
    get case-coded macro and file names, and a class of the empty package with the same simple name as a package's
    (`MuteButton`) keeps the plain name while the other gets its package in its key (test T_ClassNamesCase,
    T_ClassNamesSame). The table initialiser is `As3_gameTablesInit` (a game class called `Game` clashed with
    `Game_static_init`).
80. **E4X over a name kept as written**: `xml.namespace()` and `namespace(prefix)` give the URI of an `xmlns` declaration
    (a Namespace is its URI), `attribute(new QName(uri, local))` finds `prefix:local` by it (`Xml_attrQ`), and
    `x..ns::name` / FFDec's `x..this.ns::name` drop the namespace as `x.ns::name` does. Inkscape SVGs (sodipodi:type) need it.
    CDATA inside an XML literal is one token. An element's own namespace does not filter `x.name` (ADAPTATION).
81. **The console often gives 64 MB.** Azahar gives a game 96-124 MB; the user's New 3DS gave the installed .cia of Naya's
    Quest, Microputt, Growcube, LevelUp and Snailiad only the 64 MB region (`application region 65536 KB` in runtime.log;
    ~44 MB of heap, 12 MB of linear memory), though `tools/home/cia.rsf` asks 124 MB, and Kingdom's .cia got 124 MB
    (2026-12-13). Naya's Quest ran in Azahar and was black on the console: out of memory at its first frame, its fonts
    made from dropped 96x96 pictures that views kept alive (flash.c copy_as_view, test @view_temp, 2026-12-19). Before a
    game or an engine change goes to the console, run it in Azahar with the small region simulated
    (`PORT_CFLAGS=-DPORT_SIM_LEFT_KB=56328` at `build`, then `deploy`, `azahar`) and read runtime.log for
    `OUT OF MEMORY`, `found no room` and `LINEAR MEMORY FULL`. Build again without it afterwards.
82. **Big blocks are checked game by game.** Most of what does not fit in 64 MB is one picture held whole, 4 bytes a
    pixel: Big Pixel Racing's `CityBase1` (26.7 MB, more than 256 colours, out of memory at frame 0 with 64 MB), Naya's
    `tiles.png` (2.4 MB), Naya's 1280x960 sprite sheet unpacked whole when cut half past its edge (4.8 MB, fixed in
    `BitmapData_copyPixels`, test @pack_part), FlxTeroids' prerotated sheets (3.6 MB x 3), measured 2026-12-19. For every
    game ported or made faster, list the blocks of 1 MB or more and say where each comes from (AGENTS.md 6.2 step 9):
    `AS3_BIG_ALLOC=1000000` with `port.py run` gives the sizes, `AS3_BIG_ALLOC=<size> AS3_BIG_ONLY=<size>` the call
    stacks. A stage-sized block each frame through `Gpu_playSoftwareView` is the PC's reference player, not the
    console's. A packed bitmap unpacked whole (`BitmapData_pixelsNow` of one with `packed`) is an engine bug; an
    embedded picture read whole (`embed_read_file`) has more than 256 colours and goes into the game's notes with its
    size. Run `port.py run`, not an older exe: an exe built before a fix showed the 4.8 MB block that was already gone.
    Not only big blocks (Super Mario 63, 2026-12-22): the menu's pictures were kept into the course (`SwfCharacter.sweep` drops them now),
    free slots of the small blocks' pool were not used while it grew (`poolTight`, test @gc_tight), and a table that grew with every AS2 call
    (`arguments.callee`) wanted two blocks of 256 KB. `OUT OF MEMORY` with megabytes free means: no such piece in one; read the heap map.
    What the engine does by itself when a block does not fit, in this order, each with a line `no room for a block: ...` in
    runtime.log: the SWF's pictures out of sight are read again later; the large pictures the program made are packed
    (`BitmapData_packUrgent`, test @pack_urgent), and from then on a new large one gets no pixels for a small drawing
    (`flash/bitmap_sheet.h`, test @sheets). `OUT OF MEMORY` after these lines says why each large picture was left ("in work", "hardly smaller", "no room for it").
83. **A file name with a byte over 127 is not found in a .cia's ROMFS** (Naya's Quest on the real 3DS, 2026-12-19). makerom
    on Linux (v0.19.0) writes a UTF-8 name's byte count as its UTF-16 length (`oschar.c` uses `os_strlen`), so its
    RomFS entry for `_assets/59_§6_menu_mp3$….mp3.dsp` has a different name length than libctru looks for; the
    `.3dsx` made by 3dsxtool and Azahar's runs were fine. The sounds.idx header still loaded, then `dsp_ready` could not
    open the file: runtime.log showed `sound: 1 plays, 1 failed, 0 files missing, 0 of 6 read ahead`, Sound.play returned
    null and the game's music class got TypeError #1009 at its first play (black top screen). `port.py cia` now uses
    `safe_romfs`: every file is hard-linked in `build/.../romfs_safe` under an ASCII name with `%XX` for each such byte
    (`as3rt.c as3_embed_path` opens that name first), and Sound.play returns a silent SoundChannel when a sound cannot
    be played (test T_SoundSilentChannel, tools/tests/test_romfs_safe.py).
84. **3D that breaks in pixel art: mixed pixels, and frames without 3D** (Naya's Quest, 2026-12-22). Only the right eye was wrong, so the
    left eye's proof passed. Three causes: (a) a shape's picture was smoothed between pixels: at every joint of two blocks what
    is behind them showed through (dark and dotted lines), and a branch one pixel wide became two dim ones. Now
    `StereoField.crisp` (test @stereo_crisp). (b) Roofs, windows and doors stood on planes of their own, not on their wall's: they came
    apart from it; trees and people leaned, and their thin parts broke. (c) The game draws 40 pictures a second on a stage of
    60: in the frames between, the canvas held one eye's picture, and both eyes showed it: no 3D 20 times a second. Now
    `Gpu_sceneAgain` keeps both eyes' pictures when nothing new was drawn (test @scene_again). In all 130 rooms: 313,719
    mixed pixels before, 4,783 after (PC; what is left is mostly transparent light over the background). Check with
    `compare_pictures.py eyes` and look at the right eye enlarged, in rooms of every kind.
    Azahar's own pictures are not for this count: with its resolution on "auto" it draws larger and `azahar_screen_top_right.png`
    is the average, so an edge moved by half a pixel is mixed by exactly one half. Count on the PC, look at shapes in Azahar.
85. **A large shape painted by the CPU.** A shape with many corners, holes, a picture or a gradient went into a layer pixel by pixel:
    72 ms a frame in Shopping Cart Hero 3, 41 ms in Doodle God (Azahar, 2026-12-23). Now any shape is cut into triangles for the
    GPU (`flash/raster_polygons.h`, test @gfx_polygons), without a setting. What still cannot be (too many
    triangles, a target the GPU does not record) is counted by its reason in runtime.log: `SHAPES PAINTED BY THE CPU`.
