# swfdraw

Draws one shape or sprite of a SWF as a picture, without the Free Flash
Decompiler: the in-house replacement for the `ffdec -export sprite` step of
`tools/port.py extract_swf_symbol`. The standard library is enough (Python 3);
with NumPy the pixels are the same and made about 6 times faster. Pillow is an
optional decoder for JPEG/GIF bitmaps when it is installed (the same
dependency `tools/port.py convert_png` already has).

```
python tools/swfdraw/draw.py INPUT.swf --id 42 --frame 0 --out out.png
python tools/swfdraw/draw.py INPUT.swf --symbol Name --out out.png --argb out.argb
```

`--id` is a character id, `--symbol` a name of the export table (`ExportAssets`
or `SymbolClass`, matched exactly or by its last dotted part); with neither, the
root timeline is drawn on the stage (600x400 of the header, filled with the
`SetBackgroundColor` tag's colour, white when there is none). A character
(`--id`/`--symbol`) is drawn in its own bounds on a transparent background.
`--frame` is 0-based (0 = first frame), `--scale` is pixels a SWF pixel
(default 1), `--ss` the supersampling (1..8, default 4) and `--winding
auto|nonzero|evenodd` the fill rule. `--out` writes a PNG, `--argb` the runtime
picture; at least one is needed. An unsupported character, an unreadable tag or
an empty picture prints `FAILED:` and exits 1.

## Layers (one module each)

| file | what it does |
|---|---|
| `swfread.py` | SWF bit records with their values: RECT, MATRIX (2x3, twips), CXFORM, and the matrix maths |
| `shape.py` | DefineShape 1-4: fill/line styles, straight and quadratic edges, contours per style |
| `morph.py` | DefineMorphShape/DefineMorphShape2: start and end shapes, paired edges, interpolation by ratio |
| `raster.py` | scanline rasterizer with ss x ss supersampling and alpha masks |
| `display.py` | the display list of a sprite played to a frame, nested sprites, gradients and bitmap paints |
| `movie.py` | the SWF container: tag stream (FWS/CWS/ZWS), definitions, export names, embedded bitmaps |
| `output.py` | a small PNG writer/reader and the runtime `.argb` writer |
| `draw.py` | the command: bounds, device matrix, render, write |
| `test_draw.py`, `test_morph_timeline.py` | unittest fixtures built in memory |
| `test_raster_numpy.py` | NumPy's pixels are the plain Python's |
| `test_gradient_math.py` | the gradient math of `display.py`: spread modes, color ramp, focal radial, color transform |
| `test_contour_fill.py`, `test_raster_compositing.py` | `raster.py` on its own: fill rules, masks, compositing |
| `test_matrix_cxform.py` | `swfread.py`'s matrix and CXFORM arithmetic |
| `test_morph.py` | morph shapes: colours, paints and edges at a ratio, on the timeline |

## Supported tags

| tag | what is drawn |
|---|---|
| DefineShape (2), DefineShape2 (22), DefineShape3 (32), DefineShape4 (83) | solid fills, linear/radial/focal radial gradients, bitmap fills, line styles and LINESTYLE2 |
| DefineMorphShape (46), DefineMorphShape2 (84) | start/end shapes drawn at the placement ratio; paired edges, fills, strokes and paint matrices interpolated |
| DefineSprite (39) | its timeline, nested up to 64 deep, one frame a parent frame, looping |
| PlaceObject (4), PlaceObject2 (26), PlaceObject3 (70) | depth order, matrices, CXFORMWITHALPHA, clip depth, ratio, visible |
| RemoveObject (5), RemoveObject2 (28), ShowFrame (1) | the timeline |
| SetBackgroundColor (9) | the root frame's background (white when absent) |
| ExportAssets (56), SymbolClass (76) | `--symbol` |
| DefineButton (7), DefineButton2 (34), DefineButtonCxform (23) | a button in its up state |
| DefineBitsLossless (20), DefineBitsLossless2 (36) | bitmap fills and placed bitmaps |
| DefineBits (6) | a JPEG that shares tag 8's JPEGTables (through Pillow) |
| DefineBitsJPEG2 (21) | a PNG always; a JPEG or GIF through Pillow |
| DefineBitsJPEG3 (35), DefineBitsJPEG4 (90) | the image with its zlib alpha (PNG always, JPEG through Pillow); JPEG4's deblocking is not done |

A DefineBitsJPEG2/3/4 holding a JPEG or GIF is decoded with Pillow when it is
installed (JPEG has no decoder in the stdlib); without Pillow it is reported,
not drawn as a wrong colour. An animated GIF is its first frame.
DefineMorphShape and DefineMorphShape2 use the ratio from PlaceObject2/3.
Paired edges share a subdivision count, including line-to-curve changes.
Solid colours, gradient stops/focal points, stroke widths, and gradient/bitmap
matrices follow the same ratio; drawing a morph character by `--id`/`--symbol`
uses its start shape (ratio 0). Malformed morph tags are reported in
`Movie.unsupported` without dropping the rest of the movie.
PlaceObject3 visibility and blend mode are kept as placement state: a later
Move that omits those fields leaves them as they were, and hidden placements
stay in the display list (their children do not draw or contribute to bounds).
Tags after the last ShowFrame are definitions/metadata, not an extra frame.
The pairing approach follows [SWFRecomp-CC](https://github.com/PeerInfinity/SWFRecomp-CC/blob/48f6ca5978c0244086869709c20540d4f610f2d1/SWFRecomp/src/swf.cpp#L8868).
Text, fonts, sounds and binary data are reported as
unsupported. A button is drawn in its up state (a picture has no mouse): the
records of the other states are kept for the canvas only, and a button with no
up record (an invisible click area) draws nothing.

## Fill rule

SWF fills are even-odd unless DefineShape4's `UsesFillWindingRule` flag asks
for non-zero (the SWF specification; Ruffle's `FillRule::from_flags`). `auto`,
the default, follows that; `nonzero` and `evenodd` force one. Holes are made by
even-odd, so two contours of one fill drawn the same way cancel. Strokes are
always filled non-zero (their round joins and caps overlap).

## Shape quirks

Three details of the shape stream differ from a naive reading of the
specification, and real files need them: a gradient record starts with one
flags byte (`UB[2]` spread, `UB[2]` interpolation, `UB[4]` NumGradients); the
style arrays of a `StateNewStyles` record start on the next byte boundary; and
`MoveTo` sets the pen position absolutely (Flash, Ruffle and FFDec all do it;
the specification calls it a delta). Gradients live in the gradient square,
-16384..16384 twips around (0,0).

## How the picture maps to the runtime

The RGBA pixels are the same as `tools/port.py convert_png` takes from FFDec's
PNG, so the `.argb` file is what `flash/flash.c embed_read` loads:

* header: u32 `width | flags`, u32 height;
* bit 31 run-length codes (`0x80000000|n` + pixel, or `n` + n pixels),
  bit 30 a palette (u32 count, the ARGB colours, then an index byte a pixel),
  bit 29 the "palette tried" stamp, bit 28 deflate (`[u32 zlen][u32 rawlen]` +
  raw deflate), bits 0-27 the width;
* a pixel is ARGB in a little-endian u32: `(a << 24) | (r << 16) | (g << 8) | b`.

The writer tries the palette (256 colours or fewer), else run-length codes,
and deflates, exactly as `port.py convert_png(..., rle=True, palette=True,
deflate=True)` does.

## Limitations

* JPEG and GIF bitmaps need Pillow (optional, as `tools/port.py`'s
  `convert_png` does): without it they are reported with the reason.
* Filters, blend modes: not applied.
* Morph shapes: a start and end that do not pair up (another number of paths,
  or of points in a contour) keep the start geometry and move only the paints.
  Colours use Flash's integer weights; `morph.interpolate(..., ffdec_compat=True)`
  rounds as FFDec does (one level apart at some ratios). The timeline export
  (tools/swftimeline) still reports a morph shape as unsupported.
* Gradient interpolation mode (linear RGB) is ignored: the stops interpolate in
  sRGB; the spread modes (pad, reflect, repeat) are applied.
* Clip depth masks: a clipper masks the depths above it up to its clip depth;
  a mask nested in another mask is approximate.
* Scripts (DoAction, clip actions, button actions) are never run: a nested
  sprite loops, it does not stop.
* Strokes are round joins and caps of one width; miter/bevel joins, square caps,
  `NoHScale`/`NoVScale` and pixel hinting are ignored. Gradient strokes work,
  bitmap strokes only where the paint has a bitmap.
* Text, fonts and sounds are not drawn (a character's room still counts in a
  sprite's canvas, as FFDec's export does).
* A button draws its up state only; over, down and hit-test are for the mouse.
* A sprite's picture is its stage at one frame; FFDec's sprite export is the
  union of all frames, so its PNG can be larger than `--frame 0`.
* Placed DefineBits characters assume the SWF convention that their pixel size
  is 20 twips a pixel; bitmap fills use the fill matrix as the spec defines it.
* `--frame` past the timeline's end draws the last frame (a warning).

## Tests

```
python tools/swfdraw/test_draw.py
python tools/swfdraw/test_morph_timeline.py
python tools/swfdraw/test_gradient_math.py
python tools/swfdraw/test_contour_fill.py
python tools/swfdraw/test_matrix_cxform.py
python tools/swfdraw/test_raster_compositing.py
python tools/swfdraw/test_morph.py
```

The fixtures are SWFs built in memory: a 100x100 red rectangle, a scaled and a
90-degree rotated placement, a stroke, a two-shape sprite in both depth orders,
two frames, a nested sprite, a masking clipper, a self-containing sprite, a
linear gradient, a bitmap fill, DefineShape4, a mid-byte `StateNewStyles` style
set, an absolute `MoveTo`, the malformed-shape case, the root frame's
background, FWS/CWS/ZWS, and the PNG / `.argb` round trips. `test_morph_timeline.py`
adds paired straight/curved morph edges, placement ratios, colour interpolation
and direct morph rendering. A test of shapes 6, 10 and 12 of
`_platformgame/assets_r2/sprites_0005.swf` runs only when that file is there.
