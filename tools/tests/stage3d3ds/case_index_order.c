/* A mesh that stays is drawn with its triangles in another order after a while (s3d_order_indices); one that is mixed with what is
   behind it keeps the game's order, also when it had another before, and what an older frame draws from stays whole. */
#include "stage3d3ds.h"

enum { SIDE = 20, COUNT = SIDE * SIDE * 6 };

static uint16_t *frames(As3List *mesh, bool anyOrder, int n)
{
	uint16_t *at = NULL;
	for (int i = 0; i < n; i++) {
		renderFrame++;
		s3d_free_retired();
		at = s3d_get_ibo(mesh, 0, COUNT, anyOrder);
		s3d_order_indices();
	}
	return at;
}

int main(void)
{
	static float numbers[COUNT];
	int n = 0, wrong = 0;
	for (int i = 0; i < SIDE * SIDE; i++) {
		const int a = i / SIDE * (SIDE + 1) + i % SIDE, c = a + SIDE + 1;
		const int six[6] = {a, c + 1, c, a, a + 1, c + 1};
		for (int k = 0; k < 6; k++) {
			numbers[n++] = (float)six[k];
		}
	}
	Stage3D_bufferGen++;
	As3List mesh = floats(numbers, COUNT);
	uint16_t *first = frames(&mesh, true, 5);
	if (first == NULL || first[1] != (uint16_t)numbers[1] || frames(&mesh, true, 5) != first) {
		printf("changed at once\n");
		return 1;
	}
	const uint32_t before = IndexOrder_runs(first, COUNT, 16);
	uint16_t *then = frames(&mesh, true, 40);
	const uint32_t after = IndexOrder_runs(then, COUNT, 16);
	if (then == first || after > before * 8 / 10) {
		printf("not ordered: %u corners, before %u\n", (unsigned)after, (unsigned)before);
		wrong++;
	}
	uint16_t *mixed = frames(&mesh, false, 1);
	for (int i = 0; i < COUNT; i++) {
		if (mixed == NULL || mixed == then || mixed[i] != (uint16_t)numbers[i]) {
			printf("a mixed draw has not the game's order\n");
			wrong++;
			break;
		}
	}
	if (frames(&mesh, true, 60) != mixed) {
		printf("ordered again though a mixed draw needs it as it is\n");
		wrong++;
	}
	return wrong != 0;
}
