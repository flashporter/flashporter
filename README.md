# FlashPorter

Flash (ActionScript 3) games on the Nintendo 3DS, **translated line by line** to C.

* `tools/as2c`: the translator (as2c). It turns a game's untouched ActionScript 3 into C, together with
  the framework the game brings: its own Flixel (1.x, 2.35, 2.55 or a changed copy) or none (plain
  `flash.*`, for example Naya's Quest). [tools/as2c/README.md](tools/as2c/README.md)
* Games built on the Flash timeline (levels and buttons placed in the Flash editor) also get their SWF's
  sprites, buttons and sounds (`"timeline"` in port.json, `tools/swftimeline`). ActionScript 1/2 (AVM1)
  SWFs run on the interpreter in `as3/avm1.c` (`"avm1"` in port.json; what is still partial:
  [tools/avm1/README.md](tools/avm1/README.md)).
* `tools/as2c/lib`, `tools/as2c/lib_native`, `flash/`: the `flash.*` API (display list, BitmapData,
  text, sound, filters), in AS3 and C. On the 3DS supported bitmap operations are recorded and
  drawn by the GPU.
* `as3/`: the language runtime, with an incremental memory collector.
* `platform/`: `platform/flash` plays the Flash Player's part (stage, input, frames) on the PC (for
  scripted runs and pictures) and on the 3DS; `platform/3ds` and `platform/host` hold the GPU and
  sound players. `platform/web` is the same game for a web browser (WebAssembly, built with Emscripten:
  `port.py web`, [docs/PORTING_GUIDE.md 5.3](docs/PORTING_GUIDE.md#53-for-a-web-browser-webassembly)).
* `tools/`: the commands (`port.py`, `all_games.py`, `plays.py`) and their helpers (`port_override.py`,
  `port_hooks_gen.py`, `port_layers.py`, `game_schema.py`, `game_sync.py`, `braces.py`, `api_report.py`,
  `controls_report.py`);
  `tools/home` the HOME menu (icon, banner, .cia); `tools/azahar` runs in the
  emulator (`azahar_shot.ps1`, the profiler, long soak scripts); `tools/pictures` picture checks and 3D depth
  maps; `tools/dspadpcm` the sound encoder; `tools/game_repo` the files every game repository gets;
  `tools/flixel_src` Flixel 2.55 for the tests.
* SWF tools without FFDec, each with its README: `tools/swfexport` (pictures, sounds, binary data),
  `tools/swftimeline` (sprites, buttons, named instances), `tools/swfdraw` (one shape or sprite as a
  picture), `tools/swffont` (glyphs), `tools/swfedit` (read, edit and write a SWF), `tools/avm1` (AVM1
  action blocks), `tools/as2export` (readable AS2 out of AVM1), `tools/abcdump` (AVM2 bytecode) and
  `tools/as3export` (AS3 source out of a SWF).
* `audit/`: dated records and comparisons (in Turkish).

Split out of flixel-3ds on 2026-11-27 (as "as2c"). The hand ports of the games
were taken out on 2026-12-05 (`../_native_backup/`); the translated program is each game's only version.

* Rules for AI agents: [AGENTS.md](AGENTS.md)
* How to port a game: [docs/PORTING_GUIDE.md](docs/PORTING_GUIDE.md)
* Adding your own code to a game (port/ overrides, hooks, layers): [guide section 7.1](docs/PORTING_GUIDE.md#71-replacing-a-generated-function-for-one-game-port-overrides)
* Plan and history: [docs/AS2C_GENERAL_PLAN.md](docs/AS2C_GENERAL_PLAN.md)

```
python tools/all_games.py check sync build deploy
```
translates every game of `games.txt` (the folders next to this one, `../<name>`), tests each on the
PC, builds the .3dsx files and puts them on the Azahar emulator's SD card. `python tools/all_games.py cia` then
makes the .cia files for the HOME menu.

Each game is a repository of its own in the organization, with a copy of this engine, its C and its converted assets: it builds
without this folder. `sync` writes that copy; the workflow **Sync games** does it for every game of `games.txt` when a version
tag is pushed here ([guide, section 5.2](docs/PORTING_GUIDE.md#52-the-games-own-repository)).
