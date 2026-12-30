#include "opendsp.h"
#include <stdlib.h>
#include "../../as3/as3.h"

/* 60 KB of the program instead of 217: it is unpacked only on a console without the dumped firmware. The licence is in every
   program that holds it: its second condition asks for that. (The folder is found through -I, as an #include is) */
__asm__(".pushsection .rodata.opendsp, \"a\"\n"
	".balign 4\n"
	".globl opendsp_packed\n"
	"opendsp_packed:\n"
	".incbin \"vendor/opendsp/opendsp.cdc.deflate\"\n"
	".globl opendsp_packed_end\n"
	"opendsp_packed_end:\n"
	".incbin \"vendor/opendsp/LICENSE\"\n"
	".byte 0\n"
	".balign 4\n"
	".popsection\n");
extern const uint8_t opendsp_packed[], opendsp_packed_end[];

uint8_t *OpenDsp_unpack(void)
{
	uint8_t *image = malloc(OPENDSP_BYTES);
	if (image != NULL && !as3_inflate_into(opendsp_packed, (size_t)(opendsp_packed_end - opendsp_packed), image, OPENDSP_BYTES)) {
		free(image);
		image = NULL;
	}
	return image;
}
