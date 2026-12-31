/* A shadow map drawn and read by the GPU's shadow unit (PORT_S3D_GPU_SHADOW) and without it: a square hangs over a sloping
   floor. The floor under it is dark, the floor beside it is not, and no part of the floor shades itself. */
#include "pica_pictures.h"

#define MAP 64
static u32 map[MAP * MAP] __attribute__((aligned(128)));

static S3DVProg *program(bool caster, bool pack)
{
	/* the caster: op = v0 = the light's view of it. The floor: op = its place on the screen, v0 = the light's view of it */
	Agal p;
	agal_begin(&p, false);
	agal(&p, AGAL_MOV, AGAL_REG_OUTPUT, 0, "xyzw", VA(0), NONE);
	agal(&p, AGAL_MOV, AGAL_REG_VARYING, 0, "xyzw", caster ? VA(0) : VA(1), NONE);
	return s3d_get_vprog(agal_bytes(&p), 0, pack ? S3D_VPROG_DEPTHPACK : S3D_VPROG_SHADOW | S3D_VPROG_SHADOW2);
}

/* draws the map, then the floor's shadow over white; -> how light it is under the square, and how many pixels beside it are dark */
static bool shadow(bool unit, float slope, float gap, int *dark, int *spots)
{
	static C3D_Tex albedo;
	s3dGpuShadow = unit;
	memset(s3dVProgs, 0, sizeof s3dVProgs), memset(s3dVProgMap, 0, sizeof s3dVProgMap); /* (compiled for the other way) */
	memset(s3dRtts, 0, sizeof s3dRtts);
	s3dRtts[0].used = s3dRtts[0].shadow = true, s3dRtts[0].w = s3dRtts[0].h = MAP;
	if (!s3d_ensure_rtt_vram(0)) {
		return false;
	}
	s3dRtts[0].tex.data = map, s3dRtts[0].tex.size = sizeof map / 2;
	s3dRtts[0].texW = s3dRtts[0].texH = MAP;
	const u16 square[6] = {0, 1, 2, 2, 1, 3};
	static u16 indices[6];
	memcpy(indices, square, sizeof square);

	/* the floor goes from 0.5 - slope to 0.5 + slope away from the light, the square is `gap` nearer than the floor's middle; the
	   screen shows a quarter of the map's width, so that four pixels share a texel */
	float cast[8][4], floorAt[4][8];
	for (int i = 0; i < 4; i++) {
		const float x = i & 1 ? 1.0f : -1.0f, y = i & 2 ? 1.0f : -1.0f, z = 0.5f + slope * x;
		cast[i][0] = x * 0.125f, cast[i][1] = y * 0.125f, cast[i][2] = 0.5f - gap, cast[i][3] = 1;
		cast[i + 4][0] = x, cast[i + 4][1] = y, cast[i + 4][2] = z, cast[i + 4][3] = 1;
		floorAt[i][0] = x, floorAt[i][1] = y, floorAt[i][2] = 0.5f, floorAt[i][3] = 1;
		floorAt[i][4] = x * 0.125f + 0.5f, floorAt[i][5] = 0.5f - y * 0.125f, floorAt[i][6] = 0.5f + slope * x * 0.25f, floorAt[i][7] = 1;
	}
	for (int i = 0; i < MAP * MAP; i++) {
		screen[i] = 0xFFFFFFFFu;
	}
	nextAddress = 0x18000000u;
	chip_open();
	const u32 color = mapped(screen, sizeof screen), depth = mapped(screenDepth, sizeof screenDepth);
	S3DVProg *caster = program(true, true), *receiver = program(false, false);
	for (int which = 0; which < 2; which++) { /* the floor casts too, as it does in a game */
		for (int i = 0; i < SIDE * SIDE; i++) {
			screenDepth[i] = 0xFFFFFF;
		}
		S3DCmd *c = one_draw(caster);
		c->rtIdx = 0, c->fplan.depthPack = true, c->depthCompare = AGAL_CMP_LESS;
		c->vbo[0] = cast[which * 4], c->attrFmt[0] = 4, c->attrStride[0] = 4, c->ibo = indices, c->idxCount = 6;
		s3dRtts[0].depth = !unit;
		if (!unit && which == 1) { /* (its depth buffer still has the square) */
			S3DCmd *two = s3d_cmd_at(1);
			*two = *c, c->vbo[0] = cast[0], s3dCmdCount = 2;
			for (int i = 0; i < SIDE * SIDE; i++) {
				screen[i] = 0xFFFFFFFFu;
			}
		}
		replay(0);
		for (int i = 0; i < drawCount; i++) {
			paint(&draws[i], color, depth);
		}
	}
	if (chip_wrong()[0] != 0) {
		printf("the GPU, for the map: %s\n", chip_wrong());
	}
	memcpy(map, screen, sizeof map);

	S3DCmd *c = one_draw(receiver);
	c->tex = &albedo, c->fplan.hasTex = c->fplan.litShadowMap = true, c->shadowRtt = 0, c->vprogShadow2 = receiver;
	c->depthCompare = AGAL_CMP_ALWAYS;
	c->vbo[0] = floorAt[0], c->vbo[1] = floorAt[0] + 4;
	c->attrFmt[0] = c->attrFmt[1] = 4, c->attrStride[0] = c->attrStride[1] = 8, c->ibo = indices, c->idxCount = 6;
	replay(-1);
	draws[0] = draws[drawCount - 1], drawCount = 1; /* the shadow alone, over white */
	draws[0].depthFunc = GPU_ALWAYS;
	paint_all(0xFFFFFFFFu);
	*dark = (int)(pixel(32, 32) >> 24);
	*spots = 0;
	for (int y = 0; y < SIDE; y++) {
		for (int x = 0; x < SIDE; x++) {
			const bool beside = x < 13 || x > 50 || y < 13 || y > 50; /* (the edge is soft: a texel) */
			*spots += beside && pixel(x, y) >> 24 < 250;
		}
	}
	return true;
}

int main(void)
{
	static const struct { bool unit; float slope, gap; } ways[] = {{false, 0, 0.3f}, {true, 0, 0.3f}, {true, 0, 0.05f}, {true, 0.45f, 0.3f}, {true, -0.45f, 0.3f}};
	int wrong = 0;
	for (size_t i = 0; i < sizeof ways / sizeof ways[0]; i++) {
		int dark = 0, spots = 0;
		if (!shadow(ways[i].unit, ways[i].slope, ways[i].gap, &dark, &spots)) {
			printf("no map\n");
			return 1;
		}
		if (dark > 100 || (ways[i].unit && spots != 0)) { /* (the combiners compare with a mean of distances: a wider shadow) */
			printf("%s, slope %.2f, %.2f above the floor: %d under the square, %d dark spots beside it\n", ways[i].unit ? "the shadow unit" : "the combiners",
				ways[i].slope, ways[i].gap, dark, spots);
			wrong++;
		}
	}
	return wrong != 0;
}
