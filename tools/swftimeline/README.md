# swftimeline

What a SWF's sprites, buttons and text fields are made of, for a game that was built on the Flash timeline.
The translated code only has the classes; the levels, the buttons and the named instances (`stage.ball`,
`panel.restart_btn`) are in the SWF's tags.

```
python tools/swftimeline/export_timeline.py INPUT.swf OUTDIR
python tools/swftimeline/test_export_timeline.py
```

`tools/port.py assets` runs it into `assets/_swf/` when `port.json` has `"timeline": "<the swf>"`; the program
reads it with `flash.display.SwfTimeline` (`tools/as2c/lib`). Shapes, placed bitmaps and static texts become
pictures (`<character id>.argb`), drawn at the largest scale they are placed with (1 to 3).

## timeline.bin

Big endian (ByteArray's default). `utf` is a u16 length and UTF-8 bytes (`ByteArray.readUTF`). Lengths and
places are SWF pixels.

```
"SWTL", u8 version (2), u16 stage width, u16 stage height, u16 count
count times: u16 character id, u8 kind, u32 size, then size bytes:
  0 nothing
  1 picture   f32 x, f32 y (its top left corner in the character's space), f32 scale (picture pixels a pixel)
  2 timeline  u16 frames, u16 labels; labels: u16 frame, utf name; then for each frame: entries, u16 count, u16 depths;
              then u16 count of sounds, each u16 frame (1-based), u16 sound, u8 flags (1 stop it, 2 not while it
              plays), u16 loops (1: once)
  3 button    entries four times: up, over, down, hit
  4 edit text f32 x, y, w, h; utf font; f32 size; u32 ARGB; u8 align; u16 flags; f32 leading; utf text
entries: u16 count, then:
  u16 depth, u16 character, u16 key, f32 a, b, c, d, tx, ty, u8 flags
  flags & 1: f32 red, green, blue, alpha multipliers, f32 red, green, blue, alpha offsets (0..255)
  flags & 2: utf instance name, utf property name (as the translator names it)
  flags & 4: u16 clip depth (the entry masks the entries above it up to this depth)
  flags & 8: u8 blend mode (PlaceObject3's number: 3 multiply, 4 screen, 8 add, ...)
```

A timeline's frame holds only what changed since the frame before: its entries are the placements that are new or
differ (matrix, colour, name, clip, blend) from the same depth of the frame before, and the depths after them are
the ones it takes away. The first frame is relative to an empty one. A frame's whole content is the frame before
without the taken depths, with its entries on top. (Version 1 wrote every placement of every frame: GROW CUBE's
cube was 835 000 of them, 38 MB in the program; as changes it is 2 700.) A button's four states are whole.

Sounds: the StartSound tags of a sprite's frames (GROW CUBE's effects and music are clips that start them). With
`sounds_dir` the exporter writes the MP3 of every sound used as `<sound id>.mp3`; `tools/port.py assets` makes them
`_swf/sound<id>.mp3.dsp`, and the program starts one when its frame is entered (a jump included). MP3 sounds only;
an envelope, an in point and an out point are left out.

Character 0 is the root timeline. `key` is the frame that placed the instance: the same depth, character and key
in another frame is the same instance. Edit text flags: 1 multiline, 2 word wrap, 4 password, 8 selectable,
16 html, 32 embedded font, 64 border, 128 bold, 256 italic, 512 read only.

## Not carried over

Morph shapes and filters of a placement, a blend mode behind a filter list, sounds attached to frames, clip actions.
