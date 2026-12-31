#ifndef FLASHPORTER_FLASH_TEXT_H
#define FLASHPORTER_FLASH_TEXT_H
#include "flash.h"

typedef struct NativeTextFormat {
	const char *font;
	Number size;
	uint32_t color;
	const char *align;
} NativeTextFormat;

typedef struct NativeTextLineMetrics {
	Number width;
	Number height;
} NativeTextLineMetrics;

typedef struct NativeTextLine {
	size_t start, length;
	int width;
} NativeTextLine;

#define TEXTFIELD_MAX_LINES 16
typedef struct NativeTextField {
	Number width;
	Number height;
	bool embedFonts, selectable, multiline, wordWrap;
	Number sharpness;
	char *text;
	NativeTextFormat defaultTextFormat;
	NativeTextFormat format; /* format applied to the whole text */
	NativeTextLine lines[TEXTFIELD_MAX_LINES];
	uint32_t lineCount;
	int lineHeight;
} NativeTextField;

extern const char *TextField_fontRoot;
void TextField_fontAhead(const char *name, int size); /* foresee.h: a font that a text will need, read in the background */
void TextField_fontTick(void); /* once in a frame with time to spare: one that was read becomes a font */
NativeTextFormat NativeTextFormat_new(const char *font, Number size, uint32_t color, const char *align);
NativeTextField *NativeTextField_new(void);
void NativeTextField_set_text(NativeTextField *t, const char *text);
void NativeTextField_setTextFormat(NativeTextField *t, NativeTextFormat format);
uint32_t NativeTextField_get_numLines(NativeTextField *t);
NativeTextLineMetrics NativeTextField_getLineMetrics(NativeTextField *t, uint32_t lineIndex);

/* For flash.text.TextField written in AS3 (tools/as2c/lib/flash/text/TextField.as, declared in
   tools/as2c/lib_native/flash/text/TextRender.as): the font's numbers and the drawing of one line.
   font: the TextFormat font name ("system" or null: Flixel's nokiafc22), size in pixels. */
int32_t TextRender_advance(const char *font, int32_t size, int32_t code);
int32_t TextRender_advanceText(const char *font, int32_t size, const char *text); /* the width of a UTF-8 text */
int32_t TextRender_ascent(const char *font, int32_t size);
int32_t TextRender_descent(const char *font, int32_t size);
Number TextRender_lineHeight(const char *font, int32_t size);
/* the text with its top-left at (x, y) in the field's space, through the matrix a b c d tx ty into
   target; color 0xRRGGBB; then the colour transform (multipliers, offsets: Flash's rule) */
void TextRender_drawText(BitmapData *target, const char *font, int32_t size, const char *text, Number x, Number y, uint32_t color,
	Number a, Number b, Number c, Number d, Number tx, Number ty,
	Number redMul, Number greenMul, Number blueMul, Number alphaMul, Number redOff, Number greenOff, Number blueOff, Number alphaOff);

#endif
