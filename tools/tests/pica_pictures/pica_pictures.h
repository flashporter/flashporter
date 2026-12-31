/* THE PICTURE OF A STAGE3D DRAW, on this computer: stage3d3ds.h runs platform/3ds/stage3d_pica.inc and writes down what it tells
   citro3d. paint() makes of that the register writes that citro3d would send (3dbrew, "GPU/Internal Registers"; citro3d's
   source) and gives them to a PICA200 in software (tools/tests/pica_host). `screen` then holds what the console's memory would. */
#include "tools/tests/stage3d3ds/stage3d3ds.h"

void chip_open(void);
void chip_map(uint32_t address, void *bytes, uint32_t size);
void chip_write(uint32_t reg, uint32_t value);
const char *chip_wrong(void);

#define SIDE 64
static u32 screen[SIDE * SIDE] __attribute__((aligned(128))), screenDepth[SIDE * SIDE] __attribute__((aligned(128)));
static u32 nextAddress;
static u32 paintWide = SIDE, paintHigh = SIDE; /* the target's size */

/* a block of this computer's memory at an address of the console's; -> the address */
static u32 mapped(const void *bytes, size_t size)
{
	const u32 at = nextAddress;
	nextAddress += ((u32)size + 255u) & ~127u;
	chip_map(at, (void *)(uintptr_t)bytes, (u32)size);
	return at;
}

/* the chip's 24-bit float: 7 bits of exponent, 16 of fraction, the rest cut off */
static u32 f24(float f)
{
	union { float f; u32 u; } v = {f};
	const int e = (int)(v.u >> 23 & 255) - 127 + 63;
	return e <= 0 ? 0 : (v.u >> 31) << 23 | (u32)e << 16 | (v.u >> 7 & 0xFFFF);
}

static void write_many(u32 reg, const u32 *words, u32 n, u32 step)
{
	for (u32 i = 0; i < n; i++) {
		chip_write(reg, words[i * step]);
	}
}

/* the vertex program, and where its outputs go (libctru, shbin.c DVLE_GenerateOutmap) */
static void paint_program(const DVLB_s *p)
{
	chip_write(0x2CB, 0);
	write_many(0x2CC, p->code, p->codeSize, 1);
	chip_write(0x2D5, 0);
	write_many(0x2D6, p->desc, p->descSize, 2); /* (a descriptor has two words in the file) */
	const u32 *file = p->code - 13, *dvle = file + file[2] / 4, *out = dvle + dvle[10] / 4; /* (pica.h pica_write) */
	u32 mask = 0, map[16], count = 0;
	memset(map, 0x1F, sizeof map);
	for (u32 i = 0; i < dvle[11]; i++) {
		static const struct { u8 first, n; } place[] = {{0, 4}, {4, 4}, {8, 4}, {12, 2}, {16, 1}, {14, 2}, {22, 2}, {31, 0}, {18, 3}};
		const u32 type = out[i * 2] & 0xFFFF, reg = out[i * 2] >> 16, parts = out[i * 2 + 1];
		mask |= 1u << reg;
		for (u32 k = 0, n = 0; k < 4 && n < place[type].n; k++) {
			if ((parts >> k & 1) != 0) {
				map[reg] = (map[reg] & ~(255u << (8 * k))) | (u32)(place[type].first + n++) << (8 * k);
			}
		}
	}
	for (u32 r = 0; r < 16; r++) {
		if ((mask >> r & 1) != 0) {
			chip_write(0x050 + count++, map[r]);
		}
	}
	chip_write(0x04F, count);
	chip_write(0x2BA, 0x7FFF0000u | dvle[2]);
	chip_write(0x2BD, mask);
}

static void paint_vertices(const Drawn *d)
{
	int last = 0;
	for (int i = 0; i < d->count; i++) {
		last = d->indices[i] > last ? d->indices[i] : last;
	}
	const u32 base = 0x10000000u;
	u32 format[2] = {0, 0xFFFu << 16}, order[2] = {0, 0};
	for (int a = 0; a < d->attr.count; a++) {
		const u32 bits = (u32)(d->attr.loader[a].size - 1) << 2 | (u32)d->attr.loader[a].format;
		format[a / 8] |= bits << (a % 8 * 4);
		format[1] = (format[1] & ~(0xF0000000u | 1u << (a + 16))) | (u32)a << 28;
		order[a / 8] |= (u32)d->attr.loader[a].reg << (a % 8 * 4);
	}
	chip_write(0x200, base >> 3);
	chip_write(0x201, format[0]), chip_write(0x202, format[1]);
	chip_write(0x2BB, order[0]), chip_write(0x2BC, order[1]);
	chip_write(0x242, (u32)d->attr.count - 1);
	for (int b = 0; b < 12; b++) {
		const bool on = b < d->buf.bufCount;
		const u32 stride = on ? (u32)d->buf.buffer[b].stride : 0;
		chip_write(0x203 + 3 * (u32)b, on ? mapped(d->buf.buffer[b].data, (size_t)(last + 1) * stride) - base : 0);
		chip_write(0x204 + 3 * (u32)b, on ? (u32)d->buf.buffer[b].permutation : 0);
		chip_write(0x205 + 3 * (u32)b, on ? (u32)(d->buf.buffer[b].permutation >> 32) | stride << 16 | (u32)d->buf.buffer[b].count << 28 : 0);
	}
	chip_write(0x227, (mapped(d->indices, (size_t)d->count * 2) - base) | 1u << 31);
	chip_write(0x228, (u32)d->count);
	chip_write(0x22A, 0);
}

static void paint_textures(const Drawn *d)
{
	static const u32 first[3] = {0x081, 0x091, 0x099}, type[3] = {0x08E, 0x096, 0x09E};
	u32 on = 0;
	for (int i = 0; i < 3; i++) {
		const C3D_Tex *t = d->tex[i];
		if (t == NULL || t->data == NULL) {
			continue;
		}
		on |= 1u << i;
		chip_write(first[i], 0);
		chip_write(first[i] + 1, (u32)t->width << 16 | t->height);
		chip_write(first[i] + 2, d->texParam[i]);
		chip_write(first[i] + 3, (u32)t->minLevel << 24 | (u32)t->maxLevel << 16);
		chip_write(first[i] + 4, mapped(t->data, t->size * 2) >> 3);
		chip_write(type[i], t->fmt);
	}
	chip_write(0x080, 0x11000u | on); /* (and the texture cache is emptied) */
}

static void paint_stages(const Drawn *d)
{
	static const u32 stage[6] = {0x0C0, 0x0C8, 0x0D0, 0x0D8, 0x0F0, 0x0F8};
	for (int i = 0; i < 6; i++) {
		const C3D_TexEnv *e = &d->env[i];
		u32 source = 0, operand = 0;
		for (int k = 0; k < 3; k++) {
			source |= (u32)e->srcRgb[k] << (4 * k) | (u32)e->srcAlpha[k] << (16 + 4 * k);
			operand |= (u32)e->opRgb[k] << (4 * k) | (u32)e->opAlpha[k] << (12 + 4 * k);
		}
		chip_write(stage[i], source);
		chip_write(stage[i] + 1, operand);
		chip_write(stage[i] + 2, (u32)e->funcRgb | (u32)e->funcAlpha << 16);
		chip_write(stage[i] + 3, e->color);
		chip_write(stage[i] + 4, (u32)e->scaleRgb | (u32)e->scaleAlpha << 16);
	}
	chip_write(0x0E0, (d->fogOn ? 5u : 0u) | (u32)d->kept[0] << 8 | (u32)d->kept[1] << 12);
	chip_write(0x0E1, d->fogColor);
	chip_write(0x0E6, 0);
	for (int i = 0; i < 128; i++) { /* (citro3d, fog.c FogLut_FromArray) */
		const float in = d->fog[i] * 2048, step = d->fog[i + 128] * 2048;
		chip_write(0x0E8, (u32)(in < 0 ? 0 : in > 2047 ? 2047 : in) << 13 | ((u32)(int)step & 0x1FFF));
	}
}

/* one draw on `screen` */
static void paint(const Drawn *d, u32 color, u32 depth)
{
	const u32 viewW = d->viewport[2], viewH = d->viewport[3];
	paint_program(d->program);
	chip_write(0x2C0, 0x80000000u);
	for (int i = 0; i < 96; i++) {
		for (int k = 3; k >= 0; k--) {
			union { float f; u32 u; } v = {d->c[i][k]};
			chip_write(0x2C1, v.u);
		}
	}
	paint_vertices(d);
	paint_textures(d);
	paint_stages(d);
	chip_write(0x040, (u32)d->cull);
	chip_write(0x041, f24((float)viewW / 2)), chip_write(0x043, f24((float)viewH / 2));
	chip_write(0x068, d->viewport[1] << 16 | d->viewport[0]);
	chip_write(0x04D, f24(-1)), chip_write(0x04E, 0), chip_write(0x06D, 1);
	chip_write(0x065, (u32)d->scissor[0]);
	chip_write(0x066, (u32)d->scissor[2] << 16 | (u32)d->scissor[1]);
	chip_write(0x067, (u32)(d->scissor[4] - 1) << 16 | ((u32)(d->scissor[3] - 1) & 0xFFFF));
	chip_write(0x08F, d->lit ? 1 : 0);
	chip_write(0x100, 0x00E40100);
	chip_write(0x101, (u32)d->blend[0] | (u32)d->blend[1] << 8 | (u32)d->blend[2] << 16 | (u32)d->blend[3] << 20 | (u32)d->blend[4] << 24 | (u32)d->blend[5] << 28);
	chip_write(0x104, (d->alphaTest ? 1u : 0u) | (u32)d->alphaFunc << 4 | (u32)d->alphaRef << 8);
	chip_write(0x105, 0);
	chip_write(0x107, 1u | (u32)d->depthFunc << 4 | (u32)d->writes << 8);
	chip_write(0x112, 15), chip_write(0x113, 15), chip_write(0x114, 3), chip_write(0x115, 3);
	chip_write(0x116, 3), chip_write(0x117, 2);
	chip_write(0x11C, depth >> 3), chip_write(0x11D, color >> 3);
	chip_write(0x11E, 1u << 24 | (paintHigh - 1u) << 12 | paintWide);
	chip_write(0x25E, 3u << 8);
	chip_write(0x25F, 1);
	chip_write(0x22F, 1);
	chip_write(0x111, 1), chip_write(0x110, 1); /* (written back) */
}

/* every draw of the last replay(), on a screen of one colour (0xRRGGBBAA) and nothing nearer than the far plane */
static void paint_all(u32 colour)
{
	for (int i = 0; i < SIDE * SIDE; i++) {
		screen[i] = colour, screenDepth[i] = 0xFFFFFF;
	}
	nextAddress = 0x18000000u;
	chip_open();
	const u32 color = mapped(screen, sizeof screen), depth = mapped(screenDepth, sizeof screenDepth);
	for (int i = 0; i < drawCount; i++) {
		paint(&draws[i], color, depth);
	}
	if (chip_wrong()[0] != 0) {
		printf("the GPU: %s\n", chip_wrong());
	}
}

/* a pixel of the screen, 0xRRGGBBAA; y counts from the bottom as Stage3D's clip space does */
static u32 pixel(int x, int y)
{
	const u32 row = (u32)(SIDE - 1 - y), n = (row / 8 * (SIDE / 8) + (u32)x / 8) * 64;
	return screen[n + mortonX[x & 7] + 2u * mortonX[row & 7]];
}

typedef struct { float z; int blendSource, blendDestination, depthCompare, colorMask, clipWidth; bool depthMask; } How;

/* a picture over the whole screen, its pixels unmixed, through Context3D's own door */
static bool quad(BitmapData *picture, How how)
{
	const float z = how.z; /* position, texture coordinates: 0, 0 is the picture's upper left corner */
	const float corners[4 * 5] = {-1, -1, z, 0, 1, 1, -1, z, 1, 1, -1, 1, z, 0, 0, 1, 1, z, 1, 0};
	static const float matrix[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}, nothing[4];
	static BitmapData back;
	back.width = back.height = SIDE;
	Agal v, f;
	agal_begin(&v, false);
	agal(&v, AGAL_M44, AGAL_REG_OUTPUT, 0, "xyzw", VA(0), VC(0));
	agal(&v, AGAL_MOV, AGAL_REG_VARYING, 0, "xyzw", VA(1), NONE);
	agal_begin(&f, true);
	agal_put(&f, AGAL_TEX, 4), agal_put(&f, 0xFu << 16 | (uint32_t)AGAL_REG_TEMP << 24, 4);
	agal_source(&f, SRC(AGAL_REG_VARYING, 0, "xyzw"));
	agal_put(&f, 0, 4), agal_put(&f, AGAL_REG_SAMPLER, 4); /* fs0 <2d, nearest, clamp> */
	agal(&f, AGAL_MOV, AGAL_REG_OUTPUT, 0, "xyzw", VT(0), NONE);
	Stage3D_bufferGen++; /* (as VertexBuffer3D.uploadFromVector does) */
	As3List buffer = floats(corners, 20), index = floats((const float[]){0, 1, 2, 2, 1, 3}, 6), constants = floats(matrix, 16), fc = floats(nothing, 4);
	AnyBox buffers[2] = {any_box(any_obj(&buffer)), any_box(any_obj(&buffer))}, textures[1] = {any_box(any_obj(picture))};
	As3List b = floats(nothing, 2), t = floats(nothing, 1), offsets = floats((const float[]){0, 3}, 2), formats = floats((const float[]){3, 2}, 2),
		strides = floats((const float[]){5, 5}, 2);
	b.items = buffers, t.items = textures, b.compact = t.compact = 0;
	const int keep = AGAL_STENCIL_KEEP, always = AGAL_CMP_ALWAYS;
	if (!s3d_hw_draw(&back, NULL, NULL, agal_bytes(&v), agal_bytes(&f), &b, &offsets, &formats, &strides, &constants, &fc, &t, NULL, &index, 0, 2,
			how.blendSource, how.blendDestination, 0, how.depthMask, how.depthCompare, how.colorMask, 0, 0, how.clipWidth, how.clipWidth < 0 ? -1 : SIDE,
			always, keep, keep, keep, always, keep, keep, keep, 0, 255, 255)) {
		printf("left to the processor: %s\n", lastNote);
		return false;
	}
	return true;
}
