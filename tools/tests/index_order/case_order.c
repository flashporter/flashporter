/* platform/3ds/indexorder.h: the same triangles with the same fronts, and fewer runs of the vertex program whatever the cache is. */
#include <stdio.h>
#include "platform/3ds/indexorder.h"

enum { SIDE = 60, MOST = SIDE * SIDE * 6 };
static uint16_t mesh[MOST], other[MOST];
static int wrong;

static int by_value(const void *a, const void *b) { return memcmp(a, b, 6); }

static bool same_triangles(uint32_t count)
{
	static uint16_t a[MOST], b[MOST];
	memcpy(a, mesh, count * 2), memcpy(b, other, count * 2);
	for (uint32_t i = 0; i < count; i += 3) { /* each begins with its least corner: a turned triangle is the same, a mirrored one is not */
		for (uint16_t *t = &a[i]; t != NULL; t = t == &a[i] ? &b[i] : NULL) {
			while (t[0] > t[1] || t[0] > t[2]) {
				const uint16_t first = t[0];
				t[0] = t[1], t[1] = t[2], t[2] = first;
			}
		}
	}
	qsort(a, count / 3, 6, by_value), qsort(b, count / 3, 6, by_value);
	return memcmp(a, b, count * 2) == 0;
}

static void look(const char *name, uint32_t count, float most)
{
	if (!IndexOrder_make(mesh, other, count) || !same_triangles(count)) {
		printf("%s: other triangles\n", name);
		wrong++;
		return;
	}
	for (uint32_t cache = 8; cache <= 32; cache *= 2) {
		const uint32_t before = IndexOrder_runs(mesh, count, cache), after = IndexOrder_runs(other, count, cache);
		if (getenv("SHOW") != NULL) {
			printf("%s, %u corners kept: %.2f runs a triangle, before %.2f\n", name, (unsigned)cache, after * 3.0 / count, before * 3.0 / count);
		}
		if (after > before || (cache == 16 && after * 3.0f / count > most)) {
			printf("%s, %u corners kept: %.2f runs a triangle, before %.2f\n", name, (unsigned)cache, after * 3.0 / count, before * 3.0 / count);
			wrong++;
		}
	}
}

int main(void)
{
	uint32_t n = 0;
	for (int y = 0; y < SIDE; y++) { /* a grid, row by row as Away3D's PlaneGeometry and SphereGeometry write theirs */
		for (int x = 0; x < SIDE; x++) {
			const uint16_t a = (uint16_t)(y * (SIDE + 1) + x), b = (uint16_t)(a + 1), c = (uint16_t)(a + SIDE + 1), d = (uint16_t)(c + 1);
			const uint16_t two[6] = {a, d, c, a, b, d};
			memcpy(&mesh[n], two, sizeof two), n += 6;
		}
	}
	look("a grid by rows", n, 0.75f);
	uint32_t seed = 12345;
	for (uint32_t i = n / 3 - 1; i > 0; i--) { /* the same, shuffled */
		seed = seed * 1664525u + 1013904223u;
		const uint32_t k = (seed >> 8) % (i + 1);
		uint16_t t[3];
		memcpy(t, &mesh[i * 3], 6), memcpy(&mesh[i * 3], &mesh[k * 3], 6), memcpy(&mesh[k * 3], t, 6);
	}
	look("a grid in no order", n, 0.75f);
	for (uint32_t i = 0; i < 3000; i++) { /* triangles that share nothing, some with a corner twice, the last corner number there is */
		mesh[i] = (uint16_t)(65535u - i);
	}
	mesh[4] = mesh[3], mesh[8] = mesh[7] = mesh[6];
	look("nothing shared", 3000, 1e9f);
	return wrong != 0;
}
