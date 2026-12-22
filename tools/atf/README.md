# atf: Stage3D's compressed textures for the 3DS

`atf.py` reads and writes ATF (Adobe Texture Format). A game made for desktop AIR has DXT textures, often packed as
JPEG-XR + LZMA. The 3DS has neither; its graphics chip has ETC1, with a plane of 4-bit alpha beside it, up to 1024x1024.

```
python tools/atf/atf.py in.atf out.png
python tools/atf/atf.py in.png out.atf [largest side, 1024]
```

From a game's own script: `atf.read(bytes)` gives a PIL picture, `atf.write(picture, size=1024)` an ATF of ETC1 with all
its mip levels (`../samorost1/port/make_levels.py` does this for textures inside level files).

- **Size.** A texture larger than `size` keeps its width and height in the header and has its upper levels empty, as
  `png2atf -n` writes it. The program sees the size it knows, so the places in its atlas stay right;
  `flash.display3D.textures.Texture` takes the first level that is there.
- **Alpha.** Written only when a pixel needs it (ETC1A4: 1 byte a pixel in place of a half). Colours are NOT multiplied by
  alpha, as ATF textures are in Flash: Starling and Away3D draw them with SOURCE_ALPHA. Pixels with alpha 0 count
  almost nothing when a block's colours are chosen.
- **On the console** the blocks stay compressed (`BitmapData.etc`) and only their order changes (`flash/etc1_pica.h`).
- **Windows only** for JPEG-XR: Windows' own codec reads it (`decode_jxr.ps1`). `ValueError` elsewhere.

Tests: `python -m unittest test_atf` in this folder.
