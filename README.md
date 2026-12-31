# FlashPorter

Flash games on the Nintendo 3DS, from their own code, turned into C: ActionScript 3 is **translated line by line** from its
source, ActionScript 1 and 2 are compiled from the bytecode in the SWF. Nothing of a game is written again by hand.

| A game made with | What happens to it |
|---|---|
| ActionScript 3, from its sources or from its SWF | [`tools/as2c`](tools/as2c/README.md) turns the game **and the framework it brings** (Flixel of any version, Away3D, a library of its own, or none) into C |
| ActionScript 1 or 2 (AVM1) | its functions, frame scripts and handlers are compiled to C ahead of time ([`tools/avm1`](tools/avm1/README.md)); the player in `as3/avm1.c` runs them and interprets the rest |
| the Flash timeline (levels, buttons and clips placed in the Flash editor), in any ActionScript | [`tools/swftimeline`](tools/swftimeline/README.md) carries the SWF's sprites, buttons, texts and sounds over |
| Stage3D (Away3D) | its AGAL programs and textures are drawn by the 3DS's GPU; what is still open: [audit/plans/STAGE3D.md](audit/plans/STAGE3D.md) |

One published SWF, or a Flashpoint zip, is enough to begin: `python tools/swf2game.py THE.swf ../<name>` writes the game's folder and
says what will be slow, missing or unlike Flash.

[`games.txt`](games.txt) lists the games with a repository of their own: Flixel games and the Flixel demos, games without a framework
(Naya's Quest, Microputt, Grow Cube, Big Pixel Racing), an ActionScript 2 game (Super Mario 63) and the Away3D demos.

## The folders

* `as3/`: the language runtime (values, strings, lists, XML, E4X), an incremental memory collector and the ActionScript 1/2 player.
* `flash/`, `tools/as2c/lib`, `tools/as2c/lib_native`: the `flash.*` API (display list, BitmapData, text, sound, filters, net), in C and
  in ActionScript 3. On the 3DS bitmap operations are recorded and drawn by the GPU.
* `platform/`: `platform/flash` plays the Flash Player's part (stage, input, frames) on the PC, for scripted runs and pictures, and on
  the 3DS; `platform/3ds` and `platform/host` are the GPU and sound players; `platform/web` is the same game for a web browser
  (WebAssembly, `port.py web`, [guide 5.3](docs/PORTING_GUIDE.md#53-for-a-web-browser-webassembly)).
* `tools/`: the commands and their helpers.
  * Commands: `port.py` (one game), `all_games.py` (every game), `swf2game.py` (a new game), `plays.py` (recorded plays),
    `runtime_log.py` (the console's log), `devloop.py` and `devloop_run.py` (test builds on a real 3DS over Wi-Fi).
  * `tools/azahar`: runs in the emulator, one game or a farm of windows. `tools/pictures`: picture checks, comparison with the real
    Flash Player, 3D depth maps. `tools/home`: the HOME menu's icon, banner and .cia. `tools/game_repo`: the files every game
    repository gets.
  * SWF tools without FFDec: `swfexport` (pictures, sounds, data), `swftimeline`, `swfdraw` (one shape or sprite as a picture),
    `swffont` (glyphs), `swfedit` (read, change and write a SWF), `as3export` (ActionScript 3 source), `as2export` (readable
    ActionScript 2), `abcdump` (AVM2 bytecode), `atf` (Stage3D textures), `projector` (the SWF inside a projector .exe).
  * `tools/flixel_src`: Flixel 2.55, for the games written against it without a copy of their own, and for the tests.
* `docs/`: how to port a game, frame traces, the architecture goals. `audit/`: open work and what was tried (in Turkish).

## Documents

* Rules for AI agents: [AGENTS.md](AGENTS.md)
* How to port a game: [docs/PORTING_GUIDE.md](docs/PORTING_GUIDE.md)
* Your own code in a game (port/ overrides, hooks, layers): [guide section 7.1](docs/PORTING_GUIDE.md#71-replacing-a-generated-function-for-one-game-port-overrides)
* A slow frame, looked at from inside: [docs/FRAME_TRACE.md](docs/FRAME_TRACE.md)
* What is open: [audit/OPEN_WORK.md](audit/OPEN_WORK.md); what was tried: [audit/DENENENLER.md](audit/DENENENLER.md)
* Architecture goals: [docs/MIMARI_HEDEFLER.md](docs/MIMARI_HEDEFLER.md); history: [docs/AS2C_GENERAL_PLAN.md](docs/AS2C_GENERAL_PLAN.md)

## All games at once

```
python tools/all_games.py check build deploy
```

translates every game of `games.txt` (the folders next to this one, `../<name>`), tests each on the PC, builds the .3dsx files and
puts them on the Azahar emulator's SD card. `python tools/all_games.py cia` then makes the .cia files for the HOME menu.

Each game is a repository of its own in the organization, with a copy of this engine, its C and its converted assets: it builds
without this folder. `sync` writes that copy; the workflow **Sync games** does it for every game of `games.txt` when a version
tag is pushed here ([guide, section 5.2](docs/PORTING_GUIDE.md#52-the-games-own-repository)).
