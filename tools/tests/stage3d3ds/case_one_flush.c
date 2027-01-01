/* Buffers that a game fills again in every frame cost no call of the GSP service: the end of the frame writes the cache back. */
#include "stage3d3ds.h"

int main(void)
{
	static float corners[4][12];
	static As3List list[4];
	static const float corner[3] = {0, 1, 2};
	static As3List indices;
	indices = floats(corner, 3);
	for (int i = 0; i < 4; i++) {
		list[i] = floats(corners[i], 12);
	}
	int wrong = 0;
	for (int frame = 0; frame < 4; frame++) {
		renderFrame++;
		for (int i = 0; i < 4; i++) {
			for (int k = 0; k < 12; k++) {
				corners[i][k] = (float)(frame * 100 + i * 20 + k);
			}
		}
		Stage3D_bufferGen++;
		for (int i = 0; i < 4; i++) {
			size_t bytes = 0;
			const float *made = s3d_get_vbo(&list[i], &bytes);
			if (made == NULL || bytes != sizeof corners[i] || memcmp(made, corners[i], bytes) != 0) {
				printf("frame %d, buffer %d is not what the game wrote\n", frame, i);
				wrong++;
			}
		}
		if (s3d_get_ibo(&indices, 0, 3) == NULL) {
			printf("no indices\n");
			wrong++;
		}
	}
	if (flushes != 0) {
		printf("%d calls for 16 buffers\n", flushes);
		wrong++;
	}
	return wrong != 0;
}
