/* PORT_S3D_CULL_RUNS: of a large mesh the parts outside the view are not drawn. Every triangle that could be seen is, in each of many
   views, for both eyes and a shifted part of the stage; a mesh that changes and a program that places corners in its own way are
   drawn whole. */
#define PORT_S3D_CULL_RUNS
#include "stage3d3ds.h"

enum { ACROSS = 64, INDICES = ACROSS * ACROSS * 6 };
static float corners[(ACROSS + 1) * (ACROSS + 1) * 3], order[INDICES];
static int wrong;

/* one picture of the mesh as the game draws it: program `p`, two matrices at vc0 and vc4; then the queue's replay */
static bool picture(const Agal *p, const float constants[32], float eye, float conv, const S3DPart *part)
{
	static BitmapData back;
	static const float nothing[1];
	Agal f;
	agal_begin(&f, true);
	agal(&f, AGAL_MOV, AGAL_REG_OUTPUT, 0, "xyzw", SRC(AGAL_REG_CONSTANT, 0, "xyzw"), NONE);
	static const float white[4] = {1, 1, 1, 1};
	back.width = back.height = 64;
	As3List vcs = floats(constants, 32), fcs = floats(white, 4), none = floats(nothing, 0);
	static As3List keptCorners, keptIndices; /* (a buffer is known by its address) */
	keptCorners = floats(corners, sizeof corners / sizeof corners[0]), keptIndices = floats(order, INDICES);
	AnyBox buffers[1] = {any_box(any_obj(&keptCorners))};
	As3List b = floats(nothing, 1), offsets, formats, strides;
	b.items = buffers, b.compact = 0;
	offsets = floats((const float[]){0}, 1), formats = floats((const float[]){3}, 1), strides = floats((const float[]){3}, 1);
	renderFrame++;
	Stage3D_bufferGen++;
	s3dCmdCount = 0;
	const int keep = AGAL_STENCIL_KEEP, always = AGAL_CMP_ALWAYS;
	if (!s3d_hw_draw(&back, NULL, NULL, agal_bytes(p), agal_bytes(&f), &b, &offsets, &formats, &strides, &vcs, &fcs, &none, NULL, &keptIndices, 0,
			INDICES / 3, 1, 0, 0, true, AGAL_CMP_LESS, 15, 0, 0, -1, -1, always, keep, keep, keep, always, keep, keep, keep, 0, 255, 255)) {
		return false;
	}
	static C3D_RenderTarget screen;
	drawCount = clearCount = 0;
	s3d_fog_init();
	s3d_replay_target(&screen.frameBuf, 64, 64, -1, eye, conv, part, -1);
	return true;
}

/* which triangles were drawn; each has the unit's places of its corners, as the program left them: one that is not wholly beyond one
   side of the view has to be there. -> how many are missing though they may be seen */
static int missing(const Drawn *whole, int *drawn)
{
	static bool there[INDICES / 3];
	static float at[(ACROSS + 1) * (ACROSS + 1)][4];
	memset(there, 0, sizeof there);
	const u16 *first = s3d_cmd_at(0)->ibo;
	int twice = 0;
	*drawn = 0;
	for (int d = 0; d < drawCount; d++) {
		const int from = (int)(draws[d].indices - first);
		if (from % 3 != 0 || draws[d].count % 3 != 0 || from + draws[d].count > INDICES) {
			printf("a draw begins at %d\n", from);
			return -1;
		}
		for (int t = from / 3; t < (from + draws[d].count) / 3; t++) {
			twice += there[t];
			there[t] = true, ++*drawn;
		}
	}
	for (int i = 0; i < (ACROSS + 1) * (ACROSS + 1); i++) {
		PicaUnit u;
		pica_vertex(&u, whole, i);
		memcpy(at[i], u.o[0], sizeof at[i]);
	}
	int lost = twice;
	for (int t = 0; t < INDICES / 3; t++) {
		int beyond[6] = {0};
		for (int k = 0; k < 3; k++) {
			const float *o = at[first[t * 3 + k]];
			beyond[0] += o[0] < -o[3], beyond[1] += o[0] > o[3], beyond[2] += o[1] < -o[3], beyond[3] += o[1] > o[3];
			beyond[4] += o[2] > 0, beyond[5] += o[2] < -o[3];
		}
		bool outside = false;
		for (int s = 0; s < 6; s++) {
			outside |= beyond[s] == 3;
		}
		lost += !outside && !there[t];
	}
	return lost;
}

/* rows of the camera at (x, 3, z), turned by `turn`, 60 degrees wide */
static void camera(float m[16], float x, float z, float turn)
{
	const float c = cosf(turn), s = sinf(turn), wide = 1.732f, near = 0.5f, far = 500;
	const float view[12] = {c, 0, -s, -c * x + s * z, 0, 1, 0, -3, s, 0, c, -s * x - c * z};
	for (int k = 0; k < 4; k++) {
		const float one = k == 3;
		m[k] = wide * view[k], m[4 + k] = wide * view[4 + k];
		m[8 + k] = far / (far - near) * (view[8 + k] - near * one), m[12 + k] = view[8 + k];
	}
}

int main(void)
{
	for (int y = 0, n = 0; y < ACROSS; y++) { /* a hilly floor, 128 x 128, in blocks as a modelling program would write them */
		for (int x = 0; x < ACROSS; x++) {
			const int block = y / 8 * 8 + x / 8, in = y % 8 * 8 + x % 8;
			n = (block * 64 + in) * 6;
			const int a = y * (ACROSS + 1) + x;
			const int c[6] = {a, a + 1, a + ACROSS + 1, a + ACROSS + 1, a + 1, a + ACROSS + 2};
			for (int k = 0; k < 6; k++) {
				order[n + k] = (float)c[k];
			}
		}
	}
	for (int i = 0; i < (ACROSS + 1) * (ACROSS + 1); i++) {
		const int x = i % (ACROSS + 1), z = i / (ACROSS + 1);
		corners[i * 3] = (float)(x - 32) * 2, corners[i * 3 + 1] = sinf((float)x * 0.7f) * cosf((float)z * 0.4f), corners[i * 3 + 2] = (float)(z - 32) * 2;
	}
	Agal one, two, own;
	agal_begin(&one, false); /* Away3D's: the corner goes through a temp */
	agal(&one, AGAL_MOV, AGAL_REG_TEMP, 0, "xyzw", VA(0), NONE);
	agal(&one, AGAL_M44, AGAL_REG_TEMP, 1, "xyzw", VT(0), VC(0));
	agal(&one, AGAL_MOV, AGAL_REG_OUTPUT, 0, "xyzw", VT(1), NONE);
	agal_begin(&two, false);
	agal(&two, AGAL_M44, AGAL_REG_TEMP, 0, "xyzw", VA(0), VC(4));
	agal(&two, AGAL_M44, AGAL_REG_OUTPUT, 0, "xyzw", VT(0), VC(0));
	agal_begin(&own, false); /* moves the corner first */
	agal(&own, AGAL_ADD, AGAL_REG_TEMP, 0, "xyzw", VA(0), VC(4));
	agal(&own, AGAL_M44, AGAL_REG_OUTPUT, 0, "xyzw", VT(0), VC(0));

	float constants[32] = {0};
	for (int i = 0; i < 4; i++) {
		constants[16 + i * 5] = 1;
	}
	constants[16 + 3] = 7; /* the second matrix: 7 to the right */
	const S3DPart part = {.x = 0.4f, .y = 0.7f, .boxR = 64, .boxT = 64};
	long all = 0, kept = 0, mostDraws = 0;
	for (int way = 0; way < 4; way++) {
		const Agal *p = way == 1 ? &two : &one;
		const S3DPart *shifted = way == 3 ? &part : NULL;
		const float eye = way == 2 ? 0.08f : 0;
		for (int i = 0; i < 48; i++) {
			camera(constants, (float)(i * 7 % 50) - 25, (float)(i * 11 % 60) - 30, (float)i * 0.37f);
			if (!picture(p, constants, eye, 12, shifted)) {
				printf("left to the CPU: %s\n", lastNote);
				return 1;
			}
			int drawn;
			const int lost = missing(&draws[0], &drawn);
			if (drawCount == 0 || lost != 0) {
				printf("way %d, view %d: %d triangles are missing or drawn twice, in %d draws\n", way, i, lost, drawCount);
				wrong++;
				continue;
			}
			if (way == 0 && i < 2 && drawn != INDICES / 3) {
				printf("picture %d: not whole\n", i);
				wrong++;
			}
			if (i >= 8) {
				all += INDICES / 3, kept += drawn;
				mostDraws = drawCount > mostDraws ? drawCount : mostDraws;
			}
		}
	}
	if (kept * 2 > all || mostDraws < 2 || mostDraws > S3D_RUN_SPANS) {
		printf("%ld of %ld triangles drawn, in up to %ld draws\n", kept, all, mostDraws);
		wrong++;
	}
	/* programs and meshes that are left alone */
	camera(constants, 0, 0, 1);
	for (int i = 0; i < 6; i++) {
		picture(&own, constants, 0, 0, NULL);
		if (drawCount != 1 || draws[0].count != INDICES) {
			printf("a program that moves the corners is not drawn whole\n");
			wrong++;
		}
	}
	for (int i = 0; i < 6; i++) {
		for (int k = 0; k < 200 * 3; k++) {
			corners[k] += 0.5f;
		}
		picture(&one, constants, 0, 0, NULL);
		if (drawCount != 1 || draws[0].count != INDICES) {
			printf("a mesh that changes is not drawn whole: %d, %d\n", drawCount, draws[0].count);
			wrong++;
		}
	}
	if (getenv("SHOW") != NULL) {
		printf("%ld of %ld, up to %ld draws\n", kept, all, mostDraws);
		return 1;
	}
	return wrong != 0;
}
