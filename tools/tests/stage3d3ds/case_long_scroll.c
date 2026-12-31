/* A texture that has scrolled for minutes: the 3DS's GPU counts texels in 16 bits, so the place that is added is kept small by whole
   repeats. Not where the texture does not repeat, and not a constant that something else reads too. */
#include "stage3d3ds.h"

static int wrong;

/* the numbers that a draw sends for the texture's place in x and y */
static void look(const char *name, int kind, uint32_t wrap, float x, float y, float wantX, float wantY)
{
	static BitmapData back, picture;
	back.width = back.height = 64;
	picture.width = picture.height = 8, picture.solid = picture.transparent = true, picture.solidColor = 0x80FFFFFFu, picture.serial = 9;
	static const float corners[3 * 5] = {0, 0, 0, 0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1}, nothing[4];
	const float vc[7 * 4] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 1, 0, 0, x, 0, 1, 0, y, x, y, 0, 0};
	Agal v, f;
	agal_begin(&v, false);
	agal(&v, AGAL_M44, AGAL_REG_OUTPUT, 0, "xyzw", VA(0), VC(0));
	if (kind == 1) { /* add v0, va1, vc6 */
		agal(&v, AGAL_ADD, AGAL_REG_VARYING, 0, "xyzw", VA(1), VC(6));
	} else { /* Away3D's uvTransform */
		agal(&v, AGAL_DP4, AGAL_REG_VARYING, 0, "x", VA(1), VC(4));
		agal(&v, AGAL_DP4, AGAL_REG_VARYING, 0, "y", VA(1), VC(5));
		agal(&v, AGAL_MOV, AGAL_REG_VARYING, 0, "zw", VA(1), NONE);
	}
	if (kind == 2) { /* another reader of vc4 */
		agal(&v, AGAL_ADD, AGAL_REG_TEMP, 0, "xyzw", VA(0), VC(4));
		agal(&v, AGAL_MOV, AGAL_REG_OUTPUT, 0, "xyzw", VT(0), NONE);
	}
	agal_begin(&f, true);
	agal_put(&f, AGAL_TEX, 4), agal_put(&f, 0xFu << 16 | (uint32_t)AGAL_REG_TEMP << 24, 4);
	agal_source(&f, SRC(AGAL_REG_VARYING, 0, "xyzw"));
	agal_put(&f, 0, 4), agal_put(&f, (uint32_t)AGAL_REG_SAMPLER | wrap << 20 | 1u << 28, 4);
	agal(&f, AGAL_MOV, AGAL_REG_OUTPUT, 0, "xyzw", VT(0), NONE);
	As3List buffer = floats(corners, 15), index = floats((const float[]){0, 1, 2}, 3), constants = floats(vc, 28), fc = floats(nothing, 4);
	AnyBox buffers[2] = {any_box(any_obj(&buffer)), any_box(any_obj(&buffer))}, textures[1] = {any_box(any_obj(&picture))};
	As3List b = floats(nothing, 2), t = floats(nothing, 1), offsets = floats((const float[]){0, 3}, 2), formats = floats((const float[]){3, 2}, 2),
		strides = floats((const float[]){5, 5}, 2);
	b.items = buffers, t.items = textures, b.compact = t.compact = 0;
	const int keep = AGAL_STENCIL_KEEP, always = AGAL_CMP_ALWAYS;
	s3dCmdCount = 0;
	if (!s3d_hw_draw(&back, NULL, NULL, agal_bytes(&v), agal_bytes(&f), &b, &offsets, &formats, &strides, &constants, &fc, &t, NULL, &index, 0, 1,
			1, 0, 0, true, always, 15, 0, 0, -1, -1, always, keep, keep, keep, always, keep, keep, keep, 0, 255, 255)) {
		printf("%s: left to the processor (%s)\n", name, lastNote);
		wrong++;
		return;
	}
	const float *sent = s3d_cmd_at(0)->vconst, gotX = kind == 1 ? sent[24] : sent[19], gotY = kind == 1 ? sent[25] : sent[23];
	if (fabsf(gotX - wantX) > 1e-4f || fabsf(gotY - wantY) > 1e-4f) {
		printf("%s: %g %g, wanted %g %g\n", name, gotX, gotY, wantX, wantY);
		wrong++;
	}
}

int main(void)
{
	look("a row", 0, 1, 200.25f, -300.25f, 0.25f, 0.75f);
	look("a sum", 1, 1, 200.25f, -300.25f, 0.25f, 0.75f);
	look("a short way", 0, 1, 1.25f, -3.5f, 1.25f, -3.5f);
	look("no repeat", 0, 0, 200.25f, 300.25f, 200.25f, 300.25f);
	look("repeats down only", 0, 2, 200.25f, 300.25f, 200.25f, 0.25f);
	look("another reader", 2, 1, 200.25f, 300.25f, 200.25f, 0.25f);
	return wrong != 0;
}
