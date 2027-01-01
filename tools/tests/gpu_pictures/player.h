/* read before platform/3ds/gpu.c: where citro2d keeps its corners (gpu.c C2dBuffers) when a pointer has 64 bits */
#include <3ds.h>
#include <stddef.h>
#define __C2Di_Context C2Di_OfItsOwnType /* (gpu.c declares it as it sees it) */
#include "tools/tests/console3ds/citro2d/source/internal.h"
#undef __C2Di_Context
#define C2D_BUFFERS_AT offsetof(C2Di_Context, vtxBuf)
