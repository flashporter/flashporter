# as3export

AS3 source out of a SWF's AVM2 (AS3) ABC blocks, written the way FFDec writes it (`ffdec-cli -exportembed -export
script`), so that `tools/as2c` translates it: the classes, one file per public class, and the `_assets` folder with
the `[Embed]` files, under FFDec's names.

Built on `tools/abcdump` (`abcfile.py` for the ABC container, `avm2_ops.py` for the disassembler), which reads the
SWF through `tools/avm1/swf.py`; the `_assets` come from `tools/swfexport` (pictures, sounds, data) and
`tools/swffont/ttf.py` (fonts).

## Usage

```
python tools/as3export/export_as3.py INPUT.swf OUTDIR [--abc N] [--class Name] [--no-assets] [--engine body|old]
                                     [--max-method-lines N]
```

* `INPUT` is a SWF (FWS/CWS/ZWS) or a raw `.abc` file.
* `--abc N` keeps one DoABC block (0-based, like `abcdump.py`).
* `--class Name` keeps one class: its short name (`Starling`), dotted (`starling.core.Starling`) or `pkg::Name`;
  only that class's `_assets` are written.
* `--no-assets`: the code only, no `_assets` folder and no `[Embed]` / `[SWF]` lines.
* `--engine body` (default) structures the code (body.py); `--engine old` is the earlier reading-only text with
  `goto` and `// pcode:` lines (decompile.py).
* `--max-method-lines N` cuts a method body after N lines, for reading (default 0: no cut; a cut body does not
  translate).

The exit code is 0 after an export (partial methods are not an error), 2 when the input cannot be read or
`--abc N` does not exist.

## The files (FFDec's layout)

```
OUTDIR/Preloader.as                       [SWF(width=..., height=..., backgroundColor=..., frameRate=...)]
OUTDIR/com/adamatomic/flixel/FlxGame.as   a public class; the script's private classes after its package block
OUTDIR/mx/core/mx_internal.as             a package-level namespace, function or variable: a file of its own
OUTDIR/_assets/3_..._SndFlixel_..._SndFlixel.mp3
OUTDIR/summary.json                       the counts, per file
```

* A class named in a private namespace (GTween's `TargetProxy`, SmartURLLoader's `File`) is written after the
  package block of its script's public class: its imports and the class at column 0, without `public`.
* A script's top-level code is not written (the compiler's: it creates the classes).
* A member in a declared namespace is written with it (`mx_internal static const VERSION`, `override flash_proxy
  function getProperty`) and the class gets the import and `use namespace x;`.
* Modifiers in FFDec's order: `override public function`.
* Names FFDec uses: `param1..N` for parameters without a name, `_loc1_..` for registers, `rest` / `arguments`.

### `_assets` and the `[Embed]` lines (embeds.py)

Every SymbolClass class of a picture, sound, binary block or font gets FFDec's `[Embed]` line and its file:

* the file name is `<id>_<every ExportAssets / SymbolClass name of the character, in tag order, joined by _>`,
  or `<id>` alone when two classes share the character (`20.png`); a font adds `_<font name>` (`.ttf`);
* DefineBitsLossless/2 -> PNG, the colours un-premultiplied as FFDec does (`(int)(c * (255f / a))` in Java
  floats: 254 where c == a for some a); DefineSound MP3 -> `.mp3` (the frames, without SeekSamples);
  DefineBinaryData -> `.bin`; DefineFont2/3 -> `.ttf` (below);
* a sprite or shape class: `[Embed(source="/_assets/assets.swf", symbol="symbol<id>")]`, a file FFDec does not
  write either;
* the outline fonts no class embeds are written too (text fields' fonts: Fear Less! `41_Arial.ttf`);
* font lines: `fontName` = the name in the font tag (what text fields ask for: Flixel's "system"), `fontFamily` =
  DefineFontName (the font's real name: "Nokia Cellphone FC"), `unicodeRange` from the code table,
  `advancedAntiAliasing` = whether DefineFontAlignZones exists.

### Fonts (tools/swffont/ttf.py)

A TrueType file with FFDec's numbers, so that port.py (PIL / FreeType) draws the same pixels: its first three
glyphs (a 438 x 683 box, an empty glyph 0 wide, one 512 wide), 1024 units an EM, points rounded up on the SWF's
axes, the path written backwards (FreeType's hinter reads the direction), advances from the layout table or
width + 100 without one, line metrics from the outlines' box, ascent 683 / descent 171 without layout, an `hdmx`
table with FFDec's 29 sizes.

## What the code engine (body.py) does

* **Names no source can write.** A scrambler names a member `1+`, a package `[E`, a class `0=`. Each becomes a name AS3 can
  have, the same one in every SWF of the game (`_1$2b`, `$5bE`), and `names.json` in the output folder lists old and new:
  the asset and symbol tools read it.
* **The package of a name.** Flash's own compiler lets a name look in every package of the player. The name goes to the one
  that has it (the game's definitions, `tools/api_registry`, `tools/as2c/lib`); one that none has is a member, without a package.
* **`coerce_s` is no `String()`.** It is what an assignment to a String does: null stays null. `String(x)` is written only
  where the bytecode calls it, or where x is a number or a Boolean.

Basic blocks, a symbolic stack per block, dominators and natural loops; out of them:

* `if` / `else` with the arms in code order (an early `return` prints as FFDec's: the `else` part after the `if`),
  `?:`, `&&` / `||` (also through `convertb`), exact negation (`!=`, not `!(==)`);
* `while`, `do ... while`, `for`, `for (k in o)`, `for each (v in o)`, `break` / `continue`, labelled loops;
* `switch` (lookupswitch and the compiler's `if` chains), `try` / `catch` / `finally`;
* E4X: `x..name`, `x.@a`, filters `x..*.(name() == "a")`, XML literals `<a>{v}</a>`;
* locals declared (`var _loc3_:int;`), field initializers moved onto their declarations, a static initializer
  that does more than assign kept as a class-body block;
* `super.f()`, the global scope's slots by name, `new (x as Class)()`;
* what it cannot structure (a state machine) fails the method: the method body is replaced by a comment and the
  summary counts it `failed`.

## Method counts

* `full`: every instruction rebuilt.
* `partial`: a body cut by `--max-method-lines`, or (old engine) a `// pcode:` fallback or stack repair.
* `failed`: the body could not be structured.
* `declared`: no body (interface and abstract methods).

## Tests

```
python -m unittest discover -s tools/as3export
python -m unittest discover -s tools/swffont
```

`test_export_as3.py` (small ABCs built in memory: declarations, `if`, ternaries, `||` / `&&`, loops, `for in`,
try/catch, closures, activations, counts), `test_embeds.py` (file names, `[Embed]` / `[SWF]` lines, colours,
`unicodeRange`, the private class layout), `tools/swffont/test_ttf.py` (the TrueType file).

`test_programs.py` exports 600 made-up methods (`programs.py`: ifs, loops, switches, try / catch, `&&`, `?:`, `x++` as a
value, in the compiler's code) and runs each twice: its bytecode, instruction by instruction, and the exported text, in
node. Both must make the same calls and return the same value; without node on PATH it is skipped. More of them:

```
python tools/as3export/programs.py 1000 4000        the programs 1000..3999
python tools/as3export/programs.py --show 212       one of them: its code and the exported text
```

## Against FFDec (2026-12-10)

`_assets`: on the six AS3 games with an FFDec export (Canabalt, Blocks Cometh, Fear Less!, LevelUp, Robot Wants
Kitty, Snailiad) every `[Embed]` line is FFDec's (859 classes) and every PNG, MP3 and BIN file has the same
content (PNG compared pixel by pixel). Fonts: the same glyph points, advances and line metrics; drawn with PIL at
8, 16 and 24 px, 17 of 20 fonts give the same pixels and 3 differ in at most 4 pixels.

Code: the whole export translated with as2c (`translate.py`), against FFDec's `original_swf/scripts`:

| Game | Methods rebuilt | as2c classes (ours / FFDec) | Parse errors | `AS2C_TODO` |
|---|---|---|---|---|
| Canabalt | 367 / 367 | 247 / 247 | 0 / 0 | 0 / 0 |
| Blocks Cometh | 1168 / 1168 | 316 / 316 | 0 / 0 | 0 / 0 |
| Fear Less! | 1507 / 1507 | 370 / 370 | 0 / 0 | 0 / 0 |
| LevelUp | 1886 / 1886 | 491 / 491 | 0 / 0 | 0 / 0 |
| Robot Wants Kitty | 424 / 424 | 216 / 216 | 0 / 0 | 0 / 0 |
| Snailiad | 5325 / 5326 (1 state machine) | 852 / 852 | 0 / 0 | 0 / 0 |

Snailiad's `Base64Decoder` has one method written as a state machine (`_pc_` and a `switch`): it translates, but
reads worse than FFDec's. Dynamic member reads (as2c's `dyn` count), ours / FFDec: Canabalt 50 / 50, Blocks Cometh
279 / 276, Fear Less! 475 / 449, LevelUp 288 / 262, Robot Wants Kitty 102 / 100, Snailiad 616 / 597: a few locals
carry no type. That does not change what the game does; it may cost a little speed.

Run as a game (`port.py check` on a scratch copy whose `original_swf/scripts` is our export): Canabalt and Robot Wants
Kitty draw the same pictures as from FFDec's text, 12 of 12 frames and 2 of 2 collector-stress frames identical for
each. Robot Wants Kitty's `port/` override of `FlxTilemap_render` matched only once the text wrote `x += y` and
declared locals in FFDec's order: a game's overrides are made from the C of FFDec's text, so a different text can
stop `check` at the override guard. The other four games were not run.

Fixed on the way, with a test in `test_export_as3.py`: XML attribute names (`classInfo.@name`), RTQName names
(`mx_internal::backupApplicationDomain`), a static method calling its class (`ResourceBundle(x)`), a for-in that runs
once (`for (k in o) { ...; break; }`), an assignment copied with `dup` (ran twice), short names with imports,
`counter++` on a name (the scope object kept in a register: a null error when Canabalt ran), `x += y`.
Fixed and checked only on the six games (the bytecode is too long for a hand-written test): E4X filters already
rebuilt as for-each, a try whose end was taken through an enclosing loop or a dead block, a break through an empty
jump block, a join that was a break target, an alias register read where it was not set (`catchscope`), package
variables set by the script's init code (`decodeJson:Function = initDecodeJson()`).
