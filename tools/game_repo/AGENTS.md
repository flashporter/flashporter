# Instructions for AI agents working in this game's folder

<!-- written by FlashPorter (tools/game_repo/AGENTS.md); the next sync writes it again: change it there -->

This is **@TITLE@** for the Nintendo 3DS, made from the Flash game's own code by
FlashPorter (ActionScript 3 translated line by line, ActionScript 1/2 compiled from the SWF). The engine and the translator live in the `flashporter` folder next to this one (`../flashporter`).
Read `../flashporter/AGENTS.md` before you change anything: its rules apply here too.

## Where you may write in this folder

| Folder or file | May you edit it by hand? |
|---|---|
| `generated/` | **NO, never.** The translator writes it; your change would be lost at the next gen. |
| `engine/`, `flashporter.lock`, `.github/`, `.gitignore`, `.gitattributes` | **NO, never.** FlashPorter's `sync` writes them. |
| `assets/` | **NO, never.** Converted from `original/` and `port/assets/`. |
| `original/` | **NO.** The game author's untouched source. |
| `build/`, `release/` | No: build outputs. |
| `port/` | Yes, for this game's own changes only, when the user asked (guide 7.1). |
| `port.json`, `home/`, `tests/` | Yes, when the task needs it. |

A bug that would be wrong in every game is fixed in `../flashporter` (translator or engine), not here.

## Commands (run them in `../flashporter`)

```
python tools/port.py --game ../@NAME@ check     translate and run on the PC; then LOOK at the pictures in out/
python tools/port.py --game ../@NAME@ build     the 3DS file
python tools/port.py --game ../@NAME@ azahar    run in the emulator; read runtime.log afterwards
```

Without `../flashporter`, this folder still builds: `python engine/tools/port.py build`.

Never commit or push: the user does that. Never delete save files.
