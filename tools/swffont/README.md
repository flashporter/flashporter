# swffont

A stdlib-only font extractor for SWF files: the glyph outlines of
`DefineFont` / `DefineFont2` / `DefineFont3` as SVG paths and JSON, and the raw
CFF data of `DefineFont4`. The SWF container is read with
[tools/avm1/swf.py](../avm1/swf.py) (FWS and CWS).

```
python tools/swffont/export_fonts.py INPUT.swf OUTDIR [--id N] [--format svg|json|both]
```

`--id N` keeps one font (by its character id); `--format` defaults to `both`.
The command prints each font's name, glyph count and an example glyph path.

## Supported tags

| Tag | Name | Output |
| --- | --- | --- |
| 10 | `DefineFont` | glyph outlines; no name, code table or layout (those are in `DefineFontInfo`, not parsed) |
| 48 | `DefineFont2` | glyph outlines, name, code table, layout (ascent, descent, leading, advances, bounds, kerning) |
| 75 | `DefineFont3` | the same as `DefineFont2`, with 20-times finer coordinates |
| 91 | `DefineFont4` | the font name and its CFF data, written out raw; not parsed |

## Outputs

| File | When | Contents |
| --- | --- | --- |
| `summary.json` | always | every font: name, glyph count, code table, layout values |
| `font_<id>.json` | `json` / `both` | per glyph: code, advance, the font's bounds entry, the path's bounds, path commands |
| `font_<id>.svg` | `svg` / `both` | all glyphs of the font in a row on the baseline, one `<g>` per glyph |
| `font_<id>.cff` | for `DefineFont4` | the embedded CFF font data, unmodified |

Path commands in the JSON are `["M", x, y]`, `["L", x, y]`,
`["Q", cx, cy, x, y]` (quadratic control point, then anchor) and `["Z"]`.

## Units

Coordinates are kept in the font's own EM square, as the SWF stores them:

* `DefineFont` and `DefineFont2`: EM square 1024.
* `DefineFont3`: EM square 20480. Its SHAPE coordinates (and its layout
  values) are 20 times finer than `DefineFont2`'s, SWF spec 19.

y points down and the baseline is y = 0 (the SWF font convention, the same as
SVG), so the paths are SVG path data unchanged. A glyph's `advance` and
`bounds` come from the layout table when the font has one.

## Notes

* A glyph is a SHAPE record: fill style 1 is implied and there are no style
  arrays, so only the move-to and edge records are read. Straight and curved
  (quadratic) edges are both handled.
* A style-change move is an absolute position from the shape origin, despite
  the `MoveDelta` name; the edges are the relative deltas. (Checked against the
  SWF spec's worked examples and a JPEXS-exported TTF of the same font.)
* Empty glyphs (a space) are empty regions: an empty path, not an error.
* A malformed glyph gets an `error` in its entry and is skipped; the rest of
  the font is still written. A malformed font header is reported too and the
  tag is skipped.

## Limitations

* `DefineFont4` is dumped as CFF only: no CFF parsing, and no OpenType tables
  are written.
* No TTF/WOFF output and no glyph rasterising: outlines, metrics and codes
  only.
* `DefineFont` has no code table of its own; `DefineFontInfo` /
  `DefineFontInfo2` are not read, so its glyphs have no codes.
* The SVG is a debug sheet, not a font: glyphs are placed by advance (or by
  em/2 when there is no layout), with no kerning.
* Colour fonts, bitmap fonts and the `DefineFontAlignZones` hinting data are out
  of scope.

## Tests

```
python -m unittest discover -s tools/swffont -p "test_*.py"
```

The tests build `DefineFont2`, `DefineFont` and `DefineFont4` fixtures in
memory, check the SVG paths and the layout metadata, and cover a truncated
glyph, a truncated offset table and an empty glyph region.
