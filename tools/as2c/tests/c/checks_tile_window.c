/* Upload only the part of a still image visible through a small aperture.
   A pan can still request the remaining pages later. */
static int check_tile_window(int argc, char **argv)
{
	(void)argc, (void)argv;
	const float strip[] = {247, 162, 256, 256};
	const float centre[] = {99, 196, 394, 441};
	const float whole[] = {0, 0, 256, 256};
	const float sliver[] = {0, 0, 0.5f, 150};
	if (TileSide_window(256, 256, strip, true, false) != 62 ||
		TileSide_window(485, 525, centre, false, false) != 126 ||
		TileSide_window(256, 256, whole, true, false) != 0 ||
		TileSide_window(256, 256, sliver, true, false) != 62 ||
		TileSide_window(512, 512, NULL, false, false) != 0 ||
		TileSide_window(8192, 8192, strip, false, false) != 0) {
		printf("wrong visible page budget\n");
		return 1;
	}
	/* a sheet of tiles: the first tile says nothing about the next ones (Naya's Quest, 2026-12-31) */
	const float tile[] = {64, 128, 96, 160};
	if (TileSide_window(640, 960, tile, false, false) != 126 || !TileSide_sheet(640, 960, 32, 32, 0) || !TileSide_sheet(640, 960, 640, 960, 3) ||
		TileSide_sheet(640, 960, 640, 960, 0) || TileSide_window(640, 960, tile, false, TileSide_sheet(640, 960, 32, 32, 0)) != 0) {
		printf("the squares of a sheet follow its first tile\n");
		return 1;
	}
	printf("ok\n");
	return 0;
}
