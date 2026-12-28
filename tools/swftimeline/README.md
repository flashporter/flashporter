# swftimeline

What a SWF's sprites, buttons and text fields are made of, for a game that was built on the Flash timeline.
The translated code only has the classes; the levels, the buttons and the named instances (`stage.ball`,
`panel.restart_btn`) are in the SWF's tags.

```
python tools/swftimeline/export_timeline.py INPUT.swf OUTDIR
python tools/swftimeline/test_export_timeline.py
```

`tools/port.py assets` runs it into `assets/_swf/` when `port.json` has `"timeline": "<the swf>"`; the program
reads it with `flash.display.SwfTimeline` (`tools/as2c/lib`). Both SymbolClass and ExportAssets sprites are roots, including clips created only by name.
The exporter visits each timeline once per pass and shares unchanged placements across frames.
A move creates a new placement record so the previous frame keeps its transform.

A SWF inside the game's code (`port.json` `"translated": {"embedded": true}`) goes into the same folder: its ids, pictures
and sounds are moved up by a base (`export(..., more=[(swf, base)])`), and the program gets a small SWF with only the
header and that base (`stub`), so `Loader.loadBytes` finds its main timeline.

A picture larger than 1024x512, or longer than 1024 on a side, is cut into tiles (`LARGE_AREA`; `compact` cuts at
`TILE_AREA`). A character that has a picture for a language in `port/lang/pictures` stays whole (`whole`).

Shapes, placed bitmaps and static texts become
pictures (`<character id>.argb`), drawn at the largest scale they are placed with (1 to 3).

## timeline.bin

Big endian (ByteArray's default). `utf` is a u16 length and UTF-8 bytes (`ByteArray.readUTF`). Lengths and
places are SWF pixels.

```
"SWTL", u8 version (2), u16 stage width, u16 stage height, u16 count
count times: u16 character id, u8 kind, u32 size, then size bytes:
  0 nothing
  1 picture   f32 x, f32 y (its top left corner in the character's space), f32 scale (picture pixels a pixel)
              then, for a static text or a morph shape, u8 form: 1 static text, followed by utf text (its
              characters, a new line as \n), or 2 morph shape (SwfTimeline makes a StaticText or a MorphShape),
              3 a shape with nothing to see (all alpha 0), only there for the pointer: its picture says where, or
              4 where the pointer is on a shape whose bitmap or gradient has clear parts (Flash asks where it is filled):
              f32 cells a pixel, u16 cells across, u16 down, u8 1 all of them, or 0 and a bit for each (lowest first)
  2 timeline  u16 frames, u16 labels; labels: u16 frame, utf name; then for each frame: entries, u16 count, u16 depths;
              then u16 count of sounds, each u16 frame (1-based), u16 sound, u8 flags (1 stop it, 2 not while it
              plays), u16 loops (1: once); the main timeline with more than one scene: then u16 count of scenes, each
              u16 first frame (1-based), utf name
  3 button    entries four times: up, over, down, hit; when it has sounds: four times u16 sound (0: none), u8 flags, u16 loops
              (flags and loops as in a timeline), for the pointer leaving it, coming onto it, pressing it, letting it go
  4 edit text f32 x, y, w, h; utf font; f32 size; u32 ARGB; u8 align; u16 flags; f32 leading; utf text
  6 video     u16 base, u16 frames, u16 width, u16 height: frame n (a placement's ratio) is the character base + n in the
              entries; its pictures are in `<character id>.vid` (video.py describes the file; flash/video_decode.c plays it)
entries: u16 count, then:
  u16 depth, u16 character, u16 key, f32 a, b, c, d, tx, ty, u8 flags
  flags & 1: f32 red, green, blue, alpha multipliers, f32 red, green, blue, alpha offsets (0..255)
  flags & 2: utf instance name, utf property name (as the translator names it)
  flags & 4: u16 clip depth (the entry masks the entries above it up to this depth)
  flags & 8: u8 blend mode (PlaceObject3's number: 3 multiply, 4 screen, 8 add, ...)
  flags & 16: hidden (PlaceObject3's visible field is 0): the instance is there with visible = false
  flags & 32: its filters: u8 count, then each: u8 kind (PlaceObject3's number), u8 quality, u8 flags, u8 colours, u8 numbers;
              colours: u32 0xRRGGBB, f32 alpha (0..1), u8 ratio; numbers: f32 (tools/avm1/swf.py Filter says which)
```

A timeline's frame holds only what changed since the frame before: its entries are the placements that are new or
differ (matrix, colour, name, clip, blend) from the same depth of the frame before, and the depths after them are
the ones it takes away. The first frame is relative to an empty one. A frame's whole content is the frame before
without the taken depths, with its entries on top. (Version 1 wrote every placement of every frame: GROW CUBE's
cube was 835 000 of them, 38 MB in the program; as changes it is 2 700.) A button's four states are whole.

Sounds: the StartSound tags of a sprite's frames (GROW CUBE's effects and music are clips that start them) and the four of a
button's DefineButtonSound (flash.display.SimpleButton starts them, in an AVM1 movie too). With
`sounds_dir` the exporter writes every sound used (MP3 as `<sound id>.mp3`, PCM and ADPCM decoded to
`<sound id>.wav`; format 0 is native little-endian like format 3); `tools/port.py assets` makes them
`_swf/sound<id>.dsp`/sources, and the program starts one when its frame is entered (a jump included). MP3, PCM
and ADPCM are supported. A timeline's streamed sound (SoundStreamBlock, MP3 only) is one file, `stream_<timeline id>.mp3`:
flash.display.SwfStream plays it while the clip plays (the AVM1 player has its own way); an envelope, an in point and an out point are left out.

Character 0 is the root timeline. `key` is the frame that placed the instance: the same depth, character and key
in another frame is the same instance. Edit text flags: 1 multiline, 2 word wrap, 4 password, 8 selectable,
16 html, 32 embedded font, 64 border, 128 bold, 256 italic, 512 read only.
A picture is made as large as the largest scale its character is placed with (`Swf.reach`). A camera clip (an invisible clip whose
script scales its parent so that the clip fills the stage) makes all that is placed in the same frame nearer: `Swf.cameras` finds one
by its script, and `reach` counts its scale in.

A picture larger than 256x256 on the stage is made at the size the screen shows it (`screen_scale`). A small shape that is placed far larger than
`MAX_SCALE` gets the detail of that close-up, up to the same area (`closeup_scale`). A mask that is a plain upright box is known as one
(`box_of`), so it cuts by a clip rectangle and needs no layer.

## Not carried over

Clip actions (AS3 movies have none). The AVM1 packer handles clip actions separately (see ../avm1/README.md).

## Paged pictures

Compact exports split pictures wider or taller than 512 pixels, or of more than 65,536 (`TILE_AREA`: no block over 256 KB, for a
64 MB console has no larger hole after some minutes of play), into 256-pixel cells. A picture of an earlier export that this
one does not write is deleted.
SWTL kind 5 starts with the same three floats as a picture, followed by the full
raster width and height as two unsigned 16-bit values. Cells follow in row-major
order. Each record stores the left and top offsets in bytes and the cropped width
and height as two unsigned 16-bit values. All multi-byte values are big-endian.
A zero extent means that the cell has no painted pixels. The renderer skips it.
The early 16-byte variant has no cropping records. Its cells use the full area.
The cells can be followed by form 4 of a picture (above).

The index in _swf/<id>_<index>.argb starts at zero and counts empty cells too.
For a single picture with bit 7 set in the form byte, two u16 values after
that byte give the original width and height. The usual form payload follows.
The file `<id>_h.argb` holds a half-size copy for distant stage draws.
A densely tiled picture can also have a quarter-size image named `<id>.argb`.
For these tiled records, bit 6 together with bit 7 adds `<id>_h.argb` at
one eighth of the original dimensions. Bit 5 with bit 7 marks a second
tile grid at half resolution, named `<id>_h_<index>.argb`. Each 256-pixel
cell covers 512 original pixels, without cropping. These files use the same
alpha-weighted 2x2 reduction as the GPU upload, repeating odd edges.
Bit 7 of the tiled form byte indicates the quarter-size image. The lower six bits keep
the form. Older records without the bit keep their tiled drawing path.
The stage can use the smaller image when no axis or diagonal stretches four
source pixels beyond one screen pixel. The original pages and masks remain
available for zooming, bitmap drawing and pointer tests.

The exporter keeps a transparent texel around painted regions where available.
The renderer applies the same offsets to drawing and hit testing. Bounds use
the original raster dimensions even when no tiles have been requested.
The shared cache evicts least recently used pages at 128 entries or 12 MiB of
decoded pixels, but never one that this frame or the last one drew. Queued GPU draws may still reference an evicted image until
the end of the frame. This limit excludes texture memory and decoder buffers.

Point tests create one bit per texel from the decoded page on first use.
Alpha values from 1 to 255 set the bit. Rows share a byte at non-aligned
widths. A separate ring retains up to 64 masks (512 KiB of bit data).
The first test may load a colour page. Later tests can use the mask even
after the colour page has been evicted. Masks apply to immutable pages only.
