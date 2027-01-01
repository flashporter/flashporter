/* A CPU picture (BitmapData) shown on a 3DS screen through one GPU texture, the screen targets and
 * the test dumps. Used by platform/flash/main_3ds.c. Static functions: include this header in one
 * file only. */
#ifndef SCREEN3DS_H
#define SCREEN3DS_H
#include <3ds.h>
#include <citro2d.h>
#include <citro3d.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../flash/flash.h"

typedef struct Screen3ds {
	C3D_Tex tex;
	Tex3DS_SubTexture sub;
	C2D_Image image;
	int w, h;   /* picture size */
	int tw, th; /* texture size (powers of two) */
	bool ready;
} Screen3ds;

static int screen3ds_pow2(int v)
{
	int p = 64;
	while (p < v)
		p *= 2;
	return p;
}

/* (re)creates the texture when the picture size changed; false when it could not be made (no linear
   memory, a size above 1024): then nothing is uploaded or drawn, and runtime.log says so once. Its data
   was written without the check (a NULL pointer: audit F3DS-09, 2026-11-25). */
static bool Screen3ds_fit(Screen3ds *s, int w, int h)
{
	if (s->ready && s->w == w && s->h == h) {
		return true;
	}
	if (s->ready) {
		C3D_TexDelete(&s->tex);
	}
	s->ready = false;
	s->w = w;
	s->h = h;
	s->tw = screen3ds_pow2(w);
	s->th = screen3ds_pow2(h);
	if (s->tw > 1024 || s->th > 1024 || !C3D_TexInit(&s->tex, (u16)s->tw, (u16)s->th, GPU_RGBA8) || s->tex.data == NULL) {
		static bool told;
		if (!told) {
			told = true;
			fprintf(stderr, "screen: the %dx%d texture of a %dx%d picture could not be made: not drawn\n", s->tw, s->th, w, h);
		}
		return false;
	}
	memset(s->tex.data, 0, s->tex.size);
	s->sub = (Tex3DS_SubTexture){(u16)w, (u16)h, 0.0f, 1.0f, (float)w / s->tw, 1.0f - (float)h / s->th};
	s->image = (C2D_Image){&s->tex, &s->sub};
	s->ready = true;
	return true;
}

/* an ARGB BitmapData into the texture (RGBA8, 8x8 Morton tiles), opaque */
static void Screen3ds_upload(Screen3ds *s, const BitmapData *bd)
{
	static uint8_t morton[64];
	if (morton[63] == 0) {
		for (uint32_t py = 0; py < 8; py++)
			for (uint32_t px = 0; px < 8; px++)
				morton[py * 8 + px] = (uint8_t)((px & 1) | ((py & 1) << 1) | ((px & 2) << 1) | ((py & 2) << 2) | ((px & 4) << 2) | ((py & 4) << 3));
	}
	if (!Screen3ds_fit(s, bd->width, bd->height)) {
		return;
	}
	BITMAP_PIXELS(bd);
	uint32_t *dst = (uint32_t *)s->tex.data;
	const int tilesPerRow = s->tw >> 3;
	for (int y = 0; y < bd->height; y++) {
		const uint32_t *src = &bd->pixels[y * bd->width];
		uint32_t *tileRow = dst + (((uint32_t)(y >> 3) * (uint32_t)tilesPerRow) << 6);
		const uint8_t *m = &morton[(y & 7) * 8];
		for (int x = 0; x < bd->width; x++)
			tileRow[((uint32_t)(x >> 3) << 6) + m[x & 7]] = (src[x] << 8) | 0xFF; /* ARGB -> RGBA */
	}
	GSPGPU_FlushDataCache(s->tex.data, s->tex.size);
}

static void Screen3ds_draw(Screen3ds *s, float x, float y, float scale, bool smooth)
{
	if (!s->ready) {
		return;
	}
	C3D_TexSetFilter(&s->tex, smooth ? GPU_LINEAR : GPU_NEAREST, smooth ? GPU_LINEAR : GPU_NEAREST);
	C2D_DrawImageAt(s->image, x, y, 0.5f, NULL, scale, scale);
}

#define SCREEN3DS_TRANSFER (GX_TRANSFER_FLIP_VERT(0) | GX_TRANSFER_OUT_TILED(0) | GX_TRANSFER_RAW_COPY(0) | \
	GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGBA8) | GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGB8) | \
	GX_TRANSFER_SCALING(GX_TRANSFER_SCALE_NO))

/* citro3d copies this target to the screen at the end of each frame */
static void Screen3ds_output(C3D_RenderTarget *t, gfxScreen_t screen, gfx3dSide_t side)
{
	C3D_RenderTargetSetOutput(t, screen, side, SCREEN3DS_TRANSFER);
}

/* a screen's render target without a depth buffer: on a real 3DS a depth buffer still held the Homebrew
   Launcher's values and threw the game's pixels away (docs/PORTING_GUIDE.md, mistake 9) */
static C3D_RenderTarget *Screen3ds_target(gfxScreen_t screen, gfx3dSide_t side)
{
	C3D_RenderTarget *t = C3D_RenderTargetCreate(240, screen == GFX_TOP ? 400 : 320, GPU_RB_RGBA8, -1);
	if (t != NULL) {
		Screen3ds_output(t, screen, side);
	}
	return t;
}

static void Screen3ds_fatal(const char *message)
{
	consoleInit(GFX_TOP, NULL);
	printf("%s\n\nSTART: exit\n", message);
	while (aptMainLoop()) {
		hidScanInput();
		if (hidKeysDown() & KEY_START) {
			break;
		}
		gspWaitForVBlank();
	}
}

/* another framebuffer than libctru's is on the screen (framelead.h Lead_shown; NULL: libctru's own) */
static const u8 *(*Screen3ds_shown)(gfxScreen_t screen, gfx3dSide_t side);

/* what a screen REALLY shows (its framebuffer) as a 24-bit BMP (port.py azahar --freeze, compare_pictures.py) */
static void Screen3ds_dump(gfxScreen_t screen, gfx3dSide_t side, const char *path)
{
	u16 fw = 0, fh = 0; /* the framebuffer is the screen turned by 90 degrees: fw = 240 rows */
	const u8 *fb = gfxGetFramebuffer(screen, side, &fw, &fh);
	const u8 *other = Screen3ds_shown != NULL ? Screen3ds_shown(screen, side) : NULL;
	fb = other != NULL ? other : fb;
	GSPGPU_FramebufferFormat fmt = gfxGetScreenFormat(screen);
	int bpp = fmt == GSP_RGBA8_OES ? 4 : fmt == GSP_BGR8_OES ? 3 : 2;
	int w = fh, h = fw;
	FILE *f = fopen(path, "wb");
	if (f == NULL || fb == NULL) {
		if (f) {
			fclose(f);
		}
		return;
	}
	int row = (w * 3 + 3) & ~3;
	u8 *line = calloc(1, (size_t)row);
	if (line == NULL) { /* no memory left: no picture (not a crash while the game is being checked) */
		fclose(f);
		remove(path);
		return;
	}
	u8 head[54] = {'B', 'M'};
	u32 size = 54 + (u32)row * (u32)h;
	memcpy(head + 2, &size, 4);
	head[10] = 54, head[14] = 40;
	memcpy(head + 18, &w, 4);
	memcpy(head + 22, &h, 4);
	head[26] = 1, head[28] = 24;
	fwrite(head, 1, 54, f);
	for (int y = h - 1; y >= 0; y--) {
		for (int x = 0; x < w; x++) {
			const u8 *px = fb + ((size_t)x * fw + (size_t)(fw - 1 - y)) * (size_t)bpp;
			u8 r, g, b;
			if (bpp == 4) {
				r = px[3], g = px[2], b = px[1];
			} else if (bpp == 3) {
				r = px[2], g = px[1], b = px[0];
			} else {
				u16 v = (u16)(px[0] | px[1] << 8);
				r = (u8)((v >> 11) << 3), g = (u8)(((v >> 5) & 63) << 2), b = (u8)((v & 31) << 3);
			}
			line[x * 3] = b, line[x * 3 + 1] = g, line[x * 3 + 2] = r;
		}
		fwrite(line, 1, (size_t)row, f);
	}
	free(line);
	fclose(f);
}

#endif
