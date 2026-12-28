/* A changing fractional blur used a whole extra bitmap and scanned every
   row and column four times. Keep the same two-pass rounding on all channels. */
static int check_blur_fraction(int argc, char **argv)
{
	(void)argc, (void)argv;
	as3_gc_set_stack_base((const char *)testStackBase + 256);
	host_gc_roots();
	enum { W = 87, H = 51 };
	const Number sizes[][2] = {{2.9, 6.9}, {17.3, 12.8}, {0, 248}, {254.75, 120.3}, {19, 15.6}};
	BitmapData *pic = BitmapData_new(W, H, true, 0);
	BitmapData_pixelsNow(pic);
	FlashWork_wholes = 0;
	int bad = 0;
	for (int k = 0; k < 5; k++) {
		for (int j = 0; j < W * H; j++) {
			pic->pixels[j] = (uint32_t)(j + 1) * 0x576A79D5u;
		}
		FilterNative_blur(pic, pic, Rectangle_new(0, 0, W, H), Point_new(0, 0), sizes[k][0], sizes[k][1], 2);
		uint32_t value = 1;
		for (int j = 0; j < W * H; j++) {
			value = value * 31u + pic->pixels[j];
		}
		/* Recorded from the separate per-channel passes before merging them. */
		static const uint32_t reference[] = {0xe18876feu, 0x6d45a1cau, 0x5c2fa5e5u, 0xef460bddu, 0x9381c5a4u};
		bad += value != reference[k];
		printf("%08x ", value);
	}
	printf("whole buffers %u\n", (unsigned)FlashWork_wholes);
	if (bad || FlashWork_wholes != 0) {
		return 1;
	}
	printf("ok\n");
	return 0;
}
