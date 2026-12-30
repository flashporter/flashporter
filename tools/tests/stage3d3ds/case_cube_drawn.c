/* A cube texture whose faces were drawn into: each direction finds the place of the picture that Flash finds there. */
#include "stage3d3ds.h"

/* the face a direction meets and the place on it, 0..1 from the left and the top of the face's picture (Flash; AGAL's cube) */
static int flash_face(const float d[3], float at[2])
{
	const float a[3] = {fabsf(d[0]), fabsf(d[1]), fabsf(d[2])};
	const int axis = a[0] >= a[1] && a[0] >= a[2] ? 0 : a[1] >= a[2] ? 1 : 2;
	const int face = axis * 2 + (d[axis] < 0);
	const float s = axis == 0 ? (d[0] < 0 ? d[2] : -d[2]) : axis == 1 ? d[0] : d[2] < 0 ? -d[0] : d[0];
	const float t = axis == 1 ? (d[1] < 0 ? -d[2] : d[2]) : -d[1];
	at[0] = s / a[axis] / 2 + 0.5f, at[1] = t / a[axis] / 2 + 0.5f;
	return face;
}

int main(void)
{
	Agal p;
	agal_begin(&p, false);
	agal(&p, AGAL_MOV, AGAL_REG_OUTPUT, 0, "xyzw", VA(0), NONE);
	agal(&p, AGAL_MOV, AGAL_REG_VARYING, 0, "xyzw", VA(1), NONE);
	int wrong = 0;
	for (int i = 0; i < 6 * 9; i++) {
		float d[3];
		const int axis = i / 9 % 3;
		d[axis] = i / 27 ? -1 : 1;
		d[(axis + 1) % 3] = (float)(i % 3 - 1) * 0.75f, d[(axis + 2) % 3] = (float)(i / 3 % 3 - 1) * 0.5f;
		float want[2], found[2];
		const int face = flash_face(d, want);
		PicaUnit u = {.v = {{0, 0, 0, 1}, {d[0], d[1], d[2], 1}}}, corner = {.v = {{0.25f, 0.5f, 0, 1}}};
		if (run_vertex(&p, &u, 0, S3D_VPROG_CUBE) == NULL || u.fault[0] || run_vertex(&p, &corner, 0, S3D_VPROG_FLIPY) == NULL || corner.fault[0]) {
			printf("not compiled: %s%s\n", u.fault, corner.fault);
			return 1;
		}
		/* the PICA's cube has the same rule (Azahar, ConvertCubeCoord), z from TEXCOORD0W. Its v goes up the rows of the memory's
		   end: an uploaded picture has its top there, and a drawn one only when it was drawn with -y (s3dSlotCube) */
		const float look[3] = {u.o[1][0], u.o[1][1], u.o[2][0]};
		const int place = flash_face(look, found);
		if (corner.o[0][1] == 0.5f) {
			found[1] = 1 - found[1];
		}
		if (place != face || corner.o[0][0] != 0.25f || fabsf(found[0] - want[0]) > 1e-5f || fabsf(found[1] - want[1]) > 1e-5f) {
			wrong++;
		}
	}
	if (wrong != 0) {
		printf("%d of 54 directions find another place of the cube's picture\n", wrong);
	}
	return wrong != 0;
}
