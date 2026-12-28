/* Upload only the part of a still image visible through a small aperture.
   A pan can still request the remaining pages later. */
static int check_tile_window(int argc, char **argv)
{
	(void)argc, (void)argv;
	const float strip[] = {247, 162, 256, 256};
	const float centre[] = {99, 196, 394, 441};
	const float whole[] = {0, 0, 256, 256};
	const float sliver[] = {0, 0, 0.5f, 150};
	if (TileSide_window(256, 256, strip, true) != 62 ||
		TileSide_window(485, 525, centre, false) != 126 ||
		TileSide_window(256, 256, whole, true) != 0 ||
		TileSide_window(256, 256, sliver, true) != 62 ||
		TileSide_window(512, 512, NULL, false) != 0 ||
		TileSide_window(8192, 8192, strip, false) != 0) {
		printf("wrong visible page budget\n");
		return 1;
	}
	printf("ok\n");
	return 0;
}
