/* A vertex whose first floats the program does not read. The console gave such vertices the numbers of others when the stream began
   with the unread bytes (CitroGX, "Faults and their causes"; an emulator does not): every stream begins with an attribute, and still
   counts the whole stride. */
#include "stage3d3ds.h"

int main(void)
{
	int wrong = 0;
	/* three floats that nobody reads, a position, two more, texture coordinates, one more */
	float vertices[3][11];
	for (int i = 0; i < 33; i++) {
		vertices[i / 11][i % 11] = (float)(i + 1);
	}
	/* one stream, and one for each attribute (they share a float, so they do not fit into one) */
	for (int way = 0; way < 2; way++) {
		const int uv = way == 0 ? 8 : 5;
		Agal p;
		agal_begin(&p, false);
		agal(&p, AGAL_MOV, AGAL_REG_OUTPUT, 0, "xyzw", VA(0), NONE);
		agal(&p, AGAL_MOV, AGAL_REG_VARYING, 0, "xyzw", VA(1), NONE);
		S3DVProg *program = s3d_get_vprog(agal_bytes(&p), 0, 0);
		if (program == NULL) {
			printf("not compiled\n");
			return 1;
		}
		S3DCmd *c = one_draw(program);
		c->vbo[0] = c->vbo[1] = vertices;
		c->attrFmt[0] = 3, c->attrOff[0] = 3;
		c->attrFmt[1] = 2, c->attrOff[1] = (uint8_t)uv;
		c->attrStride[0] = c->attrStride[1] = 11;
		replay(-1);
		const Drawn *d = &draws[0];
		for (int b = 0; b < d->buf.bufCount; b++) {
			int bytes = 0;
			for (int k = 0; k < d->buf.buffer[b].count; k++) {
				const int which = (int)(d->buf.buffer[b].permutation >> (4 * k)) & 15;
				bytes += which >= 12 ? 4 * (which - 11) : 4 * d->attr.loader[which].size;
			}
			if ((d->buf.buffer[b].permutation & 15) >= 12) {
				printf("way %d stream %d begins with bytes that nobody reads\n", way, b);
				wrong++;
			}
			if (bytes != (int)d->buf.buffer[b].stride) { /* (a console hangs) */
				printf("way %d stream %d: %d bytes of a stride of %d\n", way, b, bytes, (int)d->buf.buffer[b].stride);
				wrong++;
			}
		}
		for (int v = 0; v < 3; v++) {
			PicaUnit u;
			pica_vertex(&u, d, v);
			if (u.o[0][0] != vertices[v][3] || u.o[0][1] != vertices[v][4] || u.v[1][0] != vertices[v][uv] || u.v[1][1] != vertices[v][uv + 1]) {
				printf("way %d vertex %d: position %g %g, texture %g %g\n", way, v, u.o[0][0], u.o[0][1], u.v[1][0], u.v[1][1]);
				wrong++;
			}
		}
	}
	return wrong != 0;
}
