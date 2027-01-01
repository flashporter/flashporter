/* A large vertex buffer whose positions change in one component only (a height map, water, cloth: every y, never x or z) is
   uploaded again with the new values. Its hash looks at a few hundred places, a fixed step apart: a step that is a multiple of
   the vertex's size lands on x every time, and the old copy was drawn. ByteArray and Vector.<Number>, flat and paged. */
#include "stage3d3ds.h"

enum { SIDE = 200, VERTICES = SIDE * SIDE, FLOATS = VERTICES * 3 };

static void grid(float *f, float y)
{
	for (int i = 0; i < VERTICES; i++) {
		f[i * 3] = (float)(i % SIDE);
		f[i * 3 + 1] = y;
		f[i * 3 + 2] = (float)(i / SIDE);
	}
}

/* -> how many vertices of the copy the GPU gets still have the old y */
static int stale(void *buffer, float *write, char **pages)
{
	size_t bytes = 0;
	grid(write, 0.0f);
	if (pages != NULL) {
		const uint32_t PB = 64u * 1024u - 64u;
		for (uint32_t p = 0, at = 0; at < FLOATS * 4u; p++, at += PB) {
			memcpy(pages[p], (uint8_t *)write + at, FLOATS * 4u - at < PB ? FLOATS * 4u - at : PB);
		}
	}
	Stage3D_bufferGen++;
	if (s3d_get_vbo(buffer, &bytes) == NULL) {
		return -1;
	}
	renderFrame += 3; /* (the first copy is no longer drawn: the slot can be written again) */
	grid(write, 5.0f);
	if (pages != NULL) {
		const uint32_t PB = 64u * 1024u - 64u;
		for (uint32_t p = 0, at = 0; at < FLOATS * 4u; p++, at += PB) {
			memcpy(pages[p], (uint8_t *)write + at, FLOATS * 4u - at < PB ? FLOATS * 4u - at : PB);
		}
	}
	Stage3D_bufferGen++;
	const float *gpu = s3d_get_vbo(buffer, &bytes);
	if (gpu == NULL) {
		return -1;
	}
	int old = 0;
	for (int i = 0; i < VERTICES; i++) {
		old += gpu[i * 3 + 1] != 5.0f;
	}
	return old;
}

/* (bytes.c is not part of this program: its pages, 64 KiB - 64 bytes each) */
void As3Bytes_copyOut(const As3Bytes *b, uint32_t at, void *to, uint32_t n)
{
	const uint32_t PB = 64u * 1024u - 64u;
	for (uint32_t done = 0; done < n;) {
		uint32_t p = (at + done) / PB, in = (at + done) % PB, part = PB - in < n - done ? PB - in : n - done;
		memcpy((char *)to + done, b->pages != NULL ? b->pages[p] + in : b->data + at + done, part);
		done += part;
	}
}

int main(void)
{
	static float flat[FLOATS], paged[FLOATS], vector[FLOATS];
	static const As3Class any;
	As3Bytes bytes = {.klass = &As3Bytes_class, .data = (char *)flat, .length = FLOATS * 4u};
	enum { PAGES = (FLOATS * 4 + 65471) / 65472 };
	static char page[PAGES][65536];
	char *pages[PAGES];
	for (int p = 0; p < PAGES; p++) {
		pages[p] = page[p];
	}
	As3Bytes paging = {.klass = &As3Bytes_class, .pages = pages, .length = FLOATS * 4u};
	As3List list = {.klass = &any, .items = (AnyBox *)vector, .length = FLOATS, .capacity = FLOATS, .compact = 5};
	int a = stale(&bytes, flat, NULL), b = stale(&paging, paged, pages), c = stale(&list, vector, NULL);
	if (a != 0 || b != 0 || c != 0) {
		printf("of %d vertices whose y changed, the GPU got the old y for %d (ByteArray), %d (paged ByteArray), %d (Vector)\n",
			VERTICES, a, b, c);
		return 1;
	}
	return 0;
}
