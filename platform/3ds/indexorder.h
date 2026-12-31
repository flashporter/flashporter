/* THE ORDER OF A MESH'S TRIANGLES. The 3DS's GPU keeps the last corners that its vertex program made: an index that names one of
   them costs no run of the program. Triangles that follow their neighbours therefore cost less than the same triangles in another
   order; the gc3ds project measured 10.05 against 3.73 million triangles a second for one grid on a New 2DS XL (CitroGX's book,
   chapter 4). How many corners the chip keeps is not known to us; the order below is made for 16 and is good for fewer and more.

   IndexOrder_make is Tipsify (Sander, Nehab, Barczak: "Fast Triangle Reordering for Vertex Locality and Reduced Overdraw",
   SIGGRAPH 2007): all triangles around one corner, then around the one of theirs that leaves the cache next. Its time grows with
   the number of triangles only. A triangle keeps its three corners in their order, so its front stays its front. */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

enum { INDEX_ORDER_CACHE = 16 };

/* how often the vertex program runs for these indices with a cache of so many corners, first in first out; 0: no memory */
static uint32_t IndexOrder_runs(const uint16_t *indices, uint32_t count, uint32_t cache)
{
	uint32_t *at = calloc(65536, sizeof *at), runs = 0;
	if (at == NULL) {
		return 0;
	}
	for (uint32_t i = 0; i < count; i++) {
		uint32_t *when = &at[indices[i]];
		if (*when == 0 || runs + 1 - *when > cache - 1) {
			*when = ++runs;
		}
	}
	free(at);
	return runs;
}

/* The same triangles in a better order into out (count indices, three each); false: no memory, out is not whole. */
static bool IndexOrder_make(const uint16_t *indices, uint16_t *out, uint32_t count)
{
	uint32_t corners = 0;
	for (uint32_t i = 0; i < count; i++) {
		corners = indices[i] >= corners ? indices[i] + 1u : corners;
	}
	/* first[c]..first[c + 1]: the triangles at corner c; left: those of them not yet written; at: when c came into the cache */
	uint32_t *first = calloc((size_t)corners + 2, sizeof *first), *left = calloc((size_t)corners + 1, sizeof *left),
		*at = calloc((size_t)corners + 1, sizeof *at), *around = malloc(((size_t)count + 1) * sizeof *around);
	uint16_t *before = malloc(((size_t)count + 1) * sizeof *before); /* the corners written, the newest last */
	uint8_t *written = calloc(count / 3 + 1, 1);
	const bool room = first != NULL && left != NULL && at != NULL && around != NULL && before != NULL && written != NULL;
	if (room) {
		for (uint32_t i = 0; i < count; i++) {
			first[indices[i] + 2]++;
			left[indices[i]]++;
		}
		for (uint32_t c = 2; c <= corners + 1; c++) {
			first[c] += first[c - 1];
		}
		for (uint32_t i = 0; i < count; i++) {
			around[first[indices[i] + 1]++] = i / 3;
		}
		uint32_t made = 0, beforeCount = 0, now = INDEX_ORDER_CACHE + 1, next = 0;
		int64_t centre = 0;
		while (centre >= 0) {
			const uint32_t ringFrom = made;
			for (uint32_t k = first[centre]; k < first[centre + 1]; k++) {
				const uint32_t t = around[k];
				if (written[t] != 0) {
					continue;
				}
				written[t] = 1;
				for (uint32_t j = 0; j < 3; j++) {
					const uint16_t c = indices[t * 3 + j];
					out[made++] = c;
					before[beforeCount++] = c;
					left[c]--;
					if (now - at[c] > INDEX_ORDER_CACHE) {
						at[c] = now++;
					}
				}
			}
			centre = -1;
			int64_t best = -1;
			for (uint32_t k = ringFrom; k < made; k++) { /* the oldest of these corners that is still there after its own triangles */
				const uint16_t c = out[k];
				if (left[c] > 0) {
					const uint32_t age = now - at[c];
					const int64_t worth = age + 2 * left[c] <= INDEX_ORDER_CACHE ? (int64_t)age : 0;
					if (worth > best) {
						best = worth, centre = c;
					}
				}
			}
			while (centre < 0 && beforeCount > 0) { /* none: the newest corner with triangles left */
				const uint16_t c = before[--beforeCount];
				centre = left[c] > 0 ? (int64_t)c : -1;
			}
			while (centre < 0 && next < corners) { /* none: another part of the mesh */
				centre = left[next] > 0 ? (int64_t)next : -1;
				next++;
			}
		}
	}
	free(first), free(left), free(at), free(around), free(before), free(written);
	return room;
}
