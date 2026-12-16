# swfexport: the assets of a SWF without FFDec

```
python tools/swfexport/export_assets.py INPUT.swf OUTDIR [--types image,sound,binary,text,symbolclass] [--manifest]
```

It reads the movie with the in-house reader `tools/avm1/swf.py` (the AS2 line's tag
reader) and decodes the asset tags itself, so the easy half of what JPEXS Free Flash
Decompiler did no longer needs Java or a pip package. Python 3 standard library only.

The output goes to one folder a type (`image/`, `sound/`, `binary/`, `text/`), a file
named `<id>_<symbol name>.<ext>` when ExportAssets / SymbolClass names the character,
`<id>.<ext>` otherwise. `symbols.csv` and `manifest.json` are written at the OUTDIR root.

## What is exported

| type | tags | output |
| --- | --- | --- |
| image | DefineBits (6) | JPEG: the movie's JPEGTables (8) put in front of the image, as one `.jpg` |
| | DefineBitsJPEG2 (21) | the embedded JPEG / PNG / GIF as it is |
| | DefineBitsJPEG3 (35) | the image part; the zlib alpha as a gray PNG (or raw) |
| | DefineBitsLossless (20) | PNG (palette 8-bit, 15-bit RGB, 32-bit) |
| | DefineBitsLossless2 (36) | PNG (palette 8-bit with alpha, 32-bit ARGB) |
| sound | DefineSound (14) | MP3 as it is; PCM (formats 0 and 3) as WAV; ADPCM as raw |
| binary | DefineBinaryData (87) | `.bin` |
| text | DefineText (11), DefineText2 (33) | a summary: id, bounds, each record's font, color, position, glyphs and the text when a font code table maps them |
| | DefineEditText (37) | id, bounds, variable name, initial text, font, color, layout |
| symbolclass | ExportAssets (56), SymbolClass (76) | `symbols.csv`: id, name, kind (`export`, `symbolclass`, `main` for id 0) |

`--manifest` adds `manifest.json`: the movie's version and size, every asset (type, id,
name, tag, source SWF, output file, byte size, notes) and every error. A malformed tag
is recorded there and the export goes on; a movie the reader stops on is walked tag by
tag from the raw stream instead.

A JPEG (DefineBits, DefineBitsJPEG2, DefineBitsJPEG3, JPEGTables) is repaired where a known
fault is seen, and the repair is written in the asset's notes: the erroneous `FF D9 FF D8` that
SWF files before version 8 could put in front of the SOI is removed, and swapped SOI / EOI
markers are put back.

FWS and CWS are read by `swf.py`; ZWS (LZMA) is decompressed here with `lzma`.

## What is not

- Shapes, fonts, buttons, morph shapes, videos and scripts (scripts are `as2c`'s part).
  A font is only read for its glyph -> character code table, to make text readable.
- DefineBitsJPEG3 alpha is not merged into the JPEG: the standard library has no JPEG
  decoder. The image and its alpha are written as two files (the alpha as a gray PNG
  when the JPEG's size can be read from its SOF marker). For a PNG image part the
  alpha is merged.
- Sound is not decoded or re-encoded: MP3, PCM and ADPCM bytes are wrapped or written
  as they are (format 0 is host endian and kept as it is).
- The text of a DefineText is only as good as the font code table in the movie
  (`?` marks a glyph no font maps).

## Tests

```
python tools/swfexport/test_export_assets.py
```

unittest, standard library only. The SWFs are built in memory in the test: PNG
round-trip, lossless decoding (palette with row padding, 15-bit, 32-bit), the tag walk
into sprites, the symbol CSV, a malformed tag, a reader crash with the raw fallback,
ZWS, sounds, text and the command end to end.
