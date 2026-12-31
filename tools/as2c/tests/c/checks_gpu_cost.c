/* @gpu_cost: what the draws of a frame would cost the console's GPU (platform/common/gpu_cost.h) */
#include "platform/common/gpu_cost.h"

static GpuCost gpu_cost_rect(float x, float y, float w, float h, float tw, float th, float right, float low, int bits, int vram)
{
	GpuCost c = {0};
	const float xs[4] = {x, x + w, x, x + w}, ys[4] = {y, y, y + h, y + h}, us[4] = {0, tw, 0, tw}, vs[4] = {0, 0, th, th};
	GpuCost_quad(&c, xs, ys, us, vs, 0, 0, right, low, bits, vram);
	return c;
}

static int check_gpu_cost(int argc, char **argv)
{
	(void)argc, (void)argv;
	int bad = 0;
	#define COST(what) do { if (!(what)) { printf("%d: %s\n", __LINE__, #what); bad++; } } while (0)
	GpuCost c = gpu_cost_rect(0, 0, 400, 240, 400, 240, 400, 240, 32, 1); /* a picture over the whole screen, one to one, from video memory */
	COST(c.pixels == 96000 && c.triangles == 2 && c.vertices == 4 && c.linearKB == 0 && fabs(c.vramKB - 375) < 0.01);
	COST(GpuCost_ms(&c) > 0.70 && GpuCost_ms(&c) < 0.78);
	GpuCost slow = gpu_cost_rect(0, 0, 400, 240, 400, 240, 400, 240, 32, 0); /* ... from the linear heap */
	COST(fabs(slow.linearKB - 375) < 0.01 && slow.vramKB == 0 && GpuCost_ms(&slow) > GpuCost_ms(&c) + 0.2);
	c = gpu_cost_rect(-200, 0, 400, 240, 400, 240, 400, 240, 32, 1); /* half of it beside the screen */
	COST(c.pixels == 48000 && fabs(c.vramKB - 187.5) < 0.01);
	c = gpu_cost_rect(500, 0, 400, 240, 400, 240, 400, 240, 32, 1); /* all of it: its corners still count */
	COST(c.pixels == 0 && c.vramKB == 0 && c.vertices == 4);
	c = gpu_cost_rect(0, 0, 10, 10, 1000, 1000, 400, 240, 32, 0); /* made much smaller: not every texel is read */
	COST(c.pixels == 100 && fabs(c.linearKB - 100.0 * GPU_COST_LINE / 1024) < 0.01);
	const float xs[4] = {100, 200, 50, 150}, ys[4] = {0, 50, 100, 150}, none[4] = {0}; /* turned: its own area, not its box */
	GpuCost turned = {0};
	GpuCost_quad(&turned, xs, ys, none, none, 0, 0, 400, 240, 32, 0);
	COST(fabs(turned.pixels - 12500) < 1);
	if (bad) {
		return 1;
	}
	printf("ok\n");
	return 0;
}
