/* PORT_S3D_VRAM_MESHES: buffers that stay the same for a second are read from video memory, and their bytes are the same there. One
   that the game fills again is read from main memory at once, and its copy is given back two pictures later. Without room in video
   memory there are no copies. */
#define PORT_S3D_VRAM_MESHES 64
#include <stdint.h>
int GX_RequestDma(uint32_t *from, uint32_t *to, uint32_t bytes);
#include "stage3d3ds.h"

static int jobs;
int GX_RequestDma(uint32_t *from, uint32_t *to, uint32_t bytes)
{
	jobs++;
	memcpy(to, from, bytes);
	return 0;
}

static float corners[2][24];
static As3List list[2], indices;
static S3DVProg *program;
static int wrong;

/* one picture with a draw of each buffer; -> how many of the two draws read video memory for corners and for indices */
static int picture(void)
{
	size_t bytes;
	S3DCmd c[2];
	renderFrame++;
	for (int i = 0; i < 2; i++) {
		c[i] = *one_draw(program);
		for (int k = 0; k < S3D_MAX_SLOTS; k++) {
			c[i].vbo[k] = c[i].vbo[k] != NULL ? s3d_get_vbo(&list[i], &bytes) : NULL;
		}
		c[i].ibo = s3d_get_ibo(&indices, 0, 64);
		c[i].blendDst = 1, c[i].depthMask = false; /* (they stay in this order) */
	}
	s3d_mesh_frame();
	*s3d_cmd_at(0) = c[0], *s3d_cmd_at(1) = c[1];
	s3dCmdCount = 2;
	replay(-1);
	int fast = 0;
	for (int i = 0; i < 2; i++) {
		const void *from = draws[i].buf.buffer[0].data;
		if (drawCount != 2 || memcmp(from, corners[i], sizeof corners[i]) != 0 || memcmp(draws[i].indices, c[i].ibo, 128) != 0) {
			printf("picture %u, draw %d of %d has other corners or indices\n", (unsigned)renderFrame, i, drawCount);
			wrong++;
		}
		fast += (from != (const void *)c[i].vbo[0]) + (draws[i].indices != (const void *)c[i].ibo) * 10;
	}
	return fast;
}

static void expect(const char *when, int got, int want, int blocks)
{
	if (got != want || vramBlocks != blocks) {
		printf("%s: %d from video memory, not %d; %d copies, not %d\n", when, got, want, vramBlocks, blocks);
		wrong++;
	}
}

int main(void)
{
	static float order[64];
	for (int i = 0; i < 48; i++) {
		corners[i / 24][i % 24] = (float)i;
	}
	indices = floats(order, 64);
	list[0] = floats(corners[0], 24), list[1] = floats(corners[1], 24);
	Agal p;
	agal_begin(&p, false);
	agal(&p, AGAL_M44, AGAL_REG_OUTPUT, 0, "xyzw", VA(0), VC(0));
	program = s3d_get_vprog(agal_bytes(&p), 0, 0);

	expect("new", picture(), 0, 0);
	for (int i = 0; i < 58; i++) {
		(void)picture();
	}
	expect("nearly a second", picture(), 0, 0);
	expect("a second", picture(), 22, 3);
	expect("after it", picture(), 22, 3);
	corners[1][5] = 1000;
	Stage3D_bufferGen++;
	expect("one is filled again", picture(), 21, 3);
	expect("the GPU may still read its copy", picture(), 21, 3);
	expect("it is given back", picture(), 21, 2);
	for (int i = 0; i < S3D_MAX_BUFS; i++) { /* another buffer got the place and the memory of the first */
		if (s3dBufs[i].used && s3dBufs[i].key == (uintptr_t)&list[0]) {
			corners[0][3] = 2000;
			memcpy(s3dBufs[i].data, corners[0], sizeof corners[0]);
			s3d_buf_filled(&s3dBufs[i]);
		}
	}
	expect("another buffer in the same memory", picture(), 20, 2);
	vramFull = true;
	expect("no room", picture(), 0, 2);
	(void)picture();
	expect("all are given back", picture(), 0, 0);
	if (jobs != 3) {
		printf("%d copies were made\n", jobs);
		wrong++;
	}
	return wrong != 0;
}
