# Instructions for AI agents working in this folder

This is **FlashPorter** (folder `flashporter`): the ActionScript 3 -> C translator `as2c`
(`tools/as2c`) and the runtime it runs on (the AS3 language
runtime `as3/`, the Flash layer `flash/` + `tools/as2c/lib`, the platform code `platform/`), for
Flash games on the Nintendo 3DS. A game is translated line by line WITH ITS OWN Flixel (or other
library) sources: no hand-written game code, no game-specific rules.

It was split out of `../flixel-3ds` (2026-11-27, first named as2c). flixel-3ds keeps the hand-written C Flixel and
is left as it is: do not change it from here.

Read `docs/PORTING_GUIDE.md` and `docs/AS2C_GENERAL_PLAN.md`.

## Hard rules

1. Never edit generated code (`generated/` of a game). Fix the translator (`tools/as2c`), the
   runtime (`as3/`), the Flash layer (`flash/`, `tools/as2c/lib`, `lib_native`) or the platform
   (`platform/`), for every game at once. Never a rule for one game in the tools. The one place for
   a single game's change is its own `port/` folder: whole generated functions replaced for the 3DS
   and/or PC build (guide section 7.1, tools/port_override.py), only when the change is not right
   for every game, and small.
2. A translator bug gets a test in `tools/as2c/tests/cases` first (it fails before the fix).
3. After an engine change: `python tools/as2c/tests/run_tests.py` (all must pass) and
   `python tools/all_games.py check sync build deploy` (every game must pass).
4. A deviation from Flash needs an `ADAPTATION:` comment with the reason.
5. No mouse pointer: buttons and the lower touch screen replace the mouse (guide section 3; the arrow is never drawn).
6. Speed is checked, not assumed: `runtime.log` must show the frame rate (guide section 5).
7. Report honestly: say what you looked at (PC pictures, emulator picture, speed log) and what
   you did not verify. Real hardware is not verified unless a person did it.
8. Never close an Azahar emulator window you did not start. Do not commit or push unless the
   user asks.
9. Shell here-documents swallow backslashes: do not generate C source through them. Write the
   file with an editor tool. A hook (.claude/hooks/no_heredoc_backslash.py) refuses such commands.
10. The games' own folders (`../<name>`, each a repository of the organization): from here only `generated/`, `assets/`,
    `build/` and `release/` are written by a build, and `engine/`, `flashporter.lock` and the workflows by `sync` (guide 5.2).
    Nothing in `engine/`, `generated/` and `assets/` is changed by hand. The translated program is a game's only version (the
    hand ports of 22 games are in `../_native_backup/` since 2026-12-05, Kingdom's in `kingdom_hand_2026-12-05.zip` there
    since the same day). `port/` (the game's function
    overrides) is written by people; from here only `port.py override-accept` writes in it (the
    as2c-base hashes), and only when asked.
11. Every `if` and `else` of the C code has braces, also around one line (`else if` is one chain).
    `python tools/braces.py --fix` writes them; run_tests.py and the build of a game's `port/` files
    refuse code without them. A line added in front of the only statement of an `else` made that
    statement run always (2026-12-03: a lower screen drawn twice a frame).

## Commands (run in this folder)

```
python tools/port.py --game ../<name> gen|check|build|deploy|azahar
python tools/port.py --game ../<name> sync|verify   engine/ and flashporter.lock of the game's own repository (guide 5.2)
python tools/port.py --game ../<name> override-accept   port/ overrides looked at again: new hashes
python tools/port.py --game ../<name> icon|cia      home/3ds/art.json -> icon + banner; release/<name>.cia (guide 5.0)
python tools/port.py --game ../<name> controls       the keys the sources use and the 3DS mapping they suggest
                                                    (build/controls.json; --apply writes port.json, guide 3)
python tools/all_games.py check build deploy          every game next to flashporter
python tools/all_games.py check sync build cia        also the games' own copies of the engine, and the .cia files
python tools/all_games.py publish                     commit + push what sync wrote in every game (the user runs it)
python tools/all_games.py --only kingdom check        some games only
python tools/as2c/tests/run_tests.py                  translator tests (all must pass)
```

(`--mode translated` is accepted everywhere and is the only mode.)

A player's bug in a game: replay their recording (`python tools/plays.py --game ../<name> list`, guide section 5.1)
instead of guessing, and keep it as a test (`keep`) when the user wants it. Back up their save folder first and put it back afterwards.

## No C Flixel here

as2c translates a game's own Flixel: there is no `flixel/` folder, no native mode, no `sync-engine`,
and the runtime has no C Flixel types (no As3VTable / CALL, no FlixelExt). The tests translate Flixel
2.55 (`tools/flixel_src`) like a game's own and set up FlxG without a FlxGame
(`tools/as2c/tests/cases/FlxTestSetUp.as`). Flixel's font is
`tools/flixel_src/2.55/org/flixel/data/nokiafc22.ttf`.

No game folder holds a hand port any more. What is left of them is data: the approved pictures
(`tests/golden`, the scenario check). Controls and the top-screen window come from port.json `"3ds":
{"keys", "focus"}` only.

`audit/` holds the dated audit records (copied from flixel-3ds at the split); paths in them are
those of that time.
