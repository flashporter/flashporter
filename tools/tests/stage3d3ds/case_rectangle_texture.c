/* A picture whose size is no power of two (Context3D.createRectangleTexture, Starling's textures): the middle of each of its pixels
   finds that pixel in the GPU's texture, and past its edge there is the edge, as Flash's clamp has it. */
#include "stage3d3ds.h"

uint32_t *BitmapData_pixelsNow(const BitmapData *b) { return b->pixels; }

static int wrong;

/* the texel of a texture, as the GPU counts them: x from the left, y from below, tiles of 8 x 8 in Morton order */
static uint32_t texel(const C3D_Tex *t, int x, int y)
{
	int z = 0;
	for (int b = 0; b < 3; b++) {
		z |= (x >> b & 1) << (2 * b) | (y >> b & 1) << (2 * b + 1);
	}
	return ((const u32 *)t->data)[(y / 8 * (t->width / 8) + x / 8) * 64 + z];
}

/* draws `picture` with texture coordinates from va1; constants: how many vertex constants the program reads */
static bool drawn(BitmapData *picture, int constants)
{
	static const float corners[3 * 5], count[2] = {5, 5}, matrix[95 * 4] = {[0] = 1, [5] = 1, [10] = 1, [15] = 1}, nothing[4];
	static BitmapData back;
	Agal v, f;
	agal_begin(&v, false);
	agal(&v, AGAL_M44, AGAL_REG_OUTPUT, 0, "xyzw", VA(0), VC(0));
	agal(&v, AGAL_ADD, AGAL_REG_VARYING, 0, "xyzw", VA(1), VC(constants - 1));
	agal_begin(&f, true);
	agal_tex(&f, 0, 0, 0);
	agal(&f, AGAL_MOV, AGAL_REG_OUTPUT, 0, "xyzw", VT(0), NONE);
	back.width = back.height = 64;
	As3List buffer = floats(corners, 15), index = floats((const float[]){0, 1, 2}, 3), vcs = floats(matrix, 95 * 4), fcs = floats(nothing, 4);
	AnyBox buffers[2] = {any_box(any_obj(&buffer)), any_box(any_obj(&buffer))}, textures[1] = {any_box(any_obj(picture))};
	As3List b = floats(nothing, 2), t = floats(nothing, 1), offsets, formats, strides;
	b.items = buffers, t.items = textures, b.compact = t.compact = 0;
	offsets = floats((const float[]){0, 3}, 2), formats = floats((const float[]){3, 2}, 2), strides = floats(count, 2);
	s3dCmdCount = 0;
	renderFrame++;
	const int keep = AGAL_STENCIL_KEEP, always = AGAL_CMP_ALWAYS;
	if (!s3d_hw_draw(&back, NULL, NULL, agal_bytes(&v), agal_bytes(&f), &b, &offsets, &formats, &strides, &vcs, &fcs, &t, NULL, &index, 0, 1,
			1, 0, 0, true, always, 15, 0, 0, -1, -1, always, keep, keep, keep, always, keep, keep, keep, 0, 255, 255)) {
		return false;
	}
	replay(-1);
	return drawCount == 1 && draws[0].tex[0] != NULL;
}

/* the texture's place for the picture's place (u, v), through the program that was drawn with */
static void place(float u, float v, float at[2])
{
	PicaUnit unit;
	memset(&unit, 0, sizeof unit);
	memcpy(unit.c, draws[0].c, sizeof unit.c);
	unit.v[1][0] = u, unit.v[1][1] = v, unit.v[0][3] = unit.v[1][3] = 1;
	pica_run(&unit, draws[0].program);
	at[0] = unit.o[1][0] * (float)draws[0].tex[0]->width, at[1] = unit.o[1][1] * (float)draws[0].tex[0]->height;
}

static uint32_t argb(uint32_t rgba) { return rgba >> 8 | rgba << 24; }

static uint32_t colour(int x, int y, int step) { return (x + y * 3 + step) % 7 == 0 ? 0x80000000u : 0xFF000000u | (uint32_t)(x * 5 & 255) << 16 | (uint32_t)(y * 7 & 255) << 8 | (uint32_t)(x ^ y) & 255; }

/* memory goes from the picture's top: the GPU's v = 0 is its first row there (3dbrew: textures are upside down), so row `y` of `high` */
static int lost(const BitmapData *p, int step)
{
	const C3D_Tex *t = draws[0].tex[0];
	int bad = 0;
	for (int y = 0; y < p->height; y++) {
		for (int x = 0; x < p->width; x++) {
			float at[2];
			place(((float)x + 0.5f) / (float)p->width, ((float)y + 0.5f) / (float)p->height, at);
			/* (in its middle: with GPU_LINEAR nothing of its neighbours comes in) */
			const int tx = (int)floorf(at[0]), ty = (int)floorf(at[1]);
			bad += argb(texel(t, tx, t->height - 1 - ty)) != colour(x, y, step) || fabsf(at[0] - (float)tx - 0.5f) > 0.01f || fabsf(at[1] - (float)ty - 0.5f) > 0.01f;
		}
	}
	return bad;
}

int main(void)
{
	static const int sizes[][2] = {{100, 60}, {300, 200}, {64, 50}, {7, 5}, {257, 128}};
	static uint32_t serial, pixels[300 * 200];
	for (size_t i = 0; i < sizeof sizes / sizeof sizes[0]; i++) {
		static BitmapData pictures[8];
		BitmapData *p = &pictures[i];
		p->width = sizes[i][0], p->height = sizes[i][1], p->transparent = true, p->pixels = pixels, p->serial = ++serial;
		for (int step = 0; step < 2; step++) { /* new, then changed in a part */
			for (int y = 0; y < p->height; y++) {
				for (int x = 0; x < p->width; x++) {
					pixels[y * p->width + x] = colour(x, y, step);
				}
			}
			if (step == 1) {
				p->gen++, p->texDirtyValid = true;
				p->texDirtyX = p->texDirtyY = 0, p->texDirtyW = p->width, p->texDirtyH = p->height;
			}
			if (!drawn(p, 5)) {
				printf("%d x %d: left to the CPU: %s\n", p->width, p->height, lastNote);
				return 1;
			}
			const int bad = lost(p, step);
			if (bad != 0) {
				printf("%d x %d: %d of %d pixels find another one\n", p->width, p->height, bad, p->width * p->height);
				wrong++;
			}
			float at[2]; /* a little past the edge, as a filter or a rounded corner asks for */
			place(1 + 0.4f / (float)p->width, 0.5f / (float)p->height, at);
			const C3D_Tex *t = draws[0].tex[0];
			const int tx = at[0] >= t->width ? t->width - 1 : (int)floorf(at[0]);
			if (argb(texel(t, tx, t->height - 1 - (int)floorf(at[1]))) != colour(p->width - 1, 0, step)) {
				printf("%d x %d: something else past the edge\n", p->width, p->height);
				wrong++;
			}
		}
	}
	/* a program that needs every constant still draws it, spread over the texture as before */
	static BitmapData last;
	last.width = 100, last.height = 60, last.transparent = true, last.pixels = pixels, last.serial = ++serial;
	if (!drawn(&last, 95)) {
		printf("a program with 95 constants is left to the CPU: %s\n", lastNote);
		wrong++;
	} else {
		float at[2];
		place(1, 1, at);
		if (at[0] != 128 || at[1] != 64) {
			printf("a program with 95 constants: the picture ends at %.1f, %.1f\n", at[0], at[1]);
			wrong++;
		}
	}
	/* one whose size is a power of two has nothing to do with it */
	static BitmapData square;
	square.width = square.height = 64, square.transparent = true, square.pixels = pixels, square.serial = ++serial;
	if (!drawn(&square, 5) || (s3d_cmd_at(0)->vprog->flags & 1ull << 31) != 0) {
		printf("a picture of 64 x 64 is scaled\n");
		wrong++;
	}
	return wrong != 0;
}
