# swfexport: the assets of a SWF without FFDec

```
python tools/swfexport/export_assets.py INPUT.swf OUTDIR [--types image,sound,binary,text,symbolclass,video] [--manifest]
```

It reads the movie with the in-house reader `tools/avm1/swf.py` (the AS2 line's tag
reader) and decodes the asset tags itself, so the easy half of what JPEXS Free Flash
Decompiler did no longer needs Java or a pip package. Python 3 standard library only; Pillow, when it is installed, is used for one thing (a
DefineBitsJPEG3 JPEG with alpha).

The output goes to one folder a type (`image/`, `sound/`, `binary/`, `text/`), a file
named `<id>_<symbol name>.<ext>` when ExportAssets / SymbolClass names the character,
`<id>.<ext>` otherwise (`video/` too). `symbols.csv` and `manifest.json` are written at the OUTDIR root.

## What is exported

| type | tags | output |
| --- | --- | --- |
| image | DefineBits (6) | JPEG: the movie's JPEGTables (8) put in front of the image, as one `.jpg` |
| image | DefineBitsJPEG2 (21) | the embedded JPEG / PNG / GIF as it is |
| | DefineBitsJPEG3 (35), DefineBitsJPEG4 (90) | PNG with the alpha merged (a JPEG's colours are premultiplied: clamped to the alpha, then made straight); without Pillow, the image part and the zlib alpha as a gray PNG (or raw) |
| | DefineBitsLossless (20) | PNG (palette 8-bit, 15-bit RGB, 32-bit) |
| | DefineBitsLossless2 (36) | PNG (palette 8-bit with alpha, 32-bit ARGB; premultiplied colours are unpremultiplied) |
| sound | DefineSound (14) | MP3 without its 2-byte SeekSamples (the value is in the notes); PCM (formats 0 and 3) as WAV; ADPCM as raw |
| binary | DefineBinaryData (87) | `.bin` |
| text | DefineText (11), DefineText2 (33) | a summary: id, bounds, each record's font, color, position, glyphs and the text when a font code table maps them |
| | DefineEditText (37) | id, bounds, variable name, initial text, font, color, layout |
| symbolclass | ExportAssets (56), SymbolClass (76) | `symbols.csv`: id, name, kind (`export`, `symbolclass`, `main` for id 0) |
| video | DefineVideoStream (60) + its VideoFrame (61) tags | one FLV a stream (`swfvideo.py`): the codec's packets as they are, at the movie's frame rate |

`--manifest` adds `manifest.json`: the movie's version and size, every asset (type, id,
name, tag, source SWF, output file, byte size, notes) and every error. A malformed tag
is recorded there and the export goes on; a movie the reader stops on is walked tag by
tag from the raw stream instead.

A JPEG (DefineBits, DefineBitsJPEG2, DefineBitsJPEG3, JPEGTables) is repaired where a known
fault is seen, and the repair is written in the asset's notes: the erroneous `FF D9 FF D8` that
SWF files before version 8 could put in front of the SOI is removed, and swapped SOI / EOI
markers are put back.

FWS, CWS and ZWS (LZMA) are read by `swf.py` (`swf.decompress`, the one copy every tool uses).

## What is not

- Shapes, fonts, buttons, morph shapes and scripts (scripts are `as2c`'s part).
- Video is not decoded: the FLV holds the SWF's packets (Sorenson H.263, screen video 1 and 2,
  On2 VP6 with or without alpha). Each FLV tag gets the frame type read from its packet (a type
  that cannot be read: the first frame key, the rest inter, said in the notes) and, for VP6, the
  crop byte FLV has and the SWF has not. H.263 and both screen video codecs were checked against
  FFmpeg (FLV -> SWF -> FLV, the same decoded pictures); VP6 has no FFmpeg encoder to check with.
  A frame number seen twice keeps its first packet; two different ones are an error.
  A font is only read for its glyph -> character code table, to make text readable.
- DefineBitsJPEG3 alpha is merged into a JPEG only through Pillow: the standard library
  has no JPEG decoder. Without Pillow, or when Pillow cannot read the JPEG or the alpha
  is not one byte a pixel, the image and its alpha are written as two files (the alpha
  as a gray PNG when the JPEG's size can be read from its SOF marker). For a PNG image
  part the alpha is merged without Pillow.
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
`python tools/swfexport/test_swfvideo.py`: the video frame types, the FLV file and the export.
