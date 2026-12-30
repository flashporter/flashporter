/* @opendsp: the DSP program for a console without a dumped one (platform/3ds/opendsp.c) comes out of the runtime's own
   inflater as it went in: the CRC-32 of upstream's file. Its layout and SHA-256: tools/tests/test_opendsp.py */
#if !defined(_MSC_VER) && !defined(__EMSCRIPTEN__) /* (no .incbin in these, and neither builds for the console) */
#define OPENDSP_CHECKED
#include "platform/3ds/opendsp.c"
#endif
static int check_opendsp(int argc, char **argv)
{
	(void)argc, (void)argv;
#ifdef OPENDSP_CHECKED
	uint8_t *image = OpenDsp_unpack();
	if (image == NULL) {
		printf("it does not unpack to %d bytes\n", OPENDSP_BYTES);
		return 1;
	}
	uint32_t crc = 0xffffffffu;
	for (size_t i = 0; i < OPENDSP_BYTES; i++) {
		crc ^= image[i];
		for (int k = 0; k < 8; k++) {
			crc = (crc >> 1) ^ ((crc & 1u) ? 0xedb88320u : 0u);
		}
	}
	free(image);
	if (~crc != 0x53cae8f9u) {
		printf("CRC %08x\n", (unsigned)~crc);
		return 1;
	}
	if (strstr((const char *)opendsp_packed_end, "Copyright (c) 2026, Cellenseres") == NULL) {
		printf("the licence does not stand behind it\n");
		return 1;
	}
#endif
	printf("ok\n");
	return 0;
}
