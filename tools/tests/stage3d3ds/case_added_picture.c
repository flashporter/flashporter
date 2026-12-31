/* A mesh drawn twice, the second time with a picture that is added to the first (a glow, a light map): both are drawn. Only an
   added LIGHT pass that the combiners cannot make may be left out (s3d_hw_draw's ADAPTATION for Away3D's MultiPassMaterial). */
#include "stage3d3ds.h"

static BitmapData back, pictures[2];

static bool draw(int picture, int destination, const float *factor)
{
	static const float corners[3 * 5] = {0, 0, 0, 0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1};
	static const float matrix[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}, nothing[4];
	static As3List buffer, index; /* the same buffers both times */
	buffer = floats(corners, 15), index = floats((const float[]){0, 1, 2}, 3);
	Agal v, f;
	agal_begin(&v, false);
	agal(&v, AGAL_M44, AGAL_REG_OUTPUT, 0, "xyzw", VA(0), VC(0));
	agal(&v, AGAL_MOV, AGAL_REG_VARYING, 0, "xyzw", VA(1), NONE);
	agal_begin(&f, true);
	agal_tex(&f, 0, 0, 0);
	agal(&f, factor != NULL ? AGAL_MUL : AGAL_MOV, AGAL_REG_OUTPUT, 0, "xyzw", VT(0), factor != NULL ? SRC(AGAL_REG_CONSTANT, 0, "xyzw") : NONE);
	As3List constants = floats(matrix, 16), fc = floats(factor != NULL ? factor : nothing, 4), b = floats(nothing, 2), t = floats(nothing, 1),
		offsets = floats((const float[]){0, 3}, 2), formats = floats((const float[]){3, 2}, 2), strides = floats((const float[]){5, 5}, 2);
	AnyBox buffers[2] = {any_box(any_obj(&buffer)), any_box(any_obj(&buffer))}, textures[1] = {any_box(any_obj(&pictures[picture]))};
	b.items = buffers, t.items = textures, b.compact = t.compact = 0;
	const int keep = AGAL_STENCIL_KEEP, always = AGAL_CMP_ALWAYS;
	return s3d_hw_draw(&back, NULL, NULL, agal_bytes(&v), agal_bytes(&f), &b, &offsets, &formats, &strides, &constants, &fc, &t, NULL, &index, 0, 1,
		1, destination, 0, destination == 0, AGAL_CMP_LESS_EQUAL, 15, 0, 0, -1, -1, always, keep, keep, keep, always, keep, keep, keep, 0, 255, 255);
}

int main(void)
{
	static const float half[4] = {0.5f, 0.5f, 0.5f, 1};
	int wrong = 0;
	back.width = back.height = 64;
	for (int i = 0; i < 2; i++) {
		pictures[i].width = pictures[i].height = 8;
		pictures[i].solid = pictures[i].transparent = true;
		pictures[i].solidColor = 0x80402010u;
		pictures[i].serial = (uint32_t)i + 1;
	}
	for (int k = 0; k < 2; k++) {
		s3dCmdCount = 0;
		if (!draw(0, 0, NULL) || !draw(1, 1, k == 0 ? NULL : half)) {
			printf("left to the processor: %s\n", lastNote);
			return 1;
		}
		replay(-1);
		if (drawCount != 2) {
			printf("an added picture%s: %d draws of 2\n", k == 0 ? "" : " times a constant", drawCount);
			wrong++;
		}
	}
	return wrong != 0;
}
