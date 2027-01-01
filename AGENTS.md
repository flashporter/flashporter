# Instructions for AI agents working in this folder

Read this whole file before you change anything. It is short on purpose. When a rule here and your own idea
disagree, the rule wins. When you are not sure, STOP and ask the user; do not guess.

**Scene stalls · read rule 15 before editing.** Films are made ahead of the screen and shown from a queue
([goals §4.12](docs/MIMARI_HEDEFLER.md), results §5.13). Read the `made ahead:` line of the runtime log before you look at a single
slow frame: a `slow frame` line is what the program took, `flash intervals` is what the viewer saw. After a change in the queue look at
pictures of a `realtime 1` run too, the timing log says nothing about them. Never tune engine policy to a game or frame number. This
note grants no permission to resume a stopped task or expand test scope.

## 1. What this is

**FlashPorter** (folder `flashporter`) puts Flash games on the Nintendo 3DS. It does not rewrite a game by hand:
- ActionScript 3: the translator `as2c` (`tools/as2c`) turns the game's own code, with the framework it brings (Flixel,
  Away3D, another library or none), into C, line by line.
- ActionScript 1 and 2: `tools/avm1` compiles the SWF's own actions to C; the player `as3/avm1.c` runs them.
- A game built on the Flash timeline, in any ActionScript: `tools/swftimeline` carries its clips, buttons and sounds over.
- Stage3D (Away3D) is drawn by the 3DS's GPU (`platform/3ds/stage3d_pica.inc`). Starling is put off until the user asks.

That C runs on a runtime: `as3/` (the language), `flash/` + `tools/as2c/lib` + `tools/as2c/lib_native` (the
Flash API), `platform/` (the PC runner, the 3DS and the web).

Each game is a folder next to this one (`../<name>`, for example `../anodyne`), and a git repository of its own.

More detail: `docs/PORTING_GUIDE.md` (how to port, section by section), `audit/OPEN_WORK.md` (what is open);
`docs/AS2C_GENERAL_PLAN.md` is history only.
Read the guide section your task needs before you start it.

## 2. Where you may write: the one table to remember

| Folder or file | Who writes it | May you edit it by hand? |
|---|---|---|
| `../<game>/generated/` | `port.py gen` | **NO, never.** It is thrown away at the next gen. |
| `../<game>/engine/`, `flashporter.lock`, `.github/` | `port.py sync` | **NO, never.** |
| `../<game>/assets/` | `port.py assets` | **NO, never.** |
| `../<game>/build/`, `release/` | the build | No (they are outputs). |
| `../<game>/original/` | the game's author | **NO.** It is the untouched source. |
| `../<game>/port/` | people | Yes, but only for that game's own changes (section 4), and only when the user asked. |
| `../<game>/port.json` | people | Yes, when the task needs it (keys, hooks, screens). |
| `tools/as2c/` (translator) | this repository | Yes: a fix here helps every game. Needs a test (rule 3). |
| `as3/`, `flash/`, `platform/`, `tools/as2c/lib*` | this repository | Yes: fixes for every game. |
| `../flixel-3ds`, `../kingdom-3ds*`, `../_starling*`, `../*starling*` | other projects | **NO, do not touch.** |
| `../_native_backup/` | old hand ports | **NO, do not touch.** |

## 3. Hard rules (never break these)

1. **Never edit generated code** (`generated/` of a game). If the C is wrong, fix the translator, the runtime, the
   Flash layer or the platform, for every game at once.
2. **No rule for one game in the tools.** Never write `if game == "anodyne"` (or a class name of one game) in
   `tools/`, `as3/`, `flash/` or `platform/`. A change only one game needs goes in that game's `port/` (section 4).
3. **A translator or engine bug gets a test first.** Add a case in `tools/as2c/tests/cases` (`T_Name.as` +
   `T_Name.expected`), or, for the Flash layer, the GPU or the collector, a C check (`tools/as2c/tests/c/checks_*.c`,
   run with `run_tests.py --check name`, like `--check pack_part`. PowerShell drops unquoted `@name`). Run it: it must FAIL before your fix and PASS after
   it. Say both in your report.
4. **Before an engine change is called done, run both checks, and both must pass:**
   `python tools/as2c/tests/run_tests.py --all` (all tests) and `python tools/all_games.py check build` (every game; jobs:
   trap 13). They take long, so they run ONCE, at the end of a series of changes, not after each one:
   - while a new game is being ported: only that game's `check`, `build` and Azahar runs, until it is playable and
     fast enough; more engine fixes always follow before then (the user, 2026-12-18).
   - for anything seen (pictures, menus, branding): show the pictures and wait for the user's approval first.
   Never start a second all_games run while one is running: they break each other's builds. Never change a file
   while one runs (trap 18).
5. **Every `if` and `else` in C has braces**, even around one line. `python tools/braces.py --fix` adds them; the
   build refuses code without them.
6. **A change from how Flash behaves gets an `ADAPTATION:` comment** that says why.
7. **No mouse pointer.** Buttons and the lower touch screen replace the mouse; the arrow is never drawn (guide 3).
8. **Speed is measured, not assumed.** `runtime.log` shows the frame rate (guide 5). Speed fixes go in the engine,
   for every game, never in one game's `port/`. The goal is the game's own frame rate (Microputt 30, Big Pixel
   Racing 27, most Flixel games 60), and then a cheaper frame still: room left in a frame is room for what is added
   later (3D, lower screens), so think of it while making the game fast, not afterwards.
9. **Do not write C (or any text with backslashes) through a shell here-document** (`<<EOF`). The shell eats the
   backslashes: `\n` becomes a real line break. Write the file with your editor/Write tool, then run it. A user-wide
   hook refuses such commands; when it blocks you, do not try to get around it.
10. **Never commit, push, tag or create repositories.** The user does that.
11. **Never close an Azahar emulator window you did not start.** Never delete a save file; copy saves before a test
    and put them back after.
12. **Report honestly.** Say what you checked (PC pictures, emulator picture, speed log) and what you did NOT check.
    A real 3DS is never "verified" unless a person ran it there. Do not say "fixed" when you only built it. Mark
    every number as measured or estimated, and say "Azahar", never "3DS", for what the emulator showed.
13. **Downloads need the user's yes**, and deleting anything the user made needs the user's yes.
14. **Verify existing behavior before proposing an architecture goal.** Apply this to recommendations in chat,
    plans and implementation work. Read [the trials](audit/DENENENLER.md), [open issues](audit/OPEN_WORK.md)
    and [architecture goals](docs/MIMARI_HEDEFLER.md). Run `python -B tools/architecture_scan/scan.py` from the
    repository root. Reuse a report from the same review while the source is unchanged. Follow the
    [scanner guide](tools/architecture_scan/README.md) to compare an earlier inventory and revisit affected callers.
    - Record the revision and source digest with the review. Search alternative names and follow the real path
      from caller to implementation, including build flags, platform fallbacks, bundled code and relevant tests.
      Inspect prior attempts and reversions. A keyword hit, a passing isolated test or an empty search cannot
      establish end-to-end behavior. Mark unresolved claims as unknown.
    - In the proposal cite the current implementation, caller and evidence. State what already works, the remaining
      gap, which component would make a different decision, why a past failure is avoidable and how to verify it.
      For a retry name the changed assumption and the regression case. Keep working mechanisms as the baseline.
    - Do not propose existing behavior as new work. Keep a cross-system goal separate from its experiments.
      Close a duplicate proposal without closing the wider goal until its acceptance criteria are covered.
      Keep reports outside the checkout. The scan grants no permission for wider tests or game builds.
15. **For a performance fix, prove the decision and the outcome separately.**
    - Start with the working diff, rule 14 and the last failed comparison. Preserve inherited changes.
      Before editing, state the slow operation, its caller, why it ran then, whether the previous result was
      valid, and what observation would disprove the diagnosis. If unknown, use the existing trace to check
      that fact first. A missing event proves nothing. Keep the investigation tied to the user's symptom.
    - Reproduce one defect with a failing test (rule 3). Change one shared decision at fixed input, capacity
      and quality. Test the case where the work is required too. Before adding a subsystem, demonstrate
      why the current owner or a smaller interface change cannot distinguish the two cases.
    - Compare like builds and inputs. Check neighboring frames, the next scene and the full authorized
      replay for displaced work. Report new stalls and regressions alongside gains. Keep draw time, game
      time and submission gaps separate. Investigate a regression before stacking another optimization.
      Isolate or withdraw your own failed experiment without discarding anyone else's changes.
    - For the two-film investigation use §§5.11–5.12 and 6 of the [plan](docs/MIMARI_HEDEFLER.md).
      Run the documented `--check-gaps` and `--check-peaks` checks on matched logs and retain failures.
      Different builds run once each locate candidates. Require paired repeats and separate visual checks
      before claiming improvement. Keep broader tests and builds within the user's approved scope.
    - Record one line per trial in [the trial log](audit/DENENENLER.md) with build IDs, the decision tested,
      result, regression and reason to keep or reject it. In the handoff distinguish a passing defect test,
      measured playback, and visual coverage. Mark failed or missing checks open. A plan, scan or new
      diagnostic alone does not count as a performance fix.

## 4. How to add something to ONE game (the `port/` folder)

Only when the change is wrong for other games. Otherwise fix the engine (rules 1-2).

| You want to... | Do this | Guide |
|---|---|---|
| Change what one generated function does | Copy that whole function into `port/common/<Class>.c` (both builds), `port/3ds/` or `port/pc/`; change the copy; keep it small. `port.py check` tells you when the original changed (then `override-accept`, only when the user asks). | 7.1 |
| Draw the lower screen, a menu, buttons | Write `PortHooks_drawBottom` etc. in `port/common/PortHooks.c` (see `platform/flash/port_hooks.h` for the hooks). Menus go on the lower screen, not as buttons on top. | 7.1, 7.2 |
| Add 3D depth | `port/depth/`, layers in `port.json` | 7.2, 7.3 |
| Change keys | `port.json` `"3ds": {"keys": ...}`; `port.py controls` suggests them | 3 |
| Change or translate texts | `port/lang/<language>.json` by id (`port.py lang-scan` lists the ids); never edit the game's source text | 7.4 |
| Icon, banner, .cia | `home/3ds/art.json`, then `port.py icon` / `cia` | 5.0 |

## 5. How to do the usual tasks, step by step

Run every command from this folder (`flashporter`).

**Check one game after a change**
1. `python tools/port.py --game ../<name> check` (translates, runs on the PC, writes pictures in the `out/` folder that its last line names).
2. LOOK at the pictures. "CHECK OK" alone is not enough: a black or empty picture is a failure.
3. `python tools/port.py --game ../<name> build` (the 3DS file).

**Fix a bug in the translated game**
1. Find the wrong line in `generated/game/gen/*.c` (read only).
2. Decide: is the translator wrong (it would be wrong for every game)? Then rule 3: test, fix in `tools/as2c`, rule 4.
   Is it only this game's own need? Then section 4.
3. For a player's bug: replay their recording (`python tools/plays.py --game ../<name> list`, guide 5.1), do not
   guess by playing again.

**Before a game is built**: the translator tells what will be slow, missing or unlike Flash on the console: `gen` at its end,
`port.py --game ../<name> faults` alone, `tools/as2c/faults.py` for a `.swf` or a Flashpoint `.zip`. A fault found later by playing gets a rule
there (`tools/as2c/README.md`, "Faults"); no second tool beside it.

**Port a new game**: `python tools/swf2game.py THE.zip ../<name>` makes the folder from a SWF or a zip and prints that scan. Then follow `docs/PORTING_GUIDE.md` section 2 step by step, in order. It is finished only when it is
set up like the others (guide section 2 step 6): its name in `games.txt`, `home/3ds/art.json` with icon and banner made from the
game's own pictures, `port.py icon`, `port.py sync`, and the same repository layout.

## 6. How to check your work

A check you did not do is a check you must not claim. Go from cheap to expensive: the tests, the PC, the emulator.

**6.1 The PC (always first)**
1. `python tools/port.py --game ../<name> check`. It translates, converts the assets, builds the PC program, plays
   the game's test script (`tests/play_translated.txt`, else `tests/play.txt`) and the recordings in `tests/plays/`,
   runs the scenarios (`tests/scenarios/`) and runs under collector stress.
2. Open the pictures in `out/` with your image viewer/Read tool and LOOK: is the screen drawn, are the texts there,
   is the player where they should be? A black, empty or frozen picture is a FAILURE even when it says CHECK OK.
3. `generated/game/gen/gen_report.txt`: every `AS2C_TODO` is a place the translator could not translate. More TODOs
   than before your change = you broke something.
4. A crash or a strange value: `python tools/port.py --game ../<name> debug` (address sanitizer: file and line).
5. Picture tools (all games or `--only a,b`): `python tools/pictures/compare_pictures.py gpu` (GPU path against CPU
   path), `... azahar` (emulator top screen against the PC at the same frame). `... farm --at DIR` (a whole farm run
   against the PC), `... film` (against pictures of the real Flash Player, `tools/pictures/flash_frames.py`). Results: `out/compare/<mode>.md`.
6. Does the test script still reach the part you changed? If not, write a script that does (section 7.2) and say so.

**6.2 The emulator (Azahar), after the PC is fine**
1. `python tools/port.py --game ../<name> build`, then `deploy` (copies the `.3dsx` to Azahar's SD card), then
   `azahar`. Never `azahar` without `deploy`: it would run the OLD program.
2. `azahar` starts its OWN Azahar window, plays the same test script, takes a picture (`out/azahar.png`) and closes
   that window. Options: `--wait 30` (seconds), `--freeze N` (stop at frame N), `--stall 10` (stop a hang),
   `--script FILE`, `--stereo` (3D picture), `--keep-saves`.
3. It puts the game's saves aside and back afterwards. Without `--keep-saves` the player's saves are safe; WITH it,
   copy `%APPDATA%/Azahar/sdmc/3ds/<name>/` somewhere first.
4. Other Azahar windows may be open (the user's, another session's): do not wait for them, `azahar` opens its own
   beside them (the user, 2026-12-22). Never close a window you did not start (no `Stop-Process azahar`, no "kill
   all"). `port.py azahar`: only one run of YOURS at a time. Several at once, each with its own card and settings
   (at 64 MB): `python tools/azahar/azahar_farm.py --games a,b --windows 4 --frames 6000 --mode 64 --farm DIR --out DIR`
   (`--script a.txt,b.txt`, else the game's `tests/long.txt`; 3D on; a table and each run's logs and last screens).
   Use `--mode 64` alone: a console falls to 64 MB at random, so 64 is the target (the user, 2026-12-24); `--plays` plays the
   longest recording. The farm writes the limit into the .3dsx: no build of its own.
   LOOK at the whole play before a game is given to the user: `--every 100` puts both screens of every 100th frame into
   `sheet_*.png`. A picture that found no memory is just missing there; the table of speeds does not show it.
5. Read BOTH logs: `%APPDATA%/Azahar/sdmc/3ds/<name>/runtime.log` (the game: fps, memory, start-up, errors) and
   `%APPDATA%/Azahar/log/azahar_log.txt` (the emulator: an "unmapped Read32/Write32" line is a crash on a real 3DS,
   even though the emulator goes on).
6. Speed: compare `flash fps` in runtime.log with the game's frame rate. A normal test script runs with a fixed
   clock: for real speed put `realtime 1` in the script (guide 5).
7. The emulator is not the console: it is faster at reading the card, its video memory starts empty, it does not
   crash where the console does (guide section 8). Say "Azahar", never "3DS", for what you saw there.
8. **64 MB, always.** Azahar gives a game 96-124 MB, but the console often gives only 64 MB (~44 MB of heap, 12 MB
   of linear memory), even to an installed `.cia` (guide 8, mistake 81). Before a game or an engine change goes to
   the console, run it once in Azahar with the small region simulated:
   `PORT_CFLAGS=-DPORT_SIM_LEFT_KB=56328 python tools/port.py --game ../<name> build`, `deploy`, `azahar`, and look for
   `OUT OF MEMORY`, `found no room` and `LINEAR MEMORY FULL` in runtime.log. Build and deploy again without it after.
9. **Big blocks, for every game.** Passing step 8 once is not enough: one big block can be all that is short. When a
   game is ported or made faster, list every block of 1 MB or more (guide mistake 82):
   `AS3_BIG_ALLOC=1000000 python tools/port.py --game ../<name> run --frames 2400 --png-every 0 2>&1 | grep "BIG ALLOC" | sort | uniq -c`
   (`run` rebuilds first; never run an older exe by hand: it gave a block already fixed). For each size, where it is
   asked: `AS3_BIG_ALLOC=<size> AS3_BIG_ONLY=<size>` with the same command (up to 20 call stacks). Then:
   - asked through `Gpu_playSoftwareView` (`play_one`, `play_image`): the PC's reference player, not on the 3DS; skip.
   - `BitmapData_pixelsNow` of a PACKED bitmap (a whole sheet unpacked to 4 bytes a pixel): an engine bug; fix it in
     flash/, with a test (`@pack_part`).
   - `embed_read_file`: an embedded picture of more than 256 colours, 4 bytes a pixel. Write its size in the game's
     notes and count it against the 44 MB of heap.
   - made by the game (FlxG.addBitmap, prerotated sheets): write it in the notes; it stays while the game holds it.
   On the console's own run: `PORT_CFLAGS=-DPORT_BIG_ALLOC=1300000` with `build` writes the calls of every such block to
   runtime.log (`stack:`, addresses for `arm-none-eabi-addr2line -f -e build/translated/3ds/<name>.elf`): the PC does not
   show what only the GPU's side asks for (Samorost 1, 2026-12-22). After `OUT OF MEMORY` runtime.log also has the live
   pictures by kind (as in their files, GPU surfaces, made by the program...) and the largest ones; `FLASH_CENSUS=1` on
   the PC prints the same. `PORT_CFLAGS=-DPORT_LINEAR_CHECK` finds a write past a block of linear memory.
   Tell the user each block left with its size [measured] and its cause; `FLASH_BITMAPS=1` with `run` lists the live
   bitmaps by size at the end.

**6.3 The real 3DS**:
- **Wi-Fi Dev Loop (`tools/devloop.py` + `tools/devloop_run.py`, adapted from KClough/devloop-3ds):** When the user has
  `/3ds/devloop.3dsx` open on their real 3DS (same Wi-Fi network), any agent can test on real hardware automatically:
  1. Check connectivity first: `python tools/devloop.py ping` (if unpaired, ask the user for the console's IP and
     pairing code and run `python tools/devloop.py pair <ip> <code>`; never commit or log the IP/code).
  2. Run a scripted hardware test: `python tools/devloop_run.py --game ../<name> --frames 180` (or `--script FILE`,
     `--manual`, `--wait 240`, `--clean-remote`). It compiles ONLY `platform/flash/main_3ds.c` with `-DDEVLOOP` into
     `build/translated/3ds/<name>-devloop.3dsx` (NEVER touching `release/<name>.3dsx`), sends it to
     `/3ds/<name>-devloop.3dsx`, runs it, auto-exits after `freeze N` back to `/3ds/devloop.3dsx`, and fetches
     `runtime.log`, `stderr.txt`, `screen_top.bmp`, `screen_bottom.bmp` (plus `crash.txt` + `addr2line` on crash).
     The test build has its own folder `/3ds/<name>-devloop/`: the player's saves and logs stay as they are.
     Writes to the card can get slow (measured: 1 KB in 7.7 s; the cause is unknown), also inside the game (`SLOW CARD` in
     runtime.log): the upload stops by itself then. Do not call a stall of such a run the game's. Games over 100 MB (Anodyne,
     SM63) stay out of runs of many games: alone, for a question only the console answers (the user, 2026-12-31).
  3. Watchdog (`platform/3ds/devloop_watchdog.h`): if a `-DDEVLOOP` test build freezes or crashes, it writes
     `/3ds/devloop.froze` + `crash.txt` and restarts the console. If `play` reports `FROZE`/`CRASHED` or times out,
     do NOT blindly retry — ask the user to reopen Dev Loop, fetch `/3ds/devloop.froze` and `runtime.log`/`crash.txt`,
     remove `/3ds/devloop.froze` after reading, and fix the cause first.
  4. Never ship `-DDEVLOOP` in `release/` builds, never delete `/3ds/devloop.3dsx`, `/3ds/devloop.key`, or
     `/3ds/devloop.ids`, and never run two `devloop` sessions concurrently.
- **Manual SD card / evidence:** When Dev Loop is not open, give the user the `.3dsx`/`.cia` from `release/` and tell
  them what to look at; their logs come back as `runtime.log` and `plays/` from the card (`plays.py --sd E:\`).
  What was tested on hardware can be recorded with: `python tools/build_evidence.py --game ../<name>
  record --where 3ds --result pass|fail --by <who> --note "..."` (`show` lists what the current build was tried on).

## 7. How to write tests

**7.1 Translator and engine tests** (`tools/as2c/tests/cases`)
1. Write the smallest ActionScript that shows the bug: `T_<Name>.as`, a class `T_<Name>` in the empty package with
   `public static function run():void` that prints with `trace()`. Look at a similar existing test first
   (`T_Strings.as`, `T_Arrays.as`, `T_Lang.as`) and copy its shape.
2. Write `T_<Name>.expected`: the exact lines Flash Player prints, one per `trace`. They must be what FLASH does, not
   what our program does. When unsure, run the code in Flash (section 8) or say in a comment in the `.as` why you
   believe it.
3. Put a comment at the top of the `.as`: the date, what was wrong, which game showed it.
4. Run only it: `python tools/as2c/tests/run_tests.py T_<Name>`. It must FAIL. Then fix the tool, run it again: it
   must PASS. Then run all tests (rule 4). Never "fix" a test by changing its `.expected` to the wrong output.
5. A test of one of the Python tools (`tools/port.py`, `game_sync.py`...): a `unittest` file in `tools/tests/`
   (see `test_port_state.py`), run with `python -m unittest discover tools/tests`.
6. On the console too: `python tools/as2c/tests/run_tests.py --all --3ds` runs the same tests in Azahar.

**7.2 A game's test scripts** (`../<name>/tests/`)
- `play.txt`: the input of a PC run, one line per event: `<frame> btn A down`, `<frame> btn A up`,
  `<frame> touch X Y`, `<frame> touch up` (all commands: `platform/common/script.h`). Frames count the game's own frames: in a 30 fps game frame
  600 is 20 s, in a 60 fps game 10 s. It should start the game and press every important button.
- `scenarios/<name>.txt`: a script with `# freeze N`; with `tests/golden/<name>_top.png` the picture at frame N is
  compared with that approved picture. Make a new golden picture ONLY when the user approved how it looks.
- `plays/<name>/play.txt`: a player's recording kept as a test (`plays.py keep N name`); `check` plays it again.
- Write your own throwaway scripts in a temporary folder and pass them with `--script`; do not change the game's
  `tests/` files unless the task is to improve them.

## 8. How to check against the original game and its old sources

The translated game must do what the ORIGINAL Flash game does. When you are not sure what that is, look; do not guess.

- `../<name>/original/`: the author's sources, untouched. `../<name>/original_swf/scripts/`: the published SWF
  decompiled with FFDec. When both exist, the SWF's scripts are translated: the published game can differ from its
  sources (Kingdom, guide mistake 8). Compare the two files of a class when a behaviour looks wrong.
- The SWFs are in `../<name>/original*` or `../_swf_sources/<name>/`.

**8.1 FFDec (JPEXS Free Flash Decompiler) and our own SWF tools**

FFDec is installed on this computer (`ffdec-cli.cmd` on PATH; `port.py` also looks at `%FFDEC%` and
`%LOCALAPPDATA%/Programs/FFDec/bin`). Do not download or update it without the user's yes.

| You need | Use | Notes |
|---|---|---|
| The ActionScript of a SWF, to TRANSLATE | **FFDec**: `ffdec-cli -exportembed -export script ../<name>/original_swf <the.swf>` | Writes `original_swf/scripts/` (the classes) and `scripts/_assets/` (the `[Embed]` files), which `port.py` translates and converts. Only for a new game, or when the user asks to decompile again; never over a folder that exists without asking (move it aside first). |
| To READ what the SWF's code does, or a second opinion on FFDec's text | `python tools/as3export/export_as3.py <the.swf> <out>` (ours) | No Java. Writes FFDec's layout: the classes, `_assets` and the `[Embed]`/`[SWF]` lines. Translates as well as FFDec's text on six games (below), but FFDec stays the source of `original_swf/scripts` unless the user decides otherwise. |
| The truth when FFDec's text looks wrong | `python tools/abcdump/abcdump.py <the.swf> --pcode --methods` (ours) | The bytecode itself. FFDec printed Fear Less!'s `frame = (list = p) ? 0 : 2` as `frame = this.list = p ? 0 : 2`; the bytecode showed it. |
| Pictures, sounds, binary data, texts | `python tools/swfexport/export_assets.py <the.swf> <out>` (ours) | Replaces FFDec's asset export. |
| One shape or sprite as a picture | `tools/swfdraw/draw.py` (ours) | `port.py` uses it first and FFDec only when it cannot draw a symbol. |
| Fonts | `tools/swffont/export_fonts.py` (ours) | |
| The SWF of a game sold as a projector `.exe` | `python tools/projector/extract_swf.py <Game.exe> <out.swf>` (ours) | Reads Adobe's trailer, else searches for the largest whole movie; runs nothing. |
| Change a SWF (remove, replace, list tags) | `tools/swfedit/swfedit.py` (ours) | `--list` writes nothing. |
| Stage3D textures (ATF) for the 3DS | `tools/atf/atf.py` (ours) | DXT, JPEG-XR to ETC1 with mip levels. |
| AS2 / AVM1 games | `tools/as2export/export_as2.py` (ours) | For reading. The game itself is played by the AVM1 player (`as3/avm1.c`), its actions compiled ahead by `tools/avm1`. |

Every one of our tools has a README next to it and a `test_*.py`.

**`as3export` against FFDec** (measured 2026-12-10 on Canabalt, Blocks Cometh, Fear Less!, LevelUp, Robot Wants
Kitty and Snailiad; table in `tools/as3export/README.md`): translated with as2c, our export gives the same class count,
0 parse errors and 0 `AS2C_TODO` on all six, like FFDec's text. Its `_assets` files and `[Embed]` lines are FFDec's.
Canabalt and Robot Wants Kitty, built from our export in a scratch copy, drew the same pictures as from FFDec's text
(`check`: 14 of 14 identical each); the other four were not run. A game's `port/` overrides were made from the C of
FFDec's text: where our text gives different C, `check` stops at the override and the override must be looked at.
So FFDec still makes `original_swf/scripts`. Do not put `as3export` output there or in `port.json` `"src"` unless the
user asks; if they do, move the old folder aside first and run the full `check` of that game.

FFDec makes mistakes too: its `§§push` / `§§pop` lines and some assignments inside conditions are known cases that
as2c reads specially (`tools/as2c/emit.py`, e.g. `ffdec_flag_ternary`). When a decompiled line looks odd, compare it
with `abcdump` before you trust it, and fix the reading in as2c (with a test), never the decompiled file.
- To see the real game run: play the original SWF in Ruffle (a Flash player in the browser), in the built-in browser
  pane if you have one. Some games check the site they run on (Fear Less! needed its own site's name). Compare what
  you see with the PC pictures at the same moment.
- What Flash itself does (a String or Array function, a rounding rule): Ruffle's sources and the Flash API
  documentation; write the answer down in the test (section 7.1).
- The old hand-written 3DS ports are in `../_native_backup/` (zips). They are for READING only (how a screen or key
  was laid out before); never copy their code into a game or the engine, never unpack them into a game folder.
- `tools/flixel_src/2.55` is Flixel 2.55 for the tests; a game's OWN Flixel copy (often older or changed) is the one
  that gets translated with it. Never "update" a game's Flixel.
- Downloading anything (an SWF, a tool, Ruffle) needs the user's yes first.

## 9. Before you say you are done

- [ ] For an architecture proposal, rule 14 is satisfied and the remaining gap is explicit.
- [ ] For a performance claim, rule 15 is satisfied. The comparison covers regressions and states what remains unverified.
- [ ] `run_tests.py` passed (when you changed the engine or translator), with the count.
- [ ] `all_games.py check build`: 0 failures (when you changed the engine or translator; once, at the end, rule 4).
- [ ] Before it goes to the console: an Azahar run with 64 MB simulated, and the big blocks listed (6.2 steps 8-9).
- [ ] You looked at the pictures of the games you changed.
- [ ] A new test failed before your fix and passes after it (when you fixed a bug).
- [ ] After an Azahar run: you read runtime.log AND azahar_log.txt, and you closed no window you did not start.
- [ ] Saves you touched are back as they were.
- [ ] `python tools/braces.py` says 0 without braces.
- [ ] Nothing in `generated/`, `engine/`, `assets/` or `original/` was edited by hand.
- [ ] Your report says what is NOT verified (at least: the real 3DS).
- [ ] Nothing was committed or pushed.

## 10. All commands

```
python tools/port.py --game ../<name> gen|faults|check|build|deploy|azahar
python tools/port.py --game ../<name> sync|verify   engine/ and flashporter.lock of the game's own repository (guide 5.2)
python tools/port.py --game ../<name> override-accept   port/ overrides looked at again: new hashes (only when asked)
python tools/port.py --game ../<name> icon|cia      home/3ds/art.json -> icon + banner; release/<name>.cia (guide 5.0)
python tools/port.py --game ../<name> controls       the keys the sources use and the 3DS mapping they suggest
python tools/port.py --game ../<name> lang-scan      the text ids for port/lang (guide 7.4)
python tools/all_games.py check build                 every game next to flashporter (--jobs: trap 13)
python tools/all_games.py --only kingdom check        some games only
python tools/all_games.py publish                     commit + push of every game: the USER runs it, never you
python tools/as2c/tests/run_tests.py --all            translator tests (all must pass)
python tools/as2c/tests/run_tests.py --check avm1 --check gc_   every C check whose name begins so, under a minute: after each engine edit, before --changed
python tools/as2c/tests/run_tests.py --changed        between changes: only what they can reach (the full run stays the last step)
python tools/as2c/tests/flash_traces/run_traces.py   programs recorded in Adobe AIR against ours (~3 min; its README; not part of run_tests)
python tools/as2c/tests/run_tests.py --all --web      the same tests as WebAssembly in Node.js (Emscripten)
python tools/port.py --game ../<name> web             the game for a web browser (guide 5.3)
python tools/braces.py [--fix]                        braces in C
python tools/runtime_log.py summary|compare LOG [LOG2]  a 3DS runtime.log by state; two runs by the same frames
python tools/pictures/picture_sheets.py ../<name>     a game's pictures on sheets, to look for words in them
python tools/pictures/click_play.py ../<name> OUT 640:360,205 ...  a PC run with presses at stage places, its pictures on sheets
python tools/devloop.py ping|pair|put|get|rm|run|play|allow|install  Wi-Fi Dev Loop receiver on a real 3DS
python tools/devloop_run.py --game ../<name> [--frames N|--script F|--manual] [--clean-remote]  -DDEVLOOP build + real 3DS test + logs & screens
```

`--mode translated` is accepted everywhere and is the only mode. Heavy runs (all_games, Azahar) take long: one at
a time, with as many jobs as the computer has free (trap 13).

## 11. Background you may need

- There is no hand-written C Flixel here: no `flixel/` folder, no native mode, no `sync-engine` command. The tests
  translate Flixel 2.55 (`tools/flixel_src`) like a game's own (`tools/as2c/tests/cases/FlxTestSetUp.as`).
- The old hand ports of the games are in `../_native_backup/` (since 2026-12-05). The translated program is each
  game's only version. Approved pictures are in each game's `tests/golden`.
- `docs/PORTING_GUIDE.md` section 8 lists mistakes that already happened (tiny numbers on the 3DS, CPU drawing too
  slow, video memory not empty on the console, ...). Read it before engine work.
- `audit/` (Turkish) is small on purpose; start at `audit/README.md`. **Before you propose or start a memory, speed or
  converter idea, read `audit/DENENENLER.md`**: what is done, what was tried and taken back, what was never started.
  Do not add report files: a finding is one line in `audit/OPEN_WORK.md` (after you ran it or saw it in today's code),
  a trial is one line in `DENENENLER.md`, whatever came out. When work is done, DELETE its line (git keeps the history).
  Name a heading or a mistake number, never a line number (test `tools/tests/test_audit_index.py`).
- Split out of `../flixel-3ds` on 2026-11-27; that folder is left as it is.

## 12. Traps that already caught agents (read before you trust a result)

Each of these cost an agent time (dates in the items). When something looks like a bug, check this list first.

**A result that looks wrong but is not**
1. **A check warning you did not cause.** `check` can say `WARNING: ... does not look like the native port` for an old
   approved picture (Kingdom's night: the golden is of the old letterboxed screen). Do not "fix" the game for it and do
   not make a new golden (that needs the user's yes). Compare with the golden yourself; when the difference is explained,
   write it in the game's `tests/golden/known.json` (`{"night": {"max": 45, "why": "..."}}`): check then names it as known,
   and warns again only when it grows.
2. **Numbers from different moments.** Free memory, live memory and fps change with what the game is doing (loading, an
   intro, a menu). Compare the SAME moment: the same frame of the same script, or the same point of a repeated cycle.
   "3 MB lost per language change" was the title screen compared with an intro (2026-12-10); over 8 changes there was none.
3. **A touch that "did nothing".** A script's frame was often too early: Snailiad's title waits for a touch after every
   start, and its menu comes ~490 frames after a restart. Look at the pictures around that frame before you change code.
4. **generated/ changed though you changed no tool.** A text added to `port/lang/*.json` turns that literal into
   `NativeText_lang(...)` in the generated C (28 files for Snailiad's texts). That is gen doing its job.
5. **CHECK OK but a black or empty picture.** Still a failure (section 6.1). Open the pictures.

**Things the code does not tell you**
6. **`Embed_bitmapData` makes a new copy at every call.** In `PortHooks_drawBottom` use `PortHooks_embedPicture(name)` (read
   once, kept) and `PortHooks_pictureFrame` for one frame of an animation strip (port_hooks.h). A bitmap a port/ file
   keeps in a C static is safe from the collector (globals are roots), but a temporary bitmap changed twice in one frame
   shows its last content twice on the GPU's list.
7. **A language change restarts the game in the same program** (guide 7.4): the game's statics go back to their start,
   but a static of a port/ C file does NOT. Keep such state small or read it from the game's objects each frame.
8. **Text ids are places, not words** (`<Class>.<member>#<n>`, guide 7.4). When the game's code changes, numbers can move
   and `port.py gen` stops: look at the translations again, then `lang-scan`. Never guess an id: read
   `build/translated/lang_scan.json`.
9. **Words inside pictures** cannot be found by a text search. Make contact sheets
   (`python tools/pictures/picture_sheets.py ../<game>`) and LOOK at them. The copy goes to
   `port/lang/pictures/<code>/<path under assets/ without .argb>`; draw letters in the picture's own style (from its own
   glyphs); never paint words over with the background colour.

**The machine**
10. **No heredoc with backslashes** (rule 9): a hook refuses it every time. Write the script with your editor, then run it.
    Do not retry the same command.
11. **Windows PowerShell 5.1**: no `&&`, no `-Encoding utf8NoBOM`. Python here is newer than CI's (3.10,
    `.github/workflows/tests.yml`): no `rmtree(onexc=...)` and other 3.12+ features in tools. Never rewrite a source
    file with PowerShell `Get-Content`/`Set-Content`/`WriteAllText`: it turned `§§` into mojibake in `emit_calls.py`
    (2026-12-18). Use your editor, or Python with utf-8.
12. **Azahar runs the deployed file**: `build`, then `deploy`, then `azahar`, every time. One run at a time; read both logs;
    never close a window you did not start.
13. **Heavy runs one at a time, at normal priority, on the cores that are free.** Low priority made everything slow and
    is not used (the user, 2026-12-19). Look at the processor first (PowerShell:
    `(Get-CimInstance Win32_Processor).LoadPercentage`). Free (under ~30 %), whether the user is at the computer or
    not: `PORT_JOBS=10` for run_tests, `PORT_JOBS=5 all_games.py --jobs 2` for the games (this computer has 12
    threads). Busy with the user's own work: `PORT_JOBS=4`, `--jobs 1`. Two all_games runs break each other's builds.
14. **"Works in Azahar" is not "fits on the console".** The console often gives 64 MB (section 6.2 step 8): Naya's
    Quest ran in Azahar and was a black screen on the console, out of memory at its first frame (2026-12-19).
15. **A 1 MB block every frame on the PC is not the console's.** `AS3_BIG_ALLOC` shows a stage-sized block each frame in
    most games: it is the PC's reference player (`Gpu_playSoftwareView`). Read the call stack before counting a block
    (section 6.2 step 9); the console's are the ones asked once, from the game or from flash.c.
16. **A command that reads its input from the terminal hangs the session.** `python -` (the script on stdin), `cat > f`
    and the like wait for input forever when the tool runs them (it happened twice). Write the script to a file and run
    the file, or use `python -c "..."` for one line.
17. **`build` does not translate again.** After a change in `tools/as2c` or its AS3 library (`tools/as2c/lib`, for
    example `DisplayObject.as`), run `port.py gen` (or `check`) before `build`, or Azahar runs the old code: Microputt's
    letter fix seemed to do nothing in Azahar until `gen` (2026-12-19). A change only in `as3/`, `flash/` or
    `platform/` needs no `gen`.
18. **Nothing changes on disk while all_games runs.** A file changed mid-run goes into the games built after it and not
    into the ones before: the result belongs to neither version and the run must start again (2026-12-19). Finish your
    edits first, or stop the run, change, and start it again.
19. **A script that edits several files goes through `tools/edits.py`**: all of the edits fit, or no file is touched. One that
    stopped at its second file left half a fix in the tree (2026-12-25). `--tests` applies only the test (the tree where it must fail).

**What the user decided (keep to it)**
- Menus and buttons go on the lower screen, never over the game above.
- Language picker: the arrows only change the name shown; a touch on the name applies it with ONE restart (a restart per
  arrow press was turned down).
- Fixes go in the engine for every game; `port/` only for one game's own needs (rule 2); speed fixes never in `port/`.
- The user's messages are in Turkish; answer in Turkish, keep code, comments and docs in English.
