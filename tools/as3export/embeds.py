"""The [Embed] lines and the _assets folder, named as FFDec names them.

`ffdec-cli -exportembed -export script` writes, next to the classes, `_assets/<file>` for every class that is a
SymbolClass name of a picture, sound, data block or font, and puts `[Embed(source="/_assets/<file>", ...)]` on the
class. port.py converts those files; the games' own files name them too (home/3ds/art.json, depth maps, port/lang
ids), so the names must be FFDec's:

- `<id>_<name>.<ext>` when every SymbolClass / ExportAssets entry of the character gives the same name, the names
  joined with "_" in tag order (an exported sound: `29_a.B_Snd_a.B_Snd.mp3`, the ExportAssets and the SymbolClass);
- `<id>.<ext>` when several classes share the character (Blocks Cometh's `20.png`);
- a font: `<id>_<name>_<font name>.ttf`, with fontName / fontFamily / ... lines;
- a sprite or shape: `source="/_assets/assets.swf", symbol="symbol<id>"`, a file FFDec does not write (port.py
  leaves such an Embed out, as with FFDec's export).

Pictures: DefineBitsLossless/2 as PNG (the colours as FFDec writes them: see unpremultiply), sounds: MP3 as it is in
the SWF (without the 2-byte SeekSamples), PCM/ADPCM as WAV, data: DefineBinaryData as it is.
"""
import struct
import sys
import zlib
from pathlib import Path

HERE = Path(__file__).resolve().parent
for sub in ("../swfexport", "../avm1", "../swffont", "../swftimeline"):
    p = str((HERE / sub).resolve())
    if p not in sys.path:
        sys.path.insert(0, p)

import export_assets as ea  # noqa: E402
from bytecode import DecodeError, Reader  # noqa: E402

IMAGE_TAGS = (20, 21, 35, 36)
SOUND_TAG = 14
BINARY_TAG = 87
FONT_TAGS = (48, 75)          # DefineFont2 / DefineFont3 (they carry a name and the outlines)
SYMBOL_TAGS = (2, 22, 32, 83, 39, 7, 34, 46, 84,   # shapes, sprites, buttons, morph shapes: drawn from the SWF
               11, 33, 37, 60, 6, 10, 62, 91)    # texts, edit texts, video, JPEG with tables, other fonts
DEFINE_TAGS = IMAGE_TAGS + (SOUND_TAG, BINARY_TAG) + FONT_TAGS + SYMBOL_TAGS


class Embeds:
    """the characters of one SWF that classes embed: {class name: Entry}"""

    def __init__(self, swf_path):
        self.path = Path(swf_path)
        movie, tags, errors = ea.load(self.path)
        self.errors = list(errors)
        self.names = {}       # id -> [names] in tag order (ExportAssets and SymbolClass entries)
        self.tags = {}        # id -> the defining tag
        self.class_names = {}  # id -> [SymbolClass names]
        self.font_names = {}  # font id -> the name in DefineFontName (the family FFDec writes)
        self.align_zones = set()   # font ids with DefineFontAlignZones: advancedAntiAliasing="true"
        self.movie = movie
        self.document = None      # the SymbolClass name of character 0: the main timeline's class
        self.background = 0       # SetBackgroundColor
        for t, _place in tags:
            if t.code == 9 and len(t.body) >= 3:
                self.background = t.body[0] << 16 | t.body[1] << 8 | t.body[2]
            elif t.code == 76 and self.document is None:
                for cid, name in self.symbol_entries(t):
                    if cid == 0:
                        self.document = name
        for t, _place in tags:
            if t.code == 88 and len(t.body) > 2:
                fid = struct.unpack_from("<H", t.body, 0)[0]
                self.font_names[fid] = t.body[2:].split(b"\0", 1)[0].decode("utf-8", "replace")
            elif t.code == 73 and len(t.body) >= 2:
                self.align_zones.add(struct.unpack_from("<H", t.body, 0)[0])
            elif t.code in (56, 76):
                for cid, name in self.symbol_entries(t, report=True):
                    if cid:
                        self.names.setdefault(cid, []).append(name)
                        if t.code == 76:
                            self.class_names.setdefault(cid, []).append(name)
            elif t.code in DEFINE_TAGS and len(t.body) >= 2:
                self.tags.setdefault(struct.unpack_from("<H", t.body, 0)[0], t)
        self.by_class = {}
        for cid, names in self.class_names.items():
            for name in dict.fromkeys(names):
                self.by_class[name] = cid

    def symbol_entries(self, t, report=False):
        """the (id, name) entries of an ExportAssets / SymbolClass tag; a cut tag gives the entries before the
        cut (with report, the cut is recorded in errors)"""
        out = []
        r = Reader(t.body)
        try:
            for _ in range(r.u16()):
                out.append((r.u16(), r.cstr()))
        except DecodeError as e:
            if report:
                self.errors.append(("%s tag" % ("SymbolClass" if t.code == 76 else "ExportAssets"),
                                    "cut short after %d entries: %s" % (len(out), e)))
        return out

    def stem(self, cid):
        """<id>_<every ExportAssets / SymbolClass name, in tag order>, or <id> when classes share the character
        (Canabalt 3_a.FlxGame_SndFlixel_a.FlxGame_SndFlixel, Snailiad 48_carelia1loop2_Music_Area1Song,
        Blocks Cometh 20)"""
        names = self.names.get(cid, [])
        if not names or len(set(self.class_names.get(cid, []))) > 1:
            return str(cid)
        return "%d_%s" % (cid, "_".join(ea.safe_name(n) for n in names))

    def kind(self, cid):
        if cid not in self.tags:
            return "symbol"       # a sprite (the reader keeps DefineSprite apart from the frames' tags)
        code = self.tags[cid].code
        if code in IMAGE_TAGS:
            return "image"
        if code == SOUND_TAG:
            return "sound"
        if code == BINARY_TAG:
            return "binary"
        if code in FONT_TAGS:
            return "font"
        return "symbol"

    def rename(self, table):
        """the classes as3names.rename_classes gave another name (the files keep theirs)"""
        def new(full):
            return ".".join(table.get(part, part) for part in full.split("."))
        self.by_class = {new(name): cid for name, cid in self.by_class.items()}
        self.document = new(self.document) if self.document else self.document

    def class_metadata(self, class_name):
        """the lines FFDec puts above a class: [SWF(...)] on the document class, [Embed(...)] on an asset class"""
        if class_name == self.document and self.movie is not None:
            rate = self.movie.frame_rate
            rate_text = ("%d" % rate) if rate == int(rate) else ("%g" % rate)
            return ['[SWF(width="%d", height="%d", backgroundColor="#%06X", frameRate="%s")]' % (
                self.movie.width, self.movie.height, self.background, rate_text)]
        return self.metadata(class_name)

    def metadata(self, class_name):
        """the [Embed(...)] lines of a class, or [] when it embeds nothing"""
        cid = self.by_class.get(class_name)
        if cid is None:
            return []
        kind = self.kind(cid)
        if kind == "symbol":
            return ['[Embed(source="/_assets/assets.swf", symbol="symbol%d")]' % cid]
        file = self.file_name(cid)
        if file is None:
            return []
        if kind == "binary":
            return ['[Embed(source="/_assets/%s", mimeType="application/octet-stream")]' % file]
        if kind == "font":
            return self.font_metadata(cid, file)
        return ['[Embed(source="/_assets/%s")]' % file]

    def file_name(self, cid):
        kind = self.kind(cid)
        t = self.tags[cid]
        if kind == "image":
            if t.code in (20, 36):
                return self.stem(cid) + ".png"
            if t.code == 21:
                data = t.body[2:]
            else:
                size = struct.unpack_from("<I", t.body, 2)[0]
                data = t.body[6:6 + size]
            data = ea.fix_jpeg(data)[0]
            ext = ea.image_ext(data)
            if t.code == 35 and (ext == ".png" or (ext == ".jpg" and jpeg3_merged(t) is not None)):
                return self.stem(cid) + ".png"
            return self.stem(cid) + ext
        if kind == "sound":
            fmt = t.body[2] >> 4
            return self.stem(cid) + (".mp3" if fmt == 2 else ".wav")
        if kind == "binary":
            return self.stem(cid) + ".bin"
        if kind == "font":
            try:
                info = self.font_info(cid)
            except DecodeError as e:  # a font tag cut before its name: no file, no [Embed] line
                self.report(cid, e)
                return None
            return "%s_%s.ttf" % (self.stem(cid), ea.safe_name(info["name"]))
        return None

    def report(self, cid, e):
        error = ("character %d" % cid, "%s: %s" % (type(e).__name__, e))
        if error not in self.errors:  # the same character is asked for more than once
            self.errors.append(error)

    # ---- files
    def write(self, outdir, only=None):
        """writes the files of the embedded characters (of the classes in `only`, or all) to outdir; -> [names]"""
        outdir = Path(outdir)
        written = []
        ids = {cid for name, cid in self.by_class.items() if only is None or name in only}
        # every outline font, also the ones no class embeds (the text fields' fonts: Fear Less! 41_Arial.ttf)
        ids |= {cid for cid, t in self.tags.items() if t.code in FONT_TAGS and self.glyph_count(cid) > 0}
        for cid in sorted(ids):
            kind = self.kind(cid)
            if kind == "symbol":
                continue
            if self.file_name(cid) is None:
                continue
            data = self.file_data(cid)
            if data is None:
                continue
            outdir.mkdir(parents=True, exist_ok=True)
            (outdir / self.file_name(cid)).write_bytes(data)
            written.append(self.file_name(cid))
        return written

    def file_data(self, cid):
        kind = self.kind(cid)
        t = self.tags[cid]
        try:
            if kind == "image":
                return image_png(t)
            if kind == "sound":
                return sound_data(t)
            if kind == "binary":
                return t.body[6:]
            if kind == "font":
                import ttf
                return ttf.from_define_font(t.code, t.body)
        except Exception as e:  # noqa: BLE001 - one bad character must not stop the export
            self.errors.append(("character %d" % cid, "%s: %s" % (type(e).__name__, e)))
        return None

    # ---- fonts
    def glyph_count(self, cid):
        try:
            return font_glyph_count(self.tags[cid])
        except DecodeError as e:
            self.report(cid, e)
            return 0

    def font_info(self, cid):
        t = self.tags[cid]
        r = Reader(t.body)
        r.u16()
        flags = r.u8()
        r.u8()            # language
        name = r.take(r.u8()).split(b"\0", 1)[0].decode("utf-8", "replace")
        return {"name": name, "bold": bool(flags & 0x01), "italic": bool(flags & 0x02)}

    def font_metadata(self, cid, file):
        """fontName: the name in the font tag (the one text fields ask for: Flixel's "system"); fontFamily: the
        font's real name from DefineFontName ("Nokia Cellphone FC"); unicodeRange: the code table as ranges"""
        info = self.font_info(cid)
        lines = ['[Embed(source="/_assets/%s",' % file]
        lines.append('fontName="%s",' % info["name"])
        lines.append('fontFamily="%s",' % self.font_names.get(cid, info["name"]))
        lines.append('mimeType="application/x-font",')
        lines.append('fontWeight="%s",' % ("bold" if info["bold"] else "normal"))
        lines.append('fontStyle="%s",' % ("italic" if info["italic"] else "normal"))
        ranges = unicode_ranges(font_codes(self.tags[cid]))
        if ranges:
            lines.append('unicodeRange="%s",' % ranges)
        lines.append('advancedAntiAliasing="%s",' % ("true" if cid in self.align_zones else "false"))
        lines.append('embedAsCFF="false"')
        lines.append(')]')
        return lines


def font_glyph_count(t):
    r = Reader(t.body)
    r.u16()
    r.u8()
    r.u8()
    r.take(r.u8())
    return r.u16()


def font_codes(t):
    import export_fonts
    font = export_fonts.parse_define_font2(t.body, t.code)
    return sorted({g.code for g in font.glyphs if g.code is not None})


def unicode_ranges(codes):
    """[32, 33, ..., 126, 161] -> "U+0020-007E,U+00A1-00A1" """
    out = []
    k = 0
    while k < len(codes):
        j = k
        while j + 1 < len(codes) and codes[j + 1] == codes[j] + 1:
            j += 1
        out.append("U+%04X-%04X" % (codes[k], codes[j]))
        k = j + 1
    return ",".join(out)


def image_png(t):
    r = Reader(t.body)
    r.u16()
    if t.code in (20, 36):
        fmt = r.u8()
        w, h = r.u16(), r.u16()
        if fmt == 3:
            r.u8()
        raw = zlib.decompress(r.take(r.left()))
        rgba = ea.lossless_rgba(fmt, w, h, raw, t.code == 36)
        if t.code == 36:
            rgba = unpremultiply(rgba)
        return ea.png_bytes(w, h, rgba)
    if t.code == 21:
        # FFDec writes the JPEG through its JpegFixer: no erroneous header, SOI and EOI in place
        return ea.fix_jpeg(r.take(r.left()))[0]
    size = r.u32()
    image = ea.fix_jpeg(r.take(size))[0]
    alpha = zlib.decompress(r.take(r.left()))
    ext = ea.image_ext(image)
    if ext == ".png":
        merged = ea.merge_alpha(image, alpha)
    elif ext == ".jpg":
        merged = ea.merge_jpeg_alpha(image, alpha)
    else:
        merged = None
    if merged:
        w, h, rgba = merged
        return ea.png_bytes(w, h, rgba)
    return image


def jpeg3_merged(t):
    """(w, h, RGBA) of a DefineBitsJPEG3 whose JPEG and alpha can be merged, or None
    (no Pillow, a JPEG it cannot read, an alpha of the wrong size or broken data):
    file_name names the file .png exactly when this is not None"""
    try:
        r = Reader(t.body)
        r.u16()
        image = r.take(r.u32())
        alpha = zlib.decompress(r.take(r.left()))
    except Exception:  # noqa: BLE001 - broken data: image_png reports it when it is written
        return None
    return ea.merge_jpeg_alpha(image, alpha)


unpremultiply = ea.unpremultiply  # one implementation, shared with swfexport


def sound_data(t):
    """MP3 without the 2-byte SeekSamples; PCM/ADPCM wrapped as a proper RIFF/WAVE file."""
    fmt = t.body[2] >> 4
    data = t.body[7:]
    if fmt == 2:
        return data[2:]
    if fmt in (0, 1, 3):
        flags = t.body[2]
        rate = (5512, 11025, 22050, 44100)[(flags >> 2) & 3]
        channels = 2 if (flags & 1) else 1
        is16 = (flags >> 1) & 1
        samples = struct.unpack_from("<I", t.body, 3)[0]
        if fmt == 1:
            import export_timeline as et
            return et.wav_bytes(et.decode_swf_adpcm(data, channels, samples), rate, channels, 16)
        import export_timeline as et
        return et.wav_bytes(data, rate, channels, 16 if is16 else 8)
    return data
