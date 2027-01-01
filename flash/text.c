/* flash.text.NativeTextField / NativeTextFormat subset used by FlxText.
 * Glyphs come from fonts rasterised at build time (tools/port.py convert_font)
 * from the same TTF files the SWF embeds. ADAPTATION: Flash's own text
 * rasteriser and exact line metrics are approximated by the TTF metrics. */
#include "text.h"
#include "readahead.h"
#include "foresee.h"
#include <math.h>
#include <string.h> /* memset */

const char *TextField_fontRoot = "assets/fonts";

typedef struct Glyph {
	uint32_t code; /* the code point, sorted: a binary search finds it */
	uint8_t w, h;
	uint16_t advance; /* in 1/256 pixel: whole in a pixel font; a smooth one's letters rounded each to a pixel made "Lvl.MAX" 4 of 45
	                     pixels wider, and it broke into two lines (GROW CUBE, 2026-12-17) */
	int8_t xoff, yoff;
	uint8_t *alpha;
} Glyph;

typedef struct Font {
	const char *name; /* the whole name: a [32] copy cut a longer one, never found again (read again at every use) */
	int size;
	int ascent, descent;
	Number lineHeight; /* whole but for a font that is a part of another size (font_scaled): 14 lines of 7 for 6.5 ran out of the page */
	Number part; /* 1; else this font is the glyphs of a file of another size, to be drawn so large (font_scaled) */
	Glyph *glyphs; /* from the .font file: format 1 is the 95 ASCII glyphs, format 2 the ones the text needs */
	int glyphCount;
	bool ahead; /* no text has asked for it yet (TextField_fontTick) */
	struct Font *next;
} Font;

#define FONT_MAGIC 0x544E4F46u /* "FONT", the first word of format 2 */
#define FONT_VERSION 2
#define FONT_VERSION_FINE 3 /* as 2, after each glyph's advance a byte with its 256ths of a pixel */
#define FONT_MAX_GLYPHS 65536

static Font *fonts;

static const char *font_file(const char *name)
{
	/* "system" is Flixel's embedded nokiafc22 font. */
	if (name == NULL || name[0] == 0 || as3_streq(name, "system")) {
		return "system";
	}
	return name;
}

/* A FONT'S FILE IN ONE PIECE. Its letters were read one by one, four small reads and a block of memory for each of several hundred: 100 to 150 ms
   when a text of a new size came (Anodyne's title, Azahar, 2027-01-01). The piece stays, the letters' pixels are in it (fonts are never let go; not the collector's
   memory, whose blocks may move). in NULL: from the piece; else there was no memory for it, and the letters are read one by one */
typedef struct FontIn {
	const uint8_t *at, *end;
	FILE *in;
} FontIn;

static bool font_take(FontIn *f, void *to, size_t n)
{
	if (f->in != NULL) {
		return fread(to, n, 1, f->in) == 1;
	}
	if ((size_t)(f->end - f->at) < n) {
		return false;
	}
	memcpy(to, f->at, n);
	f->at += n;
	return true;
}

static bool font_open(FontIn *f, const char *path)
{
	*f = (FontIn){0};
	void *data = NULL;
	size_t size = 0;
	if (aheadTake(path, &data, &size)) {
		f->at = data, f->end = f->at + size;
		return true;
	}
	FILE *in = fopen(path, "rb");
	if (in == NULL) {
		return false;
	}
	const long end = fseek(in, 0, SEEK_END) == 0 ? ftell(in) : 0;
	rewind(in);
	uint8_t *piece = end > 0 ? malloc((size_t)end) : NULL;
	if (piece == NULL || fread(piece, (size_t)end, 1, in) != 1) {
		free(piece);
		rewind(in);
		f->in = in;
		return true;
	}
	fclose(in);
	f->at = piece, f->end = piece + end;
	return true;
}

static void font_close(FontIn *f)
{
	if (f->in != NULL) {
		fclose(f->in);
	}
}

/* one glyph entry after its code point: 5 header bytes then w*h alpha bytes */
static bool glyph_read(Glyph *gl, FontIn *in, bool fine)
{
	uint8_t g[5], part = 0;
	if (!font_take(in, g, 1) || (fine && !font_take(in, &part, 1)) || !font_take(in, g + 1, 4)) {
		return false;
	}
	gl->advance = (uint16_t)(g[0] << 8 | part);
	gl->w = g[1];
	gl->h = g[2];
	gl->xoff = (int8_t)g[3];
	gl->yoff = (int8_t)g[4];
	const size_t n = (size_t)gl->w * gl->h;
	if (in->in == NULL) {
		if ((size_t)(in->end - in->at) < n) {
			return false;
		}
		gl->alpha = (uint8_t *)in->at;
		in->at += n;
		return true;
	}
	gl->alpha = as3_alloc_atomic(n + 1); /* (not scanned: pixels that look like an address kept dead pictures) */
	return n == 0 || font_take(in, gl->alpha, n);
}

/* read <root>/<name>_<size>.font into f: false when there is no such file (or it is broken).
   format 2 (tools/port.py convert_font): magic, version, ascent, descent, line height, count,
   then count x {code point, glyph}; format 1 (older assets): ascent, descent, line height, 95 ASCII glyphs */
static bool fontsAhead; /* a font is made that no text has asked for yet (TextField_fontTick) */
static bool font_read_file(Font *f, const char *name, int size);
static bool font_read(Font *f, const char *name, int size)
{
	uint64_t t0 = Flash_fileClock();
	JOB_ENTER(job);
	bool ok = font_read_file(f, name, size);
	JOB_LEAVE(job, JOB_FONT, size, f->glyphCount, 0, !ok);
	Flash_fileDone(t0, name);
	if (ok && !fontsAhead) {
		Foresee_font(name, size);
	}
	return ok;
}
static bool font_read_file(Font *f, const char *name, int size)
{
	char path[512];
	snprintf(path, sizeof path, "%s/%s_%d.font", TextField_fontRoot, name, size);
	FontIn file, *in = &file;
	if (!font_open(in, path)) {
		return false;
	}
	const uint8_t *start = in->at;
	f->glyphCount = 0;
	uint32_t magic = 0;
	if (!font_take(in, &magic, sizeof magic)) {
		font_close(in);
		return false;
	}
	if (magic == FONT_MAGIC) {
		uint32_t version = 0, count = 0;
		int32_t header[3];
		bool ok = font_take(in, &version, sizeof version) && (version == FONT_VERSION || version == FONT_VERSION_FINE) &&
			font_take(in, header, sizeof header) && font_take(in, &count, sizeof count) &&
			count <= FONT_MAX_GLYPHS;
		if (ok) {
			f->ascent = header[0];
			f->descent = header[1];
			f->lineHeight = header[2];
			f->glyphs = as3_alloc((count ? count : 1) * sizeof *f->glyphs);
			for (uint32_t c = 0; c < count; c++) {
				Glyph *gl = &f->glyphs[c];
				if (!font_take(in, &gl->code, sizeof gl->code) || !glyph_read(gl, in, version == FONT_VERSION_FINE)) {
					ok = false;
					break;
				}
				f->glyphCount = (int)c + 1;
			}
		}
		font_close(in);
		return ok;
	}
	/* format 1: the header begins at the file start */
	if (in->in != NULL && fseek(in->in, 0, SEEK_SET) != 0) {
		font_close(in);
		return false;
	}
	in->at = start;
	int32_t header[3];
	if (!font_take(in, header, sizeof header)) {
		font_close(in);
		return false;
	}
	f->ascent = header[0];
	f->descent = header[1];
	f->lineHeight = header[2];
	f->glyphs = as3_alloc(95 * sizeof *f->glyphs);
	for (int c = 0; c < 95; c++) {
		Glyph *gl = &f->glyphs[c];
		gl->code = 32u + (uint32_t)c;
		if (!glyph_read(gl, in, false)) {
			break; /* a cut file: what was read stays (as before) */
		}
		f->glyphCount = c + 1;
	}
	font_close(in);
	return true;
}

/* the glyph of a code point, NULL when the font has none */
static Glyph *font_glyph(Font *f, uint32_t code)
{
	/* both formats begin with ASCII 32..126: the common text needs no search */
	if (code >= 32 && code < 127 && f->glyphCount >= 95 && f->glyphs[0].code == 32 && f->glyphs[94].code == 126) {
		return &f->glyphs[code - 32];
	}
	int lo = 0, hi = f->glyphCount - 1;
	while (lo <= hi) {
		int mid = (lo + hi) / 2;
		if (f->glyphs[mid].code == code) {
			return &f->glyphs[mid];
		}
		if (f->glyphs[mid].code < code) {
			lo = mid + 1;
		} else {
			hi = mid - 1;
		}
	}
	return NULL;
}

/* the code point at p (a NUL-terminated UTF-8 text) and the bytes it takes; an invalid byte is a
   code point of its own (no glyph: skipped) */
static uint32_t utf8_next(const unsigned char *p, int *bytes)
{
	uint32_t c = p[0];
	if (c < 0x80) {
		*bytes = 1;
		return c;
	}
	if ((c & 0xE0) == 0xC0 && p[1] != 0 && (p[1] & 0xC0) == 0x80) {
		*bytes = 2;
		return ((c & 0x1Fu) << 6) | (p[1] & 0x3Fu);
	}
	if ((c & 0xF0) == 0xE0 && p[1] != 0 && p[2] != 0 && (p[1] & 0xC0) == 0x80 && (p[2] & 0xC0) == 0x80) {
		*bytes = 3;
		return ((c & 0x0Fu) << 12) | ((p[1] & 0x3Fu) << 6) | (p[2] & 0x3Fu);
	}
	if ((c & 0xF8) == 0xF0 && p[1] != 0 && p[2] != 0 && p[3] != 0 &&
		(p[1] & 0xC0) == 0x80 && (p[2] & 0xC0) == 0x80 && (p[3] & 0xC0) == 0x80) {
		*bytes = 4;
		return ((c & 0x07u) << 18) | ((p[1] & 0x3Fu) << 12) | ((p[2] & 0x3Fu) << 6) | (p[3] & 0x3Fu);
	}
	*bytes = 1;
	return c;
}

/* the sizes tools/port.py makes (DEFAULT_FONT_SIZES, plus a game's own font_sizes) */
static const int fontSizes[] = {8, 10, 12, 16, 20, 24, 32, 40, 48, 50, 64};

/* The file of size `made` stands for a smaller or larger one than there are files: its numbers for f->size, its glyphs drawn at
   that part of their size. A size 4 that was as large as 8 ran out of the page (How to Raise a Dragon, 2026-12-23). A size between
   two files stays the nearest file's: whole pixels, a little wider or narrower. */
static void font_scaled(Font *f, int made)
{
	enum { LAST = sizeof fontSizes / sizeof fontSizes[0] - 1 };
	if (f->size <= 0 || (f->size >= fontSizes[0] && f->size <= fontSizes[LAST])) {
		return;
	}
	f->part = (Number)f->size / made;
	f->ascent = (int)as3_floor(f->ascent * f->part + 0.5);
	f->descent = (int)as3_floor(f->descent * f->part + 0.5);
	f->lineHeight *= f->part;
	for (int i = 0; i < f->glyphCount; i++) {
		f->glyphs[i].advance = (uint16_t)fmin(65535, f->glyphs[i].advance * f->part + 0.5);
	}
}

/* a font of another size, the nearest one that exists */
static bool font_read_near(Font *f, const char *name, int size)
{
	int order[sizeof fontSizes / sizeof fontSizes[0]];
	int n = (int)(sizeof fontSizes / sizeof fontSizes[0]);
	for (int i = 0; i < n; i++)
		order[i] = i;
	for (int i = 1; i < n; i++) /* by distance to size */
		for (int j = i; j > 0 && abs(fontSizes[order[j]] - size) < abs(fontSizes[order[j - 1]] - size); j--) {
			int t = order[j];
			order[j] = order[j - 1];
			order[j - 1] = t;
		}
	for (int i = 0; i < n; i++)
		if (fontSizes[order[i]] != size && font_read(f, name, fontSizes[order[i]])) {
			font_scaled(f, fontSizes[order[i]]);
			return true;
		}
	return false;
}

static Font *font_load(const char *name, int size);

static Font *font_get(const char *name, int size)
{
	/* the font asked last, again: TextField.widthOf asks TextRender_advance for every character of a
	   text with one font (614 756 list searches in a Snailiad replay; audit CALLBACK_CARPISMA_FONT_SES,
	   2026-11-26). Kept by the name as given (a copy: the string may go), fonts are never freed. */
	static char lastAsked[64];
	static int lastSize = -1;
	static Font *last = NULL;
	if (name == NULL) {
		name = "system"; /* null: the default font, as text.h says (it went to strcmp: code scan KS-55) */
	}
	if (last != NULL && size == lastSize && strcmp(name, lastAsked) == 0) {
		return last;
	}
	Font *found = NULL;
	size_t askedLen = strlen(name);
	const char *asked = name;
	name = font_file(name);
	for (Font *f = fonts; f != NULL && found == NULL; f = f->next)
		if (f->size == size && strcmp(f->name, name) == 0) {
			found = f;
		}
	if (found == NULL) {
		found = font_load(name, size);
	} else if (found->ahead) {
		found->ahead = false;
		Foresee_font(name, size); /* (the next scene is told when the first of this one is asked for, also when it was there) */
	}
	if (askedLen < sizeof lastAsked) {
		memcpy(lastAsked, asked, askedLen + 1);
		lastSize = size;
		last = found;
	}
	return found;
}

/* a font not read yet: read it and add it to the list */
static Font *font_load(const char *name, int size)
{
	Font *f = as3_alloc(sizeof *f);
	AS3_STORE_WB(const char *, f->name, as3_strdup(name));
	f->size = size;
	f->part = 1;
	f->glyphs = NULL;
	f->glyphCount = 0;
	f->ahead = false;
	/* not there: the same font at the nearest size, else Flixel's system font. Flash draws a text whose
	   font is missing with a device font: it is still seen. Here it was drawn with no glyphs at all
	   (Level Up!'s system_18, a "Times New Roman" default, Snailiad's fonts under file names: no text,
	   2026-11-21). */
	if (!font_read(f, name, size) && !font_read_near(f, name, size) && !font_read(f, "system", size) &&
		!font_read_near(f, "system", size)) {
		as3_report("missing font %s_%d", name, size);
		f->ascent = size;
		f->lineHeight = size + 2;
	}
	f->next = fonts;
	fonts = f;
	return f;
}

/* the fonts that a text will need (foresee.c). The reader on the other core takes the file, then it is a font at once: its letters are only pointed at */
#define FONTS_AHEAD 16
#define FONTS_LEAVE_KB 8192 /* so much stays free: a font is never let go again */
static struct { char name[64]; int size; } fontNext[FONTS_AHEAD];
static int fontNexts;

void TextField_fontAhead(const char *name, int size)
{
	name = font_file(name);
	if (!aheadRunning() || fontNexts == FONTS_AHEAD || strlen(name) >= sizeof fontNext[0].name) {
		return;
	}
	for (int i = 0; i < fontNexts; i++) {
		if (fontNext[i].size == size && strcmp(fontNext[i].name, name) == 0) {
			return;
		}
	}
	strcpy(fontNext[fontNexts].name, name);
	fontNext[fontNexts++].size = size;
}

void TextField_fontTick(void)
{
	if (fontNexts == 0) {
		return;
	}
	const char *name = fontNext[0].name;
	const int size = fontNext[0].size;
	bool there = false;
	for (Font *f = fonts; f != NULL && !there; f = f->next) {
		there = f->size == size && strcmp(f->name, name) == 0;
	}
	char path[512];
	snprintf(path, sizeof path, "%s/%s_%d.font", TextField_fontRoot, name, size);
	if (!there && aheadRunning() && (as3_gc_free_kb == NULL || as3_gc_free_kb() > FONTS_LEAVE_KB)) {
		if (aheadReady(path)) {
			fontsAhead = true;
			font_load(name, size)->ahead = true;
			fontsAhead = false;
		} else {
			aheadWant(path, LOAD_LATER);
			if (!aheadSettled(path)) {
				return; /* being read */
			}
		}
	}
	fontNexts--;
	memmove(fontNext, fontNext + 1, (size_t)fontNexts * sizeof *fontNext);
}

NativeTextFormat NativeTextFormat_new(const char *font, Number size, uint32_t color, const char *align)
{
	return (NativeTextFormat){font, size, color, align};
}

NativeTextField *NativeTextField_new(void)
{
	NativeTextField *t = as3_alloc(sizeof *t);
	AS3_STORE_WB(const char *, t->text, as3_strdup(""));
	t->defaultTextFormat = NativeTextFormat_new("Times New Roman", 12, 0, "left");
	t->format = t->defaultTextFormat;
	return t;
}

static int text_width(Font *f, const char *s, size_t n)
{
	int w = 0; /* 1/256 pixel */
	const unsigned char *p = (const unsigned char *)s;
	for (size_t i = 0; i < n && p[i];) {
		int bytes;
		uint32_t code = utf8_next(p + i, &bytes);
		Glyph *g = font_glyph(f, code);
		if (g != NULL) {
			w += g->advance;
		}
		i += (size_t)bytes;
	}
	return (w + 128) >> 8;
}

/* Breaks the text into lines (explicit newlines, then word wrap). */
static void layout(NativeTextField *t)
{
	Font *f = font_get(t->format.font, (int)t->format.size);
	t->lineCount = 0;
	const char *s = t->text;
	Number maxWidth = t->width - 4;
	while (t->lineCount < TEXTFIELD_MAX_LINES) {
		size_t len = strcspn(s, "\n\r");
		size_t start = 0;
		do {
			size_t end = len;
			if (t->wordWrap) {
				/* longest prefix of whole words that fits */
				size_t best = 0;
				for (size_t i = start; i <= len; i++)
					if (i == len || s[i] == ' ') {
						if (text_width(f, s + start, i - start) <= maxWidth || best == 0) {
							best = i;
						} else {
							break;
						}
					}
				end = best > start ? best : len;
			}
			NativeTextLine *line = &t->lines[t->lineCount++];
			line->start = (size_t)(s - t->text) + start;
			line->length = end - start;
			line->width = text_width(f, s + start, end - start);
			start = end;
			while (start < len && s[start] == ' ')
				start++;
		} while (start < len && t->lineCount < TEXTFIELD_MAX_LINES);
		char nl = s[len];
		if (nl == 0) {
			break;
		}
		s += len + 1;
		if (nl == '\r' && *s == '\n') {
			s++;
		}
	}
	t->lineHeight = f->lineHeight;
}

void NativeTextField_set_text(NativeTextField *t, const char *text)
{
	/* an as3 string: translated code may still hold the old text (AS3 strings are values) */
	char *copy = as3_strdup(text ? text : "");
	as3_free(t->text);
	AS3_STORE_WB(const char *, t->text, copy);
}

void NativeTextField_setTextFormat(NativeTextField *t, NativeTextFormat format)
{
	t->format = format;
	AS3_STORE_WB(const char *, t->format.font, format.font); /* the game's strings, stored into t (as3.h) */
	AS3_STORE_WB(const char *, t->format.align, format.align);
}

uint32_t NativeTextField_get_numLines(NativeTextField *t)
{
	layout(t);
	return t->lineCount;
}

NativeTextLineMetrics NativeTextField_getLineMetrics(NativeTextField *t, uint32_t lineIndex)
{
	layout(t);
	NativeTextLineMetrics m = {0, 0};
	if (lineIndex < t->lineCount) {
		m.width = t->lines[lineIndex].width;
		m.height = t->lineHeight;
	}
	return m;
}

/* ---- flash.text.NativeTextField in AS3 (tools/as2c/lib): font numbers and one line of glyphs ---- */

int32_t TextRender_advance(const char *font, int32_t size, int32_t code)
{
	Glyph *g = font_glyph(font_get(font, size), code > 0 ? (uint32_t)code : 0);
	return g != NULL ? (g->advance + 128) >> 8 : 0;
}

int32_t TextRender_advanceText(const char *font, int32_t size, const char *text)
{
	return text != NULL ? text_width(font_get(font, size), text, strlen(text)) : 0;
}

int32_t TextRender_ascent(const char *font, int32_t size)
{
	return font_get(font, size)->ascent;
}

int32_t TextRender_descent(const char *font, int32_t size)
{
	return font_get(font, size)->descent;
}

Number TextRender_lineHeight(const char *font, int32_t size)
{
	return font_get(font, size)->lineHeight;
}

void TextRender_drawText(BitmapData *target, const char *font, int32_t size, const char *text, Number x, Number y, uint32_t color,
	Number a, Number b, Number c, Number d, Number tx, Number ty,
	Number redMul, Number greenMul, Number blueMul, Number alphaMul, Number redOff, Number greenOff, Number blueOff, Number alphaOff)
{
	if (target == NULL || text == NULL) {
		return;
	}
	BITMAP_SETTLE(target);
	BITMAP_WRITTEN(target);
	target->solid = false;
	Font *f = font_get(font, size);
	Number part = f->part, ascent = f->ascent / part;
	if (part != 1) { /* the glyphs of another size (font_scaled): in their own pixels from here on */
		a *= part, b *= part, c *= part, d *= part;
		x /= part, y /= part;
	}
	uint32_t r = flash_clamp255(((color >> 16) & 255) * redMul + redOff);
	uint32_t g = flash_clamp255(((color >> 8) & 255) * greenMul + greenOff);
	uint32_t bl = flash_clamp255((color & 255) * blueMul + blueOff);
	uint32_t rgb = r << 16 | g << 8 | bl;
	/* the colour of each glyph alpha, made when first used (the same clamp255 as before, once per value) */
	uint32_t srcOf[256];
	uint8_t have[256];
	memset(have, 0, sizeof have);
	/* Any matrix other than pure translation asks each target pixel for its glyph pixel:
	   forward mapping leaves holes when rotated or enlarged, and blends repeated hits when shrunk. */
	Number det = a * d - b * c;
	bool moved = a == 1 && b == 0 && c == 0 && d == 1;
	bool inverse = !moved && det != 0;
	for (const unsigned char *p = (const unsigned char *)text; *p;) {
		int bytes;
		uint32_t code = utf8_next(p, &bytes);
		p += bytes;
		Glyph *gl = font_glyph(f, code);
		if (gl == NULL) {
			continue;
		}
		if (inverse) {
			Number left = x + gl->xoff, top = y + ascent + gl->yoff, x0 = 1e9, y0 = 1e9, x1 = -1e9, y1 = -1e9;
			for (int k = 0; k < 4 && gl->w > 0 && gl->h > 0; k++) { /* its four corners in the target */
				Number px = left + (k & 1 ? gl->w : 0), py = top + (k & 2 ? gl->h : 0), cx = a * px + c * py + tx, cy = b * px + d * py + ty;
				x0 = fmin(x0, cx), x1 = fmax(x1, cx), y0 = fmin(y0, cy), y1 = fmax(y1, cy);
			}
			int32_t fromX = (int32_t)fmax(0, as3_floor(x0)), fromY = (int32_t)fmax(0, as3_floor(y0));
			int32_t toX = (int32_t)fmin(target->width, ceil(x1)), toY = (int32_t)fmin(target->height, ceil(y1));
			/* the glyph's place in whole numbers (32.32 bits), a step for each pixel of the row: two divisions of doubles a pixel were
			   9 % of the opening of Battle Panic's level (Azahar, 2026-12-24, @font_small) */
			const Number one = 4294967296.0, stepX = d / det, stepY = -b / det;
			enum { STEP_MOST = 65536 }; /* (a glyph smaller than this part of a pixel shows nothing) */
			if (fabs(stepX) > STEP_MOST || fabs(stepY) > STEP_MOST) {
				toY = fromY;
			}
			const int64_t du = (int64_t)floor(stepX * one + 0.5), dv = (int64_t)floor(stepY * one + 0.5);
			for (int32_t dy = fromY; dy < toY; dy++) {
				const Number ox = fromX + 0.5 - tx, oy = dy + 0.5 - ty;
				int64_t u = (int64_t)floor(((d * ox - c * oy) / det - left) * one + 0.5), v = (int64_t)floor(((a * oy - b * ox) / det - top) * one + 0.5);
				uint32_t *dst = &target->pixels[(size_t)dy * (size_t)target->width + (size_t)fromX];
				for (int32_t dx = fromX; dx < toX; dx++, dst++, u += du, v += dv) {
					const uint32_t gx = (uint32_t)(u >> 32), gy = (uint32_t)(v >> 32);
					const uint32_t al = gx < (uint32_t)gl->w && gy < (uint32_t)gl->h ? gl->alpha[gy * (uint32_t)gl->w + gx] : 0;
					if (al == 0) {
						continue;
					}
					if (!have[al]) {
						srcOf[al] = flash_clamp255(al * alphaMul + alphaOff) << 24 | rgb;
						have[al] = 1;
					}
					*dst = BitmapData_blendOver(srcOf[al], *dst, target->transparent);
				}
			}
			x += gl->advance / 256.0 / part;
			continue;
		}
		/* moved only (no scale, no turn: most texts): the glyph's corner once, its pixels whole steps from it */
		int32_t cornerX = moved ? Flash_ifloor(x + gl->xoff + tx) : 0, cornerY = moved ? Flash_ifloor(y + ascent + gl->yoff + ty) : 0;
		for (int gy = 0; gy < gl->h; gy++)
			for (int gx = 0; gx < gl->w; gx++) {
				uint32_t al = gl->alpha[gy * gl->w + gx];
				if (al == 0) {
					continue;
				}
				int32_t dx, dy;
				if (moved) {
					dx = cornerX + gx, dy = cornerY + gy;
				} else {
					Number px = x + gl->xoff + gx, py = y + ascent + gl->yoff + gy;
					dx = Flash_ifloor(a * px + c * py + tx), dy = Flash_ifloor(b * px + d * py + ty);
				}
				if (dx < 0 || dy < 0 || dx >= target->width || dy >= target->height) {
					continue;
				}
				if (!have[al]) {
					srcOf[al] = flash_clamp255(al * alphaMul + alphaOff) << 24 | rgb;
					have[al] = 1;
				}
				uint32_t src = srcOf[al];
				uint32_t *dst = &target->pixels[dy * target->width + dx];
				*dst = BitmapData_blendOver(src, *dst, target->transparent);
			}
		x += gl->advance / 256.0 / part;
	}
}
