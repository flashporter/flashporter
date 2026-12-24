/* Meshes whose joints do not fit the vertex unit are worked out on the CPU, into memory the GPU reads later: the queue is drawn at
   the frame's end, the last frame's while the next is made. Each keeps its own vertices until then. */
#include "stage3d3ds.h"

enum { MESHES = 40 };
static float *vertices[2][MESHES];

static As3List numbers(float *items, uint32_t n)
{
	static const As3Class any;
	return (As3List){.klass = &any, .items = (AnyBox *)items, .length = n, .capacity = n, .compact = 5};
}

static bool mesh(int frame, int i)
{
	float x = (float)(frame * 1000 + i);
	float position[9] = {x, 0, 0, x, 1, 0, x, 0, 1}, joint[3] = {100, 100, 100}, weight[3] = {1, 1, 1}, constants[128 * 4] = {0};
	constants[100 * 4] = constants[101 * 4 + 1] = constants[102 * 4 + 2] = 1; /* the joint's matrix: nothing moves */
	As3List lists[3] = {numbers(position, 9), numbers(joint, 3), numbers(weight, 3)}, vertexConstants = numbers(constants, 128 * 4);
	AnyBox objects[3];
	for (int k = 0; k < 3; k++) {
		objects[k] = any_box(any_obj(&lists[k]));
	}
	double offset[3] = {0, 0, 0}, stride[3] = {3, 1, 1};
	As3List buffers = numbers(NULL, 3), offsets = numbers(NULL, 3), strides = numbers(NULL, 3);
	buffers.items = objects, buffers.compact = 0;
	offsets.items = (AnyBox *)offset, offsets.compact = 2;
	strides.items = (AnyBox *)stride, strides.compact = 2;
	S3DVProg program = {.valid = true, .hasSkin = true, .skinPosAttr = 0, .skinIdxAttr = 1, .skinWgtAttr = 2, .skinUvAttr = 0xFF, .skinJoints = 1,
		.skinMvpBase = 0, .skinModelBase = 0xFF};
	static uint16_t indices[3] = {0, 1, 2};
	S3DFragPlan plan = {0};
	if (!s3d_try_skin_draw(&program, -1, &plan, &buffers, &offsets, &strides, &vertexConstants, NULL, NULL, indices, 3, 0, 0, 0, false, 0, 15, 0, 0, -1, -1)) {
		printf("mesh %d: not drawn (%s)\n", i, lastNote);
		return false;
	}
	vertices[frame][i] = s3d_cmd_at(s3dCmdCount - 1)->vbo[0];
	return true;
}

int main(void)
{
	int lost[3] = {0};
	for (int frame = 0; frame < 2; frame++) {
		renderFrame++;
		s3dCmdCount = 0;
		for (int i = 0; i < MESHES; i++) {
			if (!mesh(frame, i)) {
				return 1;
			}
		}
		for (int i = 0; i < MESHES; i++) {
			lost[frame] += vertices[frame][i][0] != (float)(frame * 1000 + i);
		}
	}
	for (int i = 0; i < MESHES; i++) {
		lost[2] += vertices[0][i][0] != (float)i;
	}
	if (lost[0] + lost[1] + lost[2] > 0) {
		printf("of %d meshes %d and %d were drawn with the vertices of another, the GPU lost %d of the first frame\n", MESHES, lost[0], lost[1], lost[2]);
	}
	return lost[0] + lost[1] + lost[2] > 0;
}
