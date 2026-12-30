/* OpenDSP: a program for the sound processor that is not Nintendo's, for a console without sdmc:/3ds/dspfirm.cdc
   (platform/flash/main_3ds.c sound_start). Cellenseres, BSD 2-Clause: vendor/opendsp */
#ifndef FLASHPORTER_OPENDSP_H
#define FLASHPORTER_OPENDSP_H
#include <stddef.h>
#include <stdint.h>

#define OPENDSP_BYTES 222528 /* unpacked (tools/tests/test_opendsp.py) */

/* The component for ndspUseComponent, unpacked into a block of malloc's. libctru keeps the pointer and loads it again after
   every sleep and HOME menu, so the block stays while there is sound; free() it when ndspInit refused it. NULL: no memory */
uint8_t *OpenDsp_unpack(void);

#endif
