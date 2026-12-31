/* room in video memory that was said yes to is not said yes to twice (platform/common/vrampromise.h) */
#include "platform/common/vrampromise.h"

/* video memory of two holes, in KB; a block is cut from the first hole that has room */
static struct { uint32_t left[2]; struct { int hole; uint32_t kb; } block[32]; int blocks; } vramHoles;
static void *vram_hole_take(uint32_t kb)
{
	for (int h = 0; h < 2; h++) {
		if (vramHoles.left[h] >= kb) {
			vramHoles.left[h] -= kb;
			vramHoles.block[vramHoles.blocks].hole = h, vramHoles.block[vramHoles.blocks].kb = kb;
			return &vramHoles.block[vramHoles.blocks++];
		}
	}
	return NULL;
}
static void vram_hole_free(void *block)
{
	const int i = (int)((char *)block - (char *)vramHoles.block) / (int)sizeof vramHoles.block[0];
	vramHoles.left[vramHoles.block[i].hole] += vramHoles.block[i].kb;
}

static int check_vram_promise(int argc, char **argv)
{
	(void)argc, (void)argv;
	static const uint32_t ask[3] = {64, 64, 48};
	VramPromises p = {0};
	bool yes[3];
	vramHoles.left[0] = 88, vramHoles.left[1] = 53, vramHoles.blocks = 0;
	for (int i = 0; i < 3; i++) { /* the game's frame is recorded */
		void *block = vram_hole_take(ask[i]);
		yes[i] = block != NULL;
		if (block != NULL && !VramPromises_keep(&p, block, ask[i])) {
			vram_hole_free(block);
		}
	}
	for (int i = 0; i < 3; i++) { /* ... and drawn: what was said yes to is made */
		if (yes[i]) {
			(void)VramPromises_give(&p, ask[i], vram_hole_free);
			if (vram_hole_take(ask[i]) == NULL) {
				printf("surface %d of %u KB: promised, not made\n", i, (unsigned)ask[i]);
				return 1;
			}
		}
	}
	if (!yes[0] || yes[1] || !yes[2] || p.count != 0) {
		return 2; /* the second is refused at once: its owner draws in another way */
	}
	/* one that was not made after all does not hold its room for ever */
	vramHoles.left[0] = 88, vramHoles.left[1] = 53, vramHoles.blocks = 0;
	if (!VramPromises_keep(&p, vram_hole_take(64), 64) || VramPromises_give(&p, 48, vram_hole_free) ||
		VramPromises_drop(&p, vram_hole_free) != 1 || vramHoles.left[0] != 88 || p.count != 0) {
		return 3;
	}
	/* a full table: refused, nothing written past it */
	for (int i = 0; i < VRAM_PROMISES; i++) {
		if (!VramPromises_keep(&p, vram_hole_take(1), 1)) {
			return 4;
		}
	}
	if (VramPromises_keep(&p, NULL, 1) || VramPromises_drop(&p, vram_hole_free) != VRAM_PROMISES || vramHoles.left[0] + vramHoles.left[1] != 141) {
		return 5;
	}
	printf("ok\n");
	return 0;
}
