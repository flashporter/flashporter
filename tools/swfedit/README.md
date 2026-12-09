# swfedit: read, edit and write a SWF without FFDec

```
python tools/swfedit/swfedit.py INPUT.swf -o OUTPUT.swf [operations...]
```

Reads a SWF (FWS, CWS or ZWS), applies the operations and writes it back. The tag
walker is the in-house reader `tools/avm1/swf.py` (`tag_stream`); the header (RECT,
frame rate, frame count) is read here with its `Bits`/`read_rect`, and the writer adds
what the reader does not have. Python 3 standard library only.

## Operations

| operation | what it does |
| --- | --- |
| `--remove-id N` | remove every tag of character N (in DefineSprite timelines too) and its ExportAssets / SymbolClass entries; an export tag left with no entry is removed |
| `--replace-binary ID FILE` | replace DefineBinaryData ID's payload with FILE (the id and reserved u32 stay) |
| `--replace-image ID FILE` | replace the payload of DefineBits (6), DefineBitsJPEG2 (21), DefineBitsLossless (20) or DefineBitsLossless2 (36) ID with FILE, as it is; a warning when FILE's first bytes do not look like that tag's payload |
| `--set-background RRGGBB` | set the SetBackgroundColor tag (9), or put one first when there is none (`#RRGGBB` is accepted too) |
| `--set-version N` | set the SWF version byte (0..255) |
| `--compress {fws,cws,zws}\|none` | the output compression: FWS, CWS (zlib), ZWS (LZMA) or none (= FWS); without it the input's compression is kept |
| `--list` | list the header and every tag (code, name, character id, body length; a sprite's tags indented) and write nothing |

Operations run in this order: remove, replace binary, replace image, background,
version. Each option can be given more than once (`--remove-id` and the two
replacements).

## Guarantees

- **Round trip:** an unmodified FWS comes out byte for byte the same. Every tag
  keeps its input bytes (header included, long or short form) while it is not
  changed; the RECT, frame rate and frame count are kept exactly. For CWS and ZWS
  the decompressed bodies are equal (the compressed bytes need not be: zlib's own
  output depends on its settings).
- **No silent loss:** tags are only removed by `--remove-id`; the command prints
  `tags: N -> M` and the writer reads its own output again, comparing every tag's
  code and body with the edited list before it writes the file.
- **Lengths:** a tag body of 63 bytes or more uses the long header (0x3F escape,
  u32 length). The stream always ends with the End tag (0).
- A missing id, a wrong tag kind or an unreadable input is an error and no output
  file is written.

## Notes and limits

- The background color is the SetBackgroundColor tag (9): the fixed SWF header has
  no color field.
- Replaced payloads are not decoded or re-encoded: `--replace-image` expects the
  full tag payload after the character id (for the lossless tags: format, width,
  height, optional palette size, then the zlib data). The warning is only a look at
  the first bytes.
- `--remove-id` removes the definition and its export entries, not the
  PlaceObject / RemoveObject references to it.
- Only the tags of `CHARACTER_TAGS` are matched by id (the definition tags); an id
  in another tag is not found.
- ZWS is written with the stdlib `lzma` (raw LZMA1, properties 0x5D); `tools/swfexport`
  reads it back. FWS and CWS are the safe outputs for a Flash player.
- Shapes, fonts, scripts and sounds are not decoded: they are carried as they are.

## Tests

```
python tools/swfedit/test_swfedit.py
```

unittest, standard library only: the byte-identical FWS round trip (the repo's
`tools/avm1/build/assemble_check.swf` too), CWS and ZWS body round trips, the
63-byte length boundary, removal (exports, sprites), binary and image replacement,
the header edits, `--list`, and the error cases (missing id, wrong tag kind, not a
SWF, missing input).
