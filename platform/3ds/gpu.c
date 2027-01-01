/* GPU player of the display list (flash/gpu.h) on Citro2D. THE SAME FILE FOR EVERY GAME.
 *
 * Why it exists: drawing every sprite pixel by pixel on the 3DS CPU is far too slow
 * (a simple game needed 18 ms per frame, a busy one 56 ms). Here the game's draws are
 * only *recorded* (flash/gpu.c) and this file plays them back as textured quads.
 *
 * How a frame is drawn:
 *   1. Every BitmapData that is used as a picture gets a texture; it is uploaded again
 *      only when its pixels changed (BitmapData.gen).
 *   2. The game picture (FlxG.width x FlxG.height) is a render-target texture per eye
 *      ("scene"). It is NOT cleared between frames, exactly like a Flash BitmapData:
 *      FlxCamera.fill() clears it (this is what makes FlxBlur's trails work).
 *   3. Each camera (PortView) is played into its rectangle of the scene, clipped by the
 *      GPU scissor, in camera order. The right eye is the same list with every command
 *      moved sideways by its own GpuCmd.dx: that is the whole 3D effect, at no CPU cost.
 *   4. The scene is shown on the top screen (and, for PORT_BOTTOM_MIRROR, on the lower one).
 *
 * Textures hold premultiplied colours so normal / multiply / screen are single blend
 * equations: normal (1, 1-As), multiply (Cd, 1-As), screen (1-Cd, 1).
 */
#include <3ds.h>
#include <citro2d.h>
#include <citro3d.h>
#include <math.h>
#include "gpu3ds.h"
#include "pica.h" /* the AGAL -> PICA instruction encoder */
#include "../../flash/stage3d.h" /* the AGAL opcode numbers of the PICA plan */
#include <stdarg.h>
#include <stdio.h>
void Port_note(const char *text); /* a line in runtime.log (platform/flash/main_3ds.c) */

uint32_t Gpu3ds_diag[4]; /* 0 surface missing when drawn, 1 surface could not be made, 2 commands into surfaces, 3 surface pictures drawn */
uint32_t Gpu3ds_uploadedBytes; /* texture bytes uploaded this frame (speed log) */

#include "gpu_profile.h"
#include "../common/memprobe.h"
#include "../common/frame_trace.h"
#include "../common/tilejobs.h"
#include "../../flash/filters.h"
#include "../common/vramroom.h"
#include "../common/vrampromise.h"

/* newlib's fminf and fmaxf ask fpclassify for both numbers (function calls, ~3% of a frame of many quads in Azahar);
   no number here is NaN */
static inline float min_f(float a, float b)
{
	return a < b ? a : b;
}
static inline float max_f(float a, float b)
{
	return a > b ? a : b;
}
#define fminf min_f
#define fmaxf max_f

/* the largest piece of the linear memory and of the video memory (runtime.log): 4 KB exact */
#define LARGEST_GRAIN ((size_t)4096)
static void *linear_take(size_t bytes)
{
	return linearAlloc(bytes);
}
/* A COPY THAT IS DONE WHEN THIS RETURNS. C3D_SyncTextureCopy waits for the event "a transfer ended", and the last frame's own transfer
   may have left it raised: then it returns before its copy has begun. The memory was written again or given back meanwhile, and
   other pictures' texels were copied: pieces of texts in Demons vs Fairyland's panels, not in every run (Azahar, 2026-12-23).
   citro3d's queue is the first thing in its context (it hands the context's address to gxCmdQueueWait, libcitro3d.a) */
extern gxCmdQueue_s __C3D_Context;
static void copy_now(const void *from, void *to, size_t bytes)
{
	C3D_SyncTextureCopy((u32 *)(uintptr_t)from, 0, (u32 *)to, 0, bytes, 8); /* 8: copy as it is */
	gxCmdQueueWait(&__C3D_Context, -1);
}

/* bytes from linear to video memory, done when this returns; between two frames. A DMA and not copy_now: Azahar does a texture copy
   on the computer's graphics card, by the shapes of the textures it keeps there; a DMA copies bytes, in both. It goes past
   citro3d's queue, which is empty by then */
static void dma_now(const void *from, void *to, size_t bytes)
{
	gxCmdQueueWait(&__C3D_Context, -1);
	GX_BindQueue(NULL);
	if (R_SUCCEEDED(GX_RequestDma((u32 *)(uintptr_t)from, (u32 *)to, bytes))) {
		gspWaitForEvent(GSPGPU_EVENT_DMA, false);
	}
	GX_BindQueue(&__C3D_Context);
}

static void *vram_take(size_t bytes)
{
	return vramAlloc(bytes);
}
static void *vram_take_a(size_t bytes)
{
	return vramAllocAt(bytes, VRAM_ALLOC_A);
}
static void *vram_take_b(size_t bytes)
{
	return vramAllocAt(bytes, VRAM_ALLOC_B);
}
/* only after an allocation failed: the sound reader thread takes linear memory too (memprobe.h) */
static size_t linear_largest(void)
{
	return Mem_largest(linear_take, linearFree, linearSpaceFree(), LARGEST_GRAIN);
}
void Gpu3ds_vramLargest(size_t *any, size_t *bankA, size_t *bankB)
{
	size_t room = vramSpaceFree();
	*any = Mem_largest(vram_take, vramFree, room, LARGEST_GRAIN);
	*bankA = Mem_largest(vram_take_a, vramFree, room, LARGEST_GRAIN);
	*bankB = Mem_largest(vram_take_b, vramFree, room, LARGEST_GRAIN);
}
/* " (free N KB, the largest piece M KB: A a, B b)" for a line about the video memory */
static void vram_text(char *out, size_t size)
{
	size_t any, a, b;
	Gpu3ds_vramLargest(&any, &a, &b);
	snprintf(out, size, "VRAM free %lu KB, the largest piece %lu KB (bank A %lu, bank B %lu)", (unsigned long)(vramSpaceFree() / 1024),
		(unsigned long)(any / 1024), (unsigned long)(a / 1024), (unsigned long)(b / 1024));
}

/* ---- one BitmapData = one or more texture pages (the GPU limit is 1024 px per side) ----
   A GPU texture's sides are powers of two: an 800x480 picture took a 1024x512 texture, and over all
   games 179 MB of textures held 107 MB of pictures (2026-11-23). A side is cut into power-of-two
   pieces instead when that saves enough (axis_pieces: 800 = 512 + 256 + 32), each piece a page; a draw
   is one quad per page it touches (quad_tex). A bitmap drawn SMOOTHED is never cut: bilinear sampling
   at a cut would read the clamped edge of its page, not the next page (a seam). */
#define PAGE 1024
#define MAX_PAGES 16
#define MAX_AXIS 8   /* pieces of one side: whole PAGEs, then at most 4 */
#define SPLIT_MIN_BYTES (64 * 1024) /* smaller textures stay whole (more quads for little memory) */
/* A LARGE PICTURE HAS TEXTURES ONLY WHERE IT IS SEEN. Grow Cube has a shape of 2204x2119 pixels: 19.6 MB of textures, of
   the 27 MB for all of them and the sounds. It did not fit, and every frame began again: each page made and cleared, all given
   back at the first that found no room, 18 ms a frame, and 755 textures and 30 sounds of others thrown out for it (Azahar,
   2026-12-17). Now it is cut into squares of SPARSE_SIDE pixels. One gets its texture when a part of it is drawn inside the
   clip, a transparent one never, and one that found no room is tried again after SPARSE_RETRY frames. Each texture has a pixel
   of the squares around it at its edges: a smoothed draw has no seams. */
#define SPARSE_MIN_BYTES (4 * 1024 * 1024)
/* ... and from this size on an unchanged picture of a file, where the console gave 64 MB (12 MB of linear memory) and half of it is
   used: Icarus Needs' page has pictures of 840 x 370 and 920 x 480. Four of them left 2.3 MB in holes and no 1.9 MB for the fifth,
   which was not drawn (Azahar, 2026-12-22). A square of 256 KB fits into a hole, and most squares are off the screen or empty.
   Not while there is room: a tile sheet in several textures ends citro2d's batch at each change between them */
#define SPARSE_TIGHT_BYTES (512 * 1024)
#define SPARSE_TIGHT_HEAP (16u * 1024 * 1024)
#define SPARSE_SIDE 254
#define SPARSE_RETRY 60
#define SPARSE_SOON 4 /* the first SPARSE_TRIES times: what the frame before showed (a menu) is given back two frames later */
#define SPARSE_TRIES 8
/* A picture wider than PAGE and low (a tile sheet in one row: Level Up!'s 8176x16) is FOLDED: its pages lie one below the
   other in page 0's texture. As eight textures, each change from a tile of one to a tile of another ended citro2d's
   batch: 512 tiles a frame took 6-10 ms (Azahar, 2026-12-03). Not a picture drawn smoothed (the page below would be
   read at a page's lower edge), as a cut one. */
typedef struct Page {
	C3D_Tex tex;           /* (folded: page 0's is everyone's, the others have none) */
	int pw, ph;            /* the part of the picture in it, with the empty rest */
	int tw, th, xo, yo;    /* the texture it is in, and its corner there */
	bool smooth;
	bool coarse;           /* its texture is not as good as it could be, there was no room for more: half the width and height of tw, th, or
	                          smaller texels (page_small) */
	bool ok;               /* (a sparse picture's) its texture is that of the last upload; no texture: nothing to see in it */
	bool parted;           /* (...) not ok, but only what is in part (x0, y0, x1, y1 of the picture) differs from its texture */
	int32_t part[4];
	uint32_t partFrom; /* last upload before this page became stale */
	uint32_t seen;         /* (...) renderFrame it was last wanted in */
	uint32_t turn;         /* (...) and when in it (drawTurn) */
	uint8_t tries;         /* how often in a row it found none */
	uint32_t failed;       /* (...) renderFrame + 1 when it found no memory; 0: it did not fail */
} Page;
#define EDGE_COPIES 3
typedef struct Tex {
	int w, h, cols, rows;
	int16_t *colX, *rowY;  /* where each column / row of pages starts; [cols] = w (these and the pages are in the Tex's block) */
	bool split;            /* cut into power-of-two pieces (not only at PAGE), or folded */
	bool folded;           /* (see Page) */
	bool tight;            /* sparse for want of memory (SPARSE_TIGHT_BYTES): made anew once the game writes in the picture */
	bool sparse;           /* large: only the pages that are seen have a texture (SPARSE_MIN_BYTES) */
	uint8_t half;          /* its owner's gpuHalf: how often the picture is halved, 1 or 2 (half_wanted); w, h are the smaller ones. Always sparse */
	bool counted, listed;  /* in texCount and texBytes; in texSizes too */
	int countW, countH;    /* what was counted: its pages, its place and its size may be others when it goes */
	uint32_t countBytes;
	struct Shared *shared; /* its only page is a part of this one */
	uint8_t cellX, cellY, cellW, cellH; /* ... its cells there */
	bool edge;             /* ... a smoothed picture, its edge pixels once more around it (SMOOTH_LARGEST) */
	struct { struct Shared *shared; uint8_t x, y; } copy[EDGE_COPIES]; /* ... and the same picture in other ones (edge_spot) */
	int copies;
	uint32_t changed;      /* renderFrame of its last upload */
	Page *page;            /* cols * rows */
	bool hashed;           /* hashA/B hold the uploaded pixels' hash */
	uint32_t hashA, hashB;
	uint8_t differed, unhashed; /* seen_before() */
	int form;              /* the texel form (TEXEL_ ... ): how the pixels were converted */
	uint8_t narrow;        /* 1: uniform rows, 2: uniform except for the two edge pixels */
	struct Tex *prev, *next; /* texList: every live texture, for sweep_idle */
	BitmapData *owner;     /* the bitmap whose bd->gpu this is (cleared with it: release_texture) */
	uint32_t usedFrame;    /* renderFrame it was last drawn in */
	uint32_t turn;         /* and when in it (drawTurn) */
	uint32_t wrote;        /* renderFrame its picture last changed in (textures_sink) */
	uint32_t serial;       /* no two textures have the same one (the address of a freed one comes again) */
} Tex;

/* A texture lives as long as its bitmap, but a bitmap that is kept and never drawn again kept its
   texture too: Snailiad's preloader background (Preloader.bg, a static, only made invisible) held
   2 MB of the game's 16 MB linear heap for the whole game, 100 KB were left (2026-11-23).
   A texture not drawn for TEX_IDLE game frames is freed; the bitmap keeps its pixels (or its palette
   image) and is uploaded again if it is ever drawn. */
#define TEX_IDLE 300
static Tex *texList;
static uint32_t renderFrame;
static uint32_t drawTurn; /* counts what is drawn: the order of the textures of one frame (TileTexels_goesFirst) */
static inline void tex_used(Tex *t)
{
	t->usedFrame = renderFrame;
	t->turn = ++drawTurn;
}
/* t is freed: its bitmap has it no more */
static inline void tex_forget(const Tex *t)
{
	if (t->half) {
		t->owner->gpuHalf = NULL;
	} else {
		t->owner->gpu = NULL;
	}
}

/* citro3d asks before every draw call whether one of its 2 x 100 uniforms has changed, one by one: 6% of GROW CUBE's
   time in Azahar (2026-12-17), and nothing has after the first call of a target. Four at a time here (port.py links with
   --wrap=C3D_UpdateUniforms). A new shader's constants come with C3D_BoolUnifsDirty (C3Di_LoadShaderUniforms,
   C3Di_DirtyUniforms) */
void __real_C3D_UpdateUniforms(GPU_SHADER_TYPE type);
void __wrap_C3D_UpdateUniforms(GPU_SHADER_TYPE type);
void __wrap_C3D_UpdateUniforms(GPU_SHADER_TYPE type)
{
	uint32_t any = C3D_BoolUnifsDirty[type], w[C3D_FVUNIF_COUNT / 4], n[C3D_IVUNIF_COUNT / 4];
	memcpy(w, C3D_FVUnifDirty[type], sizeof w);
	memcpy(n, C3D_IVUnifDirty[type], sizeof n);
	for (size_t i = 0; i < sizeof w / sizeof w[0]; i++)
		any |= w[i];
	for (size_t i = 0; i < sizeof n / sizeof n[0]; i++)
		any |= n[i];
	if (any != 0) {
		__real_C3D_UpdateUniforms(type);
	}
}

/* A REGISTER WRITTEN IN THE COMMAND LIST. libctru does each through two calls and a loop, for one word as for a thousand: a third
   of the work of a frame whose pictures change the blend mode (tools/tests/gpu_pictures/case_words.c). The same words here, one
   register at once (port.py links with --wrap=GPUCMD_Add) */
void __real_GPUCMD_Add(u32 header, const u32 *param, u32 paramlength);
void __wrap_GPUCMD_Add(u32 header, const u32 *param, u32 paramlength);
void __wrap_GPUCMD_Add(u32 header, const u32 *param, u32 paramlength)
{
	const u32 at = gpuCmdBufOffset;
	if (paramlength == 1 && param != NULL && gpuCmdBuf != NULL && at + 2 <= gpuCmdBufSize) {
		u32 *to = gpuCmdBuf + at;
		to[0] = param[0], to[1] = header;
		gpuCmdBufOffset = at + 2;
		return;
	}
	__real_GPUCMD_Add(header, param, paramlength);
}

/* ANOTHER BLEND MODE ALONE. For it citro3d writes all of its "effect" again: depth, stencil, alpha test, culling, 38 words, of
   which one register has changed. In the list where all of it was written before, that register is enough. What the effect looks
   like inside is citro3d's own (a prebuilt library): it is compared as words with what it was, and the one that changed has to be
   the one that stood in the blend register. A new list (a frame, C3D_FrameSplit, the return from the HOME menu) gets everything */
static bool effectKnown; /* frame_start, restart_queue: not yet */
#define EFFECT_WORDS 16 /* (no less than citro3d's C3D_Effect; what lies behind it in its context may change: then all is written) */
void __real_C3Di_EffectBind(const void *effect);
void __wrap_C3Di_EffectBind(const void *effect);
void __wrap_C3Di_EffectBind(const void *effect)
{
	static struct { const void *effect; const u32 *list; u32 at, blend, words[EFFECT_WORDS]; } last;
	u32 now[EFFECT_WORDS];
	memcpy(now, effect, sizeof now);
	if (effectKnown && last.effect == effect && last.list == gpuCmdBuf && last.at <= gpuCmdBufOffset && last.blend != 0) {
		int changed = 0, which = 0;
		for (int i = 0; i < EFFECT_WORDS; i++) {
			if (now[i] != last.words[i]) {
				changed++, which = i;
			}
		}
		if (changed == 1 && last.words[which] == last.blend && now[which] != 0) {
			last.words[which] = last.blend = now[which];
			last.at = gpuCmdBufOffset;
			GPUCMD_AddWrite(GPUREG_BLEND_FUNC, now[which]);
			return;
		}
	}
	const u32 from = gpuCmdBufOffset;
	__real_C3Di_EffectBind(effect);
	effectKnown = true;
	last.effect = effect, last.list = gpuCmdBuf, last.at = gpuCmdBufOffset, last.blend = 0;
	memcpy(last.words, now, sizeof now);
	/* what went into the blend register: a write is its value, its header, and the values of the registers behind it */
	for (u32 i = from; i + 1 < gpuCmdBufOffset;) {
		const u32 header = gpuCmdBuf[i + 1], more = header >> 20 & 0xFF;
		if ((header & 0xFFFF) == GPUREG_BLEND_FUNC && more == 0) {
			last.blend = gpuCmdBuf[i];
		}
		i += (2 + more + 1) & ~1u;
	}
}

/* two independent 32-bit hashes of the pixels (and of `transparent`, which changes the texels):
   comparing them costs a small part of a conversion and upload (Morton order, premultiply, flush) */
static void pixel_hash(const BitmapData *bd, uint32_t *ha, uint32_t *hb)
{
	/* sums of products of two pixels, each with a key of its place (NH): one multiplication for two pixels. Two sums
	   with a multiplication a pixel each before: 3.6 ms a frame in Level Up!'s menu, whose texts are drawn again and
	   again (Azahar, 2026-12-03) */
	const uint32_t *p = bd->pixels;
	int32_t n = bd->width * bd->height, i = 0;
	uint64_t sum = (uint64_t)bd->transparent << 32 | (uint32_t)n;
	uint32_t k = 0x9e3779b9u;
	for (; i + 4 <= n; i += 4, k += 0x3C6EF372u) {
		sum += (uint64_t)(p[i] + k) * (p[i + 1] ^ (k + 0x85ebca6bu));
		sum += (uint64_t)(p[i + 2] + (k ^ 0x27d4eb2fu)) * (p[i + 3] ^ (k + 0x165667b1u));
	}
	for (; i < n; i++)
		sum += (uint64_t)(p[i] + k + (uint32_t)i * 0x9e3779b1u) * 0xc2b2ae3d27d4eb4full;
	*ha = (uint32_t)sum, *hb = (uint32_t)(sum >> 32);
}

/* the pixels are the ones uploaded last time (else: the hash is now theirs) */
static bool same_pixels(Tex *t, const BitmapData *bd)
{
	uint32_t a, b;
	pixel_hash(bd, &a, &b);
	if (a == t->hashA && b == t->hashB) {
		return true;
	}
	t->hashA = a, t->hashB = b;
	return false;
}

/* A picture that was another one at each of the last DIFFERED uploads (a video, a scene drawn on the CPU) is not compared at
   the next UNHASHED ones: the hash is a tenth of a video picture's time (Lume in Azahar, 2026-12-22) */
#define DIFFERED 8
#define UNHASHED 16
static bool seen_before(Tex *t, const BitmapData *bd)
{
	if (t->unhashed > 0) {
		t->unhashed--;
		t->hashed = false;
		return false;
	}
	if (!t->hashed) {
		return false;
	}
	if (same_pixels(t, bd)) {
		t->differed = 0;
		return true;
	}
	if (++t->differed >= DIFFERED) {
		t->differed = DIFFERED - 1, t->unhashed = UNHASHED;
	}
	return false;
}

static int pow2(int v, int least)
{
	int p = least;
	while (p < v)
		p <<= 1;
	return p;
}

/* the largest power of two <= v, 8 at least */
static int floor_pow2(int v)
{
	int p = 8;
	while (p * 2 <= v)
		p <<= 1;
	return p;
}

/* the pages of one side of `len` pixels: whole PAGE pieces, then the rest as one power-of-two piece or,
   with `split`, as up to 4 (the largest power of two that fits, again and again, the last one rounded
   up) when their sum is smaller. starts[0..n] (starts[n] = len), sizes[0..n-1] the texture sizes. */
static int axis_pieces(int len, bool split, int16_t *starts, int *sizes)
{
	int n = 0, at = 0;
	while (len - at > PAGE && n < MAX_AXIS - (split ? 4 : 1)) {
		starts[n] = (int16_t)at, sizes[n] = PAGE;
		at += PAGE, n++;
	}
	if (len - at > PAGE) {
		return 0; /* too large */
	}
	int rest = len - at, bestM = 1, bestSum = pow2(rest, 8);
	for (int m = 2; split && m <= 4; m++) {
		int r = rest, sum = 0;
		for (int k = 0; k < m && r > 0; k++) {
			int p = k == m - 1 ? pow2(r, 8) : floor_pow2(r);
			sum += p, r -= p;
		}
		if (sum < bestSum) {
			bestSum = sum, bestM = m;
		}
	}
	for (int k = 0, r = rest; k < bestM && r > 0; k++) {
		int p = k == bestM - 1 ? pow2(r, 8) : floor_pow2(r);
		starts[n] = (int16_t)at, sizes[n] = p, n++;
		at += p < r ? p : r, r -= p;
	}
	starts[n] = (int16_t)len;
	return n;
}

static int sum_of(const int *v, int n)
{
	int s = 0;
	for (int i = 0; i < n; i++)
		s += v[i];
	return s;
}

/* the live textures (linear memory) by picture size, for runtime.log's memory line (Gpu3ds_textureReport):
   linear memory fell to 73 KB in Snailiad and nothing said which textures held it (2026-11-23) */
#define TEX_SIZES 48
static struct { int w, h; uint32_t count, bytes; } texSizes[TEX_SIZES];
static uint32_t texCount, texBytes;
/* SHARED TEXTURES: small pictures lie together in textures of 256x256. Flixel 2 has a frame bitmap for every sprite,
   so every sprite was another texture, and each change of texture ends citro2d's batch: a draw call of ~10 us. Mode:
   450 pictures a frame and eye, 9 ms each eye, 30 fps (Azahar, 2026-12-03). A place is 8 pixels on its grid (the GPU's
   tiles), as large as the picture's own texture would be. A turned one is read from a little inside (TURNED_INSET).
   SMOOTHED pictures have shared textures of their own (the filter belongs to the texture), each with its edge pixels once
   more around it: the filter reads there what it read past the end of a texture of its own. GROW CUBE's late game: 345
   pictures a frame, nearly all small and smoothed, 331 changes of texture (Azahar, 2026-12-18). A picture that is drawn both
   smoothed and not has a texture of its own (gpuWhole), as a larger smoothed one */
#define SHARED_SIDE 256
#define SHARED_CELLS (SHARED_SIDE / 8)
#define SHARED_LARGEST 64 /* a picture's longest side */
#define SMOOTH_LARGEST 192 /* ... a smoothed one's */
#define SMOOTH_SIDE 512    /* the second and later textures of smoothed pictures, while linear memory is plenty */
#define SMOOTH_PLENTY (6u << 20)
#define SHARED_MAX 32
typedef struct Shared {
	C3D_Tex tex;
	int side;                    /* pixels */
	bool smooth;                 /* for smoothed pictures */
	uint64_t used[SMOOTH_SIDE / 8]; /* a bit a cell */
	int noW, noH;                /* so many cells found no place in it since a picture last left (0: no search failed) */
	int count;                   /* pictures in it; 0: no texture */
	uint32_t goneFrame;          /* renderFrame + 1 when it lost its texture: citro2d knows a texture by its address, the
	                                same one is not used again in that frame */
} Shared;
static Shared shared[SHARED_MAX];

/* the textures it has of its own: a folded one has one */
static inline int tex_own(const Tex *t)
{
	return t->shared != NULL ? 0 : t->folded ? 1 : t->cols * t->rows;
}
static inline C3D_Tex *tex_of(Tex *t, int i)
{
	return t->shared != NULL ? &t->shared->tex : &t->page[t->folded ? 0 : i].tex;
}

static bool shared_place(Shared *s, int cw, int ch, int *cx, int *cy)
{
	if (s->noW != 0 && cw >= s->noW && ch >= s->noH) {
		return false;
	}
	uint64_t bits = ((uint64_t)1 << cw) - 1; /* (cw is 25 at most) */
	int cells = s->side / 8, stepX = s->smooth ? 1 : cw, stepY = s->smooth ? 1 : ch;
	for (int y = 0; y + ch <= cells; y += stepY)
		for (int x = 0; x + cw <= cells; x += stepX) {
			int r = 0;
			while (r < ch && (s->used[y + r] & bits << x) == 0)
				r++;
			if (r < ch) {
				continue;
			}
			for (r = 0; r < ch; r++)
				s->used[y + r] |= bits << x;
			*cx = x, *cy = y;
			return true;
		}
	s->noW = cw, s->noH = ch;
	return false;
}

static void spot_leave(Shared *s, int x, int y, int cw, int ch)
{
	uint64_t bits = (((uint64_t)1 << cw) - 1) << x;
	for (int r = 0; r < ch; r++)
		s->used[y + r] &= ~bits;
	s->noW = s->noH = 0;
	if (--s->count == 0) {
		C3D_TexDelete(&s->tex);
		s->goneFrame = renderFrame + 1;
	}
}
static void copies_leave(Tex *t)
{
	while (t->copies > 0) {
		t->copies--;
		spot_leave(t->copy[t->copies].shared, t->copy[t->copies].x, t->copy[t->copies].y, t->cellW, t->cellH);
	}
}
static void shared_leave(Tex *t)
{
	if (t->shared == NULL) {
		return;
	}
	copies_leave(t);
	spot_leave(t->shared, t->cellX, t->cellY, t->cellW, t->cellH);
	t->shared = NULL;
}
static void tex_count(Tex *t, int sign)
{
	if (t->counted == (sign > 0)) {
		return;
	}
	if (sign > 0) {
		t->countW = t->w, t->countH = t->h, t->countBytes = 0;
		for (int i = 0; i < tex_own(t); i++)
			t->countBytes += t->page[i].tex.size;
		if (t->shared != NULL) {
			t->countBytes = (uint32_t)t->cellW * t->cellH * 256;
		}
	}
	const uint32_t bytes = t->countBytes;
	t->counted = sign > 0;
	texCount += (uint32_t)sign, texBytes += (uint32_t)sign * bytes;
	if (sign < 0 && !t->listed) {
		return; /* the table was full when it came: taking it out made another size's count negative */
	}
	int k = 0;
	while (k < TEX_SIZES && texSizes[k].count != 0 && !(texSizes[k].w == t->countW && texSizes[k].h == t->countH))
		k++;
	t->listed = sign > 0 && k < TEX_SIZES;
	if (k == TEX_SIZES) {
		return;
	}
	texSizes[k].w = t->countW, texSizes[k].h = t->countH;
	texSizes[k].count += (uint32_t)sign, texSizes[k].bytes += (uint32_t)sign * bytes;
	if (texSizes[k].count == 0) { /* keep the table packed: the last one in its place */
		int last = k;
		while (last + 1 < TEX_SIZES && texSizes[last + 1].count != 0)
			last++;
		texSizes[k] = texSizes[last];
		texSizes[last].count = 0, texSizes[last].bytes = 0;
	}
}

/* a texture's memory: video memory (textures_sink) or linear memory */
static inline bool in_vram(const void *p)
{
	return (uintptr_t)p >= OS_VRAM_VADDR && (uintptr_t)p < OS_VRAM_VADDR + OS_VRAM_SIZE;
}
/* bytes of its own textures in the one or the other */
static size_t tex_held(const Tex *t, bool vram)
{
	size_t bytes = 0;
	for (int i = 0; i < tex_own(t); i++)
		if (t->page[i].tex.data != NULL && in_vram(t->page[i].tex.data) == vram) {
			bytes += t->page[i].tex.size;
		}
	return bytes;
}

void Gpu3ds_textureReport(char *out, size_t size)
{
	size_t sunk = 0;
	for (const Tex *t = texList; t != NULL; t = t->next)
		sunk += tex_held(t, true);
	int n = snprintf(out, size, "textures %lu, %lu KB (%lu of them in video memory):", (unsigned long)texCount, (unsigned long)(texBytes / 1024),
		(unsigned long)(sunk / 1024));
	for (int shown = 0; shown < 8 && n > 0 && (size_t)n < size; shown++) { /* the 8 that take most */
		int best = -1;
		for (int k = 0; k < TEX_SIZES && texSizes[k].count != 0; k++)
			if (texSizes[k].w >= 0 && texSizes[k].bytes > 0 && (best < 0 || texSizes[k].bytes > texSizes[best].bytes)) {
				best = k; /* not shown yet (shown ones have w < 0 until the end) */
			}
		if (best < 0) {
			break;
		}
		n += snprintf(out + n, size - (size_t)n, " %ux %dx%d %luK", (unsigned)texSizes[best].count, texSizes[best].w,
			texSizes[best].h, (unsigned long)(texSizes[best].bytes / 1024));
		texSizes[best].w = -1 - texSizes[best].w; /* shown: marked until the end of the report */
	}
	for (int k = 0; k < TEX_SIZES; k++)
		if (texSizes[k].w < 0) {
			texSizes[k].w = -1 - texSizes[k].w;
		}
}

/* the textures of its own (a sparse picture has some pages without one) */
static void pages_free(Tex *t)
{
	for (int i = 0; i < tex_own(t); i++)
		if (t->page[i].tex.data != NULL) {
			C3D_TexDelete(&t->page[i].tex);
		}
}

static void unlink_tex(Tex *t)
{
	if (t->prev) {
		t->prev->next = t->next;
	} else {
		texList = t->next;
	}
	if (t->next) {
		t->next->prev = t->prev;
	}
	t->prev = t->next = NULL;
}

/* textures replaced while a frame is recorded (another size, cut or not), or whose picture is gone: this frame's GPU commands may
   still read them, so they are freed when the next GPU frame begins (free_retired) */
static Tex *retired;
static void retire_tex(Tex *t)
{
	unlink_tex(t);
	t->owner = NULL;
	t->usedFrame = renderFrame;
	t->next = retired;
	retired = t;
}

static void free_tex(Tex *t)
{
	tex_count(t, -1);
	unlink_tex(t);
	pages_free(t);
	shared_leave(t);
	free(t);
}

/* the retired textures (retire_tex). Only from frame_start: C3D_FrameBegin has waited for all that was drawn, and nothing of this frame
   is. They were kept for two game frames: where a scene began, 8 MB of the last one's lay there, and pictures of the new one
   were not drawn for want of 128 KB (Waterlollies and The Prowlies at the River, Azahar, 64 MB, 2026-12-25) */
static void free_retired(void)
{
	while (retired != NULL) {
		Tex *t = retired;
		retired = t->next;
		tex_count(t, -1);
		pages_free(t);
		shared_leave(t);
		free(t);
	}
}

/* LINEAR MEMORY SHORT (the 16 MB the GPU and the DSP read: textures, sounds, stream buffers). A texture that found no
   room was not made: the picture was not drawn, every frame, without a word, while textures nobody had drawn for
   seconds and sounds played once held the memory (found reading the code, 2026-12-03). Now room is made, one
   allocation at a time, and the new one tried again: first the textures not drawn for ROOM_IDLE frames (the longest
   idle first), then sounds that are not playing (read from the file again when played), then every texture the GPU
   cannot still be reading (two frames). A freed texture is uploaded again when it is drawn. */
#define ROOM_IDLE 60
static bool largestAsked; /* a picture gave its texture up in use a second time: largest_smaller */
#define SINK_STILL 30            /* frames without a change; a picture of a file as it is: 0 */
static bool pictureMissed; /* one was not drawn for want of room */
static void given_in_use(BitmapData *bd)
{
	largestAsked = largestAsked || TileTexels_pushed(bd->gpuGiven, renderFrame);
	bd->gpuGiven = renderFrame;
}
uint32_t Gpu3ds_gaveTextures, Gpu3ds_gaveSounds;
static bool give_texture(uint32_t idle)
{
	Tex *oldest = NULL;
	for (Tex *t = texList; t != NULL; t = t->next)
		if (renderFrame - t->usedFrame >= idle &&
			(oldest == NULL || TileTexels_goesFirst(renderFrame - t->usedFrame, t->turn, renderFrame - oldest->usedFrame, oldest->turn)) &&
			(t->shared != NULL || tex_held(t, false) > 0)) { /* (one in video memory makes no room here) */
			oldest = t;
		}
	if (oldest == NULL) {
		return false;
	}
	if (idle < ROOM_IDLE) {
		given_in_use(oldest->owner);
	}
	tex_forget(oldest);
	free_tex(oldest);
	Gpu3ds_gaveTextures++;
	return true;
}

static void release_page(Tex *of, Page *pg)
{
	tex_count(of, -1);
	C3D_TexDelete(&pg->tex);
	memset(&pg->tex, 0, sizeof pg->tex);
	pg->ok = pg->smooth = false;
	tex_count(of, +1);
}

/* The linear heap cannot join free space on opposite sides of a live
   allocation. Reclaim one cold block of the right size before evicting
   entire textures, including pages we might draw again this frame. */
static bool give_fitting_page(size_t bytes)
{
	Tex *owner = NULL;
	Page *best = NULL;
	for (Tex *t = texList; t != NULL; t = t->next) {
		if (t->usedFrame == renderFrame) {
			continue;
		}
		for (int i = 0; t->sparse && i < t->cols * t->rows; i++) {
			Page *pg = &t->page[i];
			if (pg->tex.data && !in_vram(pg->tex.data) &&
				TileTexels_betterFit(bytes, ROOM_IDLE, pg->tex.size, renderFrame - pg->seen,
					best ? best->tex.size : 0, best ? renderFrame - best->seen : 0)) {
				best = pg;
				owner = t;
			}
		}
	}
	if (best == NULL) {
		return false;
	}
	release_page(owner, best);
	return true;
}

/* a page of a large picture that has not been seen for `idle` frames */
static bool give_page(uint32_t idle)
{
	Tex *of = NULL;
	Page *oldest = NULL;
	for (Tex *t = texList; t != NULL; t = t->next)
		for (int i = 0; t->sparse && i < t->cols * t->rows; i++) {
			Page *pg = &t->page[i];
			if (pg->tex.data != NULL && !in_vram(pg->tex.data) && renderFrame - pg->seen >= idle &&
				(oldest == NULL || TileTexels_goesFirst(renderFrame - pg->seen, pg->turn, renderFrame - oldest->seen, oldest->turn))) {
				of = t, oldest = pg;
			}
		}
	if (oldest == NULL) {
		return false;
	}
	if (idle < ROOM_IDLE) {
		given_in_use(of->owner);
	}
	release_page(of, oldest);
	return true;
}

/* Speculative work owns its allocation, never an entry in texList.
   It can be discarded even while a frame is being built. Once handed
   to a Page the texture belongs to that page alone. */
typedef struct {
	C3D_Tex tex;
	const char *name;
	uint32_t epoch, seen;
	int w, h, x, y, wide, high, row;
	bool full;
} Prepared;
static Prepared pending[2];
static uint32_t lastMiss;
static unsigned preparedMisses;
/* The existing conversion scratch can hold a pending page until the
   next synchronous conversion. It never needs a second allocation. */
static uint32_t *pageScratch;
static size_t pageRoom;
uint32_t Gpu3ds_prepared, Gpu3ds_taken, Gpu3ds_discarded;

static bool discard_prepared(Prepared *p)
{
	bool held = p->tex.data != NULL;
	if (held) {
		C3D_TexDelete(&p->tex);
	}
	if (p->name) {
		Gpu3ds_discarded++;
		lastMiss = Gpu_frameNo;
		if (preparedMisses < 4) {
			preparedMisses++;
		}
	}
	memset(p, 0, sizeof *p);
	return held;
}
static bool drop_prepared(void)
{
	for (int i = 1; i >= 0; i--) {
		if (discard_prepared(&pending[i])) {
			return true;
		}
	}
	return false;
}

static bool linear_give(void)
{
	if (drop_prepared()) {
		return true;
	}
	/* the program's huge blocks (as3.h as3_gc_spare_alloc), the dead ones first. One may be dead that no collection has
	   found yet: one collection is asked for after each that was made, not one at every shortage */
	if (as3_gc_spare_give()) {
		return true;
	}
	static uint32_t asked;
	if (asked != as3_gc_spareMade) {
		asked = as3_gc_spareMade;
		Gpu_wantCollect = true;
	}
	if (give_texture(ROOM_IDLE) || give_page(ROOM_IDLE)) {
		return true;
	}
	if (Media3ds_giveOne()) {
		Gpu3ds_gaveSounds++;
		return true;
	}
	return give_texture(2) || give_page(2);
}

/* Enough is free but in holes (textures of many sizes coming and going between the sounds): the textures are put
   together. All of them are given back at the start of the next game frame, when the GPU has nothing left to do, and
   made again, next to each other, as they are drawn: one slow frame, at most one in COMPACT_EVERY. */
#define COMPACT_EVERY 300
static bool linearScattered;
uint32_t Gpu3ds_compactions;
static void linear_compact(void)
{
	static uint32_t last;
	if (!linearScattered || (last != 0 && renderFrame - last < COMPACT_EVERY)) {
		return;
	}
	FT_START(ftCompact, FT_COMPACT, 0, 0, 0, linearSpaceFree());
	linearScattered = false;
	last = renderFrame;
	Gpu3ds_compactions++;
	for (Tex *t = texList, *next; t != NULL; t = next) {
		next = t->next;
		if (t->shared == NULL && tex_held(t, false) == 0) {
			continue; /* (in video memory) */
		}
		tex_forget(t);
		free_tex(t);
	}
	FT_STOP(ftCompact, FT_OK, linearSpaceFree());
}

extern u32 __ctru_linear_heap_size;
char Gpu3ds_fullText[600];
static bool sinkAsked; /* a texture found no room: textures_sink */
static void sink_new(const BitmapData *bd, int form, C3D_Tex *tex);
static void linear_failed(size_t bytes, const char *what)
{
	sinkAsked = true;
	Gpu_wantCollect = true; /* dead bitmaps may hold textures */
	if (linearSpaceFree() >= bytes) {
		linearScattered = true;
	}
	/* what stood there when the first picture since the last note of the log found no room (main_3ds.c) */
	if (Gpu3ds_fullText[0] == '\0') {
		size_t now = 0, last = 0, rest = 0;
		for (const Tex *t = texList; t != NULL; t = t->next) {
			const size_t held = t->shared != NULL ? 0 : tex_held(t, false);
			*(t->usedFrame == renderFrame ? &now : renderFrame - t->usedFrame == 1 ? &last : &rest) += held;
		}
		for (const Tex *t = retired; t != NULL; t = t->next)
			rest += tex_held(t, false);
		int at = snprintf(Gpu3ds_fullText, sizeof Gpu3ds_fullText,
			"frame %lu, %lu KB for a %s, free %lu KB, the largest hole %lu KB, all of it %lu KB; of the textures drawn in this frame %lu KB, in the last %lu, others %lu; ",
			(unsigned long)renderFrame, (unsigned long)(bytes / 1024), what, (unsigned long)(linearSpaceFree() / 1024),
			(unsigned long)(linear_largest() / 1024), (unsigned long)(__ctru_linear_heap_size / 1024), (unsigned long)(now / 1024),
			(unsigned long)(last / 1024), (unsigned long)(rest / 1024));
		Gpu3ds_textureReport(Gpu3ds_fullText + at, sizeof Gpu3ds_fullText - (size_t)at);
	}
	static int said;
	if (said >= 8) {
		return;
	}
	said++;
	char line[400];
	int n = snprintf(line, sizeof line, "LINEAR MEMORY FULL: no %lu KB for a %s (free %lu KB in holes, the largest %lu KB); ",
		(unsigned long)(bytes / 1024), what, (unsigned long)(linearSpaceFree() / 1024), (unsigned long)(linear_largest() / 1024));
	Gpu3ds_textureReport(line + n, sizeof line - (size_t)n);
	Port_note(line);
}

void *Gpu3ds_linearAlloc(size_t bytes)
{
	void *p;
	while ((p = linearAlloc(bytes)) == NULL)
		if (!linear_give()) {
			linear_failed(bytes, "sound");
			return NULL;
		}
	return p;
}

/* a triangle's texture (tri_cmd) leaves this much linear memory at most to the game (its sounds, its own bitmaps): Big Pixel Racing's first
   frames show every object of the world far away, 20 MB of textures for a few pixels each, and a sound then had no memory (Azahar,
   2026-12-18). The objects wait until there is room (a few frames of a loading scene) */
#define TRI_LINEAR_LEFT (6u * 1024 * 1024)
extern u32 __ctru_linear_heap_size;
uint32_t Gpu_trianglesNoRoom; /* textures refused so, since the last note of the log (main_3ds.c) */
static bool triangleTexture;
/* What the others have not used for a while is given back first. A console that gives 64 MB has 12 MB of linear memory in all: with
   6 of them kept back Big Pixel Racing's road and the player's own car were not drawn (Azahar, 2026-12-22). Far things take little
   since they are drawn from small copies (flash/gpu.c quarter_of) */
static bool tri_room(size_t bytes)
{
	size_t left = __ctru_linear_heap_size / 8;
	left = left < TRI_LINEAR_LEFT ? left : TRI_LINEAR_LEFT;
	while (linearSpaceFree() < bytes + left) {
		if (!as3_gc_spare_give() && !give_texture(ROOM_IDLE) && !give_page(ROOM_IDLE)) {
			Gpu_trianglesNoRoom++;
			return false;
		}
	}
	return true;
}

/* w x h texels, with memory for all of them. It was only for the rows with a picture (Icarus Needs' pictures of 840 x 370, 2026-12-22):
   Azahar takes a texture for as large as it is declared, so the next texture, lying in the rows left out, was taken for a part of this
   one. Battle Panic's menu showed pieces of other pictures in every second run, always right when Azahar drew by software (2026-12-24;
   sink_page had met the same). A picture with many empty rows is cut into squares instead (texture_upload_now EMPTY_MOST) */
uint32_t Gpu3ds_notDrawn; /* pictures (or squares of one) left out of a frame for want of memory, since the last note of the log */
static bool inRender;
static int splits;
/* The last thing to give: a texture the frame before this one drew and this one has not, or not yet (it is made again then: slow, and
   right). While a frame is put together the GPU stands still and nothing recorded so far reads it (sink_new). Without it a whole
   panel of Hack Slash Crawl's inventory was missing in one run of three (Azahar, 64 MB, 2026-12-24) */
static bool give_last_frames(void)
{
	return inRender && splits == 0 && (give_texture(1) || give_page(1));
}
static bool tex_init_as(C3D_Tex *tex, int w, int h, GPU_TEXCOLOR format, int texel)
{
	size_t bytes = (size_t)w * (size_t)h * (size_t)texel;
	if (triangleTexture && !tri_room(bytes)) {
		return false; /* (no giving back of the others' textures for this, and no note) */
	}
	bool tryPage = !triangleTexture && bytes >= 32 * 1024 && bytes <= 256 * 1024;
	FT_START(ftAlloc, FT_ALLOC, 0, 0, bytes, format);
	for (;;) {
		FT_START(ftAttempt, FT_ALLOC_ATTEMPT, 0, 0, bytes, 128);
		bool made = C3D_TexInit(tex, (u16)w, (u16)h, format);
		FT_STOP(ftAttempt, made ? FT_OK : FT_FAILED, made ? tex->size : 0);
		if (made) {
			break;
		}
		if (!triangleTexture && drop_prepared()) {
			continue;
		}
		if (tryPage && linearSpaceFree() >= bytes) {
			tryPage = false;
			if (give_fitting_page(bytes)) {
				continue;
			}
		}
		if (!linear_give() && !give_last_frames()) {
			FT_START(ftPressure, FT_PRESSURE, 0, 0, bytes, linearSpaceFree());
			linear_failed(bytes, "texture");
			FT_STOP(ftPressure, FT_UNKNOWN, 0);
			FT_STOP(ftAlloc, FT_FAILED, 0);
			return false;
		}
	}
	FT_STOP(ftAlloc, FT_OK, tex->size);
	return true;
}
static bool tex_init(C3D_Tex *tex, int w, int h)
{
	return tex_init_as(tex, w, h, GPU_RGBA8, 4);
}

/* ARGB (straight alpha) -> RGBA8 premultiplied texel */
static inline uint32_t tex_px(uint32_t p, bool transparent)
{
	uint32_t a = transparent ? p >> 24 : 255;
	uint32_t rr = (p >> 16) & 255, g = (p >> 8) & 255, b = p & 255;
	if (a == 0) {
		return 0;
	}
	if (a != 255) {
		/* (v*a + 127) / 255 without a divide (ARM11 has none); exact for all 8-bit v, a */
		uint32_t t;
		t = rr * a + 127, rr = (t + (t >> 8) + 1) >> 8;
		t = g * a + 127, g = (t + (t >> 8) + 1) >> 8;
		t = b * a + 127, b = (t + (t >> 8) + 1) >> 8;
	}
	return rr << 24 | g << 16 | b << 8 | a;
}

/* tex_px of a pixel that has its alpha (an opaque bitmap's: 0xFF set); most are opaque or empty */
static inline uint32_t plain_px(uint32_t p)
{
	uint32_t a = p >> 24;
	return a == 255 ? p << 8 | 255 : a == 0 ? 0 : tex_px(p, true);
}

/* the texel of a bitmap drawn with BlendMode.OVERLAY / HARDLIGHT. Those are blended as
   src * DST_COLOR + dst * SRC_COLOR (= 2 * s * d, see blend()); Flash composites the blended colour
   with the source's alpha: a * 2sd + (1 - a) * d. Both agree when the texel is s * a + (1 - a) / 2:
   2 * (s*a + (1-a)/2) * d = a * 2sd + (1 - a) * d. Without it a transparent pixel (s*a = 0) made the
   picture black: Anodyne's HOTEL, CROWD, APARTMENT, BEDROOM, CIRCUS overlays are fully transparent
   images, whole maps were black on the 3DS (2026-11-20, tests/crawl_translated_3ds.py). A tint alpha
   below 1 (darkness.alpha) still scales the whole sum. */
/* texel forms: what the blend unit needs to draw a mode exactly (blend() below) */
enum { TEXEL_PLAIN, TEXEL_OVERLAY, TEXEL_WHITE_UNDER, TEXEL_ALPHA_WHITE };

static inline uint32_t overlay_px(uint32_t p, bool transparent)
{
	uint32_t v = tex_px(p, transparent), a = v & 255, half = (256 - a) >> 1;
	uint32_t rr = (v >> 24) + half, g = ((v >> 16) & 255) + half, b = ((v >> 8) & 255) + half;
	return (rr > 255 ? 255 : rr) << 24 | (g > 255 ? 255 : g) << 16 | (b > 255 ? 255 : b) << 8 | a;
}

static const uint8_t mortonX[8] = {0, 1, 4, 5, 16, 17, 20, 21};

/* DARKEN is min(src, dst): a transparent texel must be white to leave dst alone, so the texel is
   s * a + (1 - a) (exact at a = 0 and a = 1). INVERT needs only the coverage: (a, a, a, a). */
static inline uint32_t white_under_px(uint32_t p, bool transparent)
{
	uint32_t v = tex_px(p, transparent), a = v & 255, w = 255 - a;
	return ((v >> 24) + w) << 24 | (((v >> 16) & 255) + w) << 16 | (((v >> 8) & 255) + w) << 8 | a;
}

static inline uint32_t alpha_white_px(uint32_t p, bool transparent)
{
	uint32_t a = transparent ? p >> 24 : 255;
	return a << 24 | a << 16 | a << 8 | a;
}

static inline uint32_t texel_of(int form, uint32_t p, bool transparent)
{
	switch (form) {
	case TEXEL_OVERLAY: return overlay_px(p, transparent);
	case TEXEL_WHITE_UNDER: return white_under_px(p, transparent);
	case TEXEL_ALPHA_WHITE: return alpha_white_px(p, transparent);
	default: return tex_px(p, transparent);
	}
}

static int form_of(int mode)
{
	if (mode == GPUBLEND_OVERLAY || mode == GPUBLEND_HARDLIGHT) {
		return TEXEL_OVERLAY;
	}
	if (mode == GPUBLEND_DARKEN) {
		return TEXEL_WHITE_UNDER;
	}
	if (mode == GPUBLEND_INVERT) {
		return TEXEL_ALPHA_WHITE;
	}
	return TEXEL_PLAIN;
}

/* Rows of a single colour each (vertical gradients: Kingdom's Sky and Haze, redrawn whenever the
   weather moves, 288x160 every second frame): one 8 px column is uploaded instead of the whole width
   and stretched. The same texels, ~36x less upload. From Kingdom's hand port's player
   (rows_uniform), 2026-11-21. */
#define NARROW 8
static bool rows_uniform(const BitmapData *bd)
{
	if (bd->width < 64 || bd->width > PAGE || bd->height > PAGE || bd->pixels == NULL) {
		return false;
	}
	if (BitmapData_rowsUniform(bd)) { /* known from how it was painted (flash.h) */
		return true;
	}
	for (int y = 0; y < bd->height; y++) {
		const uint32_t *row = &bd->pixels[y * bd->width];
		uint32_t p = row[0];
		for (int x = 1; x < bd->width; x++)
			if (row[x] != p) {
				return false;
			}
	}
	return true;
}

/* rows_uniform of a PACKED bitmap (flash.h): every row one index. Without it a packed gradient got a
   full-width texture: 0.8 MB more of the 3DS's linear memory in Snailiad, 80 KB left (2026-11-23) */
static int rows_uniform_packed(const BitmapData *bd)
{
	if (bd->width < 64 || bd->width > PAGE || bd->height > PAGE || bd->packed == NULL) {
		return 0;
	}
	if (bd->packed[0] & PACKED_SQUARES) {
		PackedPixels p = Packed_open(bd->packed, bd->width);
		if (!p.ix || p.patch || (bd->packed[0] & (PACKED_FINE | PACKED_HELD))) {
			return 0;
		}
		return TileTexels_rowStrip(p.ix, bd->width, bd->height, p.pal, p.first);
	}
	const uint8_t *ix = (const uint8_t *)(bd->packed + 1 + bd->packed[0]);
	for (int y = 0; y < bd->height; y++) {
		if (TileTexels_run(ix + (size_t)y * (size_t)bd->width, bd->width) < bd->width) {
			return false;
		}
	}
	return true;
}

static Tex *texture_upload(BitmapData *bd, int form);

static Tex *texture_as(BitmapData *bd, int form)
{
	Tex *t = texture_upload(bd, form);
	if (t != NULL) {
		tex_used(t);
	}
	return t;
}

/* every 64 game frames: the textures not drawn for TEX_IDLE frames are freed (see texList).
   Only between frames: none of them is in the GPU's queue. */
static void sweep_idle(void)
{
	/* (with room to spare they stay: a picture shown again needs no file then, flash.h Embed_rest. Whoever finds no room takes the
	   idle ones first, linear_give) */
	if ((renderFrame & 63) != 0 || linearSpaceFree() > __ctru_linear_heap_size / 4) {
		return;
	}
	for (Tex *t = texList, *next; t != NULL; t = next) {
		next = t->next;
		if (renderFrame - t->usedFrame > TEX_IDLE) {
			tex_forget(t);
			free_tex(t);
		}
	}
}

/* No C3D_TexFlush after an upload: the GPU runs nothing of a frame before C3D_FrameEnd (C3D_FrameBegin stops the GX
   queue, C3D_FrameEnd starts it), and C3D_FrameEnd(0) writes the whole linear heap back from the cache first. One
   service call per changed texture was 12 % of KingdomGen's time (Azahar, tools/azahar/azahar_profile.py, 2026-12-03). */
static Tex *texture_upload_now(BitmapData *bd, int form);
/* runtime.log "uploads": which pictures cost them. Battle Panic sent 520 KB a frame, 27 ms, and nothing said what (2026-12-24) */
enum { UPLOAD_SITES = 48 };
static struct { const char *name; int32_t w, h; uint32_t bytes, times; } uploadSite[UPLOAD_SITES];
static void upload_noted(const BitmapData *bd, uint32_t bytes)
{
	int k = 0;
	while (k < UPLOAD_SITES - 1 && uploadSite[k].times != 0 && (uploadSite[k].w != bd->width || uploadSite[k].h != bd->height || uploadSite[k].name != bd->embedName)) {
		k++; /* (the last one: all the others) */
	}
	uploadSite[k].name = bd->embedName, uploadSite[k].w = bd->width, uploadSite[k].h = bd->height;
	uploadSite[k].bytes += bytes, uploadSite[k].times++;
}
void Gpu3ds_uploadReport(char *out, size_t size, uint32_t frames)
{
	size_t n = 0;
	out[0] = '\0';
	for (int line = 0; line < 8; line++) {
		int best = -1;
		for (int k = 0; k < UPLOAD_SITES; k++) {
			if (uploadSite[k].times != 0 && (best < 0 || uploadSite[k].bytes > uploadSite[best].bytes)) {
				best = k;
			}
		}
		if (best < 0 || n >= size) {
			break;
		}
		n += (size_t)snprintf(out + n, size - n, "      %.1f KB/frame  %.2f times/frame  %dx%d %s\n", uploadSite[best].bytes / 1024.0 / frames,
			(double)uploadSite[best].times / frames, (int)uploadSite[best].w, (int)uploadSite[best].h,
			best == UPLOAD_SITES - 1 ? "was the last of all the others" : uploadSite[best].name != NULL ? uploadSite[best].name : "made by the program");
		uploadSite[best].times = 0;
	}
	memset(uploadSite, 0, sizeof uploadSite);
}
static Tex *texture_upload(BitmapData *bd, int form)
{
	int was = prof_to(PROF_UPLOAD);
	const uint32_t before = Gpu3ds_uploadedBytes;
	const Tex *had = bd->gpu;
	FT_START(ftUpload, FT_UPLOAD, bd->serial, bd->gen, 0, form);
	Tex *t = texture_upload_now(bd, form);
	for (int i = 0; t != NULL && t != had && !t->sparse && i < tex_own(t); i++) {
		sink_new(bd, form, &t->page[i].tex);
	}
	if (Gpu3ds_uploadedBytes != before) {
		upload_noted(bd, Gpu3ds_uploadedBytes - before);
	}
	FT_STOP(ftUpload, t ? FT_OK : FT_FAILED, Gpu3ds_uploadedBytes - before);
	prof_to(was);
	return t;
}

/* a place in a shared texture for a new Tex of one page; edge: among the smoothed pictures, with a border of one pixel */
static const C3D_Tex *lastEdge; /* the shared texture of the smoothed picture drawn last */
static Shared *edge_shared(const C3D_Tex *tex)
{
	for (int i = 0; i < SHARED_MAX; i++)
		if (&shared[i].tex == tex && shared[i].count > 0 && shared[i].smooth) {
			return &shared[i];
		}
	return NULL;
}
static bool shared_join(Tex *t, bool edge)
{
	Page *pg = &t->page[0];
	int cx, cy, cw = edge ? (t->w + 2 + 7) >> 3 : pg->pw >> 3, ch = edge ? (t->h + 2 + 7) >> 3 : pg->ph >> 3;
	Shared *s = edge ? edge_shared(lastEdge) : NULL; /* with the picture drawn before it, if it can: no change of texture */
	if (s != NULL && !shared_place(s, cw, ch, &cx, &cy)) {
		s = NULL;
	}
	int side = SHARED_SIDE;
	for (int i = 0; i < SHARED_MAX && s == NULL; i++)
		if (shared[i].count > 0 && shared[i].smooth == edge) {
			if (shared_place(&shared[i], cw, ch, &cx, &cy)) {
				s = &shared[i];
			} else if (edge && linearSpaceFree() > SMOOTH_PLENTY) {
				side = SMOOTH_SIDE;
			}
		}
	for (int i = 0; i < SHARED_MAX && s == NULL; i++) {
		Shared *n = &shared[i];
		if (n->count > 0 || n->goneFrame == renderFrame + 1) {
			continue;
		}
		if (!C3D_TexInit(&n->tex, (u16)side, (u16)side, GPU_RGBA8)) {
			return false; /* memory is short: a texture of its own, which makes room (tex_init) */
		}
		C3D_TexSetFilter(&n->tex, edge ? GPU_LINEAR : GPU_NEAREST, edge ? GPU_LINEAR : GPU_NEAREST);
		C3D_TexSetWrap(&n->tex, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
		n->side = side, n->smooth = edge, n->noW = n->noH = 0;
		memset(n->used, 0, sizeof n->used);
		shared_place(n, cw, ch, &cx, &cy);
		s = n;
	}
	if (s == NULL) {
		return false;
	}
	s->count++;
	t->shared = s;
	t->cellX = (uint8_t)cx, t->cellY = (uint8_t)cy, t->cellW = (uint8_t)cw, t->cellH = (uint8_t)ch;
	pg->xo = cx * 8, pg->yo = cy * 8, pg->tw = pg->th = s->side;
	if (edge) {
		t->edge = true;
		pg->xo++, pg->yo++, pg->pw = t->w, pg->ph = t->h;
		return true; /* (edge_fill writes all that is read) */
	}
	for (int y = 0; y < pg->ph >> 3; y++) /* a row of tiles at a time: 64 texels of 4 bytes each */
		memset((uint32_t *)s->tex.data + ((((size_t)cy + y) * SHARED_CELLS + cx) << 6), 0, (size_t)(pg->pw >> 3) * 256);
	return true;
}

/* the pixels of a smoothed picture in a shared texture from (x0, y0) on, its edge pixels once more around it */
static void edge_fill(const Tex *t, const BitmapData *bd, Shared *s, int x0, int y0)
{
	uint32_t *dst = (uint32_t *)s->tex.data;
	bool packed = bd->pixels == NULL;
	PackedPixels from = {0};
	if (packed) {
		from = Packed_open(bd->packed, bd->width);
	}
	uint32_t lastP = 0, lastV = texel_of(t->form, 0, bd->transparent);
	for (int y = -1; y <= t->h; y++) {
		int fromY = y < 0 ? 0 : y < t->h ? y : t->h - 1;
		uint32_t ly = (uint32_t)(y0 + y), py = ly & 7;
		uint32_t *line = dst + (((size_t)(ly >> 3) * (size_t)(s->side >> 3)) << 6) + (((py & 1) << 1) | ((py & 2) << 2) | ((py & 4) << 3));
		for (int x = -1; x <= t->w; x++) {
			int fromX = x < 0 ? 0 : x < t->w ? x : t->w - 1;
			uint32_t p = packed ? Packed_at(&from, fromX, fromY) : bd->pixels[(size_t)fromY * (size_t)t->w + (size_t)fromX];
			uint32_t lx = (uint32_t)(x0 + x);
			if (p != lastP) {
				lastP = p, lastV = texel_of(t->form, p, bd->transparent);
			}
			line[((lx >> 3) << 6) + mortonX[lx & 7]] = lastV;
		}
	}
}

/* A small smoothed picture is drawn from the texture `with`, the last quad's, when it is there too, so that no change of
   texture comes between the two. One that does not change gets a copy there if there is room: GROW CUBE draws a star of
   24x22 forty times a frame between blocks that lie in four textures (345 pictures: 246 -> about 100 changes) */
#define COPY_LARGEST 64
#define COPY_STILL 30 /* frames */
static Shared *edge_spot(Tex *t, const C3D_Tex *with, int *xo, int *yo)
{
	*xo = t->page[0].xo, *yo = t->page[0].yo;
	if (&t->shared->tex == with) {
		return t->shared;
	}
	for (int i = 0; i < t->copies; i++)
		if (&t->copy[i].shared->tex == with) {
			*xo = t->copy[i].x * 8 + 1, *yo = t->copy[i].y * 8 + 1;
			return t->copy[i].shared;
		}
	const BitmapData *bd = t->owner;
	if (t->copies == EDGE_COPIES || t->w > COPY_LARGEST || t->h > COPY_LARGEST || renderFrame - t->changed < COPY_STILL || bd == NULL ||
		bd->gpuGen != bd->gen || (bd->pixels == NULL && bd->packed == NULL)) {
		return t->shared;
	}
	Shared *s = edge_shared(with);
	int cx, cy;
	if (s == NULL || !shared_place(s, t->cellW, t->cellH, &cx, &cy)) {
		return t->shared;
	}
	s->count++;
	t->copy[t->copies].shared = s, t->copy[t->copies].x = (uint8_t)cx, t->copy[t->copies].y = (uint8_t)cy;
	t->copies++;
	*xo = cx * 8 + 1, *yo = cy * 8 + 1;
	edge_fill(t, bd, s, *xo, *yo);
	Gpu3ds_uploadedBytes += (uint32_t)(t->w * t->h * 4);
	return s;
}

static bool tight_page(const BitmapData *bd)
{
	return __ctru_linear_heap_size <= SPARSE_TIGHT_HEAP && BitmapData_still(bd);
}

/* tiletexels.h TileSide: the squares for a picture nobody writes in any more */
static int square_side(const BitmapData *bd)
{
	if (!bd->transparent || !BitmapData_still(bd) || (bd->pixels == NULL && bd->packed == NULL)) {
		return SPARSE_SIDE;
	}
	static TileSide look;
	TileSide_begin(&look, bd->width, bd->height);
	PackedPixels from = {0};
	if (bd->pixels == NULL) {
		from = Packed_open(bd->packed, bd->width);
	}
	if (bd->pixels || (from.ix && !from.patch)) {
		TileSide_probe(&look, bd->pixels, from.ix, from.pal, from.first);
		return TileSide_best(&look);
	}
	for (int32_t y = 0; y < bd->height && bd->width <= TILESIDE_LARGEST && bd->height <= TILESIDE_LARGEST; y++) {
		uint32_t part[256];
		for (int32_t x = 0; x < bd->width; x += 256) {
			const int32_t n = bd->width - x < 256 ? bd->width - x : 256;
			const uint32_t *px = part;
			if (bd->pixels != NULL) {
				px = bd->pixels + (size_t)y * (size_t)bd->width + (size_t)x;
			} else {
				Packed_read(&from, x, y, n, 1, part, n);
			}
			TileSide_look(&look, x, y, px, n);
		}
	}
	return TileSide_best(&look);
}

static uint32_t texSerials;
static bool wantSmooth; /* the picture is drawn smoothed (image_now) */
static bool wantSheet; /* the command asks for a piece of the picture (tiletexels.h TileSide_sheet) */
static const float *wantBox; /* the part of the picture that is drawn: x0, y0, x1, y1 in its pixels; NULL: all of it */

/* the pixels of a sparse picture's page (with the border: the picture's own edge goes on past it, as a clamped texture's); dst NULL: only looks whether there are any.
   false: all of them are transparent */
static inline int page_wide(const Page *pg) /* the texels of a sparse picture's page that are filled: whole tiles, one more than the picture's at least */
{
	int w = (pg->pw + pg->xo + 1 + 7) & ~7;
	return w < pg->tw ? w : pg->tw;
}
static inline int page_high(const Page *pg)
{
	int h = (pg->ph + pg->yo + 1 + 7) & ~7;
	return h < pg->th ? h : pg->th;
}
/* a packed picture's rows for the two below, unpacked a run at a time. Asked for pixel by pixel (Packed_at) they were a third of the
   time of a scene whose large pictures do not all fit (Waterlollies from 1800 on, 120 ms a frame: Azahar, 2026-12-25) */
#define FILL_ROOM 512
static AS3_PLAIN uint32_t fillRows[8 * (FILL_ROOM + 2)];

static bool half_fill(const Tex *t, const BitmapData *bd, int r, int c, uint32_t *dst)
{
	const Page *pg = &t->page[r * t->cols + c];
	/* (a pixel of the squares around it where there are any, and the edge once more where the texture is larger) */
	int x0 = t->colX[c] - pg->xo, y0 = t->rowY[r] - pg->yo;
	int wide = page_wide(pg), high = page_high(pg);
	size_t tilesWide = (size_t)pg->tw >> 3;
	bool packed = bd->pixels == NULL;
	PackedPixels from = {0};
	if (packed) {
		from = Packed_open(bd->packed, bd->width);
	}
	uint32_t force = bd->transparent ? 0 : 0xFF000000u, lastP = 0, lastV = texel_of(t->form, 0, bd->transparent);
	const int folds = t->half, by = 1 << folds, most = by - 1;
	if (packed && from.ix != NULL && !from.patch && t->form == TEXEL_PLAIN && x0 >= 0 && y0 >= 0) {
		if (!dst) {
			return TileTexels_foldIndex(NULL, pg->tw, from.ix, bd->width, bd->height, from.pal, from.first, x0, y0, wide, high, by, force);
		}
		TileJob job = {.dst = dst, .tw = pg->tw, .w = bd->width, .h = bd->height, .x = x0, .y = y0,
			.wide = wide, .high = high, .ix = from.ix, .pal = from.pal, .first = from.first, .by = by, .force = force};
		TileJob_run(&job, FlashParallel_split);
		return true;
	}
	const int begin = x0 < 0 ? 0 : x0 << folds, end = (x0 + wide) << folds < bd->width ? (x0 + wide) << folds : bd->width;
	const int room = FILL_ROOM * folds; /* (two rows of a half, four of a quarter that are twice as long) */
	const bool runs = packed && begin < end && end - begin <= room;
	for (int y = 0; y < high; y++) {
		const int hy = y0 + y < 0 ? 0 : y0 + y < t->h ? y0 + y : t->h - 1, sy = hy << folds;
		const int rows = sy + by <= bd->height ? by : bd->height - sy;
		const uint32_t *row[4] = {NULL}; /* (the picture's last row and pixel stand for those past it) */
		if (runs) {
			Packed_read(&from, begin, sy, end - begin, rows, fillRows, room);
		}
		for (int k = 0; k < by && (runs || !packed); k++) {
			const size_t j = (size_t)(k < rows ? k : rows - 1);
			row[k] = runs ? fillRows + j * (size_t)room : bd->pixels + ((size_t)sy + j) * (size_t)bd->width;
		}
		const int less = runs ? begin : 0;
		uint32_t *line = dst == NULL ? NULL : dst + (((size_t)(y >> 3) * tilesWide) << 6) + mortonX[y & 7] * 2;
		for (int x = 0; x < wide; x++) {
			int hx = x0 + x < 0 ? 0 : x0 + x < t->w ? x0 + x : t->w - 1, sx = hx << folds;
			const int last = bd->width - 1 - sx < most ? bd->width - 1 - sx : most;
			sx -= less; /* (past the picture's edge: hx stays inside) */
			uint32_t four[4], p = 0;
			for (int q = 0; q < (folds == 1 ? 1 : 4); q++) { /* the mean of a square of two, or of four such squares */
				const int k0 = (q & 1) * 2 < last ? (q & 1) * 2 : last, k1 = k0 < last ? k0 + 1 : last, j = q & 2;
				if (packed && !runs) {
					const int up = sy + (j < rows ? j : rows - 1), down = sy + (j + 1 < rows ? j + 1 : rows - 1);
					p = TileTexels_mean(Packed_at(&from, sx + k0, up) | force, Packed_at(&from, sx + k1, up) | force,
						Packed_at(&from, sx + k0, down) | force, Packed_at(&from, sx + k1, down) | force);
				} else {
					const uint32_t *up = row[j] + sx, *down = row[j + 1] + sx;
					p = TileTexels_mean(up[k0] | force, up[k1] | force, down[k0] | force, down[k1] | force);
				}
				four[q] = p;
			}
			if (folds > 1) {
				p = TileTexels_mean(four[0], four[1], four[2], four[3]);
			}
			if (dst == NULL) {
				if (p >> 24 != 0) {
					return true;
				}
				continue;
			}
			if (p != lastP) {
				lastP = p, lastV = texel_of(t->form, p, bd->transparent);
			}
			line[((size_t)(x >> 3) << 6) + mortonX[x & 7]] = lastV;
		}
	}
	return dst != NULL;
}

/* box: only the tiles that show something of it; NULL: all */
static bool sparse_fill(const Tex *t, const BitmapData *bd, int r, int c, uint32_t *dst, const int32_t *box)
{
	if (t->half) {
		return half_fill(t, bd, r, c, dst);
	}
	const Page *pg = &t->page[r * t->cols + c];
	int x0 = t->colX[c] - pg->xo, y0 = t->rowY[r] - pg->yo;
	int toX = x0 + page_wide(pg), toY = y0 + page_high(pg);
	bool packed = bd->pixels == NULL;
	size_t tilesWide = (size_t)pg->tw >> 3;
	PackedPixels from = {0};
	uint32_t texel[256];
	if (packed) {
		from = Packed_open(bd->packed, bd->width);
	}
	if (packed && from.ix && !from.patch && t->form == TEXEL_PLAIN && box == NULL) {
		if (dst == NULL && from.first && bd->transparent) {
			return TileSide_indexInk(from.ix, from.pal, from.first, t->w, x0 < 0 ? 0 : x0, y0 < 0 ? 0 : y0,
				toX < t->w ? toX : t->w, toY < t->h ? toY : t->h);
		}
		if (dst && (from.first || x0 < 0 || y0 < 0 || toX > t->w || toY > t->h)) {
			TileJob job = {.dst = dst, .tw = pg->tw, .w = t->w, .h = t->h, .x = x0, .y = y0, .wide = toX - x0,
				.high = toY - y0, .ix = from.ix, .pal = from.pal, .first = from.first, .count = bd->packed[0] & ~PACKED_SQUARES,
				.force = bd->transparent ? 0 : 0xFF000000u};
			TileJob_run(&job, FlashParallel_split);
			return true;
		}
	}
	/* one palette: whole tiles from its indices, the border's pixel by pixel */
	bool indexed = packed && Packed_onePalette(&from);
	for (uint32_t i = 0; indexed && i < bd->packed[0] && i < 256; i++)
		texel[i] = texel_of(t->form, from.pal[i], bd->transparent);
	if (dst == NULL && t->form == TEXEL_PLAIN && bd->transparent && (!packed || indexed)) {
		return TileTexels_ink(bd->pixels, from.ix, texel, t->w, t->h, x0, y0, toX, toY);
	}
	uint32_t lastP = 0, lastV = texel_of(t->form, 0, bd->transparent);
	const int bx = x0 < 0 ? 0 : x0, ex = toX < t->w ? toX : t->w;
	const bool runs = packed && !indexed && bx < ex && ex - bx <= FILL_ROOM;
	for (int ty = y0; ty < toY; ty += 8) {
		int32_t band[4];
		const int32_t *changed = box;
		if (box != NULL && BitmapData_copyBand(bd, pg->partFrom, ty, band)) {
			if (band[2] <= band[0]) {
				continue;
			}
			band[1] = box[1], band[3] = box[3];
			changed = band;
		}
		const uint32_t *base = bd->pixels;
		size_t stride = (size_t)t->w;
		int byY = 0, byX = 0;
		if (runs) {
			byX = bx, stride = FILL_ROOM, base = fillRows;
			byY = ty < 0 ? 0 : ty < t->h ? ty : t->h - 1;
			int low = ty + 8 < t->h ? ty + 8 : t->h;
			low = low > byY ? low : byY + 1;
			if (box == NULL || (box[1] < low && box[3] > byY)) {
				Packed_read(&from, byX, byY, ex - bx, low - byY, fillRows, FILL_ROOM);
			}
		}
		for (int tx = x0; tx < toX; tx += 8) {
			uint32_t *tile = dst == NULL ? NULL : dst + (((size_t)((ty - y0) >> 3) * tilesWide + (size_t)((tx - x0) >> 3)) << 6);
			if (changed != NULL && !TileTexels_shows(changed, tx, ty, t->w, t->h)) {
				continue;
			}
			if (indexed && dst != NULL && tx >= 0 && ty >= 0 && tx + 8 <= toX && ty + 8 <= toY && tx + 8 <= t->w && ty + 8 <= t->h) {
				TileTexels_tile(tile, from.ix + (size_t)ty * (size_t)bd->width + (size_t)tx, (size_t)bd->width, texel);
				continue;
			}
			if ((!packed || runs) && tx >= 0 && ty >= 0 && tx + 8 <= toX && ty + 8 <= toY && tx + 8 <= t->w && ty + 8 <= t->h) {
				/* a tile inside the picture: no place is asked about, and a row with nothing in it is written at once. Pixel by pixel
				   145,000 of them, nearly all clear, took 25 ms (Waterlollies' dots, Azahar, 2026-12-25) */
				const uint32_t *row = &base[(size_t)(ty - byY) * stride + (size_t)(tx - byX)];
				for (int y = 0; y < 8; y++, row += stride) {
					const uint32_t any = row[0] | row[1] | row[2] | row[3] | row[4] | row[5] | row[6] | row[7];
					if (dst == NULL) {
						if (any >> 24 != 0) {
							return true;
						}
						continue;
					}
					uint32_t *to = tile + mortonX[y] * 2;
					if (any == 0) {
						const uint32_t none = texel_of(t->form, 0, bd->transparent);
						to[0] = to[1] = to[4] = to[5] = to[16] = to[17] = to[20] = to[21] = none;
						continue;
					}
					if (any == row[0] && (row[0] & row[1] & row[2] & row[3] & row[4] & row[5] & row[6] & row[7]) == any) { /* one colour */
						if (any != lastP) {
							lastP = any, lastV = texel_of(t->form, any, bd->transparent);
						}
						to[0] = to[1] = to[4] = to[5] = to[16] = to[17] = to[20] = to[21] = lastV;
						continue;
					}
					for (int x = 0; x < 8; x++) {
						if (row[x] != lastP) {
							lastP = row[x], lastV = texel_of(t->form, lastP, bd->transparent);
						}
						to[mortonX[x]] = lastV;
					}
				}
				continue;
			}
			for (int y = ty; y < ty + 8 && y < toY; y++) {
				int fromY = y < 0 ? 0 : y < t->h ? y : t->h - 1;
				for (int x = tx; x < tx + 8 && x < toX; x++) {
					int fromX = x < 0 ? 0 : x < t->w ? x : t->w - 1;
					uint32_t p = packed && !runs ? Packed_at(&from, fromX, fromY) : base[(size_t)(fromY - byY) * stride + (size_t)(fromX - byX)];
					if (dst == NULL) {
						if (p >> 24 != 0) {
							return true;
						}
						continue;
					}
					if (p != lastP) {
						lastP = p, lastV = texel_of(t->form, p, bd->transparent);
					}
					tile[mortonX[y - ty] * 2 + mortonX[x - tx]] = lastV;
				}
			}
		}
	}
	return dst != NULL;
}

/* A spare GPU texture is optional. Never reserve a linear block near
   the threshold where the renderer switches to smaller texture pages. */
static bool prepared_room(void)
{
	return linearSpaceFree() >= __ctru_linear_heap_size / 2 + (1024u << 10);
}

static bool still_pending(const char *name)
{
	BitmapData view;
	for (int j = 0; j < 12; j++) {
		if (Embed_pending(j, &view) && view.embedName == name) {
			return true;
		}
	}
	return false;
}

static void finish_strip(Prepared *p, const BitmapData *view, PackedPixels from)
{
	const int wide = p->wide, high = p->high, w = p->w, h = p->h;
	const int row = p->row;
	uint32_t *out = p->tex.data ? p->tex.data : pageScratch;
	if (!view->pixels && wide < 256) {
		for (int y = row; y < row + 32 && y < high; y += 8) {
			memset(out + y * 256 + wide * 8, 0, (size_t)(256 - wide) * 32);
		}
	}
	p->row = TileTexels_stage(out, 256, view->pixels, from.ix, w, h, from.pal, from.first,
		view->pixels ? 0 : view->packed[0] & ~PACKED_SQUARES, p->x, p->y, wide, high, row, 0);
	if (!p->full && TileTexels_kind(out + row * 256, 32, wide / 8, (p->row - row) / 8) == TILETEXELS_FULL) {
		p->full = true;
	}
	if (p->row == high) {
		if (high < 256) {
			memset(out + high * 256, 0, (size_t)(256 - high) * 1024);
		}
		Gpu3ds_prepared++;
	}
}

/* One 32-line strip in a frame with slack. Only prebuild the most
   common 256-square RGBA layout. All other shapes, colours, scales
   and clip-dependent layouts keep the normal allocation path. */
void Gpu3ds_prefetch(void)
{
	const bool spare = prepared_room();
	for (int i = 0; i < 2; i++) {
		Prepared *p = &pending[i];
		if (p->name && (p->epoch != Embed_epoch || Gpu_frameNo - p->seen > 60 || (p->tex.data && !spare) || !still_pending(p->name))) {
			discard_prepared(p);
		}
	}
	if (__ctru_linear_heap_size > SPARSE_TIGHT_HEAP || (!spare && pageRoom < (256u << 10))) {
		return;
	}
	for (int j = 0; j < 12; j++) {
		BitmapData view;
		if (!Embed_pending(j, &view) || !view.transparent || view.width < 127 || view.height < 127) {
			continue;
		}
		PackedPixels from = {0};
		if (!view.pixels) {
			from = Packed_open(view.packed, view.width);
			if (!from.ix || from.patch) {
				continue;
			}
		}
		const int w = view.width, h = view.height;
		const bool one = w <= 256 && h <= 256;
		int wide = one ? w + 1 : w + 2, high = one ? h + 1 : h + 2;
		wide = wide >= 256 ? 256 : (wide + 7) & ~7;
		high = high >= 256 ? 256 : (high + 7) & ~7;
		Prepared *p = NULL;
		for (int i = 0; i < 2; i++) {
			if (pending[i].name == view.embedName) {
				p = &pending[i];
				break;
			}
			if (!pending[i].name && (spare || i == 0)) {
				p = &pending[i];
			}
		}
		if (!p || (p->name && p->row >= p->high)) {
			continue;
		}
		if (!p->name) {
			/* Stop speculating when recent requests were all wasted.
			   Retry one after the timeline has advanced a full horizon. */
			if (preparedMisses >= 4 && Gpu_frameNo - lastMiss < 60) {
				return;
			}
			if (!view.pixels && !TileTexels_needsRGBA(from.ix, w, h, from.pal, from.first,
					one ? 0 : -1, one ? 0 : -1, wide, high)) {
				continue;
			}
			if (spare && !C3D_TexInit(&p->tex, 256, 256, GPU_RGBA8)) {
				return;
			}
			p->name = view.embedName;
			p->full = !view.pixels; /* the indexed proof above saw colour and alpha */
			p->epoch = Embed_epoch, p->seen = Gpu_frameNo;
			p->w = w, p->h = h, p->x = p->y = one ? 0 : -1;
			p->wide = wide, p->high = high;
		}
		finish_strip(p, &view, from);
		return;
	}
}

static bool take_prepared(const Tex *t, const BitmapData *bd, int r, int c, Page *pg)
{
	if (!bd->embedName || !bd->transparent || bd->gen != bd->embedGen || t->half || t->form != TEXEL_PLAIN ||
		triangleTexture || TileTexels_pushed(bd->gpuGiven, renderFrame) || pg->tw != 256 || pg->th != 256) {
		return false;
	}
	for (int i = 0; i < 2; i++) {
		Prepared *p = &pending[i];
		if (p->epoch == Embed_epoch && p->name == bd->embedName && p->full && p->row > 0 &&
			p->w == t->w && p->h == t->h && p->x == t->colX[c] - pg->xo && p->y == t->rowY[r] - pg->yo &&
			p->wide == page_wide(pg) && p->high == page_high(pg)) {
			if (p->row < p->high) {
				PackedPixels from = {0};
				if (!bd->pixels) {
					if (!bd->packed) {
						return false;
					}
					from = Packed_open(bd->packed, bd->width);
					if (!from.ix || from.patch) {
						return false;
					}
				}
				while (p->row < p->high) {
					finish_strip(p, bd, from);
				}
			}
			if (p->tex.data) {
				pg->tex = p->tex;
			} else {
				if (!C3D_TexInit(&pg->tex, 256, 256, GPU_RGBA8)) {
					return false;
				}
				memcpy(pg->tex.data, pageScratch, 256u << 10);
			}
			memset(p, 0, sizeof *p);
			preparedMisses = 0;
			Gpu3ds_taken++;
			return true;
		}
	}
	return false;
}

/* On a console that gives 64 MB (SPARSE_TIGHT_HEAP) a page of a picture from a file, which will not change, has the smallest texels that
   can hold it (tiletexels.h): of Lume's rooms the shadow and the light round them are one byte a texel instead of four, the walls
   two. 8 MB of textures at once were more than there was: a square of the picture was missing, and every five seconds all of
   them were given back and made again to bring the holes together, 400 ms (Azahar, 2026-12-22). No room for four bytes: two */
uint32_t Gpu3ds_coarse; /* squares made so, since the start */
static bool page_small(const Tex *t, const BitmapData *bd, int r, int c, Page *pg, bool *noWork)
{
	static const GPU_TEXCOLOR formats[] = {GPU_RGBA8, GPU_A8, GPU_LA8, GPU_RGB565, GPU_RGBA4};
	if (take_prepared(t, bd, r, c, pg)) {
		return true;
	}
	/* Decide from the source, then stream to the final allocation.
	   A failed allocation keeps the existing smaller-format retries. */
	if (!t->half && t->form == TEXEL_PLAIN && pg->tw * pg->th >= 4096) {
		const int x0 = t->colX[c] - pg->xo, y0 = t->rowY[r] - pg->yo;
		const int w = page_wide(pg), h = page_high(pg);
		const uint32_t force = bd->transparent ? 0 : 0xff000000u;
		if (bd->pixels != NULL) {
			int full = TileTexels_rawKind(bd->pixels, t->w, t->h, x0, y0, w, h, force);
			int kind = TileTexels_thrifty(full, bd->gpuGiven, renderFrame);
			if (tex_init_as(&pg->tex, pg->tw, pg->th, formats[kind], TileTexels_bytes(kind))) {
				pg->coarse = full != kind;
				TileJob job = {.dst = pg->tex.data, .tw = pg->tw, .th = pg->th, .raw = bd->pixels, .w = t->w, .h = t->h,
					.x = x0, .y = y0, .wide = w, .high = h, .force = force, .kind = kind};
				TileJob_run(&job, FlashParallel_split);
				return true;
			}
		} else if (bd->packed != NULL && (bd->packed[0] & PACKED_SQUARES)) {
			PackedPixels p = Packed_open(bd->packed, bd->width);
			uint32_t count = bd->packed[0] & ~PACKED_SQUARES;
			if (p.ix && p.first && !p.patch && count <= (uint32_t)(w * h / 4) &&
				TileTexels_greyPalette(p.pal, count, force) && TileTexels_hasLight(p.ix, t->w, t->h, p.pal, p.first, x0, y0, w, h, force) &&
				tex_init_as(&pg->tex, pg->tw, pg->th, GPU_LA8, 2)) {
				uint16_t *dst = pg->tex.data;
				if (w < pg->tw) {
					for (int y = 0; y < h; y += 8) {
						memset(dst + y * pg->tw + w * 8, 0, (size_t)(pg->tw - w) * 16);
					}
				}
				if (h < pg->th) {
					memset(dst + h * pg->tw, 0, (size_t)(pg->th - h) * pg->tw * 2);
				}
				TileJob job = {.dst = dst, .tw = pg->tw, .ix = p.ix, .w = t->w, .h = t->h, .pal = p.pal, .first = p.first,
					.count = count, .x = x0, .y = y0, .wide = w, .high = h, .force = force, .grey = true};
				TileJob_run(&job, FlashParallel_split);
				return true;
			}
		}
	}
	/* Pack indexed 16-bit pages directly, including grey and opaque
	   pages that have never been evicted. Keep the usual allocation fallback. */
	if (!t->half && bd->pixels == NULL && bd->packed != NULL && bd->packed[0] <= 256 &&
		pg->tw * pg->th >= 4096) {
		PackedPixels from = Packed_open(bd->packed, bd->width);
		if (Packed_onePalette(&from)) {
			uint32_t palette[256];
			const int n = (int)bd->packed[0], x0 = t->colX[c] - pg->xo, y0 = t->rowY[r] - pg->yo;
			for (int i = 0; i < n; i++) {
				palette[i] = texel_of(t->form, from.pal[i], bd->transparent);
			}
			const int full = TileTexels_indexKind(from.ix, bd->width, bd->height, x0, y0, page_wide(pg), page_high(pg), palette, n);
			const int kind = TileTexels_thrifty(full, bd->gpuGiven, renderFrame);
			if (kind == TILETEXELS_ALPHA && tex_init_as(&pg->tex, pg->tw, pg->th, GPU_A8, 1)) {
				/* (it was expanded to four bytes a texel, looked through and packed again: a hill's dark shape of 481x491, another one in
				   every frame of littleFoot's night) */
				uint8_t alpha[256];
				for (int i = 0; i < n; i++) {
					alpha[i] = (uint8_t)palette[i];
				}
				TileJob job = {.dst = pg->tex.data, .tw = pg->tw, .th = pg->th, .ix = from.ix, .w = bd->width, .h = bd->height,
					.x = x0, .y = y0, .wide = page_wide(pg), .high = page_high(pg), .alpha = alpha};
				TileJob_run(&job, FlashParallel_split);
				return true;
			}
			if ((kind == TILETEXELS_GREY || kind == TILETEXELS_COVERED || kind == TILETEXELS_SHORT) &&
				tex_init_as(&pg->tex, pg->tw, pg->th, formats[kind], 2)) {
				static AS3_PLAIN TileTexelsTable table;
				TileTexels_useTable(&table, palette, n, kind);
				TileJob job = {.dst = pg->tex.data, .tw = pg->tw, .th = pg->th, .ix = from.ix, .w = bd->width, .h = bd->height,
					.x = x0, .y = y0, .wide = page_wide(pg), .high = page_high(pg), .lut = table.lut};
				TileJob_run(&job, FlashParallel_split);
				pg->coarse = kind != full;
				return true;
			}
		}
	}
	/* A full-colour page can go straight into its texture. The ordinary
	   path below still tries the smaller formats if allocation fails. */
	if (!t->half && t->form == TEXEL_PLAIN && bd->transparent && bd->pixels == NULL && bd->packed &&
		!TileTexels_pushed(bd->gpuGiven, renderFrame) && pg->tw * pg->th >= 4096) {
		PackedPixels p = Packed_open(bd->packed, bd->width);
		const int w = page_wide(pg), h = page_high(pg);
		if (p.ix && !p.patch && TileTexels_needsRGBA(p.ix, t->w, t->h, p.pal, p.first,
				t->colX[c] - pg->xo, t->rowY[r] - pg->yo, w, h) && tex_init(&pg->tex, pg->tw, pg->th)) {
			uint32_t *dst = pg->tex.data;
			if (w < pg->tw) {
				for (int y = 0; y < h; y += 8) {
					memset(dst + y * pg->tw + w * 8, 0, (size_t)(pg->tw - w) * 32);
				}
			}
			if (h < pg->th) {
				memset(dst + h * pg->tw, 0, (size_t)(pg->th - h) * pg->tw * 4);
			}
			sparse_fill(t, bd, r, c, pg->tex.data, NULL);
			return true;
		}
	}
	if (pending[0].name && !pending[0].tex.data) {
		discard_prepared(&pending[0]);
	}
	size_t need = (size_t)pg->tw * (size_t)pg->th * 4;
	uint32_t *work = pageScratch, *lent = NULL;
	if (pageRoom < need) {
		free(pageScratch);
		work = malloc(need);
		pageScratch = work;
		pageRoom = work != NULL ? need : 0;
	}
	/* The heap had no hole of 256 KB while linear memory had 3.7 MB: the square was not drawn, every frame, and the log did not say why
	   (Naya's Quest's arrows, Azahar, 64 MB, 2026-12-25). From there for a moment then (nobody's texture goes for it) */
	if (work == NULL) {
		lent = linearAlloc(need);
		work = lent;
	}
	if (work == NULL) {
		*noWork = true;
		return false;
	}
	sparse_fill(t, bd, r, c, work, NULL);
	int wide = page_wide(pg) >> 3, high = page_high(pg) >> 3;
	size_t across = (size_t)pg->tw >> 3;
	int kind = TileTexels_kind(work, across, wide, high);
	const int thrifty = TileTexels_thrifty(kind, bd->gpuGiven, renderFrame);
	pg->coarse = thrifty != kind;
	kind = thrifty;
	if (!tex_init_as(&pg->tex, pg->tw, pg->th, formats[kind], TileTexels_bytes(kind))) {
		/* AND NO ROOM FOR TWO: the square at half its width and height, a quarter of the memory. It is drawn as it was (a place in a texture
		   is a part of its width), a little soft. It was not drawn at all: Alter's street had pale boxes where the grass in front of it
		   should be (Azahar, 64 MB, 2026-12-24). It gets its whole texture again when there is room (coarse_again) */
		if (kind == TILETEXELS_FULL) {
			kind = TILETEXELS_SHORT;
		}
		if (!tex_init_as(&pg->tex, pg->tw, pg->th, formats[kind], TileTexels_bytes(kind))) {
			if (pg->tw < 16 || pg->th < 16 || !tex_init_as(&pg->tex, pg->tw / 2, pg->th / 2, formats[kind], TileTexels_bytes(kind))) {
				linearFree(lent);
				return false;
			}
			TileTexels_halve(work, across, wide, high);
			across /= 2, wide = (wide + 1) / 2, high = (high + 1) / 2;
			pg->coarse = true;
			Gpu3ds_coarse++;
		}
	}
	size_t bytes = (size_t)TileTexels_bytes(kind) * 64;
	/* Only the padding needs clearing. The filled tiles are all overwritten. */
	uint8_t *out = pg->tex.data;
	for (int y = 0; y < high; y++, out += across * bytes) {
		TileTexels_pack(out, work + (size_t)y * across * 64, (size_t)wide, kind);
		if ((size_t)wide < across) {
			memset(out + (size_t)wide * bytes, 0, (across - (size_t)wide) * bytes);
		}
	}
	if ((size_t)high * across * bytes < pg->tex.size) {
		memset(out, 0, pg->tex.size - (size_t)high * across * bytes);
	}
	linearFree(lent);
	return true;
}

static uint32_t sparse_wait(const Page *pg)
{
	return pg->tries < SPARSE_TRIES ? SPARSE_SOON : SPARSE_RETRY;
}

/* a sparse picture: the pages of wantBox get their textures. stale: the pixels changed since the last time */
static void sparse_upload(Tex *t, BitmapData *bd, bool stale, const int32_t *box)
{
	tex_used(t); /* (the room made for its pages is not its own) */
	for (int i = 0; i < t->cols * t->rows && stale; i++) {
		const int c = i % t->cols, r = i / t->cols;
		/* (a page has a pixel of its neighbours around it) */
		if (box == NULL || (box[0] <= t->colX[c + 1] && box[2] >= t->colX[c] && box[1] <= t->rowY[r + 1] && box[3] >= t->rowY[r])) {
			Page *pg = &t->page[i];
			if (box == NULL || t->half || (!pg->ok && !pg->parted)) {
				pg->parted = false;
			} else if (pg->ok) {
				pg->parted = true;
				pg->partFrom = bd->gpuGen;
				memcpy(pg->part, box, sizeof pg->part);
			} else { /* (not seen since the last time: both) */
				pg->part[0] = box[0] < pg->part[0] ? box[0] : pg->part[0], pg->part[1] = box[1] < pg->part[1] ? box[1] : pg->part[1];
				pg->part[2] = box[2] > pg->part[2] ? box[2] : pg->part[2], pg->part[3] = box[3] > pg->part[3] ? box[3] : pg->part[3];
			}
			pg->ok = false;
		}
	}
	for (int r = 0; r < t->rows; r++)
		for (int c = 0; c < t->cols; c++) {
			Page *pg = &t->page[r * t->cols + c];
			if (wantBox != NULL && (wantBox[2] <= t->colX[c] || wantBox[0] >= t->colX[c + 1] || wantBox[3] <= t->rowY[r] || wantBox[1] >= t->rowY[r + 1])) {
				continue;
			}
			pg->seen = renderFrame, pg->turn = ++drawTurn;
			if (pg->ok || (pg->failed != 0 && renderFrame + 1 - pg->failed < sparse_wait(pg))) {
				Gpu3ds_notDrawn += !pg->ok;
				continue;
			}
			if (pg->tex.data != NULL && (pg->tex.fmt != GPU_RGBA8 || pg->tex.width != pg->tw || pg->tex.height != pg->th)) {
				/* made smaller for want of room, and written since: the pixels do not fit into it */
				tex_count(t, -1);
				C3D_TexDelete(&pg->tex);
				memset(&pg->tex, 0, sizeof pg->tex);
				tex_count(t, +1);
			}
			if (bd->pixels == NULL && bd->packed == NULL) { /* (let go, and read again only for a page that has no texture yet) */
				Embed_back(bd);
				if (bd->packed == NULL) {
					BITMAP_PIXELS(bd);
				}
				if (bd->pixels == NULL && bd->packed == NULL) {
					return;
				}
			}
			if (pg->tex.data == NULL) {
				pg->parted = false; /* (nothing is there to be kept) */
				if (bd->transparent && t->form == TEXEL_PLAIN && !sparse_fill(t, bd, r, c, NULL, NULL)) {
					pg->ok = true;
					continue;
				}
				tex_count(t, -1);
				pg->coarse = false;
				/* (one the program made: only while there is no room for all, largest_smaller) */
				bool small = (tight_page(bd) && (t->tight || t->half)) ||
					(__ctru_linear_heap_size <= SPARSE_TIGHT_HEAP && !BitmapData_still(bd) &&
						(TileTexels_pushed(bd->gpuGiven, renderFrame) || (renderFrame - t->wrote >= SINK_STILL && linearSpaceFree() < __ctru_linear_heap_size / 4)));
				bool noWork = false;
				FT_START(ftPage, FT_UPLOAD, bd->serial, (uint32_t)(r * t->cols + c), (uint32_t)(pg->tw * pg->th), 0x100u | (uint32_t)t->half << 4 | (uint32_t)small);
				JOB_ENTER(jobPage);
				bool made = small ? page_small(t, bd, r, c, pg, &noWork) : tex_init(&pg->tex, pg->tw, pg->th);
				if (small) {
					JOB_LEAVE(jobPage, JOB_PAGE, page_wide(pg) * page_high(pg), made ? pg->tex.size : 0, t->half | (bd->pixels == NULL ? 16 : 0), !made);
				}
				FT_STOP(ftPage, made ? FT_OK : FT_FAILED, made ? pg->tex.size : 0);
				if (noWork) {
					small = false;
					made = tex_init(&pg->tex, pg->tw, pg->th); /* (it is filled where it stands) */
				} else if (!made && !small && __ctru_linear_heap_size <= SPARSE_TIGHT_HEAP) {
					small = made = page_small(t, bd, r, c, pg, &noWork); /* (one the program writes in: until it does) */
				}
				Gpu3ds_notDrawn += !made;
				pictureMissed = pictureMissed || !made;
				if (!made) {
					memset(&pg->tex, 0, sizeof pg->tex);
				}
				tex_count(t, +1);
				pg->failed = made ? 0 : renderFrame + 1;
				pg->tries = made ? 0 : pg->tries < SPARSE_TRIES ? pg->tries + 1 : SPARSE_TRIES;
				if (!made) {
#ifdef PORT_JOB_LOG
					JobLog_depth -= !small;
#endif
					continue;
				}
				pg->smooth = false;
				C3D_TexSetFilter(&pg->tex, GPU_NEAREST, GPU_NEAREST);
				C3D_TexSetWrap(&pg->tex, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
				if (small) {
					Gpu3ds_uploadedBytes += pg->tex.size;
					pg->ok = true;
					sink_new(bd, t->form, &pg->tex);
					continue;
				}
				memset(pg->tex.data, 0, pg->tex.size);
				sparse_fill(t, bd, r, c, (uint32_t *)pg->tex.data, NULL);
				JOB_LEAVE(jobPage, JOB_PAGE, page_wide(pg) * page_high(pg), pg->tex.size, t->half | (bd->pixels == NULL ? 16 : 0) | 32, 0);
				Gpu3ds_uploadedBytes += pg->tex.size;
				pg->ok = true;
				sink_new(bd, t->form, &pg->tex);
				continue;
			}
			sparse_fill(t, bd, r, c, (uint32_t *)pg->tex.data, pg->parted ? pg->part : NULL);
			if (pg->parted) {
				const int left = pg->part[0] > t->colX[c] ? pg->part[0] : t->colX[c], right = pg->part[2] < t->colX[c + 1] ? pg->part[2] : t->colX[c + 1];
				const int top = pg->part[1] > t->rowY[r] ? pg->part[1] : t->rowY[r], low = pg->part[3] < t->rowY[r + 1] ? pg->part[3] : t->rowY[r + 1];
				Gpu3ds_uploadedBytes += right > left && low > top ? (uint32_t)((right - left) * (low - top) * 4) : 0;
			} else {
				Gpu3ds_uploadedBytes += pg->tex.size;
			}
			pg->parted = false;
			pg->ok = true;
		}
}

/* A LARGE PICTURE THAT IS SHOWN AT HALF ITS SIZE OR LESS has a texture of half its width and height, a quarter of the memory; at a quarter
   or less one of a quarter (TileTexels_folds). Lume's
   stage is 800x533, 360x240 on the screen, and a room is three or four pictures of the whole stage: 2 MB each. A console that gives
   64 MB has 9 MB for all textures and sounds: parts of the letter, of the puzzles and of the cupboard were not drawn, the room
   behind them was seen (Azahar, 2026-12-22). Where the lens makes it larger the full picture is taken, only the squares that are seen.
   ADAPTATION: a pixel is the mean of four (sixteen), which the screen could not show one by one (before: one or two of them, by chance) */
#define HALF_BYTES (128 * 1024) /* of the whole picture's texture */
static int half_wanted(const GpuCmd *c, float scale)
{
	const BitmapData *bd = c->src;
	if (bd->embedName == NULL || bd->gen != bd->embedGen || c->segN > 0 || bd->stageCanvas || bd->ctPending || __ctru_linear_heap_size > SPARSE_TIGHT_HEAP ||
		(int64_t)pow2(bd->width, 8) * pow2(bd->height, 8) * 4 < HALF_BYTES || bd->width > INT16_MAX || bd->height > INT16_MAX) {
		return 0;
	}
	return TileTexels_folds(c->a, c->b, c->c, c->d, scale);
}

/* folds: how often it is halved at most; one that is there and finer stays (a picture shown at two sizes) */
static Tex *texture_half(BitmapData *bd, int form, int folds)
{
	Tex *t = bd->gpuHalf;
	if (t != NULL && (t->form != form || t->half > folds)) {
		retire_tex(t);
		t = bd->gpuHalf = NULL;
	}
	if (t == NULL) {
		int w = (bd->width + (1 << folds) - 1) >> folds, h = (bd->height + (1 << folds) - 1) >> folds;
		int cols = (w + SPARSE_SIDE - 1) / SPARSE_SIDE, rows = (h + SPARSE_SIDE - 1) / SPARSE_SIDE;
		size_t pages = (size_t)cols * (size_t)rows * sizeof(Page);
		t = calloc(1, sizeof *t + pages + (size_t)(cols + rows + 2) * sizeof(int16_t));
		if (t == NULL) {
			return NULL;
		}
		t->serial = ++texSerials;
		t->page = (Page *)(t + 1);
		t->colX = (int16_t *)((char *)t->page + pages), t->rowY = t->colX + cols + 1;
		t->sparse = true, t->half = (uint8_t)folds;
		t->w = w, t->h = h, t->cols = cols, t->rows = rows, t->form = form;
		for (int c = 0; c <= cols; c++)
			t->colX[c] = (int16_t)(c < cols ? c * SPARSE_SIDE : w);
		for (int r = 0; r <= rows; r++)
			t->rowY[r] = (int16_t)(r < rows ? r * SPARSE_SIDE : h);
		for (int i = 0; i < cols * rows; i++) {
			Page *pg = &t->page[i];
			pg->pw = t->colX[i % cols + 1] - t->colX[i % cols], pg->ph = t->rowY[i / cols + 1] - t->rowY[i / cols];
			/* no border at the picture's own edges, the GPU clamps there: half of 256 pixels is a texture of 128, not of 256 */
			pg->xo = i % cols > 0, pg->yo = i / cols > 0;
			pg->tw = pow2(pg->pw + pg->xo + (i % cols < cols - 1), 8), pg->th = pow2(pg->ph + pg->yo + (i / cols < rows - 1), 8);
		}
		tex_count(t, +1);
		t->owner = bd;
		t->wrote = renderFrame;
		t->next = texList;
		if (texList != NULL) {
			texList->prev = t;
		}
		texList = t;
		bd->gpuHalf = t;
	}
	int was = prof_to(PROF_UPLOAD);
	sparse_upload(t, bd, false, NULL);
	prof_to(was);
	return t;
}

/* A LARGE PICTURE THE PROGRAM MADE, on a console that gave 64 MB: Hack Slash Crawl's sheets of 960x960 (one per kind of figure) want
   3872 KB each in one piece of the 12 MB; the first that found none was not drawn: the player and the enemies were missing, another
   sheet in each run (Azahar, 2026-12-23). It is cut into the squares above at once, as a
   picture of a file (SPARSE_TIGHT_BYTES), also while it is written in: one of them in one piece again left holes in the inventory
   (2026-12-24). Any other when its whole texture finds no room */
static bool squaresOnly;
static bool squares_wanted(const BitmapData *bd, int64_t whole)
{
	return squaresOnly || (whole >= SPARSE_TIGHT_BYTES * 2 &&
		__ctru_linear_heap_size <= SPARSE_TIGHT_HEAP && linearSpaceFree() < (size_t)whole + __ctru_linear_heap_size / 2);
}

/* A large contiguous request can fail with megabytes free in smaller holes.
   Try it once, then let texture_upload_now split it before throwing away
   textures that the same frame will have to upload again. */
static bool texture_page_init(Page *pg, bool narrow)
{
	if (!triangleTexture && !narrow && !squaresOnly && __ctru_linear_heap_size <= SPARSE_TIGHT_HEAP &&
		(size_t)pg->tw * pg->th * 4 >= SPARSE_TIGHT_BYTES &&
		linearSpaceFree() >= (size_t)pg->tw * pg->th * 4) {
		return C3D_TexInit(&pg->tex, (u16)pg->tw, (u16)pg->th, GPU_RGBA8);
	}
	return tex_init(&pg->tex, pg->tw, pg->th);
}

#define EMPTY_MOST (256 * 1024) /* bytes of a texture with nothing in them */
#define PART_LEAST (128 * 128) /* pixels; smaller ones are written whole */
#define UPLOAD_SHARED 16384 /* pixels: fewer are done before the helper is awake */
/* the rows begin..end of a picture's changed box, as 8x8 Morton tiles: memory row 0 = top (t = 1), premultiplied. No two rows write the
   same texel, so the pixel helper takes some of them: one 306x134 picture that a filter made anew in every frame took 9 to 18 ms
   (littleFoot, Azahar, 2026-12-31) */
typedef struct {
	Tex *t;
	const BitmapData *bd;
	const int32_t *box;
	const PackedPixels *from; /* a packed picture: unpacked a row at a time into `line`, by one thread */
	uint32_t *line;
	int form;
	bool part;
} RowsJob;
static void rows_upload(void *ctx, int32_t begin, int32_t end)
{
	const RowsJob *j = ctx;
	Tex *t = j->t;
	const BitmapData *bd = j->bd;
	const int32_t *box = j->box;
	const int form = j->form;
	const bool part = j->part;
	for (int y = box[1] + begin, r = 0; y < box[1] + end; y++) {
		const uint32_t *src = j->line;
		if (j->from != NULL) {
			Packed_read(j->from, box[0] & ~7, y, box[2] - (box[0] & ~7), 1, j->line + (box[0] & ~7), bd->width);
		} else {
			src = &bd->pixels[y * bd->width];
		}
		while (y >= t->rowY[r + 1])
			r++;
		int ly = y - t->rowY[r];
		uint32_t py = (uint32_t)ly & 7;
		uint32_t mortonY = ((py & 1) << 1) | ((py & 2) << 2) | ((py & 4) << 3);
		for (int c = 0; c < t->cols; c++) {
			Page *pg = &t->page[r * t->cols + c];
			uint32_t *dst = (uint32_t *)tex_of(t, r * t->cols + c)->data;
			uint32_t tileRow = ((uint32_t)(ly + pg->yo) >> 3) * (uint32_t)(pg->tw >> 3) + (uint32_t)(pg->xo >> 3);
			const int x0 = t->colX[c], x1 = t->colX[c + 1] < box[2] ? t->colX[c + 1] : box[2];
			int x = x0;
			if (part && box[0] > x0) { /* (whole tiles from the left) */
				const int skip = (box[0] - x0) >> 3;
				x += skip << 3, tileRow += (uint32_t)skip;
			}
			if (x >= x1) {
				continue;
			}
			const uint32_t firstTile = tileRow - ((uint32_t)(x - x0) >> 3);
			if (form == TEXEL_PLAIN) {
				/* the 8 pixels of a tile's row together: their places in it are fixed (mortonX). 240 KB of a tile
				   map drawn anew took 7 ms pixel by pixel (KingdomGen, every 32 px of riding, 2026-12-03) */
				uint32_t *tile = dst + ((size_t)tileRow << 6) + mortonY, force = bd->transparent ? 0 : 0xFF000000u;
				for (; x + 8 <= x1; x += 8, tile += 64) {
					const uint32_t *s = src + x;
					uint32_t p0 = s[0] | force, p1 = s[1] | force, p2 = s[2] | force, p3 = s[3] | force;
					tile[0] = plain_px(p0), tile[1] = plain_px(p1), tile[4] = plain_px(p2), tile[5] = plain_px(p3);
					p0 = s[4] | force, p1 = s[5] | force, p2 = s[6] | force, p3 = s[7] | force;
					tile[16] = plain_px(p0), tile[17] = plain_px(p1), tile[20] = plain_px(p2), tile[21] = plain_px(p3);
				}
				if (x >= x1) {
					continue;
				}
			}
			uint32_t lastP = src[x], lastV = texel_of(form, lastP, bd->transparent);
			for (; x < x1; x++) {
				uint32_t p = src[x];
				if (p != lastP) { /* runs of equal pixels convert once */
					lastP = p, lastV = texel_of(form, p, bd->transparent);
				}
				uint32_t lx = (uint32_t)(x - x0);
				dst[((firstTile + (lx >> 3)) << 6) + mortonY + mortonX[lx & 7]] = lastV;
			}
		}
	}
}

static Tex *texture_upload_now(BitmapData *bd, int form)
{
	Tex *t = bd->gpu;
	if (t != NULL) {
		/* first: making the pixels below may need room, and give_texture takes textures not used for two frames. It gave back
		   this very one, and the upload wrote into its memory: the new pixels' own block (Lume at 64 MB, a crash in the
		   collector, Azahar, 2026-12-22; platform/3ds/linearcheck.c) */
		t->usedFrame = renderFrame;
		if (bd->gpuGen != bd->gen || t->form != form) {
			t->wrote = renderFrame;
			if (tex_held(t, true) > 0) { /* the CPU cannot write into video memory: a new one */
				retire_tex(t);
				t = bd->gpu = NULL;
			}
		}
	}
	if (bd->away && (t == NULL || bd->gpuGen != bd->gen || t->form != form)) {
		Embed_back(bd);
	}
	/* a PACKED bitmap (flash.h; a palette image is loaded so, tools/port.py) is uploaded from its palette:
	   its 32-bit pixels are never made for the texture (they were: Snailiad's sprite sheets got their
	   pixels back on the heap only to be uploaded, 2026-11-23) */
	bool fromPacked = bd->pixels == NULL && bd->packed != NULL;
	if (!fromPacked && (t == NULL || bd->gpuGen != bd->gen || t->form != form)) {
		BITMAP_PIXELS(bd); /* flash.h: made when first used */
	}
	/* only a part of it changed since its texture was made (flash.h BitmapData_changedSince): only that is written */
	int32_t box[4];
	bool part = t != NULL && bd->gpuGen != bd->gen && !t->narrow && !t->half && t->form == form && t->w == bd->width && t->h == bd->height &&
		(int64_t)bd->width * bd->height >= PART_LEAST && BitmapData_changedSince(bd, bd->gpuGen, box) &&
		(t->sparse || (int64_t)(box[2] - box[0]) * (box[3] - box[1]) * 2 <= (int64_t)bd->width * bd->height);
	int narrow = part ? 0 : (t == NULL || bd->gpuGen != bd->gen) ? (fromPacked ? rows_uniform_packed(bd) : rows_uniform(bd)) : t->narrow;
	/* drawn smoothed: one texture, no seams (see PAGE); a small one, always smoothed until now, among others like it */
	if (wantSmooth ? (bd->width > SMOOTH_LARGEST || bd->height > SMOOTH_LARGEST || (t != NULL && !t->edge)) : (t != NULL && t->edge)) {
		bd->gpuWhole = true;
	}
	const bool still = BitmapData_still(bd);
	/* (written since: its pages may hold smaller texels, which nothing writes into) */
	if (t != NULL && ((t->tight && (!still || bd->gpuGen != bd->gen)) || t->w != bd->width || t->h != bd->height || t->narrow != narrow || t->form != form || (t->split && bd->gpuWhole))) {
		retire_tex(t); /* this frame's commands may still read it (and its texel form) */
		t = bd->gpu = NULL;
	}
	part = part && t != NULL;
	if (t == NULL) {
		int16_t cx[MAX_AXIS + 1], ry[MAX_AXIS + 1];
		int cw[MAX_AXIS], rh[MAX_AXIS];
		int cols = axis_pieces(bd->width, false, cx, cw), rows = axis_pieces(bd->height, false, ry, rh);
		bool sparse = cols < 1 || rows < 1 || cols * rows > MAX_PAGES || /* (too large for pages of PAGE: it was not drawn) */
			(!narrow && cols * rows > 1 && (int64_t)sum_of(cw, cols) * sum_of(rh, rows) * 4 >= SPARSE_MIN_BYTES);
		int64_t whole = sparse || narrow || !still ? 0 : (int64_t)sum_of(cw, cols) * bd->height * 4;
		/* (one that was pushed out while it was in use: also a smaller one, its squares can have smaller texels) */
		bool tight = __ctru_linear_heap_size <= SPARSE_TIGHT_HEAP && ((whole >= SPARSE_TIGHT_BYTES &&
			linearSpaceFree() < (size_t)whole + __ctru_linear_heap_size / 2) || (whole >= HALF_BYTES && TileTexels_pushed(bd->gpuGiven, renderFrame)));
		/* (a page of its own for smaller texels: page_small) */
		bool one = !sparse && !narrow && tight_page(bd) && bd->width <= PAGE / 4 && bd->height <= PAGE / 4 && bd->width > 0 && bd->height > 0 &&
			(int64_t)pow2(bd->width, 8) * pow2(bd->height, 8) * 4 >= HALF_BYTES;
		tight = tight || one;
		const int64_t all = sparse ? 0 : (int64_t)sum_of(cw, cols) * sum_of(rh, rows) * 4;
		/* one that may not be cut in two or three (drawn smoothed) and would be empty for a good part. One that is written again and again
		   only where memory is short: the squares take longer to fill */
		bool empty = (wantSmooth || bd->gpuWhole) && (still || __ctru_linear_heap_size <= SPARSE_TIGHT_HEAP) &&
			all - (int64_t)bd->width * bd->height * 4 >= EMPTY_MOST;
		bool squares = !sparse && !narrow && !tight && (empty || squares_wanted(bd, all));
		sparse = sparse || tight || squares;
		if (sparse && (bd->width < 1 || bd->height < 1 || bd->width > INT16_MAX || bd->height > INT16_MAX)) {
			return NULL;
		}
		bool split = false;
		if (!sparse && !narrow && !bd->gpuWhole && !wantSmooth && (int64_t)sum_of(cw, cols) * sum_of(rh, rows) * 4 >= SPLIT_MIN_BYTES) {
			int16_t sx[MAX_AXIS + 1], sy[MAX_AXIS + 1];
			int sw[MAX_AXIS], sh[MAX_AXIS];
			int scols = axis_pieces(bd->width, true, sx, sw), srows = axis_pieces(bd->height, true, sy, sh);
			/* cut when it saves an eighth or more */
			if (scols >= 1 && srows >= 1 && scols * srows <= MAX_PAGES &&
				(int64_t)sum_of(sw, scols) * sum_of(sh, srows) * 8 <= (int64_t)sum_of(cw, cols) * sum_of(rh, rows) * 7) {
				split = true;
				cols = scols, rows = srows;
				memcpy(cx, sx, sizeof cx), memcpy(ry, sy, sizeof ry), memcpy(cw, sw, sizeof cw), memcpy(rh, sh, sizeof rh);
			}
		}
		int foldH = 0;
		if (!narrow && !squares && !bd->gpuWhole && bd->width > PAGE && bd->height <= PAGE / 2) {
			int fx = (bd->width + PAGE - 1) / PAGE, ph = pow2(bd->height, 8), th = pow2(fx * ph, 8);
			if (th <= PAGE && fx <= MAX_AXIS && (int64_t)PAGE * th * 4 <= (int64_t)sum_of(cw, cols) * sum_of(rh, rows) * 5) {
				foldH = th;
				split = true;
				sparse = tight = false;
				cols = fx, rows = 1;
				for (int c = 0; c < fx; c++)
					cx[c] = (int16_t)(c * PAGE), cw[c] = PAGE;
				cx[fx] = (int16_t)bd->width;
				ry[0] = 0, ry[1] = (int16_t)bd->height, rh[0] = ph;
			}
		}
		one = one && sparse;
		int side = SPARSE_SIDE;
		if (sparse) {
			/* (the smallest for one that was pushed out: they fit into holes, where 128 KB in one piece pushed out the next picture again) */
			if (tight || tight_page(bd)) {
				int window = TileSide_window(bd->width, bd->height, wantBox, one, wantSheet);
				if (window) {
					side = window;
				} else if (!TileTexels_pushed(bd->gpuGiven, renderFrame)) {
					side = square_side(bd);
				}
			}
			one = one && side == SPARSE_SIDE;
			side = one ? PAGE / 4 : side;
			cols = (bd->width + side - 1) / side, rows = (bd->height + side - 1) / side;
		}
		size_t pages = (size_t)cols * (size_t)rows * sizeof(Page);
		t = calloc(1, sizeof *t + pages + (size_t)(cols + rows + 2) * sizeof(int16_t));
		if (!t) {
			return NULL;
		}
		t->serial = ++texSerials;
		t->page = (Page *)(t + 1);
		t->colX = (int16_t *)((char *)t->page + pages), t->rowY = t->colX + cols + 1;
		t->sparse = sparse, t->tight = sparse && (tight || tight_page(bd)); /* (page_small: also for the largest) */
		t->folded = foldH > 0;
		t->w = bd->width, t->h = bd->height;
		for (int c = 0; c <= cols; c++)
			t->colX[c] = sparse ? (int16_t)(c < cols ? c * side : bd->width) : cx[c];
		for (int r = 0; r <= rows; r++)
			t->rowY[r] = sparse ? (int16_t)(r < rows ? r * side : bd->height) : ry[r];
		t->split = split;
		if (!sparse && cols * rows == 1 && !narrow && !bd->gpuWhole && (wantSmooth || (cw[0] <= SHARED_LARGEST && rh[0] <= SHARED_LARGEST))) {
			t->page[0].pw = cw[0], t->page[0].ph = rh[0];
			t->split = shared_join(t, wantSmooth); /* (given up when it is drawn smoothed, as a cut one) */
			if (wantSmooth && !t->split) {
				bd->gpuWhole = true;
			}
		}
		for (int i = 0; i < cols * rows && sparse; i++) {
			Page *pg = &t->page[i];
			pg->pw = t->colX[i % cols + 1] - t->colX[i % cols], pg->ph = t->rowY[i / cols + 1] - t->rowY[i / cols];
			pg->xo = pg->yo = one ? 0 : 1; /* (the GPU clamps at the edges of a whole one) */
			pg->tw = pow2(pg->pw + 2 * pg->xo, 8), pg->th = pow2(pg->ph + 2 * pg->yo, 8);
		}
		for (int r = 0; r < rows && t->shared == NULL && !sparse; r++)
			for (int c = 0; c < cols; c++) {
				Page *pg = &t->page[r * cols + c];
				pg->pw = narrow ? NARROW : cw[c];
				pg->ph = rh[r];
				pg->tw = pg->pw, pg->th = foldH > 0 ? foldH : pg->ph, pg->yo = foldH > 0 ? c * pg->ph : 0;
				if (foldH > 0 && c > 0) {
					continue;
				}
				if (!texture_page_init(pg, narrow)) {
					for (int i = 0; i < r * cols + c; i++)
						C3D_TexDelete(&t->page[i].tex);
					free(t);
					if (squaresOnly || narrow || triangleTexture) {
						Gpu3ds_notDrawn += !triangleTexture;
						pictureMissed = pictureMissed || !triangleTexture;
						return NULL;
					}
					squaresOnly = true;
					Tex *cut = texture_upload_now(bd, form);
					squaresOnly = false;
					return cut;
				}
				C3D_TexSetFilter(&pg->tex, GPU_NEAREST, GPU_NEAREST);
				C3D_TexSetWrap(&pg->tex, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
				memset(pg->tex.data, 0, pg->tex.size);
			}
		t->cols = cols, t->rows = rows, t->narrow = narrow;
		tex_count(t, +1);
		t->owner = bd;
		t->wrote = renderFrame;
		t->next = texList;
		if (texList) {
			texList->prev = t;
		}
		texList = t;
		bd->gpu = t;
		bd->gpuGen = bd->gen - 1;
	}
	if (t->form != form) {
		t->form = form; /* the same pixels in another texel form: upload again */
		t->hashed = false;
		bd->gpuGen = bd->gen - 1;
	}
	if (t->sparse) {
		sparse_upload(t, bd, bd->gpuGen != bd->gen, part ? box : NULL);
		bd->gpuGen = bd->gen;
		BitmapData_boxSeen(bd);
		return t;
	}
	if (bd->gpuGen != bd->gen && t->edge) {
		if (fromPacked) {
			t->hashed = false;
		} else if (seen_before(t, bd)) {
			bd->gpuGen = bd->gen;
			return t;
		} else if (!t->hashed && t->unhashed == 0) {
			t->hashed = true, pixel_hash(bd, &t->hashA, &t->hashB);
		}
		copies_leave(t);
		t->changed = renderFrame;
		edge_fill(t, bd, t->shared, t->page[0].xo, t->page[0].yo);
		bd->gpuGen = bd->gen;
		Gpu3ds_uploadedBytes += (uint32_t)(bd->width * bd->height * 4);
		return t;
	}
	bool one = false; /* packed, with one palette */
	PackedPixels from = {0};
	if (bd->gpuGen != bd->gen && fromPacked) {
		from = Packed_open(bd->packed, bd->width);
		one = Packed_onePalette(&from);
	}
	/* The same palette conversion as sparse pages, also for atlased pictures.
	   A local palette used to expand a row to ARGB, then convert every pixel
	   again. Only full uploads here. Leave the atlas padding untouched. */
	const bool local = from.ix && from.first && !from.patch && form == TEXEL_PLAIN && !part;
	if (bd->gpuGen != bd->gen && fromPacked && (one || local || t->narrow)) {
		/* 8x8 Morton tiles from the palette: each colour converted once */
		const uint8_t *ix = from.ix;
		uint32_t texel[256];
		uint32_t colours = one ? bd->packed[0] : 0; /* (by squares: each pixel's colour, below) */
		for (uint32_t i = 0; i < colours && i < 256; i++)
			texel[i] = texel_of(form, from.pal[i], bd->transparent);
		if (t->narrow) { /* one colour a row: one 8 px column (rows_uniform) */
			Page *pg = &t->page[0];
			uint32_t *dst = (uint32_t *)pg->tex.data;
			for (int y = 0; y < bd->height; y++) {
				uint32_t py = (uint32_t)y & 7;
				uint32_t mortonY = ((py & 1) << 1) | ((py & 2) << 2) | ((py & 4) << 3);
				uint32_t v = one ? texel[ix[(size_t)y * (size_t)bd->width]] : texel_of(form, Packed_at(&from, 1, y), bd->transparent);
				uint32_t *tile = dst + (((uint32_t)y >> 3) << 6) + mortonY;
				for (int lx = 0; lx < NARROW; lx++) {
					tile[mortonX[lx]] = v;
				}
				if (t->narrow == 2) {
					tile[mortonX[0]] = texel_of(form, Packed_at(&from, 0, y), bd->transparent);
					tile[mortonX[7]] = texel_of(form, Packed_at(&from, bd->width - 1, y), bd->transparent);
				}
			}
			t->hashed = false;
			bd->gpuGen = bd->gen;
			Gpu3ds_uploadedBytes += (uint32_t)(NARROW * bd->height * 4);
			return t;
		}
		for (int r = 0; r < t->rows; r++) {
			for (int c = 0; c < t->cols; c++) {
				const Page *pg = &t->page[r * t->cols + c];
				size_t wide = (size_t)pg->tw >> 3;
				uint32_t *dst = (uint32_t *)tex_of(t, r * t->cols + c)->data + (((size_t)(pg->yo >> 3) * wide + (size_t)(pg->xo >> 3)) << 6);
				int x = t->colX[c], y = t->rowY[r], w = t->colX[c + 1] - x, h = t->rowY[r + 1] - y;
				if (local) {
					TileJob job = {.dst = dst, .tw = pg->tw, .ix = ix, .w = bd->width, .h = bd->height, .pal = from.pal, .first = from.first,
						.count = bd->packed[0] & ~PACKED_SQUARES, .x = x, .y = y, .wide = w, .high = h, .force = bd->transparent ? 0 : 0xFF000000u};
					TileJob_run(&job, FlashParallel_split);
				} else {
					TileTexels_picture(dst, wide, ix + (size_t)y * bd->width + x, (size_t)bd->width, w, h, texel);
				}
			}
		}
		t->hashed = false; /* the hash is of 32-bit pixels: made again at the next upload from them */
		bd->gpuGen = bd->gen;
		Gpu3ds_uploadedBytes += (uint32_t)(bd->width * bd->height * 4);
		return t;
	}
	if (bd->gpuGen != bd->gen && !fromPacked && !part && seen_before(t, bd)) {
		/* drawn again with the very same pixels (Flixel 2.5: FlxButton.update sets frame and the
		   label's alpha every frame, so calcFrame redraws framePixels and the label's text each frame;
		   SaveDemo: 54 such bitmaps, 232 KB converted and uploaded a frame, 7.6 ms, 30 fps instead of 60) */
		bd->gpuGen = bd->gen;
		return t;
	}
	if (bd->gpuGen != bd->gen && t->narrow) {
		Page *pg = &t->page[0];
		uint32_t *dst = (uint32_t *)pg->tex.data;
		for (int y = 0; y < bd->height; y++) {
			uint32_t py = (uint32_t)y & 7;
			uint32_t mortonY = ((py & 1) << 1) | ((py & 2) << 2) | ((py & 4) << 3);
			uint32_t v = texel_of(form, bd->pixels[y * bd->width], bd->transparent);
			uint32_t *tile = dst + (((uint32_t)y >> 3) << 6) + mortonY; /* pw = 8: one tile per 8 rows */
			for (int lx = 0; lx < NARROW; lx++)
				tile[mortonX[lx]] = v;
		}
		bd->gpuGen = bd->gen;
		Gpu3ds_uploadedBytes += (uint32_t)(NARROW * bd->height * 4);
	} else if (bd->gpuGen != bd->gen) {
		/* 8x8 Morton tiles, memory row 0 = top (t = 1), premultiplied */
		if (!part) {
			box[0] = box[1] = 0, box[2] = bd->width, box[3] = bd->height;
		}
		static uint32_t *line; /* a row of a packed picture; kept */
		static int lineRoom;
		if (fromPacked && lineRoom < bd->width) {
			free(line);
			line = malloc((size_t)bd->width * sizeof *line);
			lineRoom = line != NULL ? bd->width : 0;
			if (line == NULL) {
				return t;
			}
		}
		RowsJob job = {t, bd, box, fromPacked ? &from : NULL, line, form, part};
		if (FlashParallel_split != NULL && !fromPacked && (int64_t)(box[2] - box[0]) * (box[3] - box[1]) >= UPLOAD_SHARED) {
			FlashParallel_split(rows_upload, &job, box[3] - box[1]);
		} else {
			rows_upload(&job, 0, box[3] - box[1]);
		}
		if (part || fromPacked) {
			t->hashed = false; /* the hash is of all 32-bit pixels: made again at the next whole upload from them */
		} else if (!t->hashed && t->unhashed == 0) { /* the first upload: from the next change on, the pixels are compared first */
			t->hashed = true, pixel_hash(bd, &t->hashA, &t->hashB);
		}
		bd->gpuGen = bd->gen;
		Gpu3ds_uploadedBytes += (uint32_t)((box[2] - box[0]) * (box[3] - box[1]) * 4);
	}
	BitmapData_boxSeen(bd);
	return t;
}

static Tex *texture(BitmapData *bd)
{
	return texture_as(bd, TEXEL_PLAIN);
}

/* ---- render targets: the scene (one per eye) and GPU surfaces ------------------------ */
#include "../common/surface_px.h"

typedef struct Target {
	C3D_Tex tex;
	C3D_RenderTarget *target;
	int tw, th;
	int rows; /* the rows of th that have memory (tex_rows) */
	int px;   /* bytes a pixel: 4, or 3 (../common/surface_px.h) */
	bool smooth;
	bool fresh; /* just created: must be cleared before the first use */
	uintptr_t owner; /* surfaces: AS3_HIDE(the bitmap it stands for), 0 = free slot. Hidden: a weak
	                    reference, the memory collector must not keep the bitmap alive for it */
	bool parked;        /* a surface whose texture is in linear memory (tex), without a render target: it can be drawn,
	                       not drawn into (surfaces_prepare) */
	uint32_t usedFrame; /* surfaces: renderFrame it was last drawn, or drawn into */
} Target;

static Target scene[2];
static Target small; /* the scene at 1/stride size while a mosaic is drawn (GPUCMD_MOSAIC) */
static Target lower; /* the lower screen's picture (320x240), kept between frames */
#define MAX_SURFACES 32 /* (16 before parking: video memory ran out first anyway) */
static Target surfaces[MAX_SURFACES];

/* Gpu_surfaceRoom: two free slots at least (one stays for a bitmap that must become a surface: a GPU
   surface copied into it), and a block of video memory for its texture (target_make: VRAM only; the
   two 3 MB banks are separate, so the free total says little: Split Screen had 1373 KB free and no
   1 MB block). The block is taken and given back at once. */
static uint32_t vramWanted; /* bytes of a surface that found no video memory: surfaces_prepare makes room */
static uint32_t vramWantedExtent; /* ... and of its whole texture (vram_alloc) */
static int vramWantedW, vramWantedH;
static vramAllocPos vramOnly = VRAM_ALLOC_ANY; /* targets_shift: the next target goes into this bank or nowhere */

/* THE EMPTY ROWS OF A RENDER TARGET HAVE NO MEMORY. A texture's sides are powers of two, so a 400x300 canvas took 512x512,
   1 MB, and half of the video memory held nothing (Split Screen 4.0 MB for 2.4 of pictures, 2026-12-03). The rows of
   tiles lie one after the other, the first is the top of the picture: the memory ends after the rows the picture has,
   and one more, which a smoothed draw reads at its edge (0 since the target was cleared). The frame buffer is `rows`
   high, so nothing is drawn past them. PORT_CFLAGS=-DPORT_WHOLE_TARGETS: all rows, to compare on a console */
static int rows_of(int h)
{
#ifdef PORT_WHOLE_TARGETS
	return pow2(h, 64);
#else
	int rows = (h + 1 + 7) & ~7, th = pow2(h, 64);
	return rows < th ? rows : th;
#endif
}
static int target_px(int w, int h, bool opaque)
{
	return SurfacePx_bytes(opaque, pow2(w, 64), rows_of(h));
}
static uint32_t target_bytes(int w, int h, bool opaque)
{
	return (uint32_t)pow2(w, 64) * (uint32_t)rows_of(h) * (uint32_t)target_px(w, h, opaque);
}
/* ... of its whole texture (vram_alloc) */
static uint32_t target_extent(int w, int h, bool opaque)
{
	return (uint32_t)pow2(w, 64) * (uint32_t)pow2(h, 64) * (uint32_t)target_px(w, h, opaque);
}

/* a tw x th texture with memory for its first `rows` rows: in video memory, or in the linear heap (a parked surface) */
/* Video memory is two banks of 3 MB, and a block cannot span both. vramAlloc takes the emptier bank, so the screens and
   the pictures of the screens ended up half here, half there: FlxTeroids with 3D and a lower screen of its own had 3.6 MB
   free and no room for its 640x480 canvas (1.9 MB): the canvas went to the CPU, 60 -> 40 fps (Azahar, 2026-12-03).
   A smaller block goes where a large canvas still fits afterwards; when no bank can keep that, into the bank that has
   no such room anyway. */
#define VRAM_LARGE (1024 * 480 * 4)
static bool vram_fits(size_t bytes, vramAllocPos bank)
{
	void *p = vramAllocAt(bytes, bank);
	if (p != NULL) {
		vramFree(p);
	}
	return p != NULL;
}
static vramAllocPos vram_bank(size_t bytes)
{
	/* Leave bank A for late, short targets. Only bank B ends at the VRAM boundary. */
	static const vramAllocPos banks[2] = {VRAM_ALLOC_B, VRAM_ALLOC_A};
	int any = -1;
	for (int i = 0; i < 2; i++) {
		bool before = vram_fits(VRAM_LARGE, banks[i]);
		void *p = vramAllocAt(bytes, banks[i]);
		if (p == NULL) {
			continue;
		}
		bool after = vram_fits(VRAM_LARGE, banks[i]);
		vramFree(p);
		if (before == after) {
			return banks[i];
		}
		if (any < 0) {
			any = i;
		}
	}
	return any >= 0 ? banks[any] : VRAM_ALLOC_ANY;
}
/* The rasterizer maps the entire power-of-two texture even when only the top rows
   can be sampled. A short allocation at the end of bank B covered the pixels but
   its declared texture crossed the end of VRAM (stereo, Azahar: 0x18600000). */
static void *vram_alloc(size_t bytes, size_t extent)
{
	void *p = vramOnly != VRAM_ALLOC_ANY ? vramAllocAt(bytes, vramOnly) : bytes >= VRAM_LARGE ? vramAlloc(bytes) : vramAllocAt(bytes, vram_bank(bytes));
	if (p && (uintptr_t)p + extent > OS_VRAM_VADDR + OS_VRAM_SIZE) {
		vramFree(p);
		p = vramOnly != VRAM_ALLOC_ANY ? NULL : vramAllocAt(bytes, VRAM_ALLOC_A);
		if (p && (uintptr_t)p + extent > OS_VRAM_VADDR + OS_VRAM_SIZE) {
			vramFree(p);
			return NULL;
		}
	}
	return p;
}
/* THE SCREENS LIE AT THE END OF BANK B. They stay for good and nobody draws them as a texture; a large canvas in that bank must begin
   at its very start, or its declared texture ends outside video memory (vram_alloc). With the screens there, only one canvas of
   more than 512 rows found room, with 2.3 MB free (Waterlollies, 2026-12-25). All before the place is taken meanwhile: vramFree
   both holds (or NULL) after the block was made */
void Gpu3ds_vramAtEnd(size_t bytes, void *hold[2])
{
	size_t any, a, b;
	Gpu3ds_vramLargest(&any, &a, &b);
	const size_t need = bytes + LARGEST_GRAIN;
	hold[0] = a >= 128 ? vramAllocAt(a & ~(size_t)127, VRAM_ALLOC_A) : NULL;
	hold[1] = b > need + 128 ? vramAllocAt((b - need) & ~(size_t)127, VRAM_ALLOC_B) : NULL;
}

/* for a block that citro3d allocates itself (a screen): the other bank is taken meanwhile. vramFree the result (or NULL) */
void *Gpu3ds_vramSteer(size_t bytes)
{
	vramAllocPos bank = vram_bank(bytes), other = bank == VRAM_ALLOC_A ? VRAM_ALLOC_B : VRAM_ALLOC_A;
	void *hold = NULL;
	if (bank != VRAM_ALLOC_ANY) {
		for (size_t n = 3 * 1024 * 1024; n >= 64 * 1024 && hold == NULL; n -= 64 * 1024)
			hold = vramAllocAt(n, other);
	}
	return hold;
}

static VramPromises promises; /* what surface_room said yes to since the last drawn frame (platform/common/vrampromise.h) */

static bool tex_rows(C3D_Tex *tex, int tw, int th, int rows, int px, bool vram)
{
	const GPU_TEXCOLOR format = px == 3 ? GPU_RGB8 : GPU_RGBA8;
	if (vram) {
		(void)VramPromises_give(&promises, (uint32_t)tw * (uint32_t)rows * (uint32_t)px, vramFree);
	}
	if (!(vram ? C3D_TexInitVRAM(tex, (u16)tw, 8, format) : C3D_TexInit(tex, (u16)tw, 8, format))) {
		return false;
	}
	size_t bytes = (size_t)tw * (size_t)rows * (size_t)px;
	if (vram) {
		vramFree(tex->data);
	} else {
		linearFree(tex->data);
	}
	/* Parking an idle surface is optional. A fragmented heap may have
	   no suitable hole even after evicting every live texture. */
	tex->data = vram ? vram_alloc(bytes, (size_t)tw * th * px) : linearAlloc(bytes);
	if (tex->data == NULL) {
		return false;
	}
	tex->height = (u16)th;
	tex->size = bytes;
	return true;
}

static void vram_wanted(int w, int h, bool opaque)
{
	uint32_t bytes = target_bytes(w, h, opaque);
	if (bytes > vramWanted) {
		vramWanted = bytes;
		vramWantedExtent = target_extent(w, h, opaque);
		vramWantedW = w, vramWantedH = h;
	}
}
uint32_t Gpu3ds_refusedSlots, Gpu3ds_refusedVram;
int Gpu3ds_openSlots(void)
{
	int open = 0;
	for (int i = 0; i < MAX_SURFACES; i++)
		open += surfaces[i].owner == 0;
	return open;
}
static bool sink_free(uint32_t idle);
static bool surface_room(int w, int h, bool opaque)
{
	if (Gpu3ds_openSlots() - promises.count < 2) {
		Gpu3ds_refusedSlots++;
		Gpu_wantCollect = true; /* dead bitmaps may hold slots */
		return false;
	}
	if (w <= 0 || h <= 0 || w > 1024 || h > 1024) {
		return true; /* surface_of says why */
	}
	/* a size refused a moment ago is only looked at: the textures that went out for it in vain came back in every frame */
	static uint32_t refused, refusedFrame;
	bool again = refused == target_bytes(w, h, opaque) && renderFrame - refusedFrame < 60;
	void *probe;
	while ((probe = vram_alloc(target_bytes(w, h, opaque), target_extent(w, h, opaque))) == NULL && !again && sink_free(2))
		;
	if (probe == NULL) {
		if (!again) {
			refused = target_bytes(w, h, opaque), refusedFrame = renderFrame;
		}
		Gpu3ds_refusedVram++;
		Gpu_wantCollect = true; /* dead bitmaps may hold video memory */
		vram_wanted(w, h, opaque);
		return false;
	}
	if (!VramPromises_keep(&promises, probe, target_bytes(w, h, opaque))) {
		vramFree(probe);
	}
	return true;
}
static int currentBlend = -1;
/* "multiply" into a surface with transparent places takes two draws: s * d + d * (1 - sa) with the alpha as it was, then
   s * (1 - da) on top, and the alpha. In one draw (GPUBLEND_MULTIPLY, right on the opaque stage) a picture on an empty place
   was black: the grandfather's face in Lume, in a mask's surface (Azahar, 2026-12-22). ADAPTATION: overlay, hardlight, darken,
   subtract and difference are still what they are on an opaque place */
enum { BLEND_MULTIPLY_FIRST = 100, BLEND_MULTIPLY_REST, BLEND_SCALE /* what is there times the colour drawn, alpha too */, BLEND_HARD_DARK, BLEND_HARD_LIGHT, BLEND_PUT /* the colour drawn, the alpha of before */ };
/* "hardlight" is "multiply" with 2s where the source is dark and "screen" with 2s - 1 where it is light, channel by channel: two
   draws, each of which leaves the channels of the other alone (the texel is a - 2sa, or 2sa - a, not below 0: quad()):
     dark:  d * (1 - (a - 2sa))     light:  (2sa - a) + d * (1 - (2sa - a))
   In one draw (2 * s * d) all that is light was missing: the white light over Anodyne's GO, the orange haze of its REDSEA
   (Azahar against the PC, all 1253 rooms, 2026-12-25) */

/* the last quad that went through C2D_DrawImage, for quad_again: what is in citro2d's buffers since is like it */
static struct { bool on, plain; const C3D_Tex *tex; float tint[4], place[7]; u32 firstAt, vtx, idx; } run;

static void blend(int mode)
{
	if (mode == currentBlend) {
		return;
	}
	run.on = false;
	C2D_Flush();
	/* alpha is source-over for every mode without a word on it */
	if (mode == GPUBLEND_MULTIPLY) {
		C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_DST_COLOR, GPU_ONE_MINUS_SRC_ALPHA, GPU_ONE, GPU_ONE_MINUS_SRC_ALPHA);
	} else if (mode == BLEND_MULTIPLY_FIRST) {
		C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_DST_COLOR, GPU_ONE_MINUS_SRC_ALPHA, GPU_ZERO, GPU_ONE);
	} else if (mode == BLEND_MULTIPLY_REST) {
		C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE_MINUS_DST_ALPHA, GPU_ONE, GPU_ONE, GPU_ONE_MINUS_SRC_ALPHA);
	} else if (mode == BLEND_PUT) {
		C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ZERO, GPU_ZERO, GPU_ONE);
	} else if (mode == BLEND_HARD_DARK) {
		C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ZERO, GPU_ONE_MINUS_SRC_COLOR, GPU_ZERO, GPU_ONE);
	} else if (mode == BLEND_HARD_LIGHT) {
		C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ONE_MINUS_SRC_COLOR, GPU_ONE, GPU_ONE_MINUS_SRC_ALPHA);
	} else if (mode == BLEND_SCALE) {
		C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ZERO, GPU_SRC_COLOR, GPU_ZERO, GPU_SRC_ALPHA);
	} else if (mode == GPUBLEND_SCREEN) {
		C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE_MINUS_DST_COLOR, GPU_ONE, GPU_ONE, GPU_ONE_MINUS_SRC_ALPHA);
	} else if (mode == GPUBLEND_ADD) { /* (the alphas are added too, as in Flash: T_FilterBlend) */
		C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ONE, GPU_ONE, GPU_ONE);
	} else if (mode == GPUBLEND_OVERLAY || mode == GPUBLEND_HARDLIGHT) { /* 2 * source * destination (see flash/gpu.h) */
		C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_DST_COLOR, GPU_SRC_COLOR, GPU_ONE, GPU_ONE_MINUS_SRC_ALPHA);
	} else if (mode == GPUBLEND_LIGHTEN) { /* max(s * a, d): a transparent texel is 0 */
		C3D_AlphaBlend(GPU_BLEND_MAX, GPU_BLEND_ADD, GPU_ONE, GPU_ONE, GPU_ONE, GPU_ONE_MINUS_SRC_ALPHA);
	} else if (mode == GPUBLEND_DARKEN) { /* min(texel, d), texel s * a + (1 - a) (TEXEL_WHITE_UNDER) */
		C3D_AlphaBlend(GPU_BLEND_MIN, GPU_BLEND_ADD, GPU_ONE, GPU_ONE, GPU_ONE, GPU_ONE_MINUS_SRC_ALPHA);
	} else if (mode == GPUBLEND_SUBTRACT || mode == GPUBLEND_DIFFERENCE) { /* d - s * a (DIFFERENCE: see flash/gpu.h) */
		C3D_AlphaBlend(GPU_BLEND_REVERSE_SUBTRACT, GPU_BLEND_ADD, GPU_ONE, GPU_ONE, GPU_ONE, mode == GPUBLEND_SUBTRACT ? GPU_ONE : GPU_ONE_MINUS_SRC_ALPHA);
	} else if (mode == GPUBLEND_INVERT) { /* a * (1 - d) + (1 - a) * d, texel (a, a, a, a) */
		C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE_MINUS_DST_COLOR, GPU_ONE_MINUS_SRC_ALPHA, GPU_ONE, GPU_ONE_MINUS_SRC_ALPHA);
	} else if (mode == GPUBLEND_ALPHA) { /* the picture's alpha (and premultiplied colour) times the source's */
		C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ZERO, GPU_SRC_ALPHA, GPU_ZERO, GPU_SRC_ALPHA);
	} else if (mode == GPUBLEND_ERASE) { /* ... times (1 - the source's) */
		C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ZERO, GPU_ONE_MINUS_SRC_ALPHA, GPU_ZERO, GPU_ONE_MINUS_SRC_ALPHA);
	} else if (mode == GPUBLEND_REPLACE) { /* replace (fillRect into a surface, copyPixels without mergeAlpha) */
		C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ZERO, GPU_ONE, GPU_ZERO);
	} else if (mode == GPUBLEND_PLUS) { /* GPU filter accumulation: every channel added (alpha too) */
		C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ONE, GPU_ONE, GPU_ONE);
	} else {
		C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ONE_MINUS_SRC_ALPHA, GPU_ONE, GPU_ONE_MINUS_SRC_ALPHA);
	}
	currentBlend = mode;
}

static void target_free(Target *t)
{
	if (t->target != NULL) {
		C3D_RenderTargetDelete(t->target);
		C3D_TexDelete(&t->tex);
	} else if (t->parked) {
		C3D_TexDelete(&t->tex);
	}
	memset(t, 0, sizeof *t);
}

/* surfaces given back by a bitmap's finalizer: the collector may run it while a frame is drawn or its
   commands still read the surface, and the render target was deleted under them (code scan KS-11). Freed
   two game frames later. */
#define RETIRED_TARGETS 16
static Target retiredT[RETIRED_TARGETS];
static uint32_t retiredTFrame[RETIRED_TARGETS];

static void retire_target(Target *t)
{
	if (t->target != NULL || t->parked) {
		for (int i = 0; i < RETIRED_TARGETS; i++)
			if (retiredT[i].target == NULL && !retiredT[i].parked) {
				retiredT[i] = *t;
				retiredTFrame[i] = renderFrame;
				memset(t, 0, sizeof *t);
				return;
			}
	}
	target_free(t); /* no place left (or nothing to keep): at once, as before */
}

void Gpu3ds_surfaceReport(char *out, size_t size)
{
	size_t n = 0;
	out[0] = 0;
	for (int i = 0; i < 4 + MAX_SURFACES + RETIRED_TARGETS && n + 48 < size; i++) {
		const Target *t = i == 0 ? &scene[0] : i == 1 ? &scene[1] : i == 2 ? &lower : i == 3 ? &small : i < 4 + MAX_SURFACES ? &surfaces[i - 4] : &retiredT[i - 4 - MAX_SURFACES];
		if (t->target != NULL) {
			n += (size_t)snprintf(out + n, size - n, " %s%luK %dx%d", i < 2 ? "scene " : i == 2 ? "lower " : i == 3 ? "small " : i < 4 + MAX_SURFACES ? "" : "retired ",
				(unsigned long)(t->tex.size / 1024), t->tw, t->rows);
			if (i >= 4 && i < 4 + MAX_SURFACES) {
				n += (size_t)snprintf(out + n, size - n, " -%lu", (unsigned long)(renderFrame - t->usedFrame));
			}
		}
	}
}

static void free_retired_targets(void)
{
	for (int i = 0; i < RETIRED_TARGETS; i++)
		if ((retiredT[i].target != NULL || retiredT[i].parked) && renderFrame - retiredTFrame[i] >= 2) {
			target_free(&retiredT[i]);
		}
}

/* the texture and render target of a new size into n (t's other fields kept); false: nothing made */
static bool target_new(Target *n, int tw, int th, int rows, int px)
{
	/* video memory (VRAM, 6 MB in two banks of 3 MB; one texture cannot span both) only: citro3d's
	   C3D_RenderTargetCreateFromTex returns NULL for a texture outside VRAM (it checks the address
	   first: libcitro3d.a, 2026-11-25). The linear-heap fallback that was here could never make a
	   render target: it took a block of the linear heap for nothing and said "went to linear memory"
	   (Split Screen's 320x312 surface, Kingdom's 320x192, audit PF-06). */
	/* (a surface that must exist goes before the room promised to others) */
	if (!tex_rows(&n->tex, tw, th, rows, px, true) && (VramPromises_drop(&promises, vramFree) == 0 || !tex_rows(&n->tex, tw, th, rows, px, true))) {
		return false;
	}
	C3D_TexSetFilter(&n->tex, GPU_NEAREST, GPU_NEAREST);
	C3D_TexSetWrap(&n->tex, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
	n->target = C3D_RenderTargetCreateFromTex(&n->tex, GPU_TEXFACE_2D, 0, -1);
	if (n->target == NULL) {
		C3D_TexDelete(&n->tex);
		return false;
	}
	n->target->frameBuf.height = (u16)rows;
	n->tw = tw, n->th = th, n->rows = rows, n->px = px;
	n->smooth = false;
	n->fresh = true;
	return true;
}

static bool target_make(Target *t, int w, int h, bool opaque)
{
	int tw = pow2(w, 64), th = pow2(h, 64), rows = rows_of(h), px = target_px(w, h, opaque);
	if (t->target != NULL && t->tw == tw && t->th == th && t->rows >= rows && t->px == px) {
		return true;
	}
	/* the size is checked before anything is freed, and the old target is freed only once the new one
	   exists: a size that cannot be made left the scene without any target, both screens black
	   (code scan KS-08). Only when video memory is short is the old one freed first, to make room. */
	if (tw > 1024 || th > 1024) {
		return false;
	}
	Target n = *t;
	n.target = NULL;
	if (!target_new(&n, tw, th, rows, px)) {
		if (t->target == NULL) {
			Gpu_wantCollect = true; /* dead bitmaps may hold video memory */
			return false;
		}
		uintptr_t owner = t->owner;
		target_free(t);
		t->owner = owner;
		n = *t;
		if (!target_new(&n, tw, th, rows, px)) {
			Gpu_wantCollect = true;
			return false;
		}
	} else {
		target_free(t);
	}
	*t = n;
	return true;
}

int Gpu3ds_frameRestarts; /* how often the GPU frame was ended and begun again in the middle (diagnosis) */
int Gpu3ds_targetSwitches; /* render target switches (begin), for runtime.log */
u64 Gpu3ds_restartWaitTicks; /* time in restart_queue: the CPU waiting for the GPU's work so far (runtime.log) */

/* citro2d's vertex and index buffers: the start of them in its context (prebuilt library, no header). Used only when
   buffers_known() found the sizes given to C2D_Init in their places; else every quad goes through C2D_DrawImage. */
#ifndef C2D_BUFFERS_AT /* (tools/tests/gpu_pictures/player.h: another place where a pointer has 64 bits) */
#define C2D_BUFFERS_AT 0x500
#endif
typedef struct C2dBuffers {
	u8 before[C2D_BUFFERS_AT];
	float *vtx; /* 8 floats a vertex: x y z, u v, 0 tintBlend, colour; 4 vertices a quad: left top, right top, left bottom, right bottom */
	u16 *idx;
	size_t vtxSize, vtxPos, idxSize, idxPos;
} C2dBuffers;
extern C2dBuffers __C2Di_Context;
static bool buffers_known(void)
{
	return __C2Di_Context.vtxSize == GPU3DS_MAX_OBJECTS * 4 && __C2Di_Context.idxSize == GPU3DS_MAX_OBJECTS * 6 &&
		__C2Di_Context.vtxPos <= __C2Di_Context.vtxSize && __C2Di_Context.idxPos <= __C2Di_Context.idxSize;
}

/* START DRAWING INTO A TARGET. The whole frame is one command list: C2D_SceneBegin puts the change of the frame
   buffer into it, with the write-back of what was drawn so far (citro3d C3Di_UpdateContext: FRAMEBUFFER_FLUSH), so a
   picture just drawn can be read by the next draw. Until 2026-12-03 each switch ended the list (C3D_FrameSplit):
   one GX command each, started one by one through the GSP service (9 % of KingdomGen's time), and citro3d's queue
   holds 32 of them (one more stops the program), so a frame that switched more often had to be ended in the middle,
   the CPU waiting for the GPU: 3.6 ms a frame in KingdomGen with 3D.
   A frame is still ended in the middle when citro2d's vertex buffer (a quad that does not fit is not drawn) or the
   command buffer (a full one stops the program) is nearly full: nothing linked to a screen has been drawn yet
   (inRender), so that C3D_FrameEnd shows nothing. Its flag 0: the linear heap is written back, the GPU reads the
   vertices and the textures of this frame.
   PORT_CFLAGS=-DPORT_SPLIT_TARGETS: the old way, to compare on a console. */
static bool inRender;
static int splits;
#define SPLIT_BUDGET 24
#define SPLIT_LEFT 20
static const C3D_Tex *boundTex; /* the texture of the last quad of this frame */
static void restart_queue(void)
{
	int was = prof_to(PROF_RESTART);
	u64 t = svcGetSystemTick();
	run.on = false;
	C3D_FrameEnd(0);
	C3D_FrameBegin(0);
	effectKnown = false;
	Gpu3ds_restartWaitTicks += svcGetSystemTick() - t;
	prof_to(was);
	splits = 0;
	Gpu3ds_frameRestarts++;
}

static bool frame_nearly_full(void)
{
	return gpuCmdBufOffset > gpuCmdBufSize / 4 * 3 ||
		(buffers_known() && __C2Di_Context.vtxPos > __C2Di_Context.vtxSize / 4 * 3);
}

static bool surfaceClip; /* the scissor of the surface being drawn into is on (surface_cmd) */
static C3D_RenderTarget *drawingInto;
static struct { bool on; u32 left, top, right, bottom; float x0, y0, x1, y1; } clipNow; /* the scissor, to set it again (room); x0..: from
                                                                                          the picture's top left */
static void clip_off(void)
{
	clipNow.on = false;
	C3D_SetScissor(GPU_SCISSOR_DISABLE, 0, 0, 0, 0);
}

#ifdef PORT_GPU_COST /* PORT_CFLAGS=-DPORT_GPU_COST: runtime.log says what each frame would cost the console's GPU [estimated], and the program waits for it as long:
	an emulator's GPU is done at once, so a film that is too much for the console's never stood still there */
#include "../common/gpu_cost.h"
static GpuCost gpuCost;
static uint32_t costFrame; /* the frame that is drawn */
static const C3D_Tex *costTex; /* what texture unit 0 has: citro2d binds the next one only after it has drawn */
void __real_C3D_TexBind(int unit, C3D_Tex *tex);
void __wrap_C3D_TexBind(int unit, C3D_Tex *tex);
void __wrap_C3D_TexBind(int unit, C3D_Tex *tex)
{
	costTex = unit == 0 ? tex : costTex;
	__real_C3D_TexBind(unit, tex);
}
void __real_C3D_DrawElements(GPU_Primitive_t primitive, int count, int type, const void *indices);
void __wrap_C3D_DrawElements(GPU_Primitive_t primitive, int count, int type, const void *indices);
void __wrap_C3D_DrawElements(GPU_Primitive_t primitive, int count, int type, const void *indices)
{
	const u16 *idx = indices;
	if (buffers_known() && type == C3D_UNSIGNED_SHORT && idx >= __C2Di_Context.idx && idx + count <= __C2Di_Context.idx + __C2Di_Context.idxSize) {
		static const u8 bits[] = {32, 24, 16, 16, 16, 16, 16, 8, 8, 8, 4, 4, 4, 8};
		const int texel = costTex != NULL && (unsigned)costTex->fmt < sizeof bits ? bits[costTex->fmt] : 32;
		const float tw = costTex != NULL ? costTex->width : 0, th = costTex != NULL ? costTex->height : 0;
		const int vram = costTex != NULL && (uintptr_t)costTex->data >= OS_VRAM_VADDR && (uintptr_t)costTex->data < OS_VRAM_VADDR + OS_VRAM_SIZE;
		float right = 1024, low = 1024;
		if (drawingInto != NULL) { /* (its frame buffer is turned for a screen) */
			right = drawingInto->linked ? drawingInto->frameBuf.height : drawingInto->frameBuf.width;
			low = drawingInto->linked ? drawingInto->frameBuf.width : drawingInto->frameBuf.height;
		}
		const float x0 = clipNow.on ? clipNow.x0 : 0, y0 = clipNow.on ? clipNow.y0 : 0;
		const float x1 = clipNow.on ? fminf(clipNow.x1, right) : right, y1 = clipNow.on ? fminf(clipNow.y1, low) : low;
		gpuCost.draws++, costFrame = Gpu_frameNo;
		for (int q = 0; q + 6 <= count; q += 6) { /* (0 2 1, 1 2 3 or alike: the four corners are the smallest four numbers) */
			u16 first = idx[q];
			for (int k = 1; k < 6; k++) {
				first = idx[q + k] < first ? idx[q + k] : first;
			}
			float x[4], y[4], u[4], v[4];
			for (int k = 0; k < 4; k++) {
				const float *p = __C2Di_Context.vtx + (size_t)(first + k) * 8;
				x[k] = p[0], y[k] = p[1], u[k] = p[3] * tw, v[k] = p[4] * th;
			}
			GpuCost_quad(&gpuCost, x, y, u, v, x0, y0, x1, y1, texel, vram);
		}
	}
	__real_C3D_DrawElements(primitive, count, type, indices);
}
static double costBusyUntil; /* ms: the console's GPU would be at the frames handed to it until then */
static float costHanded;     /* of the frame that is counted now: what was handed over already (a frame can be ended in its middle) */
double Gpu3ds_costLeft(void)
{
	return costBusyUntil - (double)svcGetSystemTick() / CPU_TICKS_PER_MSEC;
}
void __real_C3D_FrameEnd(u8 flags);
void __wrap_C3D_FrameEnd(u8 flags);
void __wrap_C3D_FrameEnd(u8 flags)
{
	const float all = GpuCost_ms(&gpuCost);
	const double left = Gpu3ds_costLeft();
	costBusyUntil += (left < 0 ? -left : 0) + (all - costHanded) + 1; /* (1 ms: the pictures' way to the screens, two or three jobs) */
	costHanded = all;
	__real_C3D_FrameEnd(flags);
}
bool __real_C3D_FrameBegin(u8 flags);
bool __wrap_C3D_FrameBegin(u8 flags);
bool __wrap_C3D_FrameBegin(u8 flags) /* (waits for the GPU's last frame) */
{
	for (double left; (left = Gpu3ds_costLeft()) > 0;) {
		svcSleepThread((s64)(left * 1e6) + 1000);
	}
	return __real_C3D_FrameBegin(flags);
}
/* the frame that was drawn last, in tenths of a ms, sixty a line; then a new one begins */
static void cost_frame(void)
{
	static char line[60 * 6 + 60];
	static int n, at;
	static GpuCost sum;
	if (gpuCost.draws == 0) {
		return;
	}
	if (n == 0) {
		at = snprintf(line, sizeof line, "   gpu cost [estimated, 0.1 ms] to frame %lu:", (unsigned long)Gpu_frameNo + 59);
	}
	at += snprintf(line + at, sizeof line - (size_t)at, " %d", (int)(GpuCost_ms(&gpuCost) * 10 + 0.5f));
	if (GpuCost_ms(&gpuCost) > 30) {
		char heavy[120];
		snprintf(heavy, sizeof heavy, "   gpu cost of frame %lu: %.0f ms [estimated], %.0f K pixels, %lu draws", (unsigned long)costFrame, (double)GpuCost_ms(&gpuCost), gpuCost.pixels / 1000,
			(unsigned long)gpuCost.draws);
		Port_note(heavy);
	}
	sum.pixels += gpuCost.pixels, sum.linearKB += gpuCost.linearKB, sum.vramKB += gpuCost.vramKB;
	sum.triangles += gpuCost.triangles, sum.vertices += gpuCost.vertices, sum.draws += gpuCost.draws;
	gpuCost = (GpuCost){0}, costHanded = 0;
	if (++n == 60) {
		Port_note(line);
		snprintf(line, sizeof line, "   gpu cost a frame: %.0f K pixels, %.0f KB of texels from the linear heap, %.0f from video memory, %lu quads in %lu draws: %.1f ms [estimated]",
			sum.pixels / 60e3, sum.linearKB / 60, sum.vramKB / 60, (unsigned long)sum.triangles / 120, (unsigned long)sum.draws / 60, (double)GpuCost_ms(&sum) / 60);
		Port_note(line);
		n = 0, sum = (GpuCost){0};
	}
}
#endif
static void begin(C3D_RenderTarget *target)
{
	int was = prof_to(PROF_BEGIN);
	surfaceClip = false;
	run.on = false;
	drawingInto = target;
	C2D_Flush();
	Gpu3ds_targetSwitches++;
#ifdef PORT_SPLIT_TARGETS
	if (inRender && ++splits >= SPLIT_BUDGET) {
		restart_queue();
	} else {
		C3D_FrameSplit(0);
	}
#else
	if (inRender && frame_nearly_full()) {
		restart_queue();
	}
	/* the GPU's texture cache is emptied when a texture is bound: a surface read, drawn into and read again without
	   another texture in between would show its old pixels (citro2d binds only when the texture changes) */
	else if (boundTex != NULL) {
		C3D_TexBind(0, (C3D_Tex *)boundTex);
	}
#endif
	C2D_SceneBegin(target);
	prof_to(was);
	/* no depth test: commands are drawn in order. The screen targets have a depth buffer, and on a
	   REAL console it still holds the Homebrew Launcher's values: citro2d's depth test then threw
	   away our pixels and its picture stayed on the lower screen (Azahar starts with zeros) */
	C3D_DepthTest(false, GPU_ALWAYS, GPU_WRITE_COLOR);
	clip_off();
	currentBlend = -1;
	C2D_SetTintMode(C2D_TintMult);
	blend(GPUBLEND_NORMAL);
}

/* room for n more quads in the middle of a target: a quad that does not fit is not drawn (C2D_DrawImage), so the frame
   is ended here and drawing goes on in the same target, with the same clip and blend. begin() alone was not enough: with
   a small buffer one picture of 1500 strips ran past the end and its last strips were missing (right eye, 2026-12-03).
   More than the whole buffer in one go: strips_target asks again as it draws. */
static void room(u32 n)
{
	if (!inRender || drawingInto == NULL || !buffers_known()) {
		return;
	}
	const C2dBuffers *b = &__C2Di_Context;
	if (b->vtxPos + n * 4 <= b->vtxSize && b->idxPos + n * 6 <= b->idxSize && gpuCmdBufOffset < gpuCmdBufSize / 8 * 7) {
		return;
	}
	if (b->vtxPos == 0) {
		return; /* empty already */
	}
	C2D_Flush();
	restart_queue();
	C2D_SceneBegin(drawingInto);
	if (clipNow.on) { /* (C2D_SceneBegin sets the viewport, which takes the scissor away) */
		C3D_SetScissor(GPU_SCISSOR_NORMAL, clipNow.left, clipNow.top, clipNow.right, clipNow.bottom);
	}
}

/* clip to a rectangle of a texture target (picture coordinates, y down). The GPU's
   scissor box counts rows from the bottom of the frame buffer. false: the rectangle holds no
   pixel. The box can not be empty (it is one pixel then), so the caller draws nothing, as the
   PC's player does with an empty clip (flash/gpu.c play_one). */
static bool scissor(const Target *t, float x, float y, float w, float h)
{
	int x0 = (int)x, y0 = (int)y, x1 = (int)(x + w), y1 = (int)(y + h);
	x0 = x0 < 0 ? 0 : x0, y0 = y0 < 0 ? 0 : y0;
	x1 = x1 > t->tw ? t->tw : x1, y1 = y1 > t->rows ? t->rows : y1;
	bool any = x1 > x0 && y1 > y0;
	u32 left = any ? (u32)x0 : 0, top = any ? (u32)(t->rows - y1) : 0, right = any ? (u32)x1 : 1, bottom = any ? (u32)(t->rows - y0) : 1;
	if (clipNow.on && clipNow.left == left && clipNow.top == top && clipNow.right == right && clipNow.bottom == bottom && clipNow.x0 == (float)x0 && clipNow.y0 == (float)y0) {
		return any; /* the same again: many commands under one mask stay one batch (begin takes it away with the target) */
	}
	C2D_Flush();
	clipNow.on = true;
	clipNow.left = left, clipNow.top = top, clipNow.right = right, clipNow.bottom = bottom;
	clipNow.x0 = (float)x0, clipNow.y0 = (float)y0, clipNow.x1 = (float)x1, clipNow.y1 = (float)y1;
	C3D_SetScissor(GPU_SCISSOR_NORMAL, clipNow.left, clipNow.top, clipNow.right, clipNow.bottom);
	return any;
}

/* the first time a surface cannot be made, runtime.log says why (once: it is tried every frame) */
static void surface_failed(const BitmapData *bd, const char *why)
{
	static bool said;
	if (said) {
		return;
	}
	said = true;
	char vram[120], line[240];
	vram_text(vram, sizeof vram);
	snprintf(line, sizeof line, "GPU surface %dx%d not made: %s (%s)", (int)bd->width, (int)bd->height, why, vram);
	Port_note(line);
	/* what holds the video memory: every render target (texture size, and the bitmap of a surface) */
	char list[512];
	int n = snprintf(list, sizeof list, "   VRAM render targets: scene %dx%d", scene[0].tw, scene[0].rows);
	if (scene[1].target != NULL) {
		n += snprintf(list + n, sizeof list - (size_t)n, ", right eye %dx%d", scene[1].tw, scene[1].rows);
	}
	if (lower.target != NULL && n < (int)sizeof list) {
		n += snprintf(list + n, sizeof list - (size_t)n, ", lower %dx%d", lower.tw, lower.rows);
	}
	for (int i = 0; i < MAX_SURFACES && n < (int)sizeof list; i++)
		if (surfaces[i].target != NULL) {
			const BitmapData *o = AS3_UNHIDE(const BitmapData *, surfaces[i].owner);
			n += snprintf(list + n, sizeof list - (size_t)n, ", surface %dx%d (%dx%d)", surfaces[i].tw, surfaces[i].rows,
				o != NULL ? (int)o->width : 0, o != NULL ? (int)o->height : 0);
		}
	Port_note(list);
}

static Target *surface_of(const BitmapData *bd, bool create)
{
	for (int i = 0; i < MAX_SURFACES; i++)
		if (surfaces[i].owner == AS3_HIDE(bd)) {
			surfaces[i].usedFrame = renderFrame;
			return &surfaces[i];
		}
	if (!create) {
		return NULL;
	}
	for (int i = 0; i < MAX_SURFACES; i++)
		if (surfaces[i].owner == 0) {
			surfaces[i].owner = AS3_HIDE(bd);
			if (!target_make(&surfaces[i], bd->width, bd->height, !bd->transparent)) {
				surfaces[i].owner = 0;
				if (bd->width > 0 && bd->height > 0 && bd->width <= 1024 && bd->height <= 1024) {
					vram_wanted(bd->width, bd->height, !bd->transparent);
				}
				surface_failed(bd, bd->width > 1024 || bd->height > 1024 ? "larger than 1024" :
					bd->width <= 0 || bd->height <= 0 ? "empty bitmap" : "no video memory left");
				return NULL;
			}
			surfaces[i].usedFrame = renderFrame;
			return &surfaces[i];
		}
	surface_failed(bd, "all surface slots in use (a bitmap was not disposed?)");
	return NULL;
}

/* x * 255 / a rounded, for a premultiplied channel x (0..255) of alpha a (1..254): a multiply by the table's 2^32 / a
   in place of a division (the ARM11 has no divide instruction: a library call each, three a pixel). The same as
   (x * 255 + a / 2) / a for every x and a: all 256 x 254 compared on the PC (2026-12-16). a = 1 is not in the table
   (2^32 does not fit 32 bits): x * 255 is 0 or past 255 there. */
static uint32_t unpremulBy[255];
static inline uint32_t unpremul(uint32_t x, uint32_t a)
{
	if (a == 1) {
		return x != 0 ? 255 : 0;
	}
	uint32_t q = (uint32_t)(((uint64_t)(x * 255 + a / 2) * unpremulBy[a]) >> 32);
	return q > 255 ? 255 : q;
}

/* Gpu_readSurface: called while the game runs, between two frames of the GPU (C3D_SyncTextureCopy waits for the last
   one to end). ~1 ms for 160x180 */
static bool play_early(void);
#define READ_KEPT (32u * 1024)
static uint32_t *readKept; /* one row of tiles of the widest texture, 32 KB, taken at the start: a read back is never without memory */
static bool read_surface(BitmapData *bd)
{
	Target *s = NULL;
	for (int i = 0; i < MAX_SURFACES && s == NULL; i++)
		if (surfaces[i].owner == AS3_HIDE(bd)) {
			s = &surfaces[i];
		}
	if (bd->gpuSeed || s == NULL || s->fresh || (s->target == NULL && !s->parked) || s->tw < bd->width || s->rows < bd->height || inRender) {
		return false;
	}
	/* rows of tiles, some at a time: in one piece it needed 2 MB of linear memory for a canvas of 600x450. Without them the canvas
	   became a CPU bitmap, and every draw into it was the CPU's (Hack Slash Crawl, 64 MB, 2026-12-23) */
	const uint32_t rowBytes = (uint32_t)s->tw * 8 * (uint32_t)s->px;
	uint32_t atOnce = SurfacePx_pieceRows(rowBytes, ((uint32_t)bd->height + 7) >> 3, linearSpaceFree());
	uint32_t *t = linearAlloc(atOnce * rowBytes);
	while (t == NULL && atOnce > 1) {
		atOnce >>= 1;
		t = linearAlloc(atOnce * rowBytes);
	}
	if (t == NULL && rowBytes <= READ_KEPT) {
		atOnce = 1;
		t = readKept;
	}
	if (t == NULL) {
		return false;
	}
	uint32_t *px = BitmapData_pixelsNow(bd);
	const uint32_t tileRows = ((uint32_t)bd->height + 7) >> 3;
	uint32_t first = 0; /* the row of tiles t begins with */
	for (int y = 0; px != NULL && y < bd->height; y++) {
		if (((uint32_t)y >> 3) % atOnce == 0 && (y & 7) == 0) {
			first = (uint32_t)y >> 3;
			const uint32_t bytes = (tileRows - first < atOnce ? tileRows - first : atOnce) * rowBytes;
			GSPGPU_FlushDataCache(t, bytes); /* no dirty line may be written over the copy */
			copy_now((const char *)s->tex.data + (size_t)first * rowBytes, t, bytes);
			GSPGPU_InvalidateDataCache(t, bytes);
		}
		uint32_t py = (uint32_t)y & 7;
		const uint32_t *row = t + ((((uint32_t)y >> 3) - first) * (uint32_t)(s->tw >> 3) << 6) + (((py & 1) << 1) | ((py & 2) << 2) | ((py & 4) << 3));
		uint32_t *out = px + (size_t)y * (size_t)bd->width;
		if (s->px == 3) {
			const size_t rowAt = (((size_t)y >> 3) - first) * (size_t)(s->tw >> 3) * 64 + (((py & 1) << 1) | ((py & 2) << 2) | ((py & 4) << 3));
			for (int x = 0; x < bd->width; x++) {
				out[x] = SurfacePx_read3((const uint8_t *)t, rowAt + ((size_t)(x >> 3) << 6) + mortonX[x & 7]);
			}
			continue;
		}
		for (int x = 0; x < bd->width; x++) {
			if (bd->transparent && !(x & 7) && x + 8 <= bd->width && SurfacePx_transparent8(row + ((x >> 3) << 6))) {
				memset(out + x, 0, 8 * sizeof *out);
				x += 7;
				continue;
			}
			uint32_t v = row[((x >> 3) << 6) + mortonX[x & 7]], a = v & 255; /* r g b a, premultiplied */
			if (a == 255 || !bd->transparent) {
				out[x] = 0xFF000000u | v >> 8;
			} else if (a == 0) {
				out[x] = 0;
			} else {
				out[x] = a << 24 | unpremul(v >> 24, a) << 16 | unpremul(v >> 16 & 255, a) << 8 | unpremul(v >> 8 & 255, a);
			}
		}
	}
	if (t != readKept) {
		linearFree(t);
	}
	bd->solid = false;
	bd->rowsGen = 0;
	return px != NULL;
}

static void release_texture(BitmapData *bd)
{
	/* (a finalizer: possibly inside a frame) both are freed two frames later (KS-11) */
	if (bd->gpu) {
		retire_tex(bd->gpu);
	}
	bd->gpu = NULL;
	if (bd->gpuHalf) {
		retire_tex(bd->gpuHalf);
	}
	bd->gpuHalf = NULL;
	Target *s = surface_of(bd, false);
	if (s != NULL) {
		retire_target(s);
	}
}

/* Gpu_moveSurface (flash/gpu.c canvas_handed): possibly while the GPU draws the last frame: the new owner is drawn into in the
   next one, and its picture begins anew (fresh) */
static bool move_surface(BitmapData *from, BitmapData *to)
{
	Target *s = surface_of(from, false);
	if (s == NULL || s->target == NULL || s->parked || surface_of(to, false) != NULL || s->px != target_px(to->width, to->height, !to->transparent) || from->width != to->width || from->height != to->height) {
		return false;
	}
	s->owner = AS3_HIDE(to);
	s->fresh = true;
	release_texture(from); /* (its picture of before it was a surface) */
	return true;
}

static void pica_init(void); /* the Stage3D -> PICA hooks, defined at the end */
static bool tri_source(const BitmapData *bd); /* GPUCMD_TRI (tri_cmd) */

bool Gpu3ds_init(void)
{
	AS3_SKIP_ROOT_ONCE(shared);
	for (uint32_t a = 2; a < 255; a++)
		unpremulBy[a] = 0xFFFFFFFFu / a + 1; /* read_surface's unpremul */
	Gpu_releaseTexture = release_texture;
	Gpu_triangleSource = tri_source;
	Gpu_moveSurface = move_surface;
	Gpu_surfaceRoom = surface_room;
	Gpu_readSurface = read_surface;
	Gpu_playNow = play_early;
	if (readKept == NULL) {
		readKept = linearAlloc(READ_KEPT);
	}
	/* `small` (mosaic effect) is made in Gpu3ds_prepare when a game first uses it: made here it
	   took VRAM from every game */
	/* the right eye's scene is made when 3D is first wanted (Gpu3ds_prepare): a game without 3D (a
	   translated Flash program) keeps that video memory for its own surfaces */
#ifdef PORT_VRAM_TAKE_KB /* PORT_CFLAGS=-DPORT_VRAM_TAKE_KB=512: less video memory, to test surfaces_prepare */
	for (int i = 0; i < PORT_VRAM_TAKE_KB; i += 64)
		(void)vramAlloc(64 * 1024);
#endif
	pica_init(); /* the AGAL -> PICA writer (its plan goes to runtime.log at the first Stage3D program) */
	return target_make(&scene[0], 400, 240, false); /* (`lower`: Gpu3ds_prepare, when it is wanted) */
}

/* ---- drawing one command ------------------------------------------------------------- */

/* where a command lands: picture pixel = origin + scale * view pixel */
typedef struct Place {
	float ox, oy, scale;
	float tint[4];
} Place;

static u32 premul(uint32_t argb, const Place *pl)
{
	float a = (argb >> 24) / 255.0f * pl->tint[3];
	return C2D_Color32f(((argb >> 16) & 255) / 255.0f * pl->tint[0] * a, ((argb >> 8) & 255) / 255.0f * pl->tint[1] * a,
		(argb & 255) / 255.0f * pl->tint[2] * a, a);
}

/* a matrix whose axes are not at a right angle: a turned child of a squashed clip (Microputt's aiming arrow).
   C2D_DrawImage only turns and scales: drawn that way the shear was lost and the picture pointed elsewhere */
static bool sheared(const GpuCmd *c)
{
	if (c->b == 0 && c->c == 0) {
		return false;
	}
	float x2 = c->a * c->a + c->b * c->b, y2 = c->c * c->c + c->d * c->d;
	return fabsf(c->a * c->c + c->b * c->d) > 0.001f * sqrtf(x2 * y2);
}

/* the command's whole matrix as the view transform: the picture is drawn at its own size, and citro2d's shader puts
   each corner where Flash does. A draw call of its own: sheared pictures are few */
static struct { bool waits, queued; C3D_Mtx view; } shearedQuad; /* waits: quad() sets its stages first, then it draws and puts the view back */
static void quad_sheared(C2D_Image image, const C2D_ImageTint *tint, const GpuCmd *c, float x, float y, const Place *pl)
{
	C3D_Mtx view, m;
	C2D_ViewSave(&view);
	Mtx_Identity(&m);
	m.r[0].x = c->a * pl->scale, m.r[0].y = c->c * pl->scale, m.r[0].w = pl->ox + x * pl->scale;
	m.r[1].x = c->b * pl->scale, m.r[1].y = c->d * pl->scale, m.r[1].w = pl->oy + y * pl->scale;
	C2D_ViewRestore(&m);
	C2D_DrawParams params = {{0, 0, c->sw, c->sh}, {0, 0}, 0.5f, 0};
	C2D_DrawImage(image, &params, tint);
	if (shearedQuad.waits) {
		shearedQuad.queued = true, shearedQuad.view = view;
		return;
	}
	C2D_Flush(); /* drawn while its transform is the one in place */
	C2D_ViewRestore(&view);
	run.on = false;
}

/* textured quad: rectangle (sx,sy,sw,sh) of the command's source, found in a texture of
   size pw x ph whose pixel (0,0) is source pixel (ox,oy), mapped by the command's matrix */
static bool quadNarrow; /* quad_tex of a narrow texture (rows_uniform) */
/* A turned picture in a shared texture: its edge pixels may be read a hair outside it, where another picture lies. It is
   read from this far (texels) inside its rectangle. (Turned pictures had textures of their own: Level Up!'s 130 turned
   pieces a frame and eye were 130 changes of texture, 2.5 ms each eye, Azahar, 2026-12-04) */
#define TURNED_INSET (1.0f / 16)
static bool quadInset;
static bool quadSmoothClamp;
static bool quadEdge; /* quad_tex of a smoothed picture in a shared texture (edge_fill) */
static float quadClampL, quadClampR, quadClampT, quadClampB;

/* one unturned, unmirrored quad as citro2d writes it; `first`: the first vertex of the first quad of its kind */
static inline void strip_quad(float *restrict v, const float *restrict first, float x0, float y0, float x1, float y1, float u0, float v0,
	float u1, float v1)
{
	float z = first[2], blendW = first[6]; /* first[7]: the colour, 4 bytes, only copied */
	v[0] = x0, v[1] = y0, v[2] = z, v[3] = u0, v[4] = v0, v[5] = 0, v[6] = blendW;
	memcpy(&v[7], &first[7], 4);
	v[8] = x1, v[9] = y0, v[10] = z, v[11] = u1, v[12] = v0, v[13] = 0, v[14] = blendW;
	memcpy(&v[15], &first[7], 4);
	v[16] = x0, v[17] = y1, v[18] = z, v[19] = u0, v[20] = v1, v[21] = 0, v[22] = blendW;
	memcpy(&v[23], &first[7], 4);
	v[24] = x1, v[25] = y1, v[26] = z, v[27] = u1, v[28] = v1, v[29] = 0, v[30] = blendW;
	memcpy(&v[31], &first[7], 4);
}

/* a strip whose source row goes down along it (GpuSeg.drop): the quad's right end reads `rows` further down, ih = 1 / the
   texture's height. The GPU takes the nearest row for every pixel, as Flash's displacement does */
static inline void strip_drop(float *v, float rows, float ih)
{
	v[12] -= rows * ih, v[28] -= rows * ih;
}

/* THE RIGHT EYE OF A PICTURE WITH A SHAPE (Stereo_field): the quad that citro2d just wrote is cut into the pieces on which
   the shift is a straight line, each corner moved by its own shift. A shear in the vertices costs nothing more than a quad */
static const GpuField *fieldNow;
static AS3_PLAIN GpuFieldCell fieldCell[GPU_FIELD_CELLS];
static GpuFieldFace fieldFace[3];
static inline bool place_plain(const Place *pl)
{
	return pl->scale == 1 && pl->ox == 0 && pl->oy == 0 && pl->tint[0] == 1 && pl->tint[1] == 1 && pl->tint[2] == 1 && pl->tint[3] == 1;
}
_Static_assert(sizeof(Place) == 7 * sizeof(float), "run.place");
/* a body with faces: each face's polygon as a fan of quads */
static void quad_faces(u32 at, u32 ix, int faces, const Place *pl)
{
	C2dBuffers *b = &__C2Di_Context;
	float q[32];
	memcpy(q, b->vtx + at * 8, sizeof q);
	float du = (q[11] - q[3]) / (q[8] - q[0]), dv = (q[20] - q[4]) / (q[17] - q[1]);
	for (int i = 0; i < faces; i++) {
		const GpuFieldFace *f = &fieldFace[i];
		for (int from = 0; from + 2 < f->n; from += 2) {
			for (int k = 0; k < 4; k++) {
				int c = k == 0 ? 0 : from + k < f->n ? from + k : f->n - 1; /* (three corners left: the last one twice) */
				float x = pl->ox + f->at[c][0] * pl->scale, y = pl->oy + f->at[c][1] * pl->scale, *v = b->vtx + (at + (u32)k) * 8;
				memcpy(v, q, 8 * sizeof *v);
				v[0] = x + f->at[c][2] * pl->scale, v[1] = y, v[3] = q[3] + (x - q[0]) * du, v[4] = q[4] + (y - q[1]) * dv;
			}
			u16 *k = b->idx + ix;
			k[0] = (u16)at, k[1] = (u16)(at + 1), k[2] = (u16)(at + 2), k[3] = (u16)at, k[4] = (u16)(at + 2), k[5] = (u16)(at + 3);
			at += 4, ix += 6;
		}
	}
	b->vtxPos = at, b->idxPos = ix;
}
static void quad_bent(u32 at, u32 ix, int cells, const Place *pl)
{
	C2dBuffers *b = &__C2Di_Context;
	float q[32];
	memcpy(q, b->vtx + at * 8, sizeof q);
	if (cells == 0) { /* turned: each corner where it is */
		for (int k = 0; k < 4; k++) {
			float *v = b->vtx + (at + (u32)k) * 8;
			v[0] += Gpu_fieldAt(fieldNow, (v[0] - pl->ox) / pl->scale, (v[1] - pl->oy) / pl->scale) * pl->scale;
		}
		return;
	}
	float w = q[8] - q[0], h = q[17] - q[1]; /* (the texture may be mirrored in it, the place is not) */
	for (int i = 0; i < cells; i++) {
		const GpuFieldCell *g = &fieldCell[i];
		float *v = b->vtx + (at + 4 * (u32)i) * 8;
		float x0 = pl->ox + g->x0 * pl->scale, x1 = pl->ox + g->x1 * pl->scale, y0 = pl->oy + g->y0 * pl->scale, y1 = pl->oy + g->y1 * pl->scale;
		float s0 = (x0 - q[0]) / w, s1 = (x1 - q[0]) / w, t0 = (y0 - q[1]) / h, t1 = (y1 - q[1]) / h;
		float du = q[11] - q[3], dv = q[20] - q[4];
		strip_quad(v, q, x0 + g->shift[0] * pl->scale, y0, x1 + g->shift[1] * pl->scale, y1, q[3] + du * s0, q[4] + dv * t0, q[3] + du * s1,
			q[4] + dv * t1);
		v[16] = x0 + g->shift[2] * pl->scale, v[24] = x1 + g->shift[3] * pl->scale;
		u16 *k = b->idx + ix + 6 * (u32)i;
		u32 a = at + 4 * (u32)i;
		k[0] = (u16)a, k[1] = (u16)(a + 2), k[2] = (u16)(a + 1), k[3] = (u16)(a + 1), k[4] = (u16)(a + 2), k[5] = (u16)(a + 3);
	}
	b->vtxPos = at + 4 * (u32)cells;
	b->idxPos = ix + 6 * (u32)cells;
}

/* what the next quads may be written behind (quad_again): the vertices up to here */
static void run_from(const C3D_Tex *tex, const GpuCmd *c, const Place *pl, u32 firstAt)
{
	run.on = true;
	run.plain = place_plain(pl);
	run.tex = tex;
	memcpy(run.place, pl, sizeof run.place);
	memcpy(run.tint, c->tint, sizeof run.tint);
	run.firstAt = firstAt, run.vtx = __C2Di_Context.vtxPos, run.idx = __C2Di_Context.idxPos;
}

/* fieldNow's pieces of the upright picture of command c (fieldCell, or faces of fieldFace); returns how many quads */
static int quad_pieces(const GpuCmd *c, int *faces)
{
	float x0 = c->a * c->sx + c->tx, y0 = c->d * c->sy + c->ty, x1 = x0 + c->a * c->sw, y1 = y0 + c->d * c->sh;
	if (fieldNow->f.planes > 0) {
		*faces = Gpu_fieldFaces(fieldNow, fminf(x0, x1), fminf(y0, y1), fmaxf(x0, x1), fmaxf(y0, y1), fieldFace);
		return 2 * *faces;
	}
	return Gpu_fieldCells(fieldNow, fminf(x0, x1), fminf(y0, y1), fmaxf(x0, x1), fmaxf(y0, y1), fieldCell, GPU_FIELD_CELLS);
}

static bool quadShared; /* the next quad's texture is shared by many pictures: its filter never changes */
static int known; /* 1: citro2d writes a quad as strip_quad does, -1: it does not */
static void quad_plain(C3D_Tex *tex, int pw, int ph, float ox, float oy, const GpuCmd *c, float dx, const Place *pl)
{
	if (c->sw <= 0 || c->sh <= 0) {
		return;
	}
	int cells = 0, faces = 0;
	if (fieldNow != NULL) {
		if (sheared(c)) {
			float mx = c->sx + c->sw / 2, my = c->sy + c->sh / 2;
			dx = Gpu_fieldAt(fieldNow, c->a * mx + c->c * my + c->tx, c->b * mx + c->d * my + c->ty);
		} else if (fabsf(c->b) <= 1e-5f && fabsf(c->c) <= 1e-5f) {
			cells = quad_pieces(c, &faces);
			profQuads[profEye] += (uint32_t)(cells - 1);
			room((u32)cells);
		}
	}
	room(1);
	profQuads[profEye]++;
	float u = c->sx - ox, v = c->sy - oy;
	Tex3DS_SubTexture sub = {(u16)c->sw, (u16)c->sh, u / pw, 1.0f - v / ph, (u + c->sw) / pw, 1.0f - (v + c->sh) / ph};
	if (quadNarrow) { /* one colour per row: the middle column */
		sub.left = sub.right = 3.5f / pw;
	} else if (quadInset) {
		sub.left += TURNED_INSET / pw, sub.right -= TURNED_INSET / pw;
		sub.top -= TURNED_INSET / ph, sub.bottom += TURNED_INSET / ph;
	}
	if (!quadNarrow && quadSmoothClamp) {
		if (c->sw >= 1.0f && sub.left < quadClampL) {
			sub.left = quadClampL;
		}
		if (c->sw >= 1.0f && sub.right > quadClampR) {
			sub.right = quadClampR;
		}
		if (c->sh >= 1.0f && sub.top > quadClampT) {
			sub.top = quadClampT;
		}
		if (c->sh >= 1.0f && sub.bottom < quadClampB) {
			sub.bottom = quadClampB;
		}
	}
	C2D_Image image = {tex, &sub};
	float x = c->a * c->sx + c->c * c->sy + c->tx + dx, y = c->b * c->sx + c->d * c->sy + c->ty;
	float ta = c->tint[3] * pl->tint[3];
	C2D_ImageTint tint;
	C2D_PlainImageTint(&tint, C2D_Color32f(c->tint[0] * pl->tint[0] * ta, c->tint[1] * pl->tint[1] * ta, c->tint[2] * pl->tint[2] * ta, ta), 1.0f);
	boundTex = tex;
	if (sheared(c)) {
		quad_sheared(image, &tint, c, x, y, pl);
		return;
	}
	float scaleX, scaleY, angle;
	if (fabsf(c->b) <= 1e-5f && fabsf(c->c) <= 1e-5f) { /* axis-aligned (including sin(pi) fp residue): no trig */
		scaleX = c->a, scaleY = c->d, angle = 0;
	} else {
		scaleX = sqrtf(c->a * c->a + c->b * c->b);
		if (scaleX == 0) {
			return;
		}
		angle = atan2f(c->b, c->a);
		scaleY = (c->a * c->d - c->b * c->c) / scaleX;
		if (scaleY < 0) {
			quad_sheared(image, &tint, c, x, y, pl);
			return;
		}
	}
	/* Citro2D mirrors a negative-size quad in place (it spans pos .. pos+|size|);
	   the matrix mirrors around pos: move the anchor. */
	if (angle == 0) {
		if (scaleX < 0) {
			x += c->sw * scaleX;
		}
		if (scaleY < 0) {
			y += c->sh * scaleY;
		}
	}
	C2D_DrawParams params = {{pl->ox + x * pl->scale, pl->oy + y * pl->scale, c->sw * scaleX * pl->scale, c->sh * scaleY * pl->scale},
		{0, 0}, 0.5f, angle};
	C2dBuffers *b = &__C2Di_Context;
	u32 at = b->vtxPos, ix = b->idxPos;
	bool drawn = C2D_DrawImage(image, &params, &tint);
	run.on = false;
	if (fieldNow != NULL) {
		if (drawn && buffers_known() && b->vtxPos == at + 4 && b->idxPos == ix + 6) {
			if (faces > 0) {
				quad_faces(at, ix, faces, pl);
			} else {
				quad_bent(at, ix, cells, pl);
			}
			if (known > 0 && (quadEdge || (quadShared && !c->smooth)) && angle == 0 && scaleX > 0 && scaleY > 0 && cells > 0) { /* (the first vertex has the run's colour) */
				run_from(tex, c, pl, at);
			}
		}
		return;
	}
	if (!drawn || known < 0 || (angle != 0 ? known == 0 : !(scaleX > 0 && scaleY > 0)) || quadNarrow || (c->smooth && !quadEdge) || !buffers_known()) {
		return;
	}
	if (b->vtxPos != at + 4 || b->idxPos != ix + 6) {
		return;
	}
	if (known == 0) {
		float want[32];
		strip_quad(want, b->vtx + at * 8, params.pos.x, params.pos.y, params.pos.x + params.pos.w, params.pos.y + params.pos.h, sub.left,
			sub.top, sub.right, sub.bottom);
		const u16 *i = b->idx + ix;
		known = memcmp(want, b->vtx + at * 8, sizeof want) == 0 && i[0] == at && i[1] == at + 2 && i[2] == at + 1 && i[3] == at + 1 &&
			i[4] == at + 2 && i[5] == at + 3 ? 1 : -1;
		if (known < 0) {
			Port_note("GPU: citro2d writes its quads in another way: every picture through C2D_DrawImage");
			return;
		}
	}
	run_from(tex, c, pl, at);
}

static C3D_TexEnv *env_next(int stage, GPU_COMBINEFUNC f, GPU_TEVSRC a, GPU_TEVSRC b, GPU_TEVSRC c, const float *color);

/* the colour of a stage taken from texture 0's alpha (its operand `at`) */
static void env_alpha(C3D_TexEnv *env, int at)
{
	const GPU_TEVOP_RGB rgb = GPU_TEVOP_RGB_SRC_COLOR, a = GPU_TEVOP_RGB_SRC_ALPHA;
	C3D_TexEnvOpRgb(env, at == 0 ? a : rgb, at == 1 ? a : rgb, rgb);
}

static inline bool has_offset(const GpuCmd *c)
{
	return c->off[0] != 0 || c->off[1] != 0 || c->off[2] != 0 || c->off[3] != 0;
}

/* GpuCmd.off: colour * tint + offset, then the alpha, in the texture combiner. The texel is multiplied by its alpha t, so
   the offsets are as well:
     only added:   0: texel * tint   1: + t * up   2, 3: t - (t - that), not more than t   4: * alpha
     alpha less:   0: t * alpha   1: - down   2: the one colour * that, all * the place's alpha
     else:         0: t * down (into the buffer, read two stages on)   1: texel * tint   2: - buffer   3: + t * up   4: * alpha
   ADAPTATION: with offsets of both signs a half transparent texel may come out brighter than its alpha allows (no stage left).
   The quad is queued with its tint alone (the vertices' colour), then the stages are set, and citro2d's own put back */
static int surfaceForm; /* the texel form that a surface's picture needs for its mode (form_of): made in the combiner, below */
static void quad(C3D_Tex *tex, int pw, int ph, float ox, float oy, const GpuCmd *c, float dx, const Place *pl)
{
	const bool hard = c->blend == BLEND_HARD_DARK || c->blend == BLEND_HARD_LIGHT;
	const int form = c->blend == BLEND_PUT ? TEXEL_OVERLAY : surfaceForm;
	if (!has_offset(c) && form == TEXEL_PLAIN && !hard) {
		quad_plain(tex, pw, ph, ox, oy, c, dx, pl);
		return;
	}
	C2D_Flush();
	GpuCmd own = *c;
	Place place = *pl;
	float alpha[3], up[3], down[3];
	bool minus = false;
	alpha[0] = alpha[1] = alpha[2] = c->tint[3] * pl->tint[3];
	for (int k = 0; k < 3; k++) {
		float o = c->off[k] / 255 * pl->tint[k];
		up[k] = o > 0 ? o : 0, down[k] = o < 0 ? -o : 0;
		minus = minus || o < 0;
	}
	own.tint[3] = 1, place.tint[3] = 1;
	shearedQuad.waits = true, shearedQuad.queued = false;
	quad_plain(tex, pw, ph, ox, oy, &own, dx, &place);
	shearedQuad.waits = false;
	run.on = false;
	C3D_TexEnv kept[6];
	for (int k = 0; k < 6; k++) {
		kept[k] = *C3D_GetTexEnv(k);
	}
	C3D_TexEnv *first;
	if (hard) { /* 0: p = texel * tint (into the buffer)   1: q = its alpha - p   2: q - p, or p - q   3: * alpha */
		first = env_next(0, GPU_MODULATE, GPU_TEXTURE0, GPU_PRIMARY_COLOR, GPU_PREVIOUS, up);
		C3D_TexEnvSrc(first, C3D_Alpha, GPU_TEXTURE0, 0, 0);
		C3D_TexEnvBufUpdate(C3D_RGB, GPU_TEV_BUFFER_WRITE_CONFIG(true, false, false, false));
		env_alpha(env_next(1, GPU_SUBTRACT, GPU_TEXTURE0, GPU_PREVIOUS, GPU_PREVIOUS, up), 0);
		if (c->blend == BLEND_HARD_DARK) {
			env_next(2, GPU_SUBTRACT, GPU_PREVIOUS, GPU_PREVIOUS_BUFFER, GPU_PREVIOUS, up);
		} else {
			env_next(2, GPU_SUBTRACT, GPU_PREVIOUS_BUFFER, GPU_PREVIOUS, GPU_PREVIOUS, up);
		}
		C3D_TexEnv *faded = env_next(3, GPU_MODULATE, GPU_PREVIOUS, GPU_CONSTANT, GPU_PREVIOUS, alpha);
		C3D_TexEnvSrc(faded, C3D_Alpha, GPU_PREVIOUS, GPU_CONSTANT, 0);
		C3D_TexEnvFunc(faded, C3D_Alpha, GPU_MODULATE);
		C3D_TexEnvColor(faded, C2D_Color32f(alpha[0], alpha[0], alpha[0], alpha[0]));
		C3D_TexEnvInit(C3D_GetTexEnv(4));
	} else if (!has_offset(c)) { /* what overlay_px, white_under_px and alpha_white_px make of a texel: + (1 - alpha) * half, or * one; the alpha alone */
		const float more[3] = {form == TEXEL_OVERLAY ? 0.5f : 1, form == TEXEL_OVERLAY ? 0.5f : 1, form == TEXEL_OVERLAY ? 0.5f : 1};
		first = env_next(0, GPU_MODULATE, GPU_TEXTURE0, GPU_PRIMARY_COLOR, GPU_PREVIOUS, up);
		C3D_TexEnvSrc(first, C3D_Alpha, GPU_TEXTURE0, 0, 0);
		C3D_TexEnv *faded = env_next(1, GPU_MODULATE, GPU_PREVIOUS, GPU_CONSTANT, GPU_PREVIOUS, alpha);
		C3D_TexEnvSrc(faded, C3D_Alpha, GPU_PREVIOUS, GPU_CONSTANT, 0);
		C3D_TexEnvFunc(faded, C3D_Alpha, GPU_MODULATE);
		C3D_TexEnvColor(faded, C2D_Color32f(alpha[0], alpha[0], alpha[0], alpha[0]));
		if (form == TEXEL_ALPHA_WHITE) {
			env_alpha(env_next(2, GPU_REPLACE, GPU_PREVIOUS, GPU_PREVIOUS, GPU_PREVIOUS, up), 0);
		} else {
			C3D_TexEnv *under = env_next(2, GPU_MULTIPLY_ADD, GPU_PREVIOUS, GPU_CONSTANT, GPU_PREVIOUS, more);
			C3D_TexEnvOpRgb(under, GPU_TEVOP_RGB_ONE_MINUS_SRC_ALPHA, GPU_TEVOP_RGB_SRC_COLOR, GPU_TEVOP_RGB_SRC_COLOR);
		}
		C3D_TexEnvInit(C3D_GetTexEnv(3));
		C3D_TexEnvInit(C3D_GetTexEnv(4));
	} else if (c->off[3] < 0) { /* one colour (offsets_on_gpu) */
		first = env_next(0, GPU_REPLACE, GPU_CONSTANT, GPU_CONSTANT, GPU_CONSTANT, up);
		C3D_TexEnvSrc(first, C3D_Alpha, GPU_TEXTURE0, GPU_CONSTANT, 0);
		C3D_TexEnvFunc(first, C3D_Alpha, GPU_MODULATE);
		C3D_TexEnvColor(first, C2D_Color32f(0, 0, 0, c->tint[3]));
		C3D_TexEnv *less = env_next(1, GPU_REPLACE, GPU_PREVIOUS, GPU_PREVIOUS, GPU_PREVIOUS, up);
		C3D_TexEnvSrc(less, C3D_Alpha, GPU_PREVIOUS, GPU_CONSTANT, 0);
		C3D_TexEnvFunc(less, C3D_Alpha, GPU_SUBTRACT);
		C3D_TexEnvColor(less, C2D_Color32f(0, 0, 0, fminf(-c->off[3] / 255, 1)));
		C3D_TexEnv *colour = env_next(2, GPU_MODULATE, GPU_PREVIOUS, GPU_CONSTANT, GPU_PREVIOUS, up);
		env_alpha(colour, 0);
		C3D_TexEnvSrc(colour, C3D_Alpha, GPU_PREVIOUS, GPU_CONSTANT, 0);
		C3D_TexEnvFunc(colour, C3D_Alpha, GPU_MODULATE);
		float a = pl->tint[3];
		C3D_TexEnvColor(colour, C2D_Color32f(fminf(up[0], 1) * a, fminf(up[1], 1) * a, fminf(up[2], 1) * a, a));
		C3D_TexEnvInit(C3D_GetTexEnv(3));
	} else if (minus) {
		first = env_next(0, GPU_MODULATE, GPU_TEXTURE0, GPU_CONSTANT, GPU_PREVIOUS, down);
		env_alpha(first, 0);
		env_next(1, GPU_MODULATE, GPU_TEXTURE0, GPU_PRIMARY_COLOR, GPU_PREVIOUS, up);
		env_next(2, GPU_SUBTRACT, GPU_PREVIOUS, GPU_PREVIOUS_BUFFER, GPU_PREVIOUS, up);
		env_alpha(env_next(3, GPU_MULTIPLY_ADD, GPU_TEXTURE0, GPU_CONSTANT, GPU_PREVIOUS, up), 0);
		C3D_TexEnvBufUpdate(C3D_RGB, GPU_TEV_BUFFER_WRITE_CONFIG(true, false, false, false));
	} else {
		first = env_next(0, GPU_MODULATE, GPU_TEXTURE0, GPU_PRIMARY_COLOR, GPU_PREVIOUS, up);
		env_alpha(env_next(1, GPU_MULTIPLY_ADD, GPU_TEXTURE0, GPU_CONSTANT, GPU_PREVIOUS, up), 0);
		env_alpha(env_next(2, GPU_SUBTRACT, GPU_TEXTURE0, GPU_PREVIOUS, GPU_PREVIOUS, up), 0);
		env_alpha(env_next(3, GPU_SUBTRACT, GPU_TEXTURE0, GPU_PREVIOUS, GPU_PREVIOUS, up), 0);
	}
	if (c->off[3] < 0) {
		C3D_TexEnvInit(C3D_GetTexEnv(4));
	} else if (has_offset(c)) {
		C3D_TexEnvSrc(first, C3D_Alpha, GPU_TEXTURE0, 0, 0);
		C3D_TexEnv *last = env_next(4, GPU_MODULATE, GPU_PREVIOUS, GPU_CONSTANT, GPU_PREVIOUS, alpha);
		C3D_TexEnvSrc(last, C3D_Alpha, GPU_PREVIOUS, GPU_CONSTANT, 0);
		C3D_TexEnvFunc(last, C3D_Alpha, GPU_MODULATE);
		C3D_TexEnvColor(last, C2D_Color32f(alpha[0], alpha[0], alpha[0], alpha[0]));
	}
	C3D_TexEnvInit(C3D_GetTexEnv(5));
	C2D_Flush();
	if (shearedQuad.queued) {
		C2D_ViewRestore(&shearedQuad.view);
	}
	C3D_TexEnvBufUpdate(C3D_RGB, 0);
	for (int k = 0; k < 6; k++) {
		*C3D_GetTexEnv(k) = kept[k];
	}
}

static int form_of(int mode);

/* the place of the last quad? (asked for every picture: without a call of memcmp) */
static inline bool place_same(const Place *pl)
{
	uint32_t a[7], b[7];
	memcpy(a, run.place, sizeof a), memcpy(b, pl, sizeof b);
	return ((a[0] ^ b[0]) | (a[1] ^ b[1]) | (a[2] ^ b[2]) | (a[3] ^ b[3]) | (a[4] ^ b[4]) | (a[5] ^ b[5]) | (a[6] ^ b[6])) == 0;
}

/* AN IMAGE LIKE THE LAST QUAD: the same texture, blend mode and place, not mirrored: its four vertices are written behind
   the last ones, the numbers of quad(). A tile map's tiles, sprites of one sheet or of one shared texture: 10 us each the
   long way, 540 a frame in Level Up!, 900 in Mode with 3D (Azahar, 2026-12-03). false: it takes the long way. */
static bool quad_again(const GpuCmd *c, float dx, const Place *pl, int eye)
{
	bool turned = c->b != 0 || c->c != 0;
	bool bent = eye != 0 && c->field != 0; /* cut into pieces for the right eye (quad_bent, quad_faces) */
	if (!run.on || has_offset(c) || (eye != 0 && c->right != NULL) || (bent && turned) || c->blend != currentBlend || c->segN > 0 || c->src == NULL ||
		(!turned && (!(c->a > 0) || !(c->d > 0))) || !(c->sw > 0) || !(c->sh > 0)) {
		return false;
	}
	const BitmapData *bd = c->src;
	Tex *t = bd->gpu;
	if (t == NULL || bd->gpuSurface || bd->gpuView || bd->stageCanvas || bd->gpuGen != bd->gen || t->narrow || t->w != bd->width ||
		t->h != bd->height || (t->split && bd->gpuWhole) || t->form != form_of(c->blend) || (turned && t->shared == NULL) || (c->smooth != 0) != t->edge ||
		(bent && t->shared == NULL)) { /* (a texture of its own is smoothed for it, quad_tex; a shared one stays as it is. Every
		                                  tile of Naya's Quest took the long way for the right eye, 365 of 607 a frame, 2026-12-18) */
		return false;
	}
	C2dBuffers *b = &__C2Di_Context;
	u32 at = b->vtxPos, ix = b->idxPos;
	if (at != run.vtx || ix != run.idx || at + 4 > b->vtxSize || ix + 6 > b->idxSize || !place_same(pl)) {
		return false;
	}
	int k = 0, r = 0;
	while (k + 1 < t->cols && c->sx >= t->colX[k + 1])
		k++;
	while (r + 1 < t->rows && c->sy >= t->rowY[r + 1])
		r++;
	const Page *pg = &t->page[r * t->cols + k];
	Page there;
	if (t->edge) {
		Shared *s = edge_spot(t, run.tex, &there.xo, &there.yo);
		if (&s->tex != run.tex) {
			return false;
		}
		there.tw = there.th = s->side, there.pw = pg->pw, there.ph = pg->ph;
		pg = &there;
	} else if (tex_of(t, r * t->cols + k) != run.tex) {
		return false;
	}
	float px0 = t->colX[k], py0 = t->rowY[r];
	float px1 = k == t->cols - 1 ? px0 + (float)pg->pw : t->colX[k + 1], py1 = r == t->rows - 1 ? py0 + (float)pg->ph : t->rowY[r + 1];
	if (c->sx < px0 || c->sy < py0 || c->sx + c->sw > px1 || c->sy + c->sh > py1) {
		return false;
	}
	int cells = 0, faces = 0;
	if (bent) {
		fieldNow = &Gpu_list.fields[c->field - 1];
		cells = quad_pieces(c, &faces);
		if (cells == 0 || at + 4 * (u32)cells > b->vtxSize || ix + 6 * (u32)cells > b->idxSize) {
			fieldNow = NULL;
			return false;
		}
		profQuads[profEye] += (uint32_t)(cells - 1);
	}
	t->usedFrame = renderFrame;
	profQuads[profEye]++;
	float iw = 1.0f / (float)pg->tw, ih = 1.0f / (float)pg->th; /* powers of two: exact */
	float u = c->sx - (px0 - (float)pg->xo), v = c->sy - (py0 - (float)pg->yo);
	float u0 = u * iw, v0 = 1.0f - v * ih, u1 = (u + c->sw) * iw, v1 = 1.0f - (v + c->sh) * ih;
	float *q = b->vtx + at * 8;
	if (turned) { /* the corners by the matrix: no angle, sine and cosine */
		float x0 = pl->ox + (c->a * c->sx + c->c * c->sy + c->tx + dx) * pl->scale, y0 = pl->oy + (c->b * c->sx + c->d * c->sy + c->ty) * pl->scale;
		float ax = c->a * c->sw * pl->scale, ay = c->b * c->sw * pl->scale, bx = c->c * c->sh * pl->scale, by = c->d * c->sh * pl->scale;
		float in = t->edge ? 0 : TURNED_INSET;
		strip_quad(q, b->vtx + run.firstAt * 8, 0, 0, 0, 0, u0 + in * iw, v0 - in * ih, u1 - in * iw, v1 + in * ih);
		q[0] = x0, q[1] = y0;
		q[8] = x0 + ax, q[9] = y0 + ay;
		q[16] = x0 + bx, q[17] = y0 + by;
		q[24] = x0 + ax + bx, q[25] = y0 + ay + by;
	} else {
		float x = pl->ox + (c->a * c->sx + c->tx + dx) * pl->scale, y = pl->oy + (c->d * c->sy + c->ty) * pl->scale;
		strip_quad(q, b->vtx + run.firstAt * 8, x, y, x + c->sw * c->a * pl->scale, y + c->sh * c->d * pl->scale, u0, v0, u1, v1);
	}
	if (c->tint[0] != run.tint[0] || c->tint[1] != run.tint[1] || c->tint[2] != run.tint[2] || c->tint[3] != run.tint[3]) {
		float ta = c->tint[3] * pl->tint[3]; /* the colour is the vertices' own (quad) */
		u32 color = C2D_Color32f(c->tint[0] * pl->tint[0] * ta, c->tint[1] * pl->tint[1] * ta, c->tint[2] * pl->tint[2] * ta, ta);
		for (int n = 0; n < 4; n++)
			memcpy(&q[8 * n + 7], &color, 4);
		memcpy(run.tint, c->tint, sizeof run.tint);
		run.firstAt = at;
	}
	if (bent) {
		if (faces > 0) {
			quad_faces(at, ix, faces, pl);
		} else {
			quad_bent(at, ix, cells, pl);
		}
		fieldNow = NULL;
		run.vtx = b->vtxPos, run.idx = b->idxPos;
		return true;
	}
	u16 *i = b->idx + ix;
	i[0] = (u16)at, i[1] = (u16)(at + 2), i[2] = (u16)(at + 1), i[3] = (u16)(at + 1), i[4] = (u16)(at + 2), i[5] = (u16)(at + 3);
	run.vtx = b->vtxPos = at + 4;
	run.idx = b->idxPos = ix + 6;
	return true;
}

/* THE PIECES OF A COMMAND (Gpu_copyJoins: a tile map's tiles) from piece k on, written behind the last quad, which came from the
   same texture with the same tint and blend: the arithmetic of quad_again, with what all share found once. Returns the first
   piece it could not write (another page of the sheet, the buffer is full): that one takes the long way */
static int segs_again(const GpuCmd *c, Tex *t, int k, int eye, bool shifted)
{
	C2dBuffers *b = &__C2Di_Context;
	if (!run.on || !run.plain || c->field != 0 || c->blend != currentBlend || c->smooth || c->c != 0 || !(c->d > 0) || t->narrow || b->vtxPos != run.vtx || b->idxPos != run.idx ||
		c->tint[0] != run.tint[0] || c->tint[1] != run.tint[1] || c->tint[2] != run.tint[2] || c->tint[3] != run.tint[3]) {
		return k;
	}
	u32 at = b->vtxPos, ix = b->idxPos;
	float first[8];
	memcpy(first, b->vtx + run.firstAt * 8, sizeof first);
	int begun = k, page = -1;
	float px0 = 0, py0 = 0, px1 = 0, py1 = 0, ox = 0, oy = 0, iw = 0, ih = 0;
	for (const GpuSeg *g = &Gpu_list.segs[c->seg0 + k]; k < c->segN; k++, g++) {
		if (g->b != 0 || g->drop != 0 || !(g->a > 0) || !(g->sw > 0) || !(g->sh > 0) || at + 4 > b->vtxSize || ix + 6 > b->idxSize) {
			break;
		}
		if (page < 0 || g->sx < px0 || g->sy < py0 || g->sx + g->sw > px1 || g->sy + g->sh > py1) {
			int col = 0, row = 0;
			while (col + 1 < t->cols && g->sx >= t->colX[col + 1])
				col++;
			while (row + 1 < t->rows && g->sy >= t->rowY[row + 1])
				row++;
			page = row * t->cols + col;
			if (tex_of(t, page) != run.tex) {
				break;
			}
			const Page *pg = &t->page[page];
			px0 = t->colX[col], py0 = t->rowY[row];
			px1 = col == t->cols - 1 ? px0 + (float)pg->pw : t->colX[col + 1], py1 = row == t->rows - 1 ? py0 + (float)pg->ph : t->rowY[row + 1];
			ox = px0 - (float)pg->xo, oy = py0 - (float)pg->yo;
			iw = 1.0f / (float)pg->tw, ih = 1.0f / (float)pg->th; /* powers of two: exact */
			if (g->sx < px0 || g->sy < py0 || g->sx + g->sw > px1 || g->sy + g->sh > py1) {
				break; /* across two pages */
			}
		}
		float u = g->sx - ox, v = g->sy - oy;
		float x = g->a * g->sx + g->tx + (shifted && eye ? (float)g->dx : 0), y = c->d * g->sy + g->ty;
		strip_quad(b->vtx + at * 8, first, x, y, x + g->sw * g->a, y + g->sh * c->d, u * iw, 1.0f - v * ih, (u + g->sw) * iw, 1.0f - (v + g->sh) * ih);
		u16 *i = b->idx + ix;
		i[0] = (u16)at, i[1] = (u16)(at + 2), i[2] = (u16)(at + 1), i[3] = (u16)(at + 1), i[4] = (u16)(at + 2), i[5] = (u16)(at + 3);
		at += 4, ix += 6;
	}
	run.vtx = b->vtxPos = at;
	run.idx = b->idxPos = ix;
	profQuads[profEye] += (uint32_t)(k - begun);
	return k;
}

static void set_filter(C3D_Tex *tex, bool *state, bool smooth)
{
	if (*state == smooth) {
		return;
	}
	C2D_Flush();
	C3D_TexSetFilter(tex, smooth ? GPU_LINEAR : GPU_NEAREST, smooth ? GPU_LINEAR : GPU_NEAREST);
	if (tex == boundTex) {
		C3D_TexBind(0, tex); /* the unit is told of the filter at a bind, and citro2d binds only when the texture changes */
	}
	*state = smooth;
}

static void quad_target(Target *t, float ox, float oy, const GpuCmd *c, float dx, const Place *pl)
{
	set_filter(&t->tex, &t->smooth, c->smooth || (fieldNow != NULL && !fieldNow->f.crisp));
	quad(&t->tex, t->tw, t->th, ox, oy, c, dx, pl);
}

/* a source rectangle may span several pages: one quad per page piece */
static void quad_tex(Tex *t, const GpuCmd *c, float dx, const Place *pl)
{
	for (int r = 0; r < t->rows; r++)
		for (int k = 0; k < t->cols; k++) {
			float px0 = t->colX[k], px1 = t->colX[k + 1], py0 = t->rowY[r], py1 = t->rowY[r + 1];
			/* past the bitmap's edge: the last page's texture (its transparent padding), not further: a page
			   that is filled to its edge would repeat its last pixels there (clamped), Flash clips */
			Page *last = &t->page[r * t->cols + k];
			if (k == t->cols - 1) {
				px1 = px0 + (t->narrow ? (float)t->w : (float)last->pw);
			}
			if (r == t->rows - 1) {
				py1 = py0 + (float)last->ph;
			}
			float x0 = fmaxf(c->sx, px0), x1 = fminf(c->sx + c->sw, px1);
			float y0 = fmaxf(c->sy, py0), y1 = fminf(c->sy + c->sh, py1);
			if (x1 <= x0 || y1 <= y0) {
				continue;
			}
			GpuCmd piece = *c;
			piece.sx = x0, piece.sw = x1 - x0, piece.sy = y0, piece.sh = y1 - y0;
			Page *pg = &t->page[r * t->cols + k];
			C3D_Tex *tex = tex_of(t, r * t->cols + k);
			if (t->sparse && (!pg->ok || pg->tex.data == NULL)) {
				continue; /* outside the clip, transparent, or no memory for it */
			}
			Page there;
			if (t->edge) { /* (a picture cut for the right eye's shape, or after a change of state) */
				Shared *s = edge_spot(t, boundTex, &there.xo, &there.yo);
				there.tw = there.th = s->side, there.pw = pg->pw, there.ph = pg->ph;
				tex = &s->tex, pg = &there;
				lastEdge = tex;
			}
			if (t->shared == NULL) {
				set_filter(tex, &t->page[t->folded ? 0 : r * t->cols + k].smooth, c->smooth || (fieldNow != NULL && !fieldNow->f.crisp));
			}
			quadNarrow = t->narrow;
			quadInset = t->shared != NULL && !t->edge && (c->b != 0 || c->c != 0);
			quadEdge = t->edge;
			quadShared = t->shared != NULL;
			quadSmoothClamp = false;
			/* (not for a picture with its edge pixels once more around it, edge_fill: nothing strange is read there, and the
			   clamp stretches a picture by up to half a texel at each side: a small one looked a quarter of a pixel off, and
			   the same picture in a larger bitmap did not, 2026-12-17) */
			if (c->smooth && !t->narrow && !t->sparse && !t->edge && (t->shared != NULL || t->w < pg->pw || t->h < pg->ph || t->cols > 1 || t->rows > 1)) {
				float pageW = (k == t->cols - 1 ? (float)t->w : t->colX[k + 1]) - px0;
				float pageH = (r == t->rows - 1 ? (float)t->h : t->rowY[r + 1]) - py0;
				if (pageW >= 1.0f && pageH >= 1.0f) {
					quadSmoothClamp = true;
					quadClampL = ((float)pg->xo + 0.5f) / (float)pg->tw;
					quadClampR = ((float)pg->xo + pageW - 0.5f) / (float)pg->tw;
					quadClampT = 1.0f - ((float)pg->yo + 0.5f) / (float)pg->th;
					quadClampB = 1.0f - ((float)pg->yo + pageH - 0.5f) / (float)pg->th;
				}
			}
			if (t->narrow == 2) {
				/* Keep the outer pixels and their bilinear neighbours at
				   original scale. Stretch only the identical middle. */
				const float cut[4] = {0, 2, t->w - 2, t->w};
				for (int i = 0; i < 3; i++) {
					float left = fmaxf(x0, cut[i]), right = fminf(x1, cut[i + 1]);
					if (right > left) {
						quadNarrow = i == 1;
						piece.sx = left, piece.sw = right - left;
						quad(tex, pg->tw, pg->th, i == 2 ? t->w - NARROW : 0, 0, &piece, dx, pl);
					}
				}
			} else {
				quad(tex, pg->tw, pg->th, px0 - (float)pg->xo, py0 - (float)pg->yo, &piece, dx, pl);
			}
			quadNarrow = quadInset = quadSmoothClamp = quadEdge = quadShared = false;
		}
}

/* GPUCMD_TRI: A TEXTURED TRIANGLE (flash/gpu.h; Papervision3D's faces). It goes through citro2d's quad: the first of a run is
   a quad of the picture put in place by C2D_DrawImage (texture, blend, tint) and its four vertices are then written over: the
   three corners and the second one again, so that the quad's second triangle has no area. The next ones of the same texture,
   blend and place are written behind it, as quad_again does for pictures. A large picture lies in several pages (textures, or
   squares of it that are seen: sparse): the triangle is cut to the pages it is in, in the picture's own pixels, and a piece is
   drawn from each. It is cut to what the scissor shows first, so that a sparse picture needs only the squares that are seen.
   Not drawn: a picture of one row of pages (folded), one that is a single colour a row (narrow). */
static bool tri_source(const BitmapData *bd)
{
	return bd->width > 0 && bd->height > 0 && !bd->gpuSurface && !bd->gpuView && (bd->width <= PAGE || bd->height > PAGE / 2);
}

/* one triangle of page (r, k) of t: uv its corners in picture pixels, pos where they go on the render target */
static void tri_piece(Tex *t, int r, int k, float uv[3][2], float pos[3][2], const GpuCmd *c, const Place *pl)
{
	int page = r * t->cols + k;
	const Page *pg = &t->page[page];
	if (t->sparse && (!pg->ok || pg->tex.data == NULL)) {
		return; /* outside the clip, transparent, or no memory for it */
	}
	C3D_Tex *tex = tex_of(t, page);
	float px0 = t->colX[k], py0 = t->rowY[r];
	float iw = 1.0f / (float)pg->tw, ih = 1.0f / (float)pg->th; /* powers of two */
	/* a shared texture holds other pictures right beside this one: its corners are read a hair inside it (TURNED_INSET) */
	float in = t->shared != NULL ? TURNED_INSET : 0, ku = ((float)t->w - 2 * in) / (float)t->w, kv = ((float)t->h - 2 * in) / (float)t->h;
	float st[3][2];
	for (int j = 0; j < 3; j++) {
		float u = t->shared != NULL ? in + uv[j][0] * ku : uv[j][0], v = t->shared != NULL ? in + uv[j][1] * kv : uv[j][1];
		st[j][0] = (u - px0 + (float)pg->xo) * iw, st[j][1] = 1.0f - (v - py0 + (float)pg->yo) * ih;
	}
	C2dBuffers *b = &__C2Di_Context;
	u32 at = b->vtxPos, ix = b->idxPos;
	bool again = run.on && tex == run.tex && c->blend == currentBlend && place_same(pl) && at == run.vtx && ix == run.idx &&
		at + 4 <= b->vtxSize && ix + 6 <= b->idxSize;
	float *q;
	if (again) {
		q = b->vtx + at * 8;
		strip_quad(q, b->vtx + run.firstAt * 8, 0, 0, 0, 0, 0, 0, 0, 0); /* z, blend and colour of the run */
		profQuads[profEye]++;
		if (c->tint[0] != run.tint[0] || c->tint[1] != run.tint[1] || c->tint[2] != run.tint[2] || c->tint[3] != run.tint[3]) {
			float ta = c->tint[3] * pl->tint[3];
			u32 color = C2D_Color32f(c->tint[0] * pl->tint[0] * ta, c->tint[1] * pl->tint[1] * ta, c->tint[2] * pl->tint[2] * ta, ta);
			for (int n = 0; n < 4; n++)
				memcpy(&q[8 * n + 7], &color, 4);
			memcpy(run.tint, c->tint, sizeof run.tint);
			run.firstAt = at;
		}
		u16 *i = b->idx + ix;
		i[0] = (u16)at, i[1] = (u16)(at + 2), i[2] = (u16)(at + 1), i[3] = (u16)(at + 1), i[4] = (u16)(at + 2), i[5] = (u16)(at + 3);
		run.vtx = b->vtxPos = at + 4;
		run.idx = b->idxPos = ix + 6;
	} else {
		/* a quad of one pixel of this page, as a picture is drawn: it puts the texture, blend and tint in place */
		if (t->shared == NULL) {
			set_filter(tex, &t->page[t->folded ? 0 : page].smooth, false);
		}
		GpuCmd q0;
		memset(&q0, 0, sizeof q0);
		q0.op = GPUCMD_IMAGE, q0.blend = c->blend;
		q0.sx = px0, q0.sy = py0, q0.sw = q0.sh = 1, q0.a = q0.d = 1;
		memcpy(q0.tint, c->tint, sizeof q0.tint);
		room(1);
		at = b->vtxPos, ix = b->idxPos;
		quadNarrow = quadInset = quadEdge = quadSmoothClamp = false;
		quadShared = t->shared != NULL;
		boundTex = tex;
		quad(tex, pg->tw, pg->th, px0 - (float)pg->xo, py0 - (float)pg->yo, &q0, 0, pl);
		quadShared = false;
		if (b->vtxPos != at + 4 || b->idxPos != ix + 6 || known <= 0) {
			static bool said;
			if (b->vtxPos >= at && b->idxPos >= ix) {
				b->vtxPos = at, b->idxPos = ix; /* not the quad we know: nothing of it stays (nothing was sent yet) */
			}
			run.on = false;
			if (!said) {
				said = true;
				Port_note("GPU: a triangle's quad was not written as expected: not drawn");
			}
			return;
		}
		q = b->vtx + at * 8;
	}
	for (int j = 0; j < 3; j++) {
		float *p = q + 8 * j;
		p[0] = pos[j][0], p[1] = pos[j][1], p[3] = st[j][0], p[4] = st[j][1];
	}
	memcpy(q + 24, q + 8, 5 * sizeof *q); /* the fourth: the second corner again (x, y, z, u, v) */
	t->usedFrame = renderFrame;
}

/* the pictures that had no room for a texture in this frame: not asked again for each of their triangles (Big Pixel Racing's
   title, a city of 1300 triangles: 8% of its frame, Azahar, 2026-12-22) */
#define TRI_NO_ROOM 32
static struct { const BitmapData *bd; uint32_t frame; } triNoRoom[TRI_NO_ROOM];
static inline int tri_no_room_at(const BitmapData *bd)
{
	return (int)(((uint32_t)(uintptr_t)bd >> 4) * 2654435761u >> 27);
}

static void tri_cmd(const GpuCmd *c, float dx, const Place *pl)
{
	BitmapData *bd = c->src;
	if (bd == NULL || !tri_source(bd)) {
		return;
	}
	int noRoom = tri_no_room_at(bd);
	if (triNoRoom[noRoom].bd == bd && triNoRoom[noRoom].frame == renderFrame && bd->gpu == NULL) {
		return;
	}
	static bool said;
	if (!buffers_known() || known < 0) {
		if (!said) {
			said = true;
			Port_note("GPU: triangles need citro2d's quads as it writes them: not drawn");
		}
		return;
	}
	float det = c->a * c->d - c->b * c->c;
	if (!(fabsf(det) > 1e-12f)) {
		return;
	}
	float idet = 1.0f / det;
	/* the corners, cut to what the scissor shows (a little more: its edge is the GPU's) */
	float cut[2][12][2];
	int from = 0, n = 3;
	for (int j = 0; j < 3; j++)
		cut[0][j][0] = c->tri[2 * j], cut[0][j][1] = c->tri[2 * j + 1];
	if (clipNow.on) {
		float x0 = (clipNow.x0 - 2 - pl->ox) / pl->scale - dx, x1 = (clipNow.x1 + 2 - pl->ox) / pl->scale - dx;
		float y0 = (clipNow.y0 - 2 - pl->oy) / pl->scale, y1 = (clipNow.y1 + 2 - pl->oy) / pl->scale;
		bool inside = true;
		for (int j = 0; j < 3; j++) {
			inside = inside && cut[0][j][0] >= x0 && cut[0][j][0] <= x1 && cut[0][j][1] >= y0 && cut[0][j][1] <= y1;
		}
		if (!inside) {
			n = Gpu_polyCut(cut[from], n, cut[1 - from], 0, x0, 1), from = 1 - from;
			n = n > 0 ? Gpu_polyCut(cut[from], n, cut[1 - from], 0, x1, -1) : 0, from = 1 - from;
			n = n > 0 ? Gpu_polyCut(cut[from], n, cut[1 - from], 1, y0, 1) : 0, from = 1 - from;
			n = n > 0 ? Gpu_polyCut(cut[from], n, cut[1 - from], 1, y1, -1) : 0, from = 1 - from;
		}
		if (n < 3) {
			return; /* none of it is seen */
		}
	}
	/* where the corners are in the picture, and the part of it they span */
	float uv[12][2], lo[2] = {INFINITY, INFINITY}, hi[2] = {-INFINITY, -INFINITY};
	for (int j = 0; j < n; j++) {
		float px = cut[from][j][0] - c->tx, py = cut[from][j][1] - c->ty;
		uv[j][0] = (c->d * px - c->c * py) * idet, uv[j][1] = (c->a * py - c->b * px) * idet;
		for (int a = 0; a < 2; a++) {
			lo[a] = uv[j][a] < lo[a] ? uv[j][a] : lo[a], hi[a] = uv[j][a] > hi[a] ? uv[j][a] : hi[a];
		}
	}
	float bw = (float)bd->width, bh = (float)bd->height;
	float box[4] = {fmaxf(lo[0], 0), fmaxf(lo[1], 0), fminf(hi[0], bw), fminf(hi[1], bh)};
	if (box[2] < box[0] || box[3] < box[1]) {
		return;
	}
	blend(c->blend);
	wantSmooth = false, wantBox = box;
	triangleTexture = true;
	Tex *t = texture_as(bd, form_of(c->blend));
	triangleTexture = false;
	wantBox = NULL;
	if (t == NULL) {
		AS3_SKIP_ROOT_ONCE(triNoRoom);
		triNoRoom[noRoom].bd = bd, triNoRoom[noRoom].frame = renderFrame;
	}
	if (t == NULL || t->folded || t->narrow || t->edge) {
		return;
	}
	for (int r = 0; r < t->rows; r++) {
		for (int k = 0; k < t->cols; k++) {
			float x0 = t->colX[k], x1 = t->colX[k + 1], y0 = t->rowY[r], y1 = t->rowY[r + 1];
			float poly[2][12][2];
			int m = n, side = 0;
			if (t->cols * t->rows > 1) {
				if (box[2] < x0 || box[0] > x1 || box[3] < y0 || box[1] > y1) {
					continue;
				}
				memcpy(poly[0], uv, sizeof(float) * 2 * (size_t)n);
				m = Gpu_polyCut(poly[side], m, poly[1 - side], 0, x0, 1), side = 1 - side;
				m = m > 0 ? Gpu_polyCut(poly[side], m, poly[1 - side], 0, x1, -1) : 0, side = 1 - side;
				m = m > 0 ? Gpu_polyCut(poly[side], m, poly[1 - side], 1, y0, 1) : 0, side = 1 - side;
				m = m > 0 ? Gpu_polyCut(poly[side], m, poly[1 - side], 1, y1, -1) : 0, side = 1 - side;
			} else {
				memcpy(poly[0], uv, sizeof(float) * 2 * (size_t)n);
			}
			for (int f = 1; f + 1 < m; f++) { /* a fan of triangles */
				float tu[3][2] = {{poly[side][0][0], poly[side][0][1]}, {poly[side][f][0], poly[side][f][1]},
					{poly[side][f + 1][0], poly[side][f + 1][1]}};
				float pos[3][2];
				for (int j = 0; j < 3; j++) {
					float x = c->a * tu[j][0] + c->c * tu[j][1] + c->tx + dx, y = c->b * tu[j][0] + c->d * tu[j][1] + c->ty;
					pos[j][0] = pl->ox + x * pl->scale, pos[j][1] = pl->oy + y * pl->scale;
				}
				tri_piece(t, r, k, tu, pos, c, pl);
			}
		}
	}
}

static const PortView *view_of(const BitmapData *buffer)
{
	for (int i = 0; i < Port_viewCount; i++)
		if (Port_views[i].buffer == buffer) {
			return &Port_views[i];
		}
	return NULL;
}

/* command c's piece k (a command with strips: strip k, its own stereo shift when `shifted`; else c itself) */
static inline const GpuCmd *piece_of(const GpuCmd *c, int k, float dx, bool shifted, int eye, GpuCmd *buf, float *outDx)
{
	if (c->segN <= 0) {
		*outDx = dx;
		return c;
	}
	*buf = Gpu_segCmd(&Gpu_list, c, k);
	buf->smooth = c->smooth;
	*outDx = shifted && eye ? buf->dx : 0;
	return buf;
}

/* The common case after citro2d has written and verified the first strip. A plain
   surface needs no place transform. Reuse its first vertex in cached memory, and
   publish the new buffer positions once per run. Stop before any exceptional piece. */
static int plain_strips(const GpuCmd *c, int k, u32 firstAt, float iw, float ih, bool shift)
{
	C2dBuffers *b = &__C2Di_Context;
	u32 at = b->vtxPos, ix = b->idxPos;
	float first[8];
	memcpy(first, b->vtx + firstAt * 8, sizeof first);
	int start = k;
	for (const GpuSeg *g = &Gpu_list.segs[c->seg0 + k]; k < c->segN; k++, g++) {
		if (g->b != 0 || !(g->a > 0) || !(g->sw > 0) || !(g->sh > 0) || at + 4 > b->vtxSize || ix + 6 > b->idxSize) {
			break;
		}
		float x = g->a * g->sx + g->tx + (shift ? (float)g->dx : 0), y = c->d * g->sy + g->ty;
		strip_quad(b->vtx + at * 8, first, x, y, x + g->sw * g->a, y + g->sh * c->d,
			g->sx * iw, 1.0f - g->sy * ih, (g->sx + g->sw) * iw, 1.0f - (g->sy + g->sh) * ih);
		if (g->drop != 0) {
			strip_drop(b->vtx + at * 8, g->drop, ih);
		}
		u16 *index = b->idx + ix;
		index[0] = (u16)at, index[1] = (u16)(at + 2), index[2] = (u16)(at + 1);
		index[3] = (u16)(at + 1), index[4] = (u16)(at + 2), index[5] = (u16)(at + 3);
		at += 4, ix += 6;
	}
	b->vtxPos = at;
	b->idxPos = ix;
	profQuads[profEye] += (uint32_t)(k - start);
	return k;
}

/* the strips of command c (segN > 0) from target t whose pixel (0,0) is source pixel (ox,oy): what every
   strip shares (filter, tint, texture) is set up once, with the same arithmetic as quad() (the same picture, float
   for float). The first strip goes through C2D_DrawImage, which puts the texture and the state in place; the others
   are written next to it in citro2d's vertex buffer, after a check that the first one is there as strip_quad would
   have written it (another citro2d: all strips through C2D_DrawImage, as before). Through C2D_DrawImage a strip
   cost 1.6 us, 3200 strips a frame in KingdomGen with 3D (Azahar, 2026-12-03). A strip that is turned (its b or the
   command's c not 0) or mirrored, or a narrow texture, takes the general path. */
static void strips_target(Target *t, float ox, float oy, const GpuCmd *c, const Place *pl, int eye, bool shifted)
{
	set_filter(&t->tex, &t->smooth, c->smooth);
	float iw = 1.0f / (float)t->tw, ih = 1.0f / (float)t->th; /* powers of two: exact */
	float ta = c->tint[3] * pl->tint[3];
	C2D_ImageTint tint;
	C2D_PlainImageTint(&tint, C2D_Color32f(c->tint[0] * pl->tint[0] * ta, c->tint[1] * pl->tint[1] * ta, c->tint[2] * pl->tint[2] * ta, ta), 1.0f);
	Tex3DS_SubTexture sub;
	C2D_Image image = {&t->tex, &sub};
	room((u32)c->segN < GPU3DS_MAX_OBJECTS ? (u32)c->segN : GPU3DS_MAX_OBJECTS);
	boundTex = &t->tex;
	C2dBuffers *b = &__C2Di_Context;
	bool direct = false, tried = !buffers_known();
	u32 firstAt = 0;
	const GpuSeg *g = &Gpu_list.segs[c->seg0];
	for (int k = 0; k < c->segN; k++, g++) {
		float dx = shifted && eye ? (float)g->dx : 0;
		if (g->b != 0 || c->c != 0 || quadNarrow) {
			GpuCmd q = Gpu_segCmd(&Gpu_list, c, k);
			q.smooth = c->smooth;
			quad(&t->tex, t->tw, t->th, ox, oy, &q, dx, pl);
			continue;
		}
		if (g->sw <= 0 || g->sh <= 0) {
			continue;
		}
		profQuads[profEye]++;
		float u = g->sx - ox, v = g->sy - oy;
		float u0 = u * iw, v0 = 1.0f - v * ih, u1 = (u + g->sw) * iw, v1 = 1.0f - (v + g->sh) * ih;
		float scaleX = g->a, scaleY = c->d;
		float x = g->a * g->sx + c->c * g->sy + g->tx + dx, y = g->b * g->sx + c->d * g->sy + g->ty;
		if (scaleX < 0) {
			x += g->sw * scaleX;
		}
		if (scaleY < 0) {
			y += g->sh * scaleY;
		}
		float px = pl->ox + x * pl->scale, py = pl->oy + y * pl->scale, pw = g->sw * scaleX * pl->scale, ph = g->sh * scaleY * pl->scale;
		bool plain = pw > 0 && ph > 0;
		if (direct && plain) {
			u32 at = b->vtxPos, ix = b->idxPos;
			if (at + 4 > b->vtxSize || ix + 6 > b->idxSize) {
				direct = tried = false; /* the buffer starts again: the next first strip through C2D_DrawImage */
				k--, g--;
				profQuads[profEye]--;
				room(1);
				if (b->vtxPos + 4 > b->vtxSize) {
					return; /* (no new frame can begin here: presenting) */
				}
				continue;
			}
			strip_quad(b->vtx + at * 8, b->vtx + firstAt * 8, px, py, px + pw, py + ph, u0, v0, u1, v1);
			strip_drop(b->vtx + at * 8, g->drop, ih);
			u16 *i = b->idx + ix;
			i[0] = (u16)at, i[1] = (u16)(at + 2), i[2] = (u16)(at + 1), i[3] = (u16)(at + 1), i[4] = (u16)(at + 2), i[5] = (u16)(at + 3);
			b->vtxPos = at + 4;
			b->idxPos = ix + 6;
			continue;
		}
		float mid = g->drop != 0 ? (floorf(g->sy + g->drop / 2 + 0.5f) - g->sy) * ih : 0; /* (flat: the row at its middle) */
		v0 -= mid, v1 -= mid;
		sub = (Tex3DS_SubTexture){(u16)g->sw, (u16)g->sh, u0, v0, u1, v1};
		C2D_DrawParams params = {{px, py, pw, ph}, {0, 0}, 0.5f, 0};
		u32 at = b->vtxPos, ix = b->idxPos;
		bool drawn = C2D_DrawImage(image, &params, &tint);
		if (!tried && drawn && plain) {
			tried = true;
			float want[32];
			strip_quad(want, b->vtx + at * 8, px, py, px + pw, py + ph, u0, v0, u1, v1);
			const u16 *i = b->idx + ix;
			direct = b->vtxPos == at + 4 && b->idxPos == ix + 6 && memcmp(want, b->vtx + at * 8, sizeof want) == 0 && i[0] == at &&
				i[1] == at + 2 && i[2] == at + 1 && i[3] == at + 1 && i[4] == at + 2 && i[5] == at + 3;
			firstAt = at;
			if (direct && g->drop != 0) {
				strip_quad(b->vtx + at * 8, want, px, py, px + pw, py + ph, u0, v0 + mid, u1, v1 + mid);
				strip_drop(b->vtx + at * 8, g->drop, ih);
			}
			if (direct && k + 1 < c->segN && ox == 0 && oy == 0 && pl->ox == 0 && pl->oy == 0 && pl->scale == 1 && c->d > 0) {
				k = plain_strips(c, k + 1, firstAt, iw, ih, shifted && eye) - 1;
				g = &Gpu_list.segs[c->seg0 + k];
			}
			static bool said;
			if (!direct && !said) {
				said = true;
				Port_note("GPU: citro2d writes its quads in another way: strips one by one");
			}
		}
	}
}

/* draws the picture of command c (whatever its source is). A command with strips (GpuCmd segN: a
   DisplacementMapFilter) finds its source, blend and filter once and draws every strip in one loop: ~1300
   commands of their own were looked up and set up one by one (Kingdom's water, 2026-11-27). shifted: dx is
   the right eye's shift of the command (its strips have their own) */
static void image_now(const GpuCmd *c, float dx, const Place *pl, int eye, bool shifted);
static bool overlay_now(const GpuCmd *c, float dx, const Place *pl, int eye);
static void image(const GpuCmd *c, float dx, const Place *pl, int eye, bool shifted)
{
	if (c->src == NULL) {
		return;
	}
	GpuCmd own;
	if (c->blend == GPUBLEND_OVERLAY && overlay_now(c, dx, pl, eye)) {
		return;
	}
	if (c->blend == GPUBLEND_HARDLIGHT && c->segN == 0 && !has_offset(c)) { /* ADAPTATION: strips and offsets as "overlay", in one draw */
		own = *c;
		own.blend = BLEND_HARD_DARK;
		image(&own, dx, pl, eye, shifted);
		own.blend = BLEND_HARD_LIGHT;
		image(&own, dx, pl, eye, shifted);
		return;
	}
	if (eye != 0 && c->right != NULL) { /* a picture in relief (Stereo_picture) */
		own = Gpu_rightCmd(c);
		c = &own;
	}
	fieldNow = eye != 0 && shifted && c->field != 0 ? &Gpu_list.fields[c->field - 1] : NULL;
	int was = prof_to(c->segN > 0 ? PROF_STRIPS : profSlot);
	if (c->segN > 0) {
		profCmds[profEye][PROF_STRIPS] += (uint32_t)c->segN;
	}
	image_now(c, dx, pl, eye, shifted);
	fieldNow = NULL;
	prof_to(was);
}

static void image_now(const GpuCmd *c, float dx, const Place *pl, int eye, bool shifted)
{
	if (pl->scale != 1 || pl->ox != 0 || pl->oy != 0 || pl->tint[0] != 1 || pl->tint[1] != 1 || pl->tint[2] != 1 || pl->tint[3] != 1) {
		run.on = false; /* (segs_again writes the numbers of a plain place) */
	}
	blend(c->blend);
	int n = c->segN > 0 ? c->segN : 1;
	GpuCmd buf;
	float d;
	if (c->src->gpuSurface) {
		/* a whole picture (a game's canvas) shown at a size that is not a whole multiple: smooth, so
		   small text stays readable. Not for sprites from sheets: their neighbours would bleed in. */
		float k = sqrtf(c->a * c->a + c->b * c->b) * pl->scale;
		GpuCmd smooth;
		if (!c->smooth && k != floorf(k)) {
			smooth = *c;
			smooth.smooth = 1;
			c = &smooth;
		}
		Target *s = surface_of(c->src, false);
		if (s != NULL) {
			surfaceForm = form_of(c->blend);
			if (c->segN > 0) {
				strips_target(s, 0, 0, c, pl, eye, shifted);
			} else {
				quad_target(s, 0, 0, c, dx, pl);
			}
			surfaceForm = TEXEL_PLAIN;
			Gpu3ds_diag[3]++;
		} else if (c->src->gpuSeed && BitmapData_pixelsNow(c->src) != NULL) {
			/* just became a surface and nothing was drawn into it yet: its CPU pixels */
			if (c->smooth) {
				c->src->gpuWhole = true; /* not cut into pieces: seams (see PAGE) */
			}
			Tex *t = texture(c->src);
			if (t != NULL) {
				for (int i = 0; i < n; i++) {
					const GpuCmd *q = piece_of(c, i, dx, shifted, eye, &buf, &d);
					quad_tex(t, q, d, pl);
				}
			}
		} else {
			Gpu3ds_diag[0]++;
		}
	} else if (c->src->gpuView) {
		/* a camera's own picture as the source: its rectangle of the scene (unzoomed cameras only) */
		const PortView *v = view_of(c->src);
		if (v != NULL) {
			if (c->segN > 0) {
				strips_target(&scene[eye], -v->x, -v->y, c, pl, eye, shifted);
			} else {
				quad_target(&scene[eye], -v->x, -v->y, c, dx, pl);
			}
		}
	} else {
		GpuCmd smooth;
		if (c->src->stageCanvas && !c->smooth && c->src->width * c->src->height >= 16384) {
			/* the same canvas while it is a CPU bitmap (its first frames, or one the game writes by pixel) looks the same */
			float k = sqrtf(c->a * c->a + c->b * c->b) * pl->scale;
			if (k != floorf(k)) {
				smooth = *c;
				smooth.smooth = 1;
				c = &smooth;
			}
		}
		GpuCmd small;
		const int folds = half_wanted(c, pl->scale);
		Tex *halved = folds > 0 ? c->src->gpuHalf : NULL;
		const int half = halved != NULL && halved->half < folds && halved->form == form_of(c->blend) ? halved->half : folds;
		if (half > 0) { /* the same place on the target, from the smaller picture */
			const float less = 1.0f / (float)(1 << half), more = (float)(1 << half);
			small = *c;
			small.sx *= less, small.sy *= less, small.sw *= less, small.sh *= less;
			small.a *= more, small.b *= more, small.c *= more, small.d *= more;
			c = &small;
		}
		/* what must be uploaded, and a large picture: only what the clip shows of it */
		float box[4], one[4];
		const Tex *had = c->src->gpu;
		bool look = clipNow.on && (half > 0 || had == NULL || had->sparse || c->src->gpuGen != c->src->gen), any = !look;
		for (int i = 0; i < n && look; i++) {
			const GpuCmd *q = piece_of(c, i, dx, shifted, eye, &buf, &d);
			float more = fieldNow != NULL ? 32 : 0; /* (as far as a shape may bring something in) */
			if (Gpu_sourceBox(q, d, pl->ox, pl->oy, pl->scale, clipNow.x0 - more, clipNow.y0, clipNow.x1 + more, clipNow.y1, one)) {
				for (int k = 0; k < 2; k++) {
					box[k] = any ? fminf(box[k], one[k]) : one[k];
					box[k + 2] = any ? fmaxf(box[k + 2], one[k + 2]) : one[k + 2];
				}
				any = true;
			}
		}
		if (!any) {
			return;
		}
		wantSmooth = c->smooth != 0;
		wantBox = look ? box : NULL;
		wantSheet = TileSide_sheet(c->src->width >> half, c->src->height >> half, c->sw, c->sh, c->segN);
		Tex *t = half > 0 ? texture_half(c->src, form_of(c->blend), half) : texture_as(c->src, form_of(c->blend));
		wantBox = NULL, wantSmooth = wantSheet = false;
		if (t != NULL) {
			for (int i = 0; i < n; i++) {
				if (c->segN > 0) { /* the first one puts the texture and the state in place, the others follow it */
					i = segs_again(c, t, i, eye, shifted);
					if (i >= n) {
						break;
					}
				}
				const GpuCmd *q = piece_of(c, i, dx, shifted, eye, &buf, &d);
				quad_tex(t, q, d, pl);
			}
		}
	}
}

static Target copyT;
static Target *cur; /* the render target in use: switching is expensive, so only on a change */

/* "overlay" is "hardlight" with the two pictures exchanged: the source takes the place of what is below it, and that is
   drawn over it as "hardlight", from a copy. A source with alpha a is put as s * a + (1 - a) / 2: over the half the picture
   below comes out as it is, and the blend is linear in s. false (turned, strips, the right eye's bent pictures, no copy):
   2 * s * d, right where the picture below is darker than half */
static bool overlay_now(const GpuCmd *c, float dx, const Place *pl, int eye)
{
	static const Place plain = {0, 0, 1, {1, 1, 1, 1}};
	Target *dst = cur;
	if (dst == NULL || dst->target == NULL || dst->target != drawingInto || copyT.target == NULL || dst->tw > copyT.tw || dst->rows > copyT.rows ||
		c->segN > 0 || has_offset(c) || c->b != 0 || c->c != 0 || !(c->a > 0) || !(c->d > 0) || (eye != 0 && (c->field != 0 || c->right != NULL))) {
		return false;
	}
	float x0 = pl->ox + (c->a * c->sx + c->tx + dx) * pl->scale, y0 = pl->oy + (c->d * c->sy + c->ty) * pl->scale;
	float x1 = x0 + c->sw * c->a * pl->scale, y1 = y0 + c->sh * c->d * pl->scale;
	x0 = fmaxf(x0, 0), y0 = fmaxf(y0, 0), x1 = fminf(x1, (float)dst->tw), y1 = fminf(y1, (float)dst->rows);
	if (!(x1 > x0) || !(y1 > y0)) {
		return true;
	}
	GpuCmd q = {0};
	q.op = GPUCMD_IMAGE;
	q.tint[0] = q.tint[1] = q.tint[2] = q.tint[3] = 1;
	q.sx = x0, q.sy = y0, q.sw = x1 - x0, q.sh = y1 - y0, q.a = q.d = 1;
	const bool clipped = clipNow.on, own = surfaceClip;
	const float cx0 = clipNow.x0, cy0 = clipNow.y0, cx1 = clipNow.x1, cy1 = clipNow.y1;
	begin(copyT.target);
	clip_off();
	q.blend = GPUBLEND_REPLACE;
	blend(GPUBLEND_REPLACE);
	quad_target(dst, 0, 0, &q, 0, &plain);
	begin(dst->target);
	if (clipped) {
		scissor(dst, cx0, cy0, cx1 - cx0, cy1 - cy0);
	}
	surfaceClip = own;
	GpuCmd put = *c;
	put.blend = BLEND_PUT;
	image(&put, dx, pl, eye, true);
	q.blend = BLEND_HARD_DARK;
	blend(BLEND_HARD_DARK);
	quad_target(&copyT, 0, 0, &q, 0, &plain);
	q.blend = BLEND_HARD_LIGHT;
	blend(BLEND_HARD_LIGHT);
	quad_target(&copyT, 0, 0, &q, 0, &plain);
	return true;
}

/* GPUCMD_REFLECT: the camera picture (the view's part of the scene, or a copy of it) drawn through the command's
   matrix, as an image whose source is in view pixels. The source rectangle and the matrix are scaled to
   the scene's pixels (the view is at o, k scene pixels a view pixel). The PC player drew it; here it was
   dropped, in the scene and in a surface (code scan KS-10). */
static void reflect_from(Target *src, const GpuCmd *c, float ox, float oy, float k, float dx, const Place *pl)
{
	if (src == NULL || src->target == NULL || k <= 0) {
		return;
	}
	GpuCmd q = *c;
	q.op = GPUCMD_IMAGE;
	q.sx = c->sx * k, q.sy = c->sy * k, q.sw = c->sw * k, q.sh = c->sh * k;
	q.a = c->a / k, q.b = c->b / k, q.c = c->c / k, q.d = c->d / k;
	quad_target(src, -ox, -oy, &q, dx, pl);
}

/* the scene so far -> copyT (a reflection into the scene cannot read the scene it draws into) */
static bool scene_to_copy(Target *s)
{
	static const Place plain = {0, 0, 1, {1, 1, 1, 1}};
	if (copyT.target == NULL || s->tw > copyT.tw || s->rows > copyT.rows) {
		return false;
	}
	GpuCmd q = {0};
	q.op = GPUCMD_IMAGE;
	q.tint[0] = q.tint[1] = q.tint[2] = q.tint[3] = 1;
	q.sw = (float)s->tw, q.sh = (float)s->rows, q.a = q.d = 1;
	begin(copyT.target);
	clip_off();
	blend(GPUBLEND_REPLACE);
	quad_target(s, 0, 0, &q, 0, &plain);
	return true;
}

static void draw_cmd(const GpuCmd *c, float dx, const Place *pl, int eye)
{
	if (c->op == GPUCMD_FILL) {
		room(1);
		blend(GPUBLEND_NORMAL);
		C2D_DrawRectSolid(pl->ox + (c->fx + dx) * pl->scale, pl->oy + c->fy * pl->scale, 0.5f, c->fw * pl->scale, c->fh * pl->scale,
			premul(c->color, pl));
	} else if (c->op == GPUCMD_IMAGE) {
		if (!quad_again(c, dx, pl, eye)) {
			image(c, dx, pl, eye, true);
		}
	} else if (c->op == GPUCMD_TRI) {
		if (eye && (c->fx != 0 || c->fy != 0 || c->fw != 0)) { /* a face of a 3D scene (Stereo_face) */
			GpuCmd own = Gpu_triRight(c);
			tri_cmd(&own, dx, pl);
		} else {
			tri_cmd(c, dx, pl);
		}
	} else if (c->op == GPUCMD_REFLECT) {
		reflect_from(&copyT, c, pl->ox, pl->oy, pl->scale, dx, pl); /* play() made the copy */
	}
}

/* a command that draws into a GPU surface (a tile map's buffer, FlxBloom's small picture).
   The caller has already made the surface the current render target. */
/* a bitmap that became a GPU surface (Gpu_autoSurfaces): its CPU pixels go into the new surface */
static void seed(Target *s, BitmapData *bd)
{
	static const Place plain = {0, 0, 1, {1, 1, 1, 1}};
	if (!bd->gpuSeed || BitmapData_pixelsNow(bd) == NULL) {
		return;
	}
	bd->gpuSeed = false;
	Tex *t = texture(bd);
	if (t == NULL) {
		return;
	}
	GpuCmd c;
	memset(&c, 0, sizeof c);
	c.sw = (float)bd->width, c.sh = (float)bd->height, c.a = c.d = 1;
	c.tint[0] = c.tint[1] = c.tint[2] = c.tint[3] = 1;
	blend(GPUBLEND_REPLACE);
	quad_tex(t, &c, 0, &plain);
	(void)s;
}

static void color_matrix_surface(const GpuList *list, const GpuCmd *c, Target *s);

static void surface_cmd(const GpuCmd *c, Target *s, int eye)
{
	static const Place plain = {0, 0, 1, {1, 1, 1, 1}};
	int was = prof_to(PROF_SURFACE);
	profCmds[profEye][PROF_SURFACE]++;
	if (s->fresh) { /* a new bitmap starts transparent */
		if (surfaceClip) {
			C2D_Flush();
			clip_off();
			surfaceClip = false;
		}
		blend(GPUBLEND_REPLACE);
		C2D_DrawRectSolid(0, 0, 0.5f, (float)s->tw, (float)s->rows, C2D_Color32(0, 0, 0, 0));
		s->fresh = false;
		seed(s, c->target);
	}
	if (!surfaceClip) {
		/* a bitmap ends at its edge; its texture is larger, and what was drawn past the edge stayed there. A picture
		   drawn smoothed and scaled reads half of the next row: KingdomGen's last row was one of two shades, by what
		   had piled up below the camera's picture (Azahar, 2026-12-03) */
		scissor(s, 0, 0, (float)c->target->width, (float)c->target->height);
		surfaceClip = true;
	}
	float dx = eye ? c->dx : 0; /* a surface filled again for the right eye (played_now) */
	if (c->op == GPUCMD_FILL) {
		room(1);
		if (currentBlend != GPUBLEND_NORMAL || (c->color >> 24) != 0xFF) { /* (an opaque colour replaces what is below it there too) */
			blend(GPUBLEND_REPLACE);
		}
		C2D_DrawRectSolid(c->fx + dx, c->fy, 0.5f, c->fw, c->fh, premul(c->color, &plain));
	} else if (c->op == GPUCMD_IMAGE) {
		bool cut = c->clipped != 0, shown = true;
		if (cut) { /* the draw's clip, inside the surface's own */
			float x0 = c->clipX + (eye ? c->clipDx : 0), y0 = c->clipY, x1 = x0 + c->clipW, y1 = y0 + c->clipH;
			x0 = x0 > 0 ? x0 : 0, y0 = y0 > 0 ? y0 : 0;
			x1 = x1 < (float)c->target->width ? x1 : (float)c->target->width;
			y1 = y1 < (float)c->target->height ? y1 : (float)c->target->height;
			shown = scissor(s, x0, y0, x1 - x0, y1 - y0); /* an empty clip: nothing (the box would let one pixel through) */
		}
		if (shown && c->blend == GPUBLEND_MULTIPLY && c->target->transparent) {
			GpuCmd half = *c;
			half.blend = BLEND_MULTIPLY_FIRST;
			image(&half, dx, &plain, eye, true);
			half.blend = BLEND_MULTIPLY_REST;
			image(&half, dx, &plain, eye, true);
		} else if (shown && !quad_again(c, dx, &plain, eye)) {
			image(c, dx, &plain, eye, true);
		} /* (strips have shifts of their own: without them KingdomGen's water, which a
			                                    translated game draws into its canvas, had no depth, 2026-12-03) */
		if (cut) {
			scissor(s, 0, 0, (float)c->target->width, (float)c->target->height);
		}
	} else if (c->op == GPUCMD_TRI) {
		if (eye && (c->fx != 0 || c->fy != 0 || c->fw != 0)) {
			GpuCmd own = Gpu_triRight(c);
			tri_cmd(&own, dx, &plain);
		} else {
			tri_cmd(c, dx, &plain);
		}
	}
	else if (c->op == GPUCMD_MATRIX) {
		color_matrix_surface(&Gpu_list, c, s);
	} else if (c->op == GPUCMD_REFLECT && Port_viewCount > 0) {
		/* the camera picture (the first view's part of the scene) into the surface */
		const PortView *v = &Port_views[0];
		blend(GPUBLEND_NORMAL);
		reflect_from(&scene[eye], c, v->x, v->y, v->scale, 0, &plain);
	}
	prof_to(was);
}

/* GPUCMD_MOSAIC: the view's rectangle of the scene is drawn 1/stride as large into `small`
   and back at full size, both with nearest sampling: squares of one colour. */
static void mosaic(const PortView *v, int eye, int stride)
{
	static const Place plain = {0, 0, 1, {1, 1, 1, 1}};
	float k = (float)stride * v->scale; /* square size in scene pixels */
	/* `small` is made once at start-up (Gpu3ds_init): making a render target while a frame is
	   drawn hangs the console (docs/PORTING_GUIDE.md, mistake 9) */
	if (k < 2 || small.target == NULL || v->w / k + 2 > small.tw || v->h / k + 2 > small.rows) {
		return;
	}
	small.fresh = false;
	GpuCmd c = {0};
	c.op = GPUCMD_IMAGE;
	c.tint[0] = c.tint[1] = c.tint[2] = c.tint[3] = 1;
	/* scene -> small. The sample point of a small pixel is the centre of its square. */
	begin(small.target);
	blend(GPUBLEND_REPLACE);
	c.sx = v->x, c.sy = v->y, c.sw = v->w, c.sh = v->h;
	c.a = c.d = 1.0f / k;
	c.tx = -v->x / k, c.ty = -v->y / k;
	quad_target(&scene[eye], 0, 0, &c, 0, &plain);
	/* small -> scene */
	begin(scene[eye].target);
	scissor(&scene[eye], v->x, v->y, v->w, v->h);
	blend(GPUBLEND_REPLACE);
	c.sx = 0, c.sy = 0, c.sw = ceilf(v->w / k), c.sh = ceilf(v->h / k);
	c.a = c.d = k;
	c.tx = v->x, c.ty = v->y;
	quad_target(&small, 0, 0, &c, 0, &plain);
	blend(GPUBLEND_NORMAL);
}

static C3D_TexEnv *env_next(int stage, GPU_COMBINEFUNC f, GPU_TEVSRC a, GPU_TEVSRC b, GPU_TEVSRC c, const float *color)
{
	C3D_TexEnv *env = C3D_GetTexEnv(stage);
	C3D_TexEnvInit(env);
	C3D_TexEnvSrc(env, C3D_RGB, a, b, c);
	C3D_TexEnvFunc(env, C3D_RGB, f);
	C3D_TexEnvColor(env, C2D_Color32f(fminf(color[0], 1), fminf(color[1], 1), fminf(color[2], 1), 1));
	return env;
}

/* Gpu_matrixPlan's matrix in one pass, all three channels (the picture is in texture 0, its quad is queued):
     stage 0: rgb / 2 + 1/2     stage 1: DOT3 with 1/2 + weight / 2 -> the grey value
     stage 2: grey * |g| / S    stage 3: rgb * own / S, plus stage 2 (below 0: stage 2 waits in the combiner's buffer)
     stage 4: minus stage 2 (then stage 5 has the offset), else minus the offsets below 0
     stage 5: plus the offsets above 0, times S
   false: offsets of both signs and a grey below 0, one stage too few */
static bool matrix_stages(const GpuMatrixPlan *p)
{
	float half[3] = {0.5f, 0.5f, 0.5f}, dot[3], grey[3], own[3], up[3], down[3], S = (float)p->scale;
	bool anyUp = false, anyDown = false;
	for (int r = 0; r < 3; r++) {
		dot[r] = 0.5f + p->weight[r] / 2;
		grey[r] = fabsf(p->grey[r]) / S, own[r] = p->own[r] / S;
		up[r] = p->bias[r] > 0 ? p->bias[r] / S : 0, down[r] = p->bias[r] < 0 ? -p->bias[r] / S : 0;
		anyUp = anyUp || up[r] > 0, anyDown = anyDown || down[r] > 0;
	}
	if (p->greyMinus && anyUp && anyDown) {
		return false;
	}
	env_next(0, GPU_MULTIPLY_ADD, GPU_TEXTURE0, GPU_CONSTANT, GPU_CONSTANT, half);
	env_next(1, GPU_DOT3_RGB, GPU_PREVIOUS, GPU_CONSTANT, GPU_PREVIOUS, dot);
	env_next(2, GPU_MODULATE, GPU_PREVIOUS, GPU_CONSTANT, GPU_PREVIOUS, grey);
	C3D_TexEnv *last;
	if (p->greyMinus) {
		/* the buffer is taken after stage 2 and read in stage 4 */
		C3D_TexEnvBufUpdate(C3D_RGB, GPU_TEV_BUFFER_WRITE_CONFIG(false, false, true, false));
		env_next(3, GPU_MODULATE, GPU_TEXTURE0, GPU_CONSTANT, GPU_PREVIOUS, own);
		env_next(4, GPU_SUBTRACT, GPU_PREVIOUS, GPU_PREVIOUS_BUFFER, GPU_PREVIOUS, half);
		last = env_next(5, anyDown ? GPU_SUBTRACT : GPU_ADD, GPU_PREVIOUS, GPU_CONSTANT, GPU_PREVIOUS, anyDown ? down : up);
	} else {
		env_next(3, GPU_MULTIPLY_ADD, GPU_TEXTURE0, GPU_CONSTANT, GPU_PREVIOUS, own);
		env_next(4, GPU_SUBTRACT, GPU_PREVIOUS, GPU_CONSTANT, GPU_PREVIOUS, down);
		last = env_next(5, GPU_ADD, GPU_PREVIOUS, GPU_CONSTANT, GPU_PREVIOUS, up);
	}
	C3D_TexEnvScale(last, C3D_RGB, p->scale == 1 ? GPU_TEVSCALE_1 : p->scale == 2 ? GPU_TEVSCALE_2 : GPU_TEVSCALE_4);
	return true;
}

/* GPUCMD_MATRIX: out = M * (r, g, b, a) + offset over the view's rectangle of the scene.
   The texture combiner has no matrix, but DOT3 is one row of it: 4 * sum over r,g,b of (a_k - 1/2) * (b_k - 1/2)
   (only r, g, b: DOT3_RGBA just writes the result to alpha too, so an offset cannot ride in alpha; the
   first version tried and Kingdom's night came out brighter instead of darker).
     stage 0: a = rgb / 2 + 1/2
     stage 1: DOT3 with b_k = 1/2 + m_k / (2S)      -> D = sum(m_k c_k) / S   (S = 1, 2 or 4: D stays <= 1)
     stage 2: D + (m_alpha + offset) / S             (ADD or SUBTRACT a constant)
     stage 3: times S (the stage scale)              -> the row, clamped to 0..1 as in Flash
   A row whose sum is below 0 before the offset is cut to 0 there (a positive offset then gives too much:
   strong saturation matrices only). One pass per colour channel writes only that channel (the write
   mask), all reading a copy of the scene taken first. Opaque scenes only (alpha = 1). The weights have
   8 bits: a matrix entry is exact to 2S/255. Kingdom's night colour (its hand port has a shader for its
   own three-step matrix; this is any matrix).
   A matrix that Gpu_matrixPlan knows takes one pass: matrix_stages above. */
/* the matrix over rectangle x, y, w, h of target `dst` (the scene, or a GPU surface) */
/* the matrix's product over the whole picture, one fill (Gpu_matrixScale). The alpha row was not done at all: Anodyne's darkness
   (its sheet's alpha set by a colorTransform) was black instead of 80 % in the first temple and stayed over the street, where
   its alpha is 0 (a player's report; Azahar, 2026-12-25) */
static void scale_into(Target *dst, float x, float y, float w, float h, const float k[4])
{
	begin(dst->target);
	scissor(dst, x, y, w, h);
	room(1);
	blend(BLEND_SCALE);
	C2D_DrawRectSolid(x, y, 0.5f, w, h, C2D_Color32f(k[0], k[1], k[2], k[3]));
	blend(GPUBLEND_NORMAL);
}

static void color_matrix_tile(const GpuList *list, const GpuCmd *c, Target *dst, float x, float y, float w, float h)
{
	static const Place plain = {0, 0, 1, {1, 1, 1, 1}};
	const Number *m = list->matrices[c->color];
	GpuCmd q = {0};
	q.op = GPUCMD_IMAGE;
	q.tint[0] = q.tint[1] = q.tint[2] = q.tint[3] = 1;
	q.sx = x, q.sy = y, q.sw = w, q.sh = h, q.a = q.d = 1;
	/* Copy this rectangle to the origin of the reusable scratch target. */
	q.tx = -x, q.ty = -y;
	begin(copyT.target);
	blend(GPUBLEND_REPLACE);
	quad_target(dst, 0, 0, &q, 0, &plain);
	/* Apply the matrix back at the original position. */
	q.sx = q.sy = 0;
	q.tx = x, q.ty = y;
	begin(dst->target);
	scissor(dst, x, y, w, h);
	blend(GPUBLEND_REPLACE);
	static const GPU_WRITEMASK masks[3] = {GPU_WRITE_RED, GPU_WRITE_GREEN, GPU_WRITE_BLUE};
	GpuMatrixPlan plan;
	bool one = false;
#ifndef PORT_MATRIX_PASSES /* -DPORT_MATRIX_PASSES: always three passes, to compare */
	if (Gpu_matrixPlan(m, &plan)) {
		quad_target(&copyT, 0, 0, &q, 0, &plain);
		one = matrix_stages(&plan);
		if (one) {
			C3D_DepthTest(false, GPU_ALWAYS, (GPU_WRITEMASK)(GPU_WRITE_RED | GPU_WRITE_GREEN | GPU_WRITE_BLUE));
			C2D_Flush();
			C3D_TexEnvBufUpdate(C3D_RGB, 0);
		}
	}
#endif
	for (int r = 0; r < 3 && !one; r++) {
		const Number *row = m + r * 5;
		float bias = (float)(row[3] + row[4] / 255.0);
		float pos = 0, big = fabsf(bias);
		for (int k = 0; k < 3; k++) {
			pos += row[k] > 0 ? (float)row[k] : 0;
			big = fmaxf(big, fabsf((float)row[k]));
		}
		big = fmaxf(big, pos); /* D = sum / S must not pass 1 */
		float S = big <= 1 ? 1 : big <= 2 ? 2 : 4;
		quad_target(&copyT, 0, 0, &q, 0, &plain);
		C3D_TexEnv *env = C3D_GetTexEnv(0);
		C3D_TexEnvInit(env);
		C3D_TexEnvSrc(env, C3D_RGB, GPU_TEXTURE0, GPU_CONSTANT, GPU_CONSTANT);
		C3D_TexEnvFunc(env, C3D_RGB, GPU_MULTIPLY_ADD);
		C3D_TexEnvSrc(env, C3D_Alpha, GPU_CONSTANT, 0, 0);
		C3D_TexEnvFunc(env, C3D_Alpha, GPU_REPLACE);
		C3D_TexEnvColor(env, C2D_Color32(128, 128, 128, 255));
		env = C3D_GetTexEnv(1);
		C3D_TexEnvInit(env);
		C3D_TexEnvSrc(env, C3D_RGB, GPU_PREVIOUS, GPU_CONSTANT, 0);
		C3D_TexEnvFunc(env, C3D_RGB, GPU_DOT3_RGB);
		C3D_TexEnvSrc(env, C3D_Alpha, GPU_PREVIOUS, 0, 0);
		C3D_TexEnvFunc(env, C3D_Alpha, GPU_REPLACE);
		C3D_TexEnvColor(env, C2D_Color32f(fminf(fmaxf(0.5f + (float)row[0] / (2 * S), 0), 1), fminf(fmaxf(0.5f + (float)row[1] / (2 * S), 0), 1),
			fminf(fmaxf(0.5f + (float)row[2] / (2 * S), 0), 1), 1));
		env = C3D_GetTexEnv(2);
		C3D_TexEnvInit(env);
		C3D_TexEnvSrc(env, C3D_RGB, GPU_PREVIOUS, GPU_CONSTANT, 0);
		C3D_TexEnvFunc(env, C3D_RGB, bias < 0 ? GPU_SUBTRACT : GPU_ADD);
		float b = fminf(fabsf(bias) / S, 1);
		C3D_TexEnvColor(env, C2D_Color32f(b, b, b, 1));
		env = C3D_GetTexEnv(3);
		C3D_TexEnvInit(env); /* REPLACE previous */
		C3D_TexEnvScale(env, C3D_RGB, S == 1 ? GPU_TEVSCALE_1 : S == 2 ? GPU_TEVSCALE_2 : GPU_TEVSCALE_4);
		for (int k = 4; k < 6; k++)
			C3D_TexEnvInit(C3D_GetTexEnv(k));
		C3D_DepthTest(false, GPU_ALWAYS, masks[r]);
		C2D_Flush();
	}
	/* citro2d's own state back (its texture combiner, the write mask) */
	C2D_Prepare();
	C3D_DepthTest(false, GPU_ALWAYS, GPU_WRITE_COLOR);
	C2D_SetTintMode(C2D_TintMult);
	currentBlend = -1;
	blend(GPUBLEND_NORMAL);
}

static void color_matrix_into(const GpuList *list, const GpuCmd *c, Target *dst, float x, float y, float w, float h)
{
	const Number *m = list->matrices[c->color];
	if (w <= 0 || h <= 0) {
		return;
	}
	float product[4];
	bool whole, scaled = Gpu_matrixScale(m, c->target != NULL && c->target->transparent, product, &whole);
	if (whole) {
		if (scaled) {
			scale_into(dst, x, y, w, h, product);
		}
		return;
	}
	if (copyT.target == NULL) {
		return;
	}
	/* A colour matrix only reads the pixel it replaces. Even a small
	   scratch buffer works: finish each disjoint tile before reusing it. */
	for (float top = y; top < y + h; top += copyT.rows) {
		float rows = fminf(y + h - top, copyT.rows);
		for (float left = x; left < x + w; left += copyT.tw) {
			color_matrix_tile(list, c, dst, left, top, fminf(x + w - left, copyT.tw), rows);
		}
	}
	if (scaled) {
		scale_into(dst, x, y, w, h, product);
	}
}

static void color_matrix(const GpuList *list, const GpuCmd *c, const PortView *v, int eye)
{
	float x = v->x + c->fx * v->scale, y = v->y + c->fy * v->scale, w = c->fw * v->scale, h = c->fh * v->scale;
	if (x < v->x) {
		w -= v->x - x, x = v->x;
	}
	if (y < v->y) {
		h -= v->y - y, y = v->y;
	}
	if (x + w > v->x + v->w) {
		w = v->x + v->w - x;
	}
	if (y + h > v->y + v->h) {
		h = v->y + v->h - y;
	}
	color_matrix_into(list, c, &scene[eye], x, y, w, h);
	scissor(&scene[eye], v->x, v->y, v->w, v->h);
}

/* a GPU surface (a bitmap's own pixels: no view scale) */
static void color_matrix_surface(const GpuList *list, const GpuCmd *c, Target *s)
{
	float x = c->fx < 0 ? 0 : c->fx, y = c->fy < 0 ? 0 : c->fy;
	float w = c->fx + c->fw - x, h = c->fy + c->fh - y;
	const BitmapData *bd = c->target;
	if (x + w > bd->width) {
		w = (float)bd->width - x;
	}
	if (y + h > bd->height) {
		h = (float)bd->height - y;
	}
	color_matrix_into(list, c, s, x, y, w, h);
	clip_off();
	begin(s->target);
}

/* ---- surfaces composed when they are read (as the Kingdom hand port's player: compose_surface) ----
   Played in list order, every command for another target switched the render target: Kingdom stamps a
   light into PlayState.darkness between the torches' own draws, and a translated program draws
   everything into its camera buffer (a surface) as well, so a frame switched targets dozens of times
   and emptied citro3d's GX queue in the middle of every frame (begin: SPLIT_BUDGET), the CPU waiting for
   the GPU each time. Now a command into a surface waits until something reads that surface (or the
   frame ends) and the surface's waiting commands are played together. The order that matters is kept:
   - a command reading surface U plays U's earlier commands first (and only those);
   - before a command writes surface T, every waiting command that reads T is played (it must see T
     as it was);
   - a command that reads the scene (a camera picture, a reflection) is played at once, since the scene
     goes on. */
#define LAZY_MAX (MAX_SURFACES * 2)
typedef struct Lazy {
	const BitmapData *bd;
	Target *t;      /* NULL: no surface could be made (its commands are dropped, the owner is told) */
	int next;       /* its first command not played yet */
	uint64_t reads; /* the lazies its waiting commands read (bit = index in lazy[]: LAZY_MAX 64) */
} Lazy;
static Lazy lazy[LAZY_MAX];
static int lazyCount;

static void use_target(Target *t)
{
	if (cur != t) {
		cur = t;
		begin(t->target);
	}
}

/* create: the surface gets a command this frame (a surface only read is not made here: image() then
   shows a new automatic surface's CPU pixels, gpuSeed) */
static int lazy_index(const BitmapData *bd, bool create)
{
	int k = 0;
	while (k < lazyCount && lazy[k].bd != bd)
		k++;
	if (k == lazyCount) {
		if (lazyCount == LAZY_MAX) {
			return -1;
		}
		lazy[k].bd = bd, lazy[k].next = 0, lazy[k].reads = 0, lazy[k].t = NULL;
		lazyCount++;
	}
	if (lazy[k].t == NULL) {
		Target *st = surface_of(bd, create);
		if (st != NULL && st->target == NULL) {
			st = NULL; /* parked, with no render target: commands cannot be played into it */
		}
		lazy[k].t = st;
		if (st == NULL && create) {
			((BitmapData *)bd)->gpuLost = true; /* the owner draws it again next frame */
			Gpu_wantCollect = true; /* dead bitmaps may hold surface slots */
		}
	}
	return k;
}

/* are the surface's commands played now? Once a frame all are; then (the right eye, a second camera, the stage on the lower
   screen) only those that Gpu_surfaceReplayed names: another one keeps its picture, and would get its draws twice */
static bool playAgain;
static bool played_now(const GpuList *list, const BitmapData *surface, int eye)
{
	return !playAgain || Gpu_surfaceReplayed(list, surface, eye != 0);
}

static bool reads_scene(const GpuCmd *c)
{
	return c->op == GPUCMD_REFLECT || (c->src != NULL && c->src->gpuView);
}

static void lazy_flush(const GpuList *list, int li, int upto, int eye)
{
	Lazy *L = &lazy[li];
	for (int k = L->next; k < upto; k++) {
		const GpuCmd *c = &list->cmds[k];
		if (c->target != L->bd) {
			continue;
		}
		L->next = k + 1;
		if (c->src != NULL && c->src != L->bd && c->src->gpuSurface && played_now(list, c->src, eye)) {
			int ui = lazy_index(c->src, false);
			if (ui >= 0) {
				lazy_flush(list, ui, k, eye);
			}
		}
		if (L->t == NULL) {
			Gpu3ds_diag[1]++;
			continue;
		}
		Gpu3ds_diag[2]++;
		use_target(L->t);
		surface_cmd(c, L->t, eye);
	}
	if (upto > L->next) {
		L->next = upto;
	}
}

/* command i draws into a surface: what it needs is noted, and drawn when somebody reads it */
static void surface_seen(const GpuList *list, int i, int eye)
{
	const GpuCmd *c = &list->cmds[i];
	int li = lazy_index(c->target, true);
	if (li < 0) {
		Gpu3ds_diag[1]++;
		return;
	}
	/* waiting readers of this surface first */
	for (int r = 0; r < lazyCount; r++)
		if (r != li && (lazy[r].reads & (1ull << li))) {
			lazy_flush(list, r, i, eye);
			lazy[r].reads = 0;
		}
	if (c->src != NULL && c->src != c->target && c->src->gpuSurface && played_now(list, c->src, eye)) {
		int ui = lazy_index(c->src, false);
		if (ui >= 0) {
			lazy[li].reads |= 1ull << ui;
		}
	}
	if (reads_scene(c)) {
		lazy_flush(list, li, i + 1, eye);
		lazy[li].reads = 0;
	}
}

/* A FRAME BEGINS WITH NO TEXTURE BOUND. citro2d and citro3d keep the ADDRESS of the C3D_Tex drawn last, C3D_TexDelete does not take it
   out, and citro2d binds only when that address changes. Between two frames a texture is given back, or its data moves to video memory
   in the same C3D_Tex: a first draw with the same address read the old place, which was somebody else's by then, and a first plain
   colour sent what lay in the freed C3D_Tex to the GPU (Waterlollies stood still at frame 1863, the GPU asked to read 0x6CA26000;
   Azahar, 64 MB, 2026-12-24) */
static void frame_start(void)
{
	free_retired();
	effectKnown = false;
	static C3D_Tex none;
	if (none.data == NULL && C3D_TexInit(&none, 8, 8, GPU_RGBA8)) {
		memset(none.data, 0, none.size);
		GSPGPU_FlushDataCache(none.data, none.size);
	}
	C2D_Prepare(); /* (citro2d's: forgotten; its own state again) */
	if (none.data != NULL) {
		C3D_TexBind(0, &none);
	}
	C3D_DepthTest(false, GPU_ALWAYS, GPU_WRITE_COLOR);
	currentBlend = -1;
	boundTex = NULL;
	run.on = false;
	splits = 0; /* C3D_FrameBegin has just emptied the queue */
	inRender = true;
}

static uint32_t earlyBytes; /* uploaded by play_early in this frame */

/* Gpu_playNow: a GPU frame of its own while the game runs, with the surface commands recorded so far. No screen is
   linked to a surface, so C3D_FrameEnd shows nothing; the read after it (C3D_SyncTextureCopy) waits for its end */
static bool play_early(void)
{
	if (inRender) {
		return false;
	}
	Gpu3ds_prepare();
	C3D_FrameBegin(0);
	uint32_t before = Gpu3ds_uploadedBytes;
	frame_start();
	profEye = 0;
	lazyCount = 0;
	cur = NULL;
	for (int i = 0; i < Gpu_list.count; i++) {
		if (Gpu_list.cmds[i].target != NULL) { /* (the stage's stay recorded) */
			surface_seen(&Gpu_list, i, 0);
		}
	}
	for (int k = 0; k < lazyCount; k++)
		lazy_flush(&Gpu_list, k, Gpu_list.count, 0);
	C2D_Flush();
	clip_off();
	memset(lazy, 0, sizeof lazy);
	lazyCount = 0;
	run.on = false;
	inRender = false;
	Gpu_sceneForget(); /* surfaces were painted, and their commands are not in the frame's list */
	C3D_FrameEnd(0);
	earlyBytes += Gpu3ds_uploadedBytes - before;
	return true;
}

static void s3d_pica_hw_init(void);
static void s3d_prepare_targets(void);
static void s3d_replay_frame(void);
static void s3d_composite_to_scene(int eye);
static bool s3dHasFrame;
static bool s3dLowerDrawn, s3dLowerFromEye;
static void s3d_composite_to_lower(float z);
const StereoField *Port_stage3dShape(void); /* flash_port.c (port_hooks.h) */
static bool s3dComposited[2];

static void play(const GpuList *list, int eye)
{
	prof_to(PROF_OTHER);
	profEye = eye;
	lazyCount = 0;
	playAgain = eye != 0;
	bool preFlushed = true;
	bool hasSurface = false;
	for (int i = 0; i < list->count && preFlushed; i++) {
		const GpuCmd *c = &list->cmds[i];
		if (c->target != NULL) {
			hasSurface = true;
			if (reads_scene(c)) {
				preFlushed = false;
			}
		} else if (c->src != NULL && c->src->gpuSurface) {
			for (int j = i + 1; j < list->count; j++) {
				if (list->cmds[j].target == c->src) {
					preFlushed = false;
					break;
				}
			}
		}
	}
	if (preFlushed && hasSurface) {
		cur = NULL;
		for (int i = 0; i < list->count; i++) {
			const GpuCmd *c = &list->cmds[i];
			if (c->target == NULL) {
				continue;
			}
			if (played_now(list, c->target, eye)) {
				surface_seen(list, i, eye);
			}
		}
		for (int k = 0; k < lazyCount; k++) {
			lazy_flush(list, k, list->count, eye);
		}
		lazyCount = 0;
	} else {
		preFlushed = false;
	}
	cur = &scene[eye];
	begin(cur->target);
	if (scene[eye].fresh) { /* a new picture starts black */
		C2D_DrawRectSolid(0, 0, 0.5f, (float)scene[eye].tw, (float)scene[eye].rows, C2D_Color32(0, 0, 0, 255));
		scene[eye].fresh = false;
	}
	for (int vi = 0; vi < Port_viewCount; vi++) {
		const PortView *v = &Port_views[vi];
		Place pl = {v->x, v->y, v->scale, {v->tint[0], v->tint[1], v->tint[2], v->tint[3]}};
		if (vi == 1) { /* what the first camera filled stays, but for the surfaces painted more than once */
			lazyCount = 0;
			playAgain = true;
		}
		use_target(&scene[eye]);
		scissor(&scene[eye], v->x, v->y, v->w, v->h);
		bool cutOn = false; /* the scissor is a command's clip: it stays until one without it, or with another, comes */
		for (int i = 0; i < list->count; i++) {
			const GpuCmd *c = &list->cmds[i];
			if (c->target != NULL) {
				/* surfaces are filled while the first camera is played */
				if (!preFlushed && played_now(list, c->target, vi == 0 ? eye : 0)) {
					surface_seen(list, i, eye);
				}
				continue;
			}
			if (c->view != v->buffer) {
				continue;
			}
			if (c->lowerOnly) {
				continue;
			}
			if (s3dHasFrame && !s3dComposited[eye] && vi == 0 && c->op != GPUCMD_FILL) {
				s3d_composite_to_scene(eye);
			}
			if (!preFlushed && c->src != NULL && c->src->gpuSurface && played_now(list, c->src, vi == 0 ? eye : 0)) {
				int ui = lazy_index(c->src, false);
				if (ui >= 0) {
					lazy_flush(list, ui, i, eye);
				}
			}
			if (cur != &scene[eye]) {
				use_target(&scene[eye]);
				scissor(&scene[eye], v->x, v->y, v->w, v->h);
				cutOn = false;
			} else if (cutOn && !c->clipped) {
				scissor(&scene[eye], v->x, v->y, v->w, v->h);
				cutOn = false;
			}
			int slot = c->op == GPUCMD_FILL ? PROF_FILL : c->op == GPUCMD_IMAGE || c->op == GPUCMD_TRI ? PROF_IMAGE : c->op == GPUCMD_REFLECT ? PROF_REFLECT
				: c->op == GPUCMD_MATRIX ? PROF_MATRIX : PROF_MOSAIC;
			int was = prof_to(slot);
			profCmds[eye][slot]++;
			if (c->op == GPUCMD_REFLECT && !c->cont) {
				scene_to_copy(&scene[eye]);
				begin(scene[eye].target);
				cur = &scene[eye];
				scissor(&scene[eye], v->x, v->y, v->w, v->h);
				blend(GPUBLEND_NORMAL);
			}
			if (c->op == GPUCMD_MOSAIC) {
				mosaic(v, eye, (int)c->color);
			} else if (c->op == GPUCMD_MATRIX) {
				color_matrix(list, c, v, eye);
			} else {
				/* a command with a clip of its own (a turned matrix): the scissor cuts it, the view's
				   rectangle stays around it */
				bool cut = c->clipped != 0, shown = true;
				if (cut) {
					float x0 = pl.ox + (c->clipX + (eye ? c->clipDx : 0)) * pl.scale, y0 = pl.oy + c->clipY * pl.scale;
					float x1 = x0 + c->clipW * pl.scale, y1 = y0 + c->clipH * pl.scale;
					float vx0 = x0 > v->x ? x0 : v->x, vy0 = y0 > v->y ? y0 : v->y;
					float vx1 = x1 < v->x + v->w ? x1 : v->x + v->w, vy1 = y1 < v->y + v->h ? y1 : v->y + v->h;
					shown = scissor(&scene[eye], vx0, vy0, vx1 - vx0, vy1 - vy0); /* empty (off the view): nothing */
					cutOn = true;
				}
				if (shown) {
					draw_cmd(c, eye ? c->dx : 0, &pl, eye);
				}
			}
			if (c->op == GPUCMD_MOSAIC || c->op == GPUCMD_MATRIX) {
				cur = &scene[eye]; /* both end drawing into the scene again */
			}
			prof_to(was);
		}
		for (int k = 0; k < lazyCount; k++) { /* what nothing read this frame: the surfaces keep it for later frames */
			lazy_flush(list, k, list->count, eye);
		}
	}
	if (s3dHasFrame && !s3dComposited[eye]) {
		s3d_composite_to_scene(eye);
	}
	C2D_Flush();
	clip_off();
	/* lazy[] is a root of the collector (.bss): its bitmaps of this frame must not stay alive after it, nor
	   the surfaces they hold (code scan KS-09: only lazyCount was reset) */
	memset(lazy, 0, sizeof lazy);
	lazyCount = 0;
}

/* PARKED SURFACES. Video memory holds a few large surfaces (6 MB in two banks), and a surface kept it as long as its
   bitmap lived, also when nothing drew it any more (a menu's picture behind the game): a new one then found no room and
   went to the CPU, 10 to 50 times slower. Now, when one was refused, the surface not used for the longest time (at
   least PARK_IDLE frames) moves its texture to linear memory, until a block of the wanted size is free. A parked
   surface is drawn from there; before a frame that draws INTO it, it moves back. Both copies are made by the GPU
   between two frames (the same tiles, so a plain copy). */
#ifndef PARK_IDLE
#define PARK_IDLE 30
#endif
uint32_t Gpu3ds_parks, Gpu3ds_unparks;
static void tiles_copy(C3D_Tex *from, C3D_Tex *to)
{
	copy_now(from->data, to->data, from->size);
}

static bool park_one(const Target *keep, uint32_t idle)
{
	Target *oldest = NULL;
	for (int i = 0; i < MAX_SURFACES; i++) {
		Target *s = &surfaces[i];
		if (s == keep || s->owner == 0 || s->target == NULL || s->fresh || renderFrame - s->usedFrame < idle) {
			continue;
		}
		if (oldest == NULL || renderFrame - s->usedFrame > renderFrame - oldest->usedFrame) {
			oldest = s;
		}
	}
	C3D_Tex tex;
	if (oldest == NULL || !tex_rows(&tex, oldest->tw, oldest->th, oldest->rows, oldest->px, false)) {
		return false;
	}
	/* no dirty line of what was there before may be written over the copy later (the CPU never reads it) */
	GSPGPU_FlushDataCache(tex.data, tex.size);
	tiles_copy(&oldest->tex, &tex);
	C3D_TexSetFilter(&tex, oldest->smooth ? GPU_LINEAR : GPU_NEAREST, oldest->smooth ? GPU_LINEAR : GPU_NEAREST);
	C3D_TexSetWrap(&tex, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
	C3D_RenderTargetDelete(oldest->target);
	C3D_TexDelete(&oldest->tex);
	oldest->target = NULL;
	oldest->tex = tex;
	oldest->parked = true;
	Gpu3ds_parks++;
	return true;
}

/* TEXTURES IN VIDEO MEMORY. A console that gives 64 MB has 12 MB of linear memory for all textures and sounds, and the 6 MB of video
   memory held little beside the screens: Alter's street found no room for the leaves in front of it and Demons vs Fairyland's map
   for its corners, which were not drawn, with 4.8 MB of video memory free (Azahar, 2026-12-23). The CPU cannot write there, the
   GPU can copy: between two frames the textures whose picture stands still move over, the largest first, while linear memory is
   short. One whose picture changes is made again in linear memory (texture_upload_now); a surface that finds no room gets the
   longest unused of them back (sink_free). PORT_CFLAGS=-DSINK_TEST: every texture moves at once: pictures must not change */
#define SINK_LEAST (16 * 1024)   /* bytes */
#define SINK_LEAVE (1024 * 1024) /* for the surfaces and the right eye (VramSink_may) */
uint32_t Gpu3ds_sinks, Gpu3ds_sinksFreed;
static bool sink_free(uint32_t idle)
{
	Tex *oldest = NULL;
	for (Tex *t = texList; t != NULL; t = t->next)
		if (renderFrame - t->usedFrame >= idle && (oldest == NULL || renderFrame - t->usedFrame > renderFrame - oldest->usedFrame) && tex_held(t, true) > 0) {
			oldest = t;
		}
	if (oldest == NULL) {
		return false;
	}
	tex_forget(oldest);
	free_tex(oldest);
	Gpu3ds_sinksFreed++;
	return true;
}


static bool sink_page(C3D_Tex *tex)
{
	size_t texel = tex->fmt == GPU_RGBA8 ? 4 : tex->fmt == GPU_A8 ? 1 : 2;
	/* the whole declared size, not only the rows with a picture: Azahar takes a texture for as large as it is declared, and one that
	   lay in the rows left out showed pieces of other pictures (Demons vs Fairyland; a console reads only what is sampled) */
	size_t whole = (size_t)tex->width * tex->height * texel;
	void *to = vram_alloc(whole, whole);
	if (to == NULL) {
		return false;
	}
	if (!VramSink_may(vramSpaceFree(), SINK_LEAVE)) {
		vramFree(to);
		return false;
	}
	GSPGPU_FlushDataCache(tex->data, tex->size);
	dma_now(tex->data, to, tex->size);
	linearFree(tex->data);
	tex->data = to;
	Gpu3ds_sinks++;
	return true;
}

/* A surface that was refused gets another chance only after the game
   changes and shows it again. A large one needs more than SINK_LEAVE
   in one bank. Do not immediately fill the gap we just made for it.
   Only optional moves wait, ordinary allocations are still available. */
static uint32_t sinkWait;
static bool sink_waiting(void)
{
	return sinkWait != 0 && Gpu_frameNo - sinkWait < 4;
}

/* A TEXTURE JUST MADE MOVES AT ONCE while linear memory is short, before anything draws with it. textures_sink works between two frames
   only, so all that one frame shows had to lie in linear memory first: Hack Slash Crawl's inventory with a tip over it wants 10 MB,
   and the panel behind the texts was missing, in another run the tip's (Azahar, 64 MB, 2026-12-24). Inside a frame the GPU stands still
   (C3D_FrameBegin stopped its queue, which is empty: splits), and sink_free takes only what no command of this frame reads */
static void sink_new(const BitmapData *bd, int form, C3D_Tex *tex)
{
	if (sink_waiting()) {
		return;
	}
#ifndef SINK_TEST
	if (linearSpaceFree() >= __ctru_linear_heap_size / 4) {
		return;
	}
#endif
	if (form != TEXEL_PLAIN || !BitmapData_still(bd) || splits != 0 || tex->data == NULL || in_vram(tex->data) || tex->size < SINK_LEAST) {
		return;
	}
	while (!sink_page(tex)) {
		if (!sink_free(ROOM_IDLE)) {
			return;
		}
	}
}

/* one square that was made at half its size (page_small) is made again as it should be, now that there is room. One in a while: each
   may read its picture's file */
#define COARSE_EVERY 15 /* frames */
/* The small ones have smaller texels and still push each other out: then the largest texture in one piece, which is drawn in every frame and
   so never gives anything up, is made of squares with smaller texels too, one in LARGEST_EVERY frames. (Alter's street: two pictures of
   512 KB each stood there with four bytes a texel, while seven of 190 KB had no room beside them; Azahar, 64 MB, 2026-12-24) */
#define LARGEST_EVERY 8
#define MISSED_ROOM (2u * 1024 * 1024)
/* what it has in linear memory that squares with smaller texels would halve: a texture in one piece, or squares with four bytes a texel
   (two pictures of 640 and 720 KB of those stood beside the same seven of Alter, later in its street: 53 ms a frame, 2026-12-24). Also a
   large one the program made and has not written in for a while: the four or five sheets of 960x960 that Hack Slash Crawl paints its
   dungeon on were 6 to 7 of the 12 MB, and the inventory over them had holes (the same day) */
static size_t tex_thriftless(const Tex *t)
{
	const bool still = BitmapData_still(t->owner);
	if (t->narrow || t->folded || t->shared != NULL || (!still && (!t->sparse || renderFrame - t->wrote < SINK_STILL))) {
		return 0;
	}
	if (!t->sparse) {
		return tex_held(t, false);
	}
	size_t bytes = 0;
	for (int i = 0; i < t->cols * t->rows && (t->tight || !still); i++) {
		const Page *pg = &t->page[i];
		if (pg->tex.data != NULL && !in_vram(pg->tex.data) && pg->tex.fmt == GPU_RGBA8) {
			bytes += pg->tex.size;
		}
	}
	return bytes;
}
static void largest_smaller(void)
{
	static uint32_t last;
	if (!(largestAsked || pictureMissed) || (!pictureMissed && renderFrame - last < LARGEST_EVERY) || __ctru_linear_heap_size > SPARSE_TIGHT_HEAP) {
		return;
	}
	size_t wanted = pictureMissed ? MISSED_ROOM : 1; /* (one picture, or as many as make room for what was not drawn) */
	largestAsked = pictureMissed = false;
	last = renderFrame;
	while (wanted > 0) {
		Tex *most = NULL;
		size_t mostBytes = 0;
		for (Tex *t = texList; t != NULL; t = t->next) {
			const size_t bytes = tex_thriftless(t);
			if (bytes >= HALF_BYTES * 2 && bytes > mostBytes) {
				most = t, mostBytes = bytes;
			}
		}
		if (most == NULL) {
			return;
		}
		most->owner->gpuGiven = renderFrame;
		tex_forget(most);
		free_tex(most);
		Gpu_sceneForget();
		wanted -= wanted < mostBytes / 2 ? wanted : mostBytes / 2;
	}
}

static void coarse_again(void)
{
	static uint32_t last;
	if (renderFrame - last < COARSE_EVERY || linearSpaceFree() < __ctru_linear_heap_size / 4) {
		return;
	}
	for (Tex *t = texList; t != NULL; t = t->next) {
		for (int i = 0; t->sparse && renderFrame - t->usedFrame < 2 && i < t->cols * t->rows; i++) {
			Page *pg = &t->page[i];
			if (pg->coarse && pg->tex.data != NULL && renderFrame - pg->seen < 2) {
				tex_count(t, -1);
				C3D_TexDelete(&pg->tex);
				memset(&pg->tex, 0, sizeof pg->tex);
				pg->ok = pg->coarse = false;
				tex_count(t, +1);
				last = renderFrame;
				Gpu_sceneForget();
				return;
			}
		}
	}
}

static void textures_sink(void)
{
	if (sink_waiting()) {
		return;
	}
	size_t heap = __ctru_linear_heap_size;
#ifdef SINK_TEST
	const bool always = true;
#else
	const bool always = false;
#endif
	if (!always && !sinkAsked && linearSpaceFree() >= heap / 4) {
		return;
	}
	bool moved = false;
	size_t below = SIZE_MAX; /* pieces of this size found no room */
	while (always || linearSpaceFree() < heap / 2) {
		C3D_Tex *best = NULL;
		for (Tex *t = texList; t != NULL; t = t->next) {
			const BitmapData *bd = t->owner;
			if (t->shared != NULL || t->form != TEXEL_PLAIN || (!t->half && bd->gpuGen != bd->gen) || (!BitmapData_still(bd) && renderFrame - t->wrote < SINK_STILL) ||
				(!always && renderFrame - t->usedFrame >= ROOM_IDLE)) {
				continue;
			}
			for (int i = 0; i < tex_own(t); i++) {
				C3D_Tex *tex = &t->page[i].tex;
				if (tex->data != NULL && !in_vram(tex->data) && tex->size >= SINK_LEAST && tex->size < below && (best == NULL || tex->size > best->size)) {
					best = tex;
				}
			}
		}
		if (best == NULL) {
			break;
		}
		size_t size = best->size;
		if (sink_page(best)) {
			moved = true;
		} else if (!sink_free(ROOM_IDLE) && !(sinkAsked && sink_free(2))) { /* (as linear_give) */
			below = size;
		}
	}
	for (Tex *t = texList; t != NULL && sinkAsked && moved; t = t->next)
		for (int i = 0; t->sparse && i < t->cols * t->rows; i++)
			t->page[i].failed = 0; /* those that found no room try again now */
	if (sinkAsked && moved) {
		Gpu_sceneForget();
	}
	sinkAsked = false;
}

/* ROOM IN ONE PIECE FOR A LARGE CANVAS (../common/vramroom.h), between two frames; the GPU copies what moves. A texture of 1024x1024
   that has memory for its first rows only must still end inside video memory as a whole (vram_alloc), so a canvas of 680x550 (2.2 MB)
   can only begin in the first 860 KB: the room is asked for with the texture's extent. PORT_CFLAGS=-DSHIFT_TEST: the targets move in
   every frame: pictures must not change */
#define BANK_B (OS_VRAM_VADDR + OS_VRAM_SIZE / 2)
uint32_t Gpu3ds_shifts;
static bool vram_room(uint32_t bytes, uint32_t extent)
{
	void *probe = vram_alloc(bytes, extent);
	if (probe != NULL) {
		vramFree(probe);
	}
	return probe != NULL;
}

static bool target_shift(Target *t, int bank)
{
	const int own = (uintptr_t)t->tex.data >= BANK_B;
	if (t->target == NULL || t->fresh || own == bank) {
		return false;
	}
	bank = bank == 2 ? own : bank;
	Target n = *t;
	n.target = NULL;
	vramOnly = bank == 1 ? VRAM_ALLOC_B : VRAM_ALLOC_A;
	bool made = target_new(&n, t->tw, t->th, t->rows, t->px);
	vramOnly = VRAM_ALLOC_ANY;
	if (!made) {
		return false;
	}
	if (bank == own && (uintptr_t)n.tex.data > (uintptr_t)t->tex.data) { /* (libctru gives the first hole of the bank) */
		C3D_RenderTargetDelete(n.target);
		C3D_TexDelete(&n.tex);
		return false;
	}
	tiles_copy(&t->tex, &n.tex);
	C3D_TexSetFilter(&n.tex, t->smooth ? GPU_LINEAR : GPU_NEAREST, t->smooth ? GPU_LINEAR : GPU_NEAREST);
	C3D_RenderTargetDelete(t->target);
	C3D_TexDelete(&t->tex);
	n.smooth = t->smooth;
	n.fresh = false;
	*t = n;
	Gpu3ds_shifts++;
	return true;
}

/* the targets move until `bytes` fit (bytes 0: all of them, to and fro) */
enum { SHIFT_OWN = 4 };
static bool shift_move(void *with, int i, int bank)
{
	(void)with;
	Target *const own[SHIFT_OWN] = {&scene[0], &scene[1], &lower, &small};
	return target_shift(i < SHIFT_OWN ? own[i] : &surfaces[i - SHIFT_OWN], bank);
}
static bool shift_fits(void *with)
{
	const uint32_t *want = with;
	return want[0] != 0 && vram_room(want[0], want[1]);
}
static bool targets_shift(uint32_t bytes, uint32_t extent)
{
	uint32_t want[2] = {bytes, extent};
	const VramShift all = {SHIFT_OWN + MAX_SURFACES, shift_move, shift_fits, want};
	return VramShift_run(&all);
}

/* runtime.log: what lies where, once for each size that found no room */
static void vram_map(void)
{
	static uint32_t said[4];
	static int saidCount;
	for (int i = 0; i < saidCount; i++) {
		if (said[i] == vramWantedExtent + vramWanted) {
			return;
		}
	}
	if (saidCount == 4) {
		return;
	}
	said[saidCount++] = vramWantedExtent + vramWanted;
	char line[240], vram[120];
	vram_text(vram, sizeof vram);
	int n = snprintf(line, sizeof line, "GPU: no video memory for a %dx%d canvas (%s); in bank A, KB from its start:", vramWantedW, vramWantedH, vram);
	const Target *const own[] = {&scene[0], &scene[1], &lower, &small};
	for (int i = 0; i < 4 + MAX_SURFACES && n < (int)sizeof line - 24; i++) {
		const Target *t = i < 4 ? own[i] : &surfaces[i - 4];
		if (t->target != NULL && (uintptr_t)t->tex.data < BANK_B) {
			n += snprintf(line + n, sizeof line - (size_t)n, " %s %lu+%lu", i < 2 ? "scene" : i == 2 ? "lower" : i == 3 ? "small" : "canvas",
				(unsigned long)(((uintptr_t)t->tex.data - OS_VRAM_VADDR) / 1024), (unsigned long)(t->tex.size / 1024));
		}
	}
	Port_note(line);
}

/* room for a canvas between two frames: the targets move, then the textures and the surfaces nobody uses now go, the oldest first */
static bool vram_make_room(uint32_t bytes, uint32_t extent)
{
	for (;;) {
		if (vram_room(bytes, extent) || (vramSpaceFree() >= bytes && targets_shift(bytes, extent))) {
			return true;
		}
		if (!sink_free(0) && !park_one(NULL, PARK_IDLE)) {
			return false;
		}
	}
}

/* THE SURFACES THIS FRAME DRAWS INTO ARE MADE BEFORE THE TEXTURES MOVE (textures_sink), the largest first. A bitmap becomes a surface
   when there is room for it (surface_room), but the surface was made at its first draw, and between the two the textures took the
   room: Relic of War's 720x480 canvas was refused three times and drawn on the CPU from then on, 60 -> 16 fps (Azahar, 64 MB,
   2026-12-24). One that finds no room is refused at its draw as before */
static void surfaces_promised(int64_t least)
{
	int64_t below = INT64_MAX;
	for (;;) {
		const BitmapData *largest = NULL;
		int64_t most = 0;
		for (int i = 0; i < Gpu_list.count; i++) {
			const BitmapData *bd = Gpu_list.cmds[i].target;
			if (bd == NULL || (i > 0 && Gpu_list.cmds[i - 1].target == bd) || !bd->gpuSurface || bd->gpuView || bd->width <= 0 || bd->height <= 0 ||
				bd->width > 1024 || bd->height > 1024) {
				continue;
			}
			const int64_t bytes = target_bytes(bd->width, bd->height, !bd->transparent);
			if (bytes > most && bytes < below && surface_of(bd, false) == NULL) {
				largest = bd, most = bytes;
			}
		}
		if (largest == NULL) {
			return;
		}
		/* Several layers often have identical dimensions. Reserving only
		   one lets ordinary textures split the remaining hole before
		   playback. A successful reservation removes that bitmap from
		   the next search. On failure advance to a smaller size. */
		if (most < least || Gpu3ds_openSlots() <= 0) {
			return;
		}
		bool made = vram_make_room((uint32_t)most, target_extent(largest->width, largest->height, !largest->transparent)) &&
			surface_of(largest, true) != NULL;
		below = made ? most + 1 : most;
	}
}

static void surfaces_prepare(void)
{
#ifdef SHIFT_TEST
	targets_shift(0, 0);
#endif
#ifdef PARK_TEST /* frames: every surface not used for so many is parked: pictures must not change */
	while (park_one(NULL, PARK_TEST))
		;
#endif
	/* what was promised while the frame was recorded is made first, small ones too: its room is not given to anything else */
	if (VramPromises_drop(&promises, vramFree) > 0) {
		surfaces_promised(1);
	}
	if (vramWanted != 0) {
		/* a size that could not be helped is not tried in every frame: it would send the textures out again and again */
		static uint32_t noRoom, noRoomFrame;
		if (noRoom != vramWanted || renderFrame - noRoomFrame >= 60) {
			bool room = vram_make_room(vramWanted, vramWantedExtent);
			if (room && vramWanted > SINK_LEAVE) {
				sinkWait = Gpu_frameNo;
			}
			if (!room) {
				vram_map();
			}
			noRoom = room ? 0 : vramWanted;
			noRoomFrame = renderFrame;
		}
		vramWanted = 0;
	}
	surfaces_promised(SINK_LEAVE / 4);
	/* the parked ones this frame draws into. None parked (most frames): no look at the frame's commands */
	bool anyParked = false;
	for (int k = 0; k < MAX_SURFACES && !anyParked; k++)
		anyParked = surfaces[k].parked;
	for (int i = 0; anyParked && i < Gpu_list.count; i++) {
		const BitmapData *bd = Gpu_list.cmds[i].target;
		if (bd == NULL || (i > 0 && Gpu_list.cmds[i - 1].target == bd)) {
			continue;
		}
		Target *s = NULL;
		for (int k = 0; k < MAX_SURFACES && s == NULL; k++)
			if (surfaces[k].parked && surfaces[k].owner == AS3_HIDE(bd)) {
				s = &surfaces[k];
			}
		if (s == NULL) {
			continue;
		}
		Target n = *s;
		n.target = NULL;
		bool made;
		while (!(made = target_new(&n, s->tw, s->th, s->rows, s->px)) && park_one(s, PARK_IDLE))
			;
		if (!made) {
			continue; /* (lazy_index: lost, as a surface that could not be made) */
		}
		tiles_copy(&s->tex, &n.tex);
		C3D_TexDelete(&s->tex); /* (the copy is done: C3D_SyncTextureCopy waits; nothing draws between two frames) */
		n.parked = false;
		n.fresh = false;
		*s = n;
		Gpu3ds_unparks++;
	}
}

/* video memory for `bytes` in one piece, if surfaces nobody uses now can make it */
bool Gpu3ds_vramRoom(size_t bytes)
{
	void *probe;
	while ((probe = vramAlloc(bytes)) == NULL && (sink_free(inRender ? 2 : 0) || park_one(NULL, PARK_IDLE)))
		;
	if (probe == NULL) {
		Gpu_wantCollect = true;
		return false;
	}
	vramFree(probe);
	return true;
}

bool Gpu3ds_wantLower; /* the game has a lower screen of its own: only then its picture has memory (330 KB) */

void Gpu3ds_prepare(void)
{
#ifdef PORT_GPU_COST
	cost_frame();
#endif
	/* render targets are deleted only here, outside a frame: C3D_RenderTargetDelete inside one is a
	   panic (svcBreak in citro3d's renderqueue.c; Mode in Azahar, 2026-11-27) */
	free_retired_targets();
	s3d_prepare_targets();
	if (Gpu3ds_wantLower && lower.target == NULL && Gpu3ds_vramRoom(target_bytes(320, 240, false))) {
		target_make(&lower, 320, 240, false);
	}
	surfaces_prepare();
	/* a game picture of another size (e.g. 400x300) needs bigger scene textures. Textures that
	   the GPU may still be using must not be deleted in the middle of a frame, so this is done
	   before C3D_FrameBegin. */
	if (Port_sceneW <= 0 || Port_sceneH <= 0) {
		return;
	}
	bool made = target_make(&scene[0], Port_sceneW, Port_sceneH, false);
	if (!made) { /* the game's canvases that nobody draws now, then the right eye, give up their room: the screen would stand still */
		(void)Gpu3ds_vramRoom(target_bytes(Port_sceneW, Port_sceneH, false));
		made = target_make(&scene[0], Port_sceneW, Port_sceneH, false);
		if (!made && scene[1].target != NULL) {
			target_free(&scene[1]);
			made = target_make(&scene[0], Port_sceneW, Port_sceneH, false);
		}
	}
	if (!made) {
		/* nothing would be shown at all (both screens black): say why, once */
		static bool said;
		if (!said) {
			said = true;
			char vram[120], line[200];
			vram_text(vram, sizeof vram);
			snprintf(line, sizeof line, "GPU: the %dx%d scene texture could not be made (%s)", Port_sceneW, Port_sceneH, vram);
			Port_note(line);
		}
	}
	if (Port_stereo || scene[1].target != NULL) {
		target_make(&scene[1], Port_sceneW, Port_sceneH, false);
	}
	/* `small` (GPUCMD_MOSAIC: the scene, at most 400x240, at half size or less): made the first time
	   a list has a mosaic, here because a render target must not be made inside a frame */
	textures_sink();
	largest_smaller();
	coarse_again();
	if (small.target == NULL) {
		for (int i = 0; i < Gpu_list.count; i++)
			if (Gpu_list.cmds[i].op == GPUCMD_MOSAIC) {
				target_make(&small, 202, 122, false);
				break;
			}
	}
	/* Prepare the shared scratch target before playback, while allocations are safe. */
	bool reflects = false; /* a reflection into the scene reads a copy of it too (draw_cmd, KS-10), and "overlay" (overlay_now) */
	for (int i = 0; i < Gpu_list.count && !reflects; i++)
		reflects = (Gpu_list.cmds[i].op == GPUCMD_REFLECT && Gpu_list.cmds[i].target == NULL) || (Gpu_list.cmds[i].op == GPUCMD_IMAGE && Gpu_list.cmds[i].blend == GPUBLEND_OVERLAY);
	if (copyT.target != NULL || Gpu_list.matrixCount > 0 || reflects) {
		/* Only reflections and overlays need the entire scene. Growing to
		   the largest bitmap for a matrix could discard a working target
		   when VRAM was fragmented, silently dropping the filter. */
		if (reflects && (copyT.target == NULL || pow2(Port_sceneW, 64) > copyT.tw || rows_of(Port_sceneH) > copyT.rows)) {
			target_make(&copyT, Port_sceneW, Port_sceneH, false);
		}
		if (copyT.target == NULL && Gpu_list.matrixCount > 0) {
			for (int size = 256; size >= 64; size /= 2) {
				if (target_make(&copyT, size, size, false)) {
					break;
				}
			}
		}
	}
}

bool Gpu3ds_showSurfaces;

/* Gpu3ds_showSurfaces: the surfaces into the lower screen's picture, in a 3 x 2 grid of 106 x 120 cells */
static void show_surfaces(void)
{
	static const Place plain = {0, 0, 1, {1, 1, 1, 1}};
	begin(lower.target);
	blend(GPUBLEND_REPLACE);
	C2D_DrawRectSolid(0, 0, 0.5f, (float)lower.tw, (float)lower.rows, C2D_Color32(40, 0, 40, 255));
	int cell = 0;
	for (int i = 0; i < MAX_SURFACES && cell < 6; i++) {
		Target *s = &surfaces[i];
		const BitmapData *bd = AS3_UNHIDE(const BitmapData *, s->owner);
		if (s->owner == 0 || (s->target == NULL && !s->parked) || bd == NULL) {
			continue;
		}
		float cw = 106, ch = 120, k = fminf(cw / (float)bd->width, ch / (float)bd->height);
		GpuCmd c;
		memset(&c, 0, sizeof c);
		c.sw = (float)bd->width, c.sh = (float)bd->height, c.a = c.d = k;
		c.tx = (float)(cell % 3) * cw, c.ty = (float)(cell / 3) * ch;
		c.tint[0] = c.tint[1] = c.tint[2] = c.tint[3] = 1;
		c.smooth = 1;
		blend(GPUBLEND_NORMAL);
		quad_target(s, 0, 0, &c, 0, &plain);
		cell++;
	}
	C2D_Flush();
	lower.fresh = false;
}

/* THE LOWER SCREEN'S PICTURE STAYS WHILE NOTHING IN IT CHANGES. A game's own lower screen (PortHooks_drawBottom) is recorded
   anew every frame, mostly the same commands with the same pictures: they were all drawn again (Level Up!: 1 ms a frame).
   `kept`: the commands it was drawn from, with the texture each picture had and the pixels that were in it. */
static struct Kept {
	GpuCmd c;
	uint32_t serial, gen;
} *kept;
static GpuSeg *keptSegs;
static int keptCount = -1, keptCap, keptSegCap, keptAge; /* count -1: the picture is not known */
#define KEPT_FRAMES 60 /* drawn at least this often all the same */
uint32_t Gpu3ds_lowerKept, Gpu3ds_sceneKept;

static bool lower_cmd(const GpuCmd *c, const BitmapData *view)
{
	return c->target == NULL && c->view == view;
}

static void tex_shown(const BitmapData *bd)
{
	if (bd->gpu != NULL) {
		tex_used(bd->gpu);
	}
	if (bd->gpuHalf != NULL) {
		tex_used(bd->gpuHalf);
	}
}

/* the picture of command c is a plain texture that holds its pixels: which one (0: it is not, its picture may change unseen) */
static uint32_t lower_serial(const GpuCmd *c)
{
	const BitmapData *bd = c->src;
	if (bd == NULL || bd->gpuSurface || bd->gpuView || bd->stageCanvas) {
		return 0;
	}
	const Tex *t = bd->gpu, *half = bd->gpuHalf;
	if (half != NULL && bd->gen == bd->embedGen && (t == NULL || bd->gpuGen == bd->gen)) { /* (which of the two was drawn is the command's matter) */
		return half->serial + (t != NULL ? t->serial * 0x10001u : 0);
	}
	return t == NULL || bd->gpuGen != bd->gen ? 0 : t->serial;
}

static bool lower_same(const GpuList *list, const BitmapData *view)
{
	if (keptCount < 0 || ++keptAge >= KEPT_FRAMES) {
		return false;
	}
	int n = 0, s = 0;
	for (int i = 0; i < list->count; i++) {
		const GpuCmd *c = &list->cmds[i];
		if (!lower_cmd(c, view)) {
			continue;
		}
		if (n >= keptCount) {
			return false;
		}
		const struct Kept *k = &kept[n++];
		GpuCmd is = *c;
		is.seg0 = 0; /* (where the pieces are in this frame's list) */
		if (memcmp(&is, &k->c, sizeof is) != 0) {
			return false;
		}
		if (c->op == GPUCMD_IMAGE && (lower_serial(c) != k->serial || c->src->gen != k->gen)) {
			return false;
		}
		if (c->segN > 0) {
			if (memcmp(&list->segs[c->seg0], &keptSegs[s], sizeof(GpuSeg) * (size_t)c->segN) != 0) {
				return false;
			}
			s += c->segN;
		}
	}
	if (n != keptCount) {
		return false;
	}
	for (int i = 0; i < list->count; i++) /* shown, so not idle (sweep_idle) */
		if (lower_cmd(&list->cmds[i], view) && list->cmds[i].op == GPUCMD_IMAGE) {
			tex_shown(list->cmds[i].src);
		}
	return true;
}

/* after it was drawn: remember from what */
static void lower_keep(const GpuList *list, const BitmapData *view)
{
	int n = 0, s = 0;
	keptCount = -1, keptAge = 0;
	for (int i = 0; i < list->count; i++)
		if (lower_cmd(&list->cmds[i], view)) {
			n++, s += list->cmds[i].segN > 0 ? list->cmds[i].segN : 0;
		}
	if (n > keptCap) {
		struct Kept *more = realloc(kept, sizeof *more * (size_t)(n + 64));
		if (more == NULL) {
			return;
		}
		kept = more, keptCap = n + 64;
	}
	if (s > keptSegCap) {
		GpuSeg *more = realloc(keptSegs, sizeof *more * (size_t)(s + 64));
		if (more == NULL) {
			return;
		}
		keptSegs = more, keptSegCap = s + 64;
	}
	n = s = 0;
	for (int i = 0; i < list->count; i++) {
		const GpuCmd *c = &list->cmds[i];
		if (!lower_cmd(c, view)) {
			continue;
		}
		struct Kept *k = &kept[n++];
		memcpy(&k->c, c, sizeof *c);
		k->c.seg0 = 0;
		k->serial = k->gen = 0;
		if (c->op == GPUCMD_IMAGE) {
			k->serial = lower_serial(c);
			if (k->serial == 0) {
				return; /* a surface, a camera's picture: drawn every frame */
			}
			k->gen = c->src->gen;
		} else if (c->op != GPUCMD_FILL) {
			return;
		}
		if (c->segN > 0) {
			memcpy(&keptSegs[s], &list->segs[c->seg0], sizeof(GpuSeg) * (size_t)c->segN);
			s += c->segN;
		}
	}
	keptCount = n;
}

/* PortHooks_bottomStage: the stage's own commands once more, into the lower screen, at its part and size (sharp: not the
   top screen's smaller picture made larger). The fills, pictures and triangles of the first view only: a colour matrix, a
   mosaic or a reflection works on the scene's own target and is left out there */
static void lower_stage(const GpuList *list)
{
	if (Port_viewCount < 1) {
		return;
	}
	/* the screen's 320 pixels: lower.tw is its texture's width (512), which made the part 1.6 times too large (Azahar,
	   2026-12-18: Microputt's ball far from the middle) */
	float z = 320.0f / Port_lowerStageW;
	Place pl = {-Port_lowerStageX * z, -Port_lowerStageY * z, z, {1, 1, 1, 1}};
	const BitmapData *buffer = Port_views[0].buffer;
	lazyCount = 0;
	playAgain = true;
	bool behind = s3dLowerDrawn || s3dLowerFromEye || Port_lowerStageSkip3d;
	bool again = Gpu_anyReused(list); /* a filter's surface holds the last object's picture (Super Mario 63's file menu showed
		one name on every button, 2026-12-22) */
	cur = NULL;
	use_target(&lower);
	scissor(&lower, 0, 0, (float)lower.tw, (float)lower.rows);
	blend(GPUBLEND_NORMAL);
	if (s3dLowerFromEye) {
		s3d_composite_to_lower(z);
	}
	for (int i = 0; i < list->count; i++) {
		const GpuCmd *c = &list->cmds[i];
		if (behind && c->target == NULL && c->view == buffer) {
			if (c->op == GPUCMD_FILL) {
				continue; /* (the stage's colour: Stage3D's picture lies over it) */
			}
			behind = false;
		}
		if (again && c->target != NULL && played_now(list, c->target, 0)) {
			surface_seen(list, i, 0);
			continue;
		}
		if (c->target != NULL || c->view != buffer || c->upper || (c->op != GPUCMD_FILL && c->op != GPUCMD_IMAGE && c->op != GPUCMD_TRI)) {
			continue;
		}
		if (again && c->src != NULL && c->src->gpuSurface && played_now(list, c->src, 0)) {
			int ui = lazy_index(c->src, false);
			if (ui >= 0) {
				lazy_flush(list, ui, i, 0);
			}
		}
		if (cur != &lower) {
			use_target(&lower);
			scissor(&lower, 0, 0, (float)lower.tw, (float)lower.rows);
			blend(GPUBLEND_NORMAL);
		}
		bool shown = true;
		if (c->clipped != 0) {
			shown = scissor(&lower, pl.ox + c->clipX * z, pl.oy + c->clipY * z, c->clipW * z, c->clipH * z);
		}
		if (shown) {
			draw_cmd(c, 0, &pl, 0);
		}
		if (c->clipped != 0) {
			scissor(&lower, 0, 0, (float)lower.tw, (float)lower.rows);
		}
	}
	clip_off();
	memset(lazy, 0, sizeof lazy); /* (as at play()'s end) */
	lazyCount = 0;
}

void Gpu3ds_render(const GpuList *list, bool game, const BitmapData *bottomView)
{
	Gpu3ds_uploadedBytes = earlyBytes;
	earlyBytes = 0;
	frame_start();
	prof_begin();
	if (game && scene[0].target != NULL) {
		linear_compact(); /* before the first command: C3D_FrameBegin has waited for the last frame */
		s3d_replay_frame();
		static PortView viewsKept[PORT_MAX_VIEWS];
		static int viewsN;
		bool two = Port_stereo && scene[1].target != NULL;
		if (s3dHasFrame || scene[0].fresh || (two && scene[1].fresh) || viewsN != Port_viewCount ||
			memcmp(viewsKept, Port_views, sizeof viewsKept) != 0) {
			Gpu_sceneForget();
		}
		viewsN = Port_viewCount;
		memcpy(viewsKept, Port_views, sizeof viewsKept);
		if (Gpu_sceneAgain(list, bottomView)) {
			Gpu3ds_sceneKept++; /* both eyes' pictures stay as they are */
		} else {
			play(list, 0);
			if (two) {
				play(list, 1);
			}
			renderFrame++; /* only drawn game frames age textures: a pause does not free them all */
			sweep_idle();
		}
	}
	prof_to(PROF_OTHER);
	profEye = 0;
	bool lowerStage = Port_lowerStageW > 0 && Port_lowerStageH > 0;
	if (bottomView != NULL && lower.target != NULL && !lower.fresh && !Gpu3ds_showSurfaces && !lowerStage && lower_same(list, bottomView)) {
		Gpu3ds_lowerKept++;
	} else if (bottomView != NULL && lower.target != NULL && lowerStage && !Port_lowerStageSkip3d && s3dHasFrame && !s3dLowerDrawn && !s3dLowerFromEye && !lower.fresh) {
		Gpu3ds_lowerKept++; /* no Stage3D frame came: its part of the picture, and what lies on it, stays */
	} else if (bottomView != NULL && lower.target != NULL) {
		static const Place plain = {0, 0, 1, {1, 1, 1, 1}};
		prof_to(PROF_BOTTOM);
		begin(lower.target);
		/* clear it first: video memory is NOT empty on a real console. Where the panel does not
		   paint, the Homebrew Launcher's last picture showed through (Azahar starts with zeros,
		   so only the real 3DS showed it) */
		if (!(lowerStage && s3dLowerDrawn) && (lower.fresh || lowerStage || !Gpu_coversAll(list, bottomView))) {
			uint32_t c = lowerStage ? Port_lowerStageColor : 0xFF000000u; /* (past the stage's edges: its colour) */
			blend(GPUBLEND_REPLACE);
			C2D_DrawRectSolid(0, 0, 0.5f, (float)lower.tw, (float)lower.rows,
				C2D_Color32((u8)(c >> 16), (u8)(c >> 8), (u8)c, 255));
			blend(GPUBLEND_NORMAL);
		}
		lower.fresh = false;
		if (lowerStage) {
			lower_stage(list);
		}
		for (int i = 0; i < list->count; i++)
			if (list->cmds[i].target == NULL && list->cmds[i].view == bottomView &&
				(list->cmds[i].op != GPUCMD_IMAGE || !quad_again(&list->cmds[i], 0, &plain, 0))) {
				draw_cmd(&list->cmds[i], 0, &plain, 0);
			}
		C2D_Flush();
		lower_keep(list, bottomView);
		prof_to(PROF_OTHER);
	}
	if (Gpu3ds_showSurfaces && lower.target != NULL) {
		show_surfaces();
	}
	if (splits > SPLIT_LEFT) { /* (PORT_SPLIT_TARGETS only) */
		restart_queue(); /* room for presenting the screens */
	}
	prof_to(PROF_OTHER);
	profOn = false;
	inRender = false;
}

/* the first pixel of something `size` wide in the middle of `room`: a WHOLE pixel. 1:1 the picture is copied with the
   nearest texel: half a pixel off (a picture of 137 rows), every pixel lies exactly between two texels and the 3DS takes
   the one or the other as it likes, pixel by pixel: ragged lines and text nobody could read (Canabalt, Save Demo on a
   New 3DS, 2026-12-04; the emulator always takes the same one). The PC's picture rounds down too */
static float middle(float room, float size)
{
	return floorf((room - size) / 2);
}

/* black on what a picture at x, y, w x h leaves free of a screen of screenW x 240: not under the picture, which hides it
   (the whole screen was filled first, 3 fills of a screen for each frame with 3D). A column or row that the picture covers
   only in part is black first. The picture replaces it: its colours are multiplied by its alpha, so that is the same as
   drawing it over black */
static void black_around(float x, float y, float w, float h, float screenW)
{
	float x0 = fminf(fmaxf(ceilf(x), 0), screenW), y0 = fminf(fmaxf(ceilf(y), 0), 240);
	float x1 = fminf(fmaxf(floorf(x + w), x0), screenW), y1 = fminf(fmaxf(floorf(y + h), y0), 240);
	const u32 black = C2D_Color32(0, 0, 0, 255);
	if (y0 > 0) {
		C2D_DrawRectSolid(0, 0, 0.5f, screenW, y0, black);
	}
	if (y1 < 240) {
		C2D_DrawRectSolid(0, y1, 0.5f, screenW, 240 - y1, black);
	}
	if (x0 > 0) {
		C2D_DrawRectSolid(0, y0, 0.5f, x0, y1 - y0, black);
	}
	if (x1 < screenW) {
		C2D_DrawRectSolid(x1, y0, 0.5f, screenW - x1, y1 - y0, black);
	}
}

/* the whole scene (or a part of it) as one quad on a screen, black around it */
static void show(int eye, float sx, float sy, float sw, float sh, float x, float y, float scale, float screenW)
{
	black_around(x, y, sw * scale, sh * scale, screenW);
	static const Place plain = {0, 0, 1, {1, 1, 1, 1}};
	GpuCmd c;
	memset(&c, 0, sizeof c);
	c.sx = sx, c.sy = sy, c.sw = sw, c.sh = sh;
	c.a = c.d = scale;
	c.tx = x - scale * sx, c.ty = y - scale * sy;
	c.tint[0] = c.tint[1] = c.tint[2] = c.tint[3] = 1;
	c.smooth = scale != (float)(int)scale;
	blend(GPUBLEND_REPLACE);
	quad_target(&scene[eye], 0, 0, &c, 0, &plain);
}

void Gpu3ds_present(C3D_RenderTarget *top, C3D_RenderTarget *topRight, C3D_RenderTarget *bottom, bool stretch, bool mirror)
{
	if (scene[0].target == NULL) {
		return;
	}
	float w = (float)Port_sceneW, h = (float)Port_sceneH;
	/* no C2D_TargetClear needed: the screens have no depth buffer (see screen_target in main.c) and
	   every screen starts with a full black rectangle below, so nothing old can stay */
	/* the right eye only when it is a target of its own: the translated runtime passes the top screen twice
	   (no stereo there), and it was drawn twice every frame (audit PF-24 / FPS-09) */
	int eyes = topRight != NULL && topRight != top ? 2 : 1;
	for (int i = 0; i < eyes; i++) {
		begin(i == 0 ? top : topRight);
		int eye = (i == 1 && Port_stereo && scene[1].target != NULL) ? 1 : 0;
		if (scene[eye].fresh) {
			C2D_DrawRectSolid(0, 0, 0.5f, 400, 240, C2D_Color32(0, 0, 0, 255));
			continue; /* not drawn yet (play() clears it): the black screen, not what video memory held (code scan KS-64) */
		}
		if (Port_tall) { /* the part above the lower screen's (which shows the same picture, 240 rows further up) */
			show(eye, 0, 0, w, h, middle(400, w), 480 - h, 1, 400);
		} else if (Port_windowed) {
			/* a sharp 1:1 window of a picture that is larger than the screen (Flash_game.focus), or the part a game
			   wants to be seen (PortHooks_view), drawn at the size it has on the screen */
			float ww = (float)Port_windowW, wh = (float)Port_windowH;
			show(eye, (float)Port_windowX, (float)Port_windowY, ww, wh, middle(400, ww), middle(240, wh), 1, 400);
		} else {
			float sx = 400.0f / w, sy = 240.0f / h;
			if (!stretch) {
				if (sx > sy) { sx = sy; }
				/* a picture that is a little smaller than the screen is shown 1:1 (sharp pixels) */
				if (sx > 1.0f && sx < 2.0f) {
					sx = 1.0f;
				}
				show(eye, 0, 0, w, h, middle(400, w * sx), middle(240, h * sx), sx, 400);
			} else {
				/* fill the screen: the two axes may be scaled differently */
				static const Place plain = {0, 0, 1, {1, 1, 1, 1}};
				GpuCmd c;
				memset(&c, 0, sizeof c);
				c.sw = w, c.sh = h, c.a = sx, c.d = sy;
				c.tint[0] = c.tint[1] = c.tint[2] = c.tint[3] = 1;
				c.smooth = true;
				blend(GPUBLEND_REPLACE);
				quad_target(&scene[eye], 0, 0, &c, 0, &plain);
			}
		}
	}
	begin(bottom);
	if (mirror) { /* PORT_BOTTOM_MIRROR: the game picture again (once drawn: KS-64) */
		if (!scene[0].fresh) {
			show(0, 0, 0, w, h, Port_mirrorX, Port_mirrorY, Port_mirrorScale, 320);
		} else {
			C2D_DrawRectSolid(0, 0, 0.5f, 320, 240, C2D_Color32(0, 0, 0, 255));
		}
	}
	else if (lower.target != NULL && !lower.fresh) {
		static const Place plain = {0, 0, 1, {1, 1, 1, 1}};
		GpuCmd c;
		memset(&c, 0, sizeof c);
		c.sw = 320, c.sh = 240, c.a = c.d = 1;
		c.tint[0] = c.tint[1] = c.tint[2] = c.tint[3] = 1;
		blend(GPUBLEND_REPLACE); /* it covers the whole screen */
		quad_target(&lower, 0, 0, &c, 0, &plain);
	} else {
		C2D_DrawRectSolid(0, 0, 0.5f, 320, 240, C2D_Color32(0, 0, 0, 255));
	}
	C2D_Flush();
	currentBlend = -1;
}

/* ---- Stage3D on the PICA: the AGAL mapping plan -------------------------------------------
 * The CPU reference (flash/stage3d_render.c) executes every AGAL opcode and stays the
 * fallback.  The PICA200's VERTEX (and geometry) units run shaders of their own, but its
 * FRAGMENT stage is fixed-function (3dbrew "Shader Instruction Set"; libctru has
 * shaderProgramSetVsh / SetGsh, no Fsh - a fragment program is texture env / alpha test
 * setup there).  So a fragment AGAL program can only be approximated by the fixed-function
 * combiners; the CPU reference draws it.  This project has no shader toolchain yet (the
 * native Samorost port reuses Citro2D's render2d shader, samorost1-3ds/source/canvas.c).
 *
 * The table is what a PICA vertex-shader writer will read: for each AGAL opcode, the PICA
 * instructions (nihstro/3dbrew names: MOV MUL ADD DP3 DP4 RCP RSQ EX2 LG2 FLR MIN MAX SGE
 * SLT) or the reason it cannot run there.  The real games' own shaders use only
 * mov mul tex add sub frc max div (the source inventory of the Samorost scripts).
 */
typedef struct {
	GpuPicaKind kind;
	const char *note;
} PicaPlan;

static const PicaPlan picaPlan[] = {
	[AGAL_MOV] = {GpuPicaAlu, "MOV"},
	[AGAL_ADD] = {GpuPicaAlu, "ADD"},
	[AGAL_SUB] = {GpuPicaAlu, "ADD, the second source negated"},
	[AGAL_MUL] = {GpuPicaAlu, "MUL"},
	[AGAL_DIV] = {GpuPicaSequence, "RCP b, then MUL"},
	[AGAL_RCP] = {GpuPicaAlu, "RCP"},
	[AGAL_MIN] = {GpuPicaAlu, "MIN"},
	[AGAL_MAX] = {GpuPicaAlu, "MAX"},
	[AGAL_FRC] = {GpuPicaSequence, "FLR, then ADD with the floor negated"},
	[AGAL_SQT] = {GpuPicaSequence, "RSQ, then MUL"},
	[AGAL_RSQ] = {GpuPicaAlu, "RSQ"},
	[AGAL_POW] = {GpuPicaSequence, "LG2, MUL, EX2"},
	[AGAL_LOG] = {GpuPicaAlu, "LG2"},
	[AGAL_EXP] = {GpuPicaAlu, "EX2"},
	[AGAL_NRM] = {GpuPicaSequence, "DP3, RSQ, MUL"},
	[AGAL_SIN] = {GpuPicaCpu, "the PICA has no sine"},
	[AGAL_COS] = {GpuPicaCpu, "the PICA has no cosine"},
	[AGAL_CRS] = {GpuPicaSequence, "MUL and MAD a component"},
	[AGAL_DP3] = {GpuPicaAlu, "DP3"},
	[AGAL_DP4] = {GpuPicaAlu, "DP4"},
	[AGAL_ABS] = {GpuPicaSequence, "MAX(x, -x)"},
	[AGAL_NEG] = {GpuPicaAlu, "MOV, the source negated"},
	[AGAL_SAT] = {GpuPicaSequence, "MAX with 0, then MIN with 1"},
	[AGAL_M33] = {GpuPicaSequence, "three DP3"},
	[AGAL_M44] = {GpuPicaSequence, "four DP4"},
	[AGAL_M34] = {GpuPicaSequence, "three DP4"},
	[AGAL_DDX] = {GpuPicaCpu, "a screen derivative: the fragment stage is fixed-function"},
	[AGAL_DDY] = {GpuPicaCpu, "a screen derivative: the fragment stage is fixed-function"},
	[AGAL_IFE] = {GpuPicaBranch, "IF/JMP of the PICA's flow control"},
	[AGAL_INE] = {GpuPicaBranch, "IF/JMP of the PICA's flow control"},
	[AGAL_IFG] = {GpuPicaBranch, "IF/JMP of the PICA's flow control"},
	[AGAL_IFL] = {GpuPicaBranch, "IF/JMP of the PICA's flow control"},
	[AGAL_ELS] = {GpuPicaBranch, "JMP past the else part"},
	[AGAL_EIF] = {GpuPicaBranch, "the end of the block"},
	[AGAL_KIL] = {GpuPicaCpu, "fragment only: the fixed-function alpha test, not a shader instruction"},
	[AGAL_TEX] = {GpuPicaCpu, "fragment only: the fixed-function texture unit (no TEX in a vertex shader)"},
	[AGAL_SGE] = {GpuPicaAlu, "SGE"},
	[AGAL_SLT] = {GpuPicaAlu, "SLT"},
	[AGAL_SGN] = {GpuPicaSequence, "SLT and SGE, then a select of -1 / 0 / 1"},
	[AGAL_SEQ] = {GpuPicaSequence, "SGE both ways, MUL (1 when equal)"},
	[AGAL_SNE] = {GpuPicaSequence, "SGE both ways, then 1 minus the product"},
};

GpuPicaKind GpuPica_plan(uint32_t agal)
{
	return agal < sizeof picaPlan / sizeof picaPlan[0] ? picaPlan[agal].kind : GpuPicaCpu;
}

const char *GpuPica_planNote(uint32_t agal)
{
	return agal < sizeof picaPlan / sizeof picaPlan[0] && picaPlan[agal].note != NULL
		? picaPlan[agal].note
		: "not an AGAL opcode";
}

/* Port_note takes one finished line: the formatted notes of the PICA plan go through here */
static void pica_note(const char *format, ...)
{
	char line[256];
	va_list args;
	va_start(args, format);
	vsnprintf(line, sizeof line, format, args);
	va_end(args);
	Port_note(line);
}

void GpuPica_report(void)
{
	int counts[5] = {0};
	int opcodes = 0;
	for (uint32_t i = 0; i < sizeof picaPlan / sizeof picaPlan[0]; i++) {
		if (picaPlan[i].note == NULL) {
			continue; /* 34-38: no AGAL opcode has these numbers */
		}
		counts[picaPlan[i].kind]++;
		opcodes++;
	}
	pica_note("Stage3D PICA plan: %d ALU, %d sequence, %d branch, %d sampler, %d CPU of %d AGAL opcodes",
	          counts[GpuPicaAlu], counts[GpuPicaSequence], counts[GpuPicaBranch], counts[GpuPicaSampler],
	          counts[GpuPicaCpu], opcodes);
	/* the instruction encoder's own checks against 3dbrew's documented layout */
	pica_note("Stage3D PICA encoder self-check: %d failures", Pica_selfCheck());
}

/* The DVLB reader: what a shader binary holds, the shape a PICA writer must
 * produce (libctru shbin.h).  A port that ships one calls this to see it. */
/* ---- the AGAL -> PICA bridge: stage3d_render.c hands over a vertex program ---------------- */

static PicaProgram picaProgram;

/* an AGAL register to a PICA register number: DST has o0-o15 and r0-r15, SRC v, r and c
 * (3dbrew "Registers"); a varying write is an output (o0 is the position) */
static uint8_t picaRegister(uint8_t type, uint8_t index, bool dst)
{
	switch (type) {
	case AGAL_REG_ATTRIBUTE: return PICA_SRC_VERTEX_ATTR(index);
	case AGAL_REG_CONSTANT: return PICA_SRC_CONSTANT(index);
	case AGAL_REG_TEMP: return dst ? PICA_DST_TEMP(index) : PICA_SRC_TEMP(index);
	case AGAL_REG_OUTPUT: return PICA_DST_OUTPUT(index);
	case AGAL_REG_VARYING: return PICA_DST_OUTPUT(index + 1);
	default: return 0;
	}
}

/* AGAL has component i at bit i (mask) or bits 2i (swizzle); PICA has the mask at 3-i and
 * the swizzle at 6-2i */
static uint8_t picaMask(uint8_t mask)
{
	uint8_t out = 0;
	for (int i = 0; i < 4; i++) {
		if (mask & (1u << i)) {
			out |= (uint8_t)(1u << (3 - i));
		}
	}
	return out;
}

static uint8_t picaSwizzle(uint8_t swz)
{
	uint8_t out = 0;
	for (int i = 0; i < 4; i++) {
		out |= (uint8_t)(((swz >> (2 * i)) & 3) << (6 - 2 * i));
	}
	return out;
}

static void s3d_fog_init(void); /* stage3d_pica.inc (included below): the fog unit is set up at the first Stage3D program */

static void stage3d_pica_begin(void)
{
	static bool reported;
	if (!reported) { /* once, at the first Stage3D program: a game without Stage3D never pays for it */
		reported = true;
		s3d_fog_init();
		GpuPica_report();
	}
	Pica_programInit(&picaProgram);
}

static void stage3d_pica_instr(const Stage3DAgalInstr *in)
{
	PicaOp op;
	memset(&op, 0, sizeof op);
	op.agal = in->opcode;
	op.dst = picaRegister(in->dstType, in->dstIndex, true);
	op.dstMask = picaMask(in->dstMask);
	op.src1 = picaRegister(in->srcType[0], in->srcIndex[0], false);
	op.src1Swz = picaSwizzle(in->srcSwizzle[0]);
	op.src1Neg = in->srcNegate[0];
	op.src2 = picaRegister(in->srcType[1], in->srcIndex[1], false);
	op.src2Swz = picaSwizzle(in->srcSwizzle[1]);
	op.src2Neg = in->srcNegate[1];
	Pica_programAdd(&picaProgram, &op);
}

static void stage3d_pica_end(void)
{
	static uint32_t binary[512];
	PicaShader shader;
	Pica_shaderInit(&shader);
	shader.program = picaProgram;
	/* the first slice's fixed tables: one matrix uniform and the position output */
	shader.uniforms[0].name = "vc0";
	shader.uniforms[0].reg = 0;
	shader.uniformCount = 1;
	shader.outputs[0].type = 0; /* position */
	shader.outputs[0].reg = 0;
	shader.outputs[0].mask = 0xF;
	shader.outputCount = 1;
	uint32_t size = Pica_writeShader(&shader, binary, sizeof binary);
	GpuPica_reportDvlb(binary, size);
}

static void pica_init(void)
{
	Stage3D_picaBeginHook = stage3d_pica_begin;
	Stage3D_picaInstrHook = stage3d_pica_instr;
	Stage3D_picaEndHook = stage3d_pica_end;
	s3d_pica_hw_init();
}

void GpuPica_reportDvlb(const void *data, uint32_t size)
{
	if (data == NULL || size < 16) {
		Port_note("PICA DVLB: no shader binary");
		return;
	}
	DVLB_s *dvlb = DVLB_ParseFile((u32 *)(uintptr_t)data, size);
	if (dvlb == NULL) {
		Port_note("PICA DVLB: not a shader binary");
		return;
	}
	pica_note("PICA DVLB: %lu code words, %lu operand descriptors, %lu entries",
	          (unsigned long)dvlb->DVLP.codeSize, (unsigned long)dvlb->DVLP.opdescSize, /* both counts, not bytes */
	          (unsigned long)dvlb->numDVLE);
	for (u32 i = 0; i < dvlb->numDVLE; i++) {
		DVLE_s *entry = &dvlb->DVLE[i];
		pica_note("PICA DVLE %lu: %s, main %lu..%lu, %lu constants, %lu outputs",
		          (unsigned long)i, entry->type == VERTEX_SHDR ? "vertex" : "geometry",
		          (unsigned long)entry->mainOffset, (unsigned long)entry->endmainOffset,
		          (unsigned long)entry->constTableSize, (unsigned long)entry->outTableSize);
	}
	DVLB_Free(dvlb);
}

#include "stage3d_pica.inc"
