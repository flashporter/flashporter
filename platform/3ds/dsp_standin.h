/* A DSP component with nothing in it, for the DSP emulation of Azahar (platform/flash/main_3ds.c, sound_start). It holds no
   program: a console, or an emulator that runs the DSP's own code, can play nothing with it.

   Azahar took any bytes as the component until 2026-11-29. Since then it looks at them as the console's dsp module does and
   refuses a wrong one: the size in the header is the size given, "DSP1" stands at 0x100, there are 1 to 10 segments, each
   lies inside the component and inside the DSP's memory, and the SHA-256 kept with it is that of its bytes. This is the
   smallest that passes: the header alone, with one segment of 0 bytes.

   Layout (3dbrew, "DSP Binary"): 0x000 signature (not looked at), 0x100 "DSP1", 0x104 size, 0x108 memory layout, 0x10D type
   of the special segment, 0x10E number of segments, 0x10F flags, 0x120 the segments, 0x30 bytes each: offset, address, size
   (32 bits), 3 bytes, the memory type, the SHA-256.
   Test: tools/tests/test_dsp_standin.py */
#ifndef FLASHPORTER_DSP_STANDIN_H
#define FLASHPORTER_DSP_STANDIN_H
#include <stdint.h>

#define DSP_STANDIN_BYTES 0x300 /* the header with its 10 places for segments */

static const uint8_t dsp_standin[DSP_STANDIN_BYTES] __attribute__((aligned(4))) = {
	[0x100] = 'D', 'S', 'P', '1',
	[0x104] = DSP_STANDIN_BYTES & 0xFF, DSP_STANDIN_BYTES >> 8, 0, 0,
	[0x10E] = 1,
	[0x120] = 0x00, 0x03, 0, 0, /* segment 0: its 0 bytes begin at the component's end */
	[0x12F] = 2,                /* data memory */
	/* the SHA-256 of no bytes */
	[0x130] = 0xE3, 0xB0, 0xC4, 0x42, 0x98, 0xFC, 0x1C, 0x14, 0x9A, 0xFB, 0xF4, 0xC8, 0x99, 0x6F, 0xB9, 0x24,
	0x27, 0xAE, 0x41, 0xE4, 0x64, 0x9B, 0x93, 0x4C, 0xA4, 0x95, 0x99, 0x1B, 0x78, 0x52, 0xB8, 0x55,
};

#endif
