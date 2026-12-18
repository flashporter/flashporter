/* @gfx_bitmap_triangle (2026-12-18): flash/raster.c bitmap_triangle, flash/gpu.c Gpu_triangle.
 *
 * A textured triangle (Papervision3D draws every face as beginBitmapFill, moveTo, lineTo, lineTo, endFill) in a recorded frame is
 * ONE GPUCMD_TRI instead of pixels the CPU wrote; played by the reference player it must show what the scan lines of the CPU path
 * show. Corners far outside the picture are cut to a fan of commands; corners beyond the bitmap's edge are cut to it when the fill does
 * not repeat (the bitmap is clear there) and not taken when it does; a colour offset is not taken (the caller draws them as before). Big Pixel Racing's 3D scene took 90 ms a frame of CPU triangles in
 * Azahar. minCmd = maxCmd = 0: the triangle must not be taken.
 */

static int triangle_case(const char *name, const double *pts, int npts, const double *fm, const double *m, const double *ct, bool repeat,
	int minCmd, int maxCmd, int allowedDiff)
{
	const int W = 64, H = 48;
	BitmapData *tex = BitmapData_new(16, 16, true, 0);
	BitmapData_pixelsNow(tex);
	for (int y = 0; y < 16; y++) {
		for (int x = 0; x < 16; x++) {
			BitmapData_setPixel32(tex, x, y, 0xFF000000u | (uint32_t)(x * 16) << 16 | (uint32_t)(y * 16) << 8 | (uint32_t)((x + y) % 2 ? 200 : 40));
		}
	}
	BitmapData *cpu = BitmapData_new(W, H, false, 0x202020), *gpu = BitmapData_new(W, H, false, 0x202020);
	BitmapData_pixelsNow(cpu);
	BitmapData_pixelsNow(gpu);
	As3List *points = num_list(pts, npts), *mm = num_list(m, 6), *tint = num_list(ct, 8);
	As3List *fill = List_new();
	List_push(fill, any_str("bitmap"));
	List_push(fill, any_obj(tex));
	List_push(fill, any_obj(num_list(fm, 6)));
	List_push(fill, any_bool(repeat));
	GraphicsRaster_fillPolygon(cpu, points, fill, mm, tint);
	Gpu_beginFrame(gpu);
	Gpu_recording = true;
	bool ok = GraphicsRaster_recordable(gpu, points, fill, mm, tint);
	int before = Gpu_list.count;
	if (ok) {
		GraphicsRaster_fillPolygon(gpu, points, fill, mm, tint);
	}
	int commands = Gpu_list.count - before;
	bool tri = commands > 0 && Gpu_list.cmds[before].op == GPUCMD_TRI;
	Gpu_recording = false;
	if (maxCmd == 0) {
		printf("%s: recordable %d, %d commands\n", name, (int)ok, commands);
		return ok || commands != 0;
	}
	if (!ok || !tri || commands < minCmd || commands > maxCmd) {
		printf("%s: recordable %d, %d commands (wanted TRI, %d to %d)\n", name, (int)ok, commands, minCmd, maxCmd);
		return 1;
	}
	Gpu_playSoftware(&Gpu_list, gpu, false);
	int differ = 0, covered = 0;
	for (int y = 0; y < H; y++) {
		for (int x = 0; x < W; x++) {
			uint32_t a = BitmapData_getPixel32(cpu, x, y), b = BitmapData_getPixel32(gpu, x, y);
			covered += a != 0xFF202020u;
			differ += a != b;
		}
	}
	printf("%s: %d command(s), %d pixels covered, %d differ from the scan lines\n", name, commands, covered, differ);
	return covered < 20 || differ > allowedDiff;
}

static int check_gfx_bitmap_triangle(int argc, char **argv)
{
	(void)argc, (void)argv;
	const double plainCt[8] = {1, 1, 1, 1, 0, 0, 0, 0}, halfCt[8] = {1, 0.5, 1, 0.5, 0, 0, 0, 0}, offCt[8] = {1, 1, 1, 1, 30, 0, 0, 0};
	const double ident[6] = {1, 0, 0, 1, 0, 0}, fm[6] = {2, 0, 0, 2, 4, 3}; /* the bitmap at 2x: 16 px -> 32, at (4, 3) */
	const double turned[6] = {0.8, 0.6, -0.6, 0.8, 30, 4};                    /* the shape, turned */
	const double tri[6] = {6, 5, 34, 9, 12, 33};                              /* inside the bitmap's 4..36 x 3..35 */
	const double closed[8] = {6, 5, 34, 9, 12, 33, 6, 5};
	/* corners 1200 to 1300 px outside the picture, the bitmap 160 px a texel: the picture shows the texel edges at x 32 and y 24 */
	const double far[6] = {-1200, -1200, 1300, -1200, -1200, 1300}, farFm[6] = {160, 0, 0, 160, -1248, -1256};
	const double outside[6] = {6, 5, 70, 9, 12, 60}; /* the corners reach past the bitmap: its fill repeats */
	/* the path's points are in the target's pixels: the corners of tri through the shape's matrix (Graphics.render does it) */
	double turnedTri[6];
	for (int k = 0; k < 3; k++) {
		turnedTri[2 * k] = turned[0] * tri[2 * k] + turned[2] * tri[2 * k + 1] + turned[4];
		turnedTri[2 * k + 1] = turned[1] * tri[2 * k] + turned[3] * tri[2 * k + 1] + turned[5];
	}
	int fails = 0;
	fails += triangle_case("plain", tri, 6, fm, ident, plainCt, false, 1, 1, 4);
	fails += triangle_case("closed", closed, 8, fm, ident, plainCt, false, 1, 1, 4);
	fails += triangle_case("turned and faded", turnedTri, 6, fm, turned, halfCt, false, 1, 1, 8);
	fails += triangle_case("far corners", far, 6, farFm, ident, plainCt, false, 2, 5, 8);
	fails += triangle_case("beyond the bitmap", outside, 6, fm, ident, plainCt, true, 0, 0, 0);
	/* the same corners with a fill that does not repeat: the bitmap is clear beyond its edge, the triangle is cut to it (Papervision's
	   faces reach a little past their texture; one such face made the whole sprite fall back to CPU pixels, Azahar 2026-12-18) */
	fails += triangle_case("clear beyond the bitmap", outside, 6, fm, ident, plainCt, false, 1, 6, 8);
	fails += triangle_case("colour offsets", tri, 6, fm, ident, offCt, false, 0, 0, 0);
	if (fails) {
		return 1;
	}
	printf("ok\n");
	return 0;
}
