/* The hardware fragment lighting (S3D_VPROG_LIGHTENV): the PICA200 turns (0, 0, 1) by the vertex's quaternion into the normal
   and lights a pixel by its product with the light's position (a directional light's vector towards it). It has to be what
   the fragment program computes, dp3 ft, <direction constant>, <normal>. */
#include "stage3d3ds.h"

int main(void)
{
	static const float normals[][3] = {{0, 0, 1}, {1, 0, 0}, {0, 1, 0}, {-0.6f, 0, 0.8f}, {0.48f, 0.64f, -0.6f}, {0, -3, 4}, {0, 0, -1}, {0, 0, -0.7f}};
	static const float direction[3] = {0.6f, 0.0f, 0.8f};
	int wrong = 0;
	for (int varying = 1; varying < 4; varying++) { /* v0: the texture coordinates */
		Agal p;
		agal_begin(&p, false);
		agal(&p, AGAL_MOV, AGAL_REG_VARYING, varying, "xyzw", VA(1), NONE);
		agal(&p, AGAL_MOV, AGAL_REG_VARYING, 0, "xyzw", VA(2), NONE);
		if (varying > 1) { /* one more varying that nothing here needs, written after it */
			agal(&p, AGAL_MOV, AGAL_REG_VARYING, 1, "xyzw", VA(2), NONE);
		}
		agal(&p, AGAL_DP4, AGAL_REG_TEMP, 0, "x", VA(0), VC(0));
		agal(&p, AGAL_SAT, AGAL_REG_TEMP, 0, "x", VT(0), NONE); /* (works in the renderer's own registers) */
		agal(&p, AGAL_MOV, AGAL_REG_OUTPUT, 0, "xyzw", VA(0), NONE);
		for (size_t i = 0; i < sizeof normals / sizeof normals[0]; i++) {
			const float *n = normals[i];
			PicaUnit u = {.v = {{3, 4, 5, 6}, {n[0], n[1], n[2], 1}, {0.25f, 0.5f, 0, 1}}};
			S3DVProg *program = s3d_get_vprog(agal_bytes(&p), 0, S3D_VPROG_LIGHTENV | (uint32_t)varying << 17);
			if (program == NULL) {
				printf("v%d: not compiled\n", varying);
				return 1;
			}
			S3DCmd *c = one_draw(program);
			C3D_Tex albedo = {0};
			c->tex = &albedo, c->fplan.hasTex = true;
			c->litEnv = true, c->litEnvLights = 1;
			memcpy(c->litEnvDir[0], direction, sizeof direction);
			c->litEnvCol[0][0] = c->litEnvCol[0][1] = c->litEnvCol[0][2] = 1;
			replay(-1);
			memcpy(u.c, draws[0].c, sizeof u.c);
			pica_run(&u, program->prog.dvlb);
			const float *q = u.o[3]; /* o1 texture, o2 its w, o3 the quaternion */
			float turned[3] = {2 * (q[0] * q[2] + q[3] * q[1]), 2 * (q[1] * q[2] - q[3] * q[0]), 1 - 2 * (q[0] * q[0] + q[1] * q[1])};
			const C3D_FVec *to = &draws[0].light[0].position;
			float lit = turned[0] * to->x + turned[1] * to->y + turned[2] * to->z;
			float length = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
			float wanted = (n[0] * direction[0] + n[1] * direction[1] + n[2] * direction[2]) / length;
			if (u.fault[0] || !draws[0].lit || !(fabsf(lit - wanted) < 0.01f)) {
				printf("v%d, normal %g %g %g: %s light %g, wanted %g (the normal became %.2f %.2f %.2f)\n", varying, n[0], n[1], n[2], u.fault, lit, wanted,
					turned[0], turned[1], turned[2]);
				wrong++;
			}
		}
	}
	return wrong != 0;
}
