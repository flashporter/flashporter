/* The cache of vertex and index buffers looks at a buffer's contents only after an upload into that buffer, and then at all of them.
   One made with Context3DBufferUsage.DYNAMIC_DRAW is not looked at: each upload is a new filling. */
#include "stage3d3ds.h"

void As3Bytes_copyOut(const As3Bytes *b, uint32_t at, void *to, uint32_t bytes) { memcpy(to, b->data + at, bytes); }

static int wrong;
static void expect(bool holds, const char *what)
{
	if (!holds) {
		printf("%s\n", what);
		wrong++;
	}
}

static void make(As3Bytes *b, void *data, size_t bytes)
{
	memset(b, 0, sizeof *b);
	b->klass = &As3Bytes_class, b->data = data, b->length = (uint32_t)bytes;
}

static const float *corners(As3Bytes *b)
{
	size_t bytes;
	return s3d_get_vbo(b, &bytes);
}

static void next(void) { renderFrame += 3; } /* (the GPU has read what was drawn) */

int main(void)
{
	enum { LARGE = 20000 };
	static float large[LARGE], small[64];
	static As3Bytes places[4096]; /* two of them share a place of the map */
	As3Bytes *a = &places[0], *b = NULL;
	for (int i = 1; i < 4096 && b == NULL; i++) {
		b = Stage3D_bufferPlace(&places[i]) == Stage3D_bufferPlace(a) ? &places[i] : NULL;
	}
	if (b == NULL) {
		printf("no two buffers share a place\n");
		return 1;
	}
	make(a, large, sizeof large), make(b, small, sizeof small);
	filled(a), filled(b);
	const float *first = corners(a), *other = corners(b);

	/* one number of a large mesh changes, each time another */
	for (int i = 1; i < LARGE; i += 997) {
		large[i] += 1;
		filled(a), next();
		const float *now = corners(a);
		if (now == NULL || now[i] != large[i]) {
			printf("the change of number %d was not seen\n", i);
			wrong++;
		}
	}
	first = corners(a);

	/* uploads into the one do not have the other looked at (its memory changes here without an upload) */
	As3Bytes *c = &places[1]; /* a place of its own */
	static float third[64];
	make(c, third, sizeof third), filled(c);
	const float *kept = corners(c);
	third[0] = 5, small[0] = 1;
	filled(b), next();
	other = corners(b);
	expect(other[0] == 1, "an upload was not seen");
	expect(corners(c) == kept && kept[0] == 0, "a buffer was looked at though another was filled");
	/* nor do two in one place of the map take it from each other */
	first = corners(a); /* (the upload into the other had it looked at once more) */
	small[0] = 2, large[0] += 1;
	const float was = first[0];
	for (int i = 0; i < 3; i++) {
		next();
		expect(corners(a) == first && first[0] == was && corners(b) == other && other[0] == 1, "two buffers in one place were looked at again");
	}

	/* the same numbers again: a static buffer stays what it is, a dynamic one is filled anew */
	expect(corners(c) == kept, "not kept");
	third[0] = 0;
	filled(c), next();
	expect(corners(c) == kept, "the same numbers were copied again");
	static float fourth[64];
	As3Bytes *d = &places[2];
	make(d, fourth, sizeof fourth), filled(d);
	Stage3D_bufferDynamic[Stage3D_bufferPlace(d)] = 1;
	const float *before = corners(d);
	S3DBuf *known = s3d_buf_known(d, false, 64);
	expect(known != NULL && known->dynamic && !s3d_buf_known(c, false, 64)->dynamic, "dynamicDraw did not reach the buffer");
	expect(corners(d) == before, "filled without an upload");
	filled(d), next();
	expect(corners(d) != before, "a dynamic buffer was compared");

	/* indices: an odd number of them, drawn in two parts */
	static uint16_t order[9] = {0, 1, 2, 3, 4, 5, 6, 7, 8};
	As3Bytes *e = &places[3];
	make(e, order, sizeof order), filled(e);
	const uint16_t *head = s3d_get_ibo(e, 0, 3), *tail = s3d_get_ibo(e, 3, 6);
	order[8] = 1;
	expect(s3d_get_ibo(e, 0, 3) == head && s3d_get_ibo(e, 3, 6) == tail && tail[5] == 8, "indices were looked at without an upload");
	filled(e), next();
	tail = s3d_get_ibo(e, 3, 6);
	expect(tail != NULL && tail[5] == 1, "the last of an odd number of indices was not seen");
	return wrong != 0;
}
