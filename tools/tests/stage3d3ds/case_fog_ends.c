/* A draw with fog (Away3D's FogMethod) gives the fog unit a table of its own: what is far is not seen up to the far plane, and
   the next draw without fog is not fogged, nor is what a later frame draws. */
#include "stage3d3ds.h"

static bool clear_of_fog(const Drawn *d)
{
	for (int i = 0; i < 128; i++) {
		if (d->fog[i] != 1.0f) {
			return false;
		}
	}
	return true;
}

/* what the unit makes of a depth in [0, 1): the entry, and as much of the step as the depth is past it */
static float seen(const Drawn *d, float z)
{
	int i = (int)(z * 128);
	float v = d->fog[i] + d->fog[i + 128] * (z * 128 - (float)i);
	return v < 0 ? 0 : v > 1 ? 1 : v;
}

int main(void)
{
	int wrong = 0;
	Agal p;
	agal_begin(&p, false);
	agal(&p, AGAL_M44, AGAL_REG_OUTPUT, 0, "xyzw", VA(0), VC(0));
	S3DVProg *program = s3d_get_vprog(agal_bytes(&p), 0, 0);
	/* near 1, far 100: clip z = 1.0101 z - 1.0101, w = z */
	static const float projection[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1.010101f, -1.010101f, 0, 0, 1, 0};
	for (int i = 0; i < 3; i++) { /* without, with, without */
		*s3d_cmd_at(i) = *one_draw(program);
	}
	for (int i = 0; i < 3; i++) {
		S3DCmd *c = s3d_cmd_at(i);
		c->vconstCount = 4;
		memcpy(c->vconst, projection, sizeof projection);
		c->fog = i == 1;
		c->fogMin = 10, c->fogInvRange = 1 / 40.0f;
	}
	for (int frame = 0; frame < 2; frame++) {
		s3dCmdCount = 3;
		replay(-1);
		for (int i = 0; i < 3; i++) {
			if (clear_of_fog(&draws[i]) != (i != 1)) {
				printf("frame %d, draw %d: %s\n", frame, i, i == 1 ? "no fog" : "fog of another draw");
				wrong++;
			}
		}
	}
	static const float far[] = {60, 80, 99};
	for (int i = 0; i < 3; i++) { /* fogged from 10 to 50 */
		float v = seen(&draws[1], 1.010101f - 1.010101f / far[i]);
		if (v > 0.01f) {
			printf("distance %g: %g of it is seen\n", far[i], v);
			wrong++;
		}
	}
	if (memcmp(now.fog, draws[0].fog, sizeof now.fog) != 0 || !clear_of_fog(&now)) {
		printf("the table is left for what is drawn after\n");
		wrong++;
	}
	return wrong != 0;
}
