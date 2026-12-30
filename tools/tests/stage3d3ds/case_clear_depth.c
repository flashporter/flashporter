/* A texture drawn into has 16 bits of depth, or 24 with the stencil above them: a clear gives the memory fill the depth in
   the bits its buffer has. */
#include "stage3d3ds.h"

int main(void)
{
	static const struct { int format; Number depth; uint32_t word; } ways[] = {
		{GPU_RB_DEPTH16, 1, 0xFFFF}, {GPU_RB_DEPTH16, 0, 0}, {GPU_RB_DEPTH16, 0.5, 0x7FFF},
		{GPU_RB_DEPTH24_STENCIL8, 1, 0x05FFFFFF}, {GPU_RB_DEPTH24_STENCIL8, 0.5, 0x057FFFFF},
	};
	int wrong = 0;
	for (size_t i = 0; i < sizeof ways / sizeof ways[0]; i++) {
		static C3D_RenderTarget target;
		target.frameBuf.depthFmt = ways[i].format;
		s3dRtts[0].rt = &target, s3dRtts[0].depth = true;
		S3DCmd *c = one_draw(NULL);
		c->isClear = true, c->rtIdx = 0;
		c->clearMask = AGAL_CLEAR_DEPTH | AGAL_CLEAR_COLOR;
		c->clearDepth = (uint32_t)((float)ways[i].depth * 16777215.0f); /* s3d_hw_clear */
		c->clearStencil = 5;
		replay(0);
		uint32_t seen = clears[0].depth & (ways[i].format == GPU_RB_DEPTH16 ? 0xFFFFu : 0xFFFFFFFFu); /* what the fill uses */
		if (clearCount != 1 || seen != ways[i].word) {
			printf("depth %g in format %d: %d clears, %08x\n", (double)ways[i].depth, ways[i].format, clearCount, (unsigned)seen);
			wrong++;
		}
	}
	return wrong != 0;
}
