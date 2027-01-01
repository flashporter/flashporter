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

/* @gfx_triangle_scene (2026-12-22): GraphicsRaster_triangles records a Graphics whose every path is a textured triangle in one
 * call: the commands are those of the paths drawn one by one, in the same order; with one path that is no such triangle (a
 * colour, a stroke, a colour offset) nothing is recorded and the answer is false. */
static As3List *scene_path(const double *pts, int n, As3List *fill, bool stroke)
{
	As3List *path = List_new();
	List_push(path, any_obj(fill));
	List_push(path, stroke ? any_obj(List_new()) : ANY_NULL);
	List_push(path, any_obj(num_list(pts, n)));
	return path;
}

static int check_gfx_triangle_scene(int argc, char **argv)
{
	(void)argc, (void)argv;
	const double m[6] = {0.8, 0.6, -0.6, 0.8, 30, 4}, ct[8] = {1, 0.5, 1, 0.5, 0, 0, 0, 0}, offCt[8] = {1, 1, 1, 1, 30, 0, 0, 0};
	const double fm[6] = {2, 0, 0, 2, 4, 3};
	const double shapes[4][8] = {{6, 5, 34, 9, 12, 33}, {6, 5, 34, 9, 12, 33, 6, 5}, {6, 5, 70, 9, 12, 60}, {-900, -900, 900, -880, -700, 900}};
	const int counts[4] = {6, 8, 6, 6};
	BitmapData *tex = BitmapData_new(16, 16, true, 0xFF3366AA), *gpu = BitmapData_new(64, 48, false, 0x202020);
	As3List *fill = List_new(), *solid = List_new(), *paths = List_new(), *mm = num_list(m, 6), *tint = num_list(ct, 8);
	List_push(fill, any_str("bitmap"));
	List_push(fill, any_obj(tex));
	List_push(fill, any_obj(num_list(fm, 6)));
	List_push(fill, any_bool(false));
	List_push(solid, any_str("solid"));
	List_push(solid, any_num(0xFF0000));
	List_push(solid, any_num(1));
	for (int i = 0; i < 4; i++) {
		List_push(paths, any_obj(scene_path(shapes[i], counts[i], fill, false)));
	}
	List_push(paths, any_obj(scene_path(shapes[0], 6, NULL, false))); /* neither filled nor stroked: nothing to see */
	Gpu_beginFrame(gpu);
	Gpu_recording = true;
	int fails = 0, start = Gpu_list.count;
	for (int i = 0; i < 4; i++) {
		double at[8];
		for (int k = 0; k < counts[i]; k += 2) {
			at[k] = m[0] * shapes[i][k] + m[2] * shapes[i][k + 1] + m[4];
			at[k + 1] = m[1] * shapes[i][k] + m[3] * shapes[i][k + 1] + m[5];
		}
		GraphicsRaster_fillPolygon(gpu, num_list(at, counts[i]), fill, mm, tint);
	}
	int one = Gpu_list.count - start;
	bool ok = GraphicsRaster_triangles(gpu, paths, mm, tint);
	int all = Gpu_list.count - start - one;
	fails += !ok || one < 4 || all != one;
	for (int i = 0; i < one && all == one; i++) {
		const GpuCmd *a = &Gpu_list.cmds[start + i], *b = &Gpu_list.cmds[start + one + i];
		fails += a->op != GPUCMD_TRI || b->op != GPUCMD_TRI || a->src != b->src || memcmp(a->tri, b->tri, sizeof a->tri) != 0 ||
			memcmp(a->tint, b->tint, sizeof a->tint) != 0 || a->a != b->a || a->d != b->d || a->tx != b->tx || a->sx != b->sx || a->sw != b->sw;
	}
	printf("scene: %d commands one by one, %d at once\n", one, all);
	int before = Gpu_list.count;
	fails += GraphicsRaster_triangles(gpu, paths, mm, num_list(offCt, 8));
	List_push(paths, any_obj(scene_path(shapes[0], 6, solid, false)));
	fails += GraphicsRaster_triangles(gpu, paths, mm, tint);
	List_set(paths, 5, any_obj(scene_path(shapes[0], 6, fill, true)));
	fails += GraphicsRaster_triangles(gpu, paths, mm, tint);
	fails += Gpu_list.count != before;
	Gpu_recording = false;
	fails += GraphicsRaster_triangles(gpu, paths, mm, tint);
	if (fails != 0) {
		return 1;
	}
	printf("ok\n");
	return 0;
}

/* @gfx_triangle_far (2026-12-22): flash/gpu.c quarter_of: a picture of 4 MB or more drawn at a fifth of its size takes a copy of
 * a quarter of its width and height as its texture, and shows the same colours in the same places; painted again right after, it
 * is not taken (the copy would be made every frame). */
static int check_gfx_triangle_far(int argc, char **argv)
{
	(void)argc, (void)argv;
	const int W = 1100, H = 1030;
	BitmapData *big = BitmapData_new(W, H, false, 0xFF000000u), *gpu = BitmapData_new(200, 200, false, 0x202020);
	for (int y = 0; y < H; y += 103) {
		for (int x = 0; x < W; x += 110) {
			BitmapData_fillRect(big, Rectangle_new(x, y, 110, 103), 0xFF000000u | (uint32_t)(x / 5) << 16 | (uint32_t)(y / 5) << 8 | 90u);
		}
	}
	const Number v[6] = {10, 10, 190, 12, 14, 180}, m[6] = {0.2, 0, 0, 0.2, 0, 0}, mul[4] = {1, 1, 1, 1};
	Gpu_beginFrame(gpu);
	Gpu_recording = true;
	int before = Gpu_list.count;
	bool ok = Gpu_triangle(gpu, big, v, m, mul, true, NULL, true);
	int commands = Gpu_list.count - before;
	const BitmapData *src = commands == 1 ? Gpu_list.cmds[before].src : NULL;
	int wide = src != NULL ? (int)src->width : 0;
	Gpu_recording = false;
	Gpu_playSoftware(&Gpu_list, gpu, false);
	int differ = 0, covered = 0;
	for (int y = 14; y < 170; y++) {
		for (int x = 16; x < 180 - y; x++) {
			int bx = x * 5 + 2, by = y * 5 + 2;
			if (bx % 110 < 6 || bx % 110 > 103 || by % 103 < 6 || by % 103 > 96) {
				continue; /* beside an edge of two colours */
			}
			covered++;
			differ += BitmapData_getPixel32(gpu, x, y) != BitmapData_getPixel32(big, bx, by);
		}
	}
	BitmapData_setPixel32(big, 5, 5, 0xFFFFFFFFu);
	Gpu_beginFrame(gpu);
	Gpu_recording = true;
	bool again = Gpu_triangle(gpu, big, v, m, mul, true, NULL, true);
	Gpu_recording = false;
	printf("taken %d, %d command, a texture %d wide, %d of %d pixels differ; painted again: taken %d\n", ok, commands, wide, differ, covered, again);
	bool kept = big->quarter != NULL;
	for (int i = 0; i < 130; i++) { /* not drawn any more: the copy goes */
		Gpu_beginFrame(gpu);
	}
	printf("the copy: %d, after 130 frames without it: %d\n", kept, big->quarter != NULL);
	if (!ok || commands != 1 || wide != (W + 3) / 4 || differ != 0 || covered < 5000 || again || !kept || big->quarter != NULL) {
		return 1;
	}
	printf("ok\n");
	return 0;
}

/* @gfx_triangle_shared (2026-12-22): two bitmaps of one embedded picture (flash.c embed_packed: packedOf) are drawn from one
 * texture; seen from afar a picture of 128x128 is drawn from a small copy, one for the two (Big Pixel Racing's title: 30 pictures
 * had no room for their textures and were not drawn). A changed bitmap is drawn from its own pixels again. */
static const BitmapData *triangle_src(BitmapData *gpu, const BitmapData *of, Number scale)
{
	const Number v[6] = {2, 2, 128 * scale, 3, 4, 128 * scale}, m[6] = {scale, 0, 0, scale, 0, 0}, mul[4] = {1, 1, 1, 1};
	int before = Gpu_list.count;
	return Gpu_triangle(gpu, of, v, m, mul, true, NULL, true) && Gpu_list.count == before + 1 ? Gpu_list.cmds[before].src : NULL;
}

static int check_gfx_triangle_shared(int argc, char **argv)
{
	(void)argc, (void)argv;
	BitmapData_packing = true;
	BitmapData *one = BitmapData_new(128, 128, false, 0xFF104080u), *gpu = BitmapData_new(200, 200, false, 0x202020);
	for (int y = 0; y < 128; y += 8) {
		BitmapData_fillRect(one, Rectangle_new(y, y, 8, 40), 0xFFFFFF00u + (uint32_t)y);
	}
	for (int i = 0; i < 5000 && one->packed == NULL; i++) {
		BitmapData_packIdle();
	}
	if (one->packed == NULL) {
		printf("never packed\n");
		return 1;
	}
	BitmapData *two = BitmapData_new(128, 128, false, 0);
	as3_store_ptr(&two->pixels, NULL);
	as3_store_ptr(&two->packed, one->packed);
	as3_store_ptr((void **)&two->packedOf, one);
	two->solid = false;
	Gpu_beginFrame(gpu);
	Gpu_recording = true;
	const BitmapData *a = triangle_src(gpu, one, 1), *b = triangle_src(gpu, two, 1);
	const BitmapData *farA = triangle_src(gpu, one, 0.2), *farB = triangle_src(gpu, two, 0.2);
	BitmapData_setPixel32(two, 3, 3, 0xFFFFFFFFu);
	const BitmapData *own = triangle_src(gpu, two, 1);
	Gpu_recording = false;
	int farW = farA != NULL ? (int)farA->width : 0;
	printf("near: the first %d, the second from it %d; far: %d wide, one copy %d; changed: its own %d\n", a == one, b == one, farW, farA == farB,
		own == two);
	if (a != one || b != one || farW != 32 || farA != farB || own != two) {
		return 1;
	}
	printf("ok\n");
	return 0;
}

/* @stereo_face (2026-12-22): two faces of a 3D scene that share an edge (Stereo_face): the left eye is as without depth; in the right eye
 * each corner is moved by its own shift, in parts of a pixel, the shared edge stays closed (no pixel of the background in it), and
 * the texture goes with the corners. Both ways of drawing a Graphics (the whole scene at once, and path by path) give the same. */
static As3List *face_fill(BitmapData *tex, const double fm[6], const float corners[9])
{
	As3List *fill = List_new();
	List_push(fill, any_str("bitmap"));
	List_push(fill, any_obj(tex));
	List_push(fill, any_obj(num_list(fm, 6)));
	List_push(fill, any_bool(false));
	Stereo_face(corners);
	GraphicsRaster_face(fill);
	Stereo_face(NULL);
	return fill;
}

static int check_stereo_face(int argc, char **argv)
{
	(void)argc, (void)argv;
	const int W = 100, H = 80;
	const double ident[6] = {1, 0, 0, 1, 0, 0}, plain[8] = {1, 1, 1, 1, 0, 0, 0, 0}, fm[6] = {1, 0, 0, 1, 10, 10};
	/* a square 10,10 .. 74,74: its left side on the screen, its right side 6 pixels behind it */
	const double p1[6] = {10, 10, 74, 10, 10, 74}, p2[6] = {74, 10, 74, 74, 10, 74};
	const float c1[9] = {10, 10, 0, 74, 10, 6, 10, 74, 0}, c2[9] = {74, 10, 6, 74, 74, 6, 10, 74, 0};
	BitmapData *tex = BitmapData_new(64, 64, false, 0xFF0000FFu);
	BitmapData_fillRect(tex, Rectangle_new(0, 0, 32, 64), 0xFFFF0000u);
	int fails = 0;
	Stereo_maxShift = 8;
	for (int way = 0; way < 2; way++) {
		BitmapData *gpu = BitmapData_new(W, H, false, 0x202020), *eye[2];
		As3List *f1 = face_fill(tex, fm, c1), *f2 = face_fill(tex, fm, c2), *mm = num_list(ident, 6), *tint = num_list(plain, 8);
		Gpu_beginFrame(gpu);
		Gpu_recording = true;
		if (way == 0) {
			As3List *paths = List_new();
			List_push(paths, any_obj(scene_path(p1, 6, f1, false)));
			List_push(paths, any_obj(scene_path(p2, 6, f2, false)));
			fails += !GraphicsRaster_triangles(gpu, paths, mm, tint);
		} else {
			GraphicsRaster_fillPolygon(gpu, num_list(p1, 6), f1, mm, tint);
			GraphicsRaster_fillPolygon(gpu, num_list(p2, 6), f2, mm, tint);
		}
		Gpu_recording = false;
		for (int e = 0; e < 2; e++) {
			eye[e] = BitmapData_new(W, H, false, 0x202020);
			Gpu_playSoftware(&Gpu_list, eye[e], e != 0);
		}
		int holes = 0, redL = 0, redR = 0, endL = 0, endR = 0;
		for (int y = 12; y < 72; y++) {
			for (int x = 12; x < 73; x++) {
				holes += BitmapData_getPixel(eye[1], x, y) == 0x202020;
			}
		}
		for (int x = 0; x < W; x++) {
			redL += BitmapData_getPixel(eye[0], x, 40) == 0xFF0000, redR += BitmapData_getPixel(eye[1], x, 40) == 0xFF0000;
			endL += BitmapData_getPixel(eye[0], x, 40) == 0x0000FF, endR += BitmapData_getPixel(eye[1], x, 40) == 0x0000FF;
		}
		printf("way %d: %d commands, holes %d, red %d -> %d, blue %d -> %d\n", way, Gpu_list.count, holes, redL, redR, endL, endR);
		fails += Gpu_list.count != 2 || holes != 0 || redL != 32 || endL != 32 || redR != 35 || endR != 35;
	}
	Stereo_maxShift = 0;
	if (fails != 0) {
		return 1;
	}
	printf("ok\n");
	return 0;
}

/* @gfx_bitmap_rect (2026-12-23): a rectangle filled with a bitmap is one GPUCMD_IMAGE (flash/raster.c bitmap_rect) and shows what the
 * CPU's scan lines show: the whole bitmap, a part of it, a scaled one, one that ends inside the rectangle when it does not
 * repeat. Not taken: a bitmap that repeats inside it, a turned one, a colour offset. Time 4 Cat shows its 640x480 canvas so,
 * and fades with a translucent rectangle of one colour: one blended command (blended_rect). */
static int rect_case(const char *name, const double r[4], const double *fm, const double *ct, bool repeat, bool taken)
{
	const int W = 64, H = 48;
	const double ident[6] = {1, 0, 0, 1, 0, 0};
	double pts[10] = {r[0], r[1], r[2], r[1], r[2], r[3], r[0], r[3], r[0], r[1]};
	BitmapData *tex = BitmapData_new(16, 16, true, 0);
	for (int y = 0; y < 16; y++) {
		for (int x = 0; x < 16; x++) {
			BitmapData_setPixel32(tex, x, y, 0xFF000000u | (uint32_t)(x * 16) << 16 | (uint32_t)(y * 16) << 8 | (uint32_t)((x + y) % 2 ? 200 : 40));
		}
	}
	BitmapData *cpu = BitmapData_new(W, H, false, 0x202020), *gpu = BitmapData_new(W, H, false, 0x202020);
	BitmapData_pixelsNow(cpu);
	BitmapData_pixelsNow(gpu);
	As3List *points = num_list(pts, 10), *mm = num_list(ident, 6), *tint = num_list(ct, 8), *fill = List_new();
	List_push(fill, any_str("bitmap"));
	List_push(fill, any_obj(tex));
	List_push(fill, any_obj(num_list(fm, 6)));
	List_push(fill, any_bool(repeat));
	List_push(fill, any_bool(false));
	GraphicsRaster_fillPolygon(cpu, points, fill, mm, tint);
	Gpu_beginFrame(gpu);
	Gpu_recording = true;
	bool ok = GraphicsRaster_recordable(gpu, points, fill, mm, tint);
	int before = Gpu_list.count;
	if (ok) {
		GraphicsRaster_fillPolygon(gpu, points, fill, mm, tint);
	}
	int commands = Gpu_list.count - before;
	Gpu_recording = false;
	int differ = 0, covered = 0;
	if (ok) {
		Gpu_playSoftware(&Gpu_list, gpu, false);
		for (int y = 0; y < H; y++) {
			for (int x = 0; x < W; x++) {
				uint32_t a = BitmapData_getPixel32(cpu, x, y), b = BitmapData_getPixel32(gpu, x, y);
				covered += a != 0xFF202020u;
				differ += a != b;
			}
		}
	}
	printf("%s: recordable %d, %d commands, %d pixels covered, %d differ\n", name, (int)ok, commands, covered, differ);
	return taken ? !ok || commands != 1 || covered < 20 || differ != 0 : ok || commands != 0;
}

static int blended_case(double alpha, int commandsWanted)
{
	const int W = 64, H = 48;
	const double ident[6] = {1, 0, 0, 1, 0, 0}, ct[8] = {1, 1, 1, 1, 0, 0, 0, 0};
	const double pts[10] = {3.2, 4.6, 70, 4.6, 70, 30.4, 3.2, 30.4, 3.2, 4.6};
	BitmapData *cpu = BitmapData_new(W, H, false, 0x205080), *gpu = BitmapData_new(W, H, false, 0x205080);
	BitmapData_pixelsNow(cpu);
	BitmapData_pixelsNow(gpu);
	As3List *points = num_list(pts, 10), *mm = num_list(ident, 6), *tint = num_list(ct, 8), *fill = List_new();
	List_push(fill, any_str("solid"));
	List_push(fill, any_num(0xFFC040));
	List_push(fill, any_num(alpha));
	GraphicsRaster_fillPolygon(cpu, points, fill, mm, tint);
	Gpu_beginFrame(gpu);
	Gpu_recording = true;
	bool ok = GraphicsRaster_recordable(gpu, points, fill, mm, tint);
	int before = Gpu_list.count;
	GraphicsRaster_fillPolygon(gpu, points, fill, mm, tint);
	int commands = Gpu_list.count - before, largest = 0;
	Gpu_recording = false;
	Gpu_playSoftware(&Gpu_list, gpu, false);
	for (int y = 0; y < H; y++) {
		for (int x = 0; x < W; x++) {
			uint32_t a = BitmapData_getPixel32(cpu, x, y), b = BitmapData_getPixel32(gpu, x, y);
			for (int s = 0; s < 32; s += 8) {
				int d = abs((int)((a >> s) & 255) - (int)((b >> s) & 255));
				largest = d > largest ? d : largest;
			}
		}
	}
	printf("one colour, alpha %.2f: recordable %d, %d commands, largest difference %d\n", alpha, (int)ok, commands, largest);
	return !ok || commands != commandsWanted || largest > 1;
}

static int check_gfx_bitmap_rect(int argc, char **argv)
{
	(void)argc, (void)argv;
	const double plainCt[8] = {1, 1, 1, 1, 0, 0, 0, 0}, offCt[8] = {1, 1, 1, 1, 30, 0, 0, 0};
	const double at[6] = {1, 0, 0, 1, 4, 3}, twice[6] = {2, 0, 0, 2, 4, 3}, turned[6] = {0.8, 0.6, -0.6, 0.8, 14, 4};
	const double whole[4] = {4, 3, 20, 19}, part[4] = {7, 5, 15, 12}, large[4] = {4, 3, 36, 35}, beyond[4] = {4, 3, 40, 30};
	int fails = 0;
	fails += rect_case("whole", whole, at, plainCt, false, true);
	fails += rect_case("whole, repeats", whole, at, plainCt, true, true);
	fails += rect_case("a part", part, at, plainCt, true, true);
	fails += rect_case("at 2x", large, twice, plainCt, false, true);
	fails += rect_case("a part at 2x", part, twice, plainCt, false, true);
	fails += rect_case("beyond the bitmap", beyond, at, plainCt, false, true);
	fails += rect_case("beyond, repeats", beyond, at, plainCt, true, false);
	fails += rect_case("turned", whole, turned, plainCt, false, false);
	/* a figure that looks the other way: the fill is mirrored at the rectangle's edge, which shows the next copy of it (How to Raise a
	   Dragon, 2027-01-01) */
	const double mirrored[6] = {-1, 0, 0, 1, 4, 3}, mirrored2[6] = {-2, 0, 0, 2, 4, 3}, upside[6] = {1, 0, 0, -1, 4, 3}, further[6] = {1, 0, 0, 1, -28, 35};
	const double inPlace[6] = {-1, 0, 0, 1, 20, 3};
	fails += rect_case("mirrored, the copy beside it", whole, mirrored, plainCt, true, true);
	fails += rect_case("mirrored at 2x", large, mirrored2, plainCt, true, true);
	fails += rect_case("a part of it mirrored", part, mirrored, plainCt, true, true);
	fails += rect_case("upside down", whole, upside, plainCt, true, true);
	fails += rect_case("two copies further", whole, further, plainCt, true, true);
	fails += rect_case("mirrored in its place", whole, inPlace, plainCt, false, true);
	fails += rect_case("mirrored, over two copies", beyond, mirrored, plainCt, true, false);
	fails += rect_case("colour offsets", whole, at, offCt, false, false);
	fails += blended_case(0.4, 1) + blended_case(1, 1) + blended_case(0, 0);
	if (fails) {
		return 1;
	}
	printf("ok\n");
	return 0;
}

/* @gfx_polygons (2026-12-23): any shape as triangles of the GPU (flash/raster_polygons.h) shows what the CPU's scan lines show: a
 * shape with a hole, one that crosses itself, a picture that repeats (turned too), a linear gradient, a translucent colour (no
 * pixel twice), one much larger than the target. Only pixels at the shape's edge may differ, and few of them: where a pixel's
 * middle lies on an edge the two may decide differently. Not taken: too many triangles; then nothing is drawn at all. A
 * translucent line and the non-zero rule are taken since 2026-12-24 (polygon_line below: each pixel of such a line once). Shopping Cart Hero 3 painted its hills on the CPU, 74 ms a frame in Azahar. */
static As3List *poly_path(const double *pts, int n, As3List *fill, As3List *line)
{
	As3List *path = List_new();
	List_push(path, fill != NULL ? any_obj(fill) : ANY_NULL);
	List_push(path, line != NULL ? any_obj(line) : ANY_NULL);
	List_push(path, any_obj(num_list(pts, n)));
	return path;
}

static int polygons_case(const char *name, const double *pts, int n, As3List *fill, As3List *line, const double *m, const double *ct, int most,
	bool taken, int allowedPixels, int allowedStep)
{
	const int W = 160, H = 120;
	BitmapData *cpu = BitmapData_new(W, H, false, 0x205080), *gpu = BitmapData_new(W, H, false, 0x205080);
	BitmapData_pixelsNow(cpu);
	BitmapData_pixelsNow(gpu);
	As3List *mm = num_list(m, 6), *tint = num_list(ct, 8), *paths = List_new();
	List_push(paths, any_obj(poly_path(pts, n, fill, line)));
	double at[256];
	for (int i = 0; i + 1 < n; i += 2) {
		at[i] = m[0] * pts[i] + m[2] * pts[i + 1] + m[4], at[i + 1] = m[1] * pts[i] + m[3] * pts[i + 1] + m[5];
	}
	if (fill != NULL) {
		GraphicsRaster_fillPolygon(cpu, num_list(at, n), fill, mm, tint);
	}
	Gpu_beginFrame(gpu);
	Gpu_recording = true;
	int before = Gpu_list.count;
	bool ok = GraphicsRaster_polygons(gpu, paths, mm, tint, most);
	int commands = Gpu_list.count - before;
	Gpu_recording = false;
	Gpu_playSoftware(&Gpu_list, gpu, false);
	int differ = 0, covered = 0, drawn = 0;
	for (int y = 0; y < H; y++) {
		for (int x = 0; x < W; x++) {
			uint32_t a = BitmapData_getPixel32(cpu, x, y), b = BitmapData_getPixel32(gpu, x, y);
			int largest = 0;
			for (int s = 0; s < 24; s += 8) {
				int d = abs((int)((a >> s) & 255) - (int)((b >> s) & 255));
				largest = d > largest ? d : largest;
			}
			covered += a != 0xFF205080u, drawn += b != 0xFF205080u;
			differ += largest > allowedStep;
		}
	}
	printf("%s: taken %d, %d commands, CPU %d pixels, GPU %d, %d differ\n", name, (int)ok, commands, covered, drawn, differ);
	if (!taken) {
		return ok || commands != 0 || drawn != 0;
	}
	return !ok || commands < 1 || drawn < 100 || (fill != NULL && differ > allowedPixels);
}

static As3List *poly_solid(double rgb, double alpha)
{
	As3List *f = List_new();
	List_push(f, any_str("solid"));
	List_push(f, any_num(rgb));
	List_push(f, any_num(alpha));
	return f;
}

static As3List *poly_line_style(double width, double rgb, double alpha)
{
	const double v[3] = {width, rgb, alpha};
	return num_list(v, 3);
}

static As3List *poly_gradient(const char *kind, const double *box)
{
	const double colors[3] = {0xFF4020, 0x20FF40, 0x4020FF}, alphas[3] = {1, 1, 1}, ratios[3] = {0, 100, 255};
	As3List *f = List_new();
	List_push(f, any_str(kind));
	List_push(f, any_obj(num_list(colors, 3)));
	List_push(f, any_obj(num_list(alphas, 3)));
	List_push(f, any_obj(num_list(ratios, 3)));
	List_push(f, any_obj(num_list(box, 6)));
	return f;
}

static As3List *poly_picture(const double *fm, bool repeat)
{
	BitmapData *tex = BitmapData_new(16, 16, true, 0);
	for (int y = 0; y < 16; y++) {
		for (int x = 0; x < 16; x++) {
			/* smooth steps: a sample beside the exact place is a small difference, a wrong place is a large one */
			BitmapData_setPixel32(tex, x, y, 0xFF000000u | (uint32_t)(x * 12) << 16 | (uint32_t)(y * 12) << 8 | (uint32_t)(255 - (x + y) * 6));
		}
	}
	As3List *f = List_new();
	List_push(f, any_str("bitmap"));
	List_push(f, any_obj(tex));
	List_push(f, any_obj(num_list(fm, 6)));
	List_push(f, any_bool(repeat));
	List_push(f, any_bool(false));
	return f;
}

/* a translucent line along pts: every pixel nearer to it than its half width (less one) is painted, none farther away than an
 * octagon's corner (and one), and all of them have the one colour that a single blend gives: no pixel twice, no hole */
static int polygon_line(const char *name, const double *pts, int n, double width, As3List *paint, bool say)
{
	const int W = 160, H = 120;
	const double id[6] = {1, 0, 0, 1, 0, 0}, plain[8] = {1, 1, 1, 1, 0, 0, 0, 0};
	BitmapData *gpu = BitmapData_new(W, H, false, 0x205080);
	BitmapData_pixelsNow(gpu);
	As3List *paths = List_new(), *line = poly_line_style(width, 0xFFFFFF, 0.5);
	if (paint != NULL) {
		List_push(line, any_obj(paint));
	}
	List_push(paths, any_obj(poly_path(pts, n, NULL, line)));
	Gpu_beginFrame(gpu);
	Gpu_recording = true;
	int before = Gpu_list.count;
	bool ok = GraphicsRaster_polygons(gpu, paths, num_list(id, 6), num_list(plain, 8), 1500);
	int commands = Gpu_list.count - before;
	Gpu_recording = false;
	Gpu_playSoftware(&Gpu_list, gpu, false);
	int holes = 0, beyond = 0, twice = 0, drawn = 0;
	for (int y = 0; y < H; y++) {
		for (int x = 0; x < W; x++) {
			double nearest = 1e9;
			for (int i = 0; i + 3 < n; i += 2) {
				if (isnan(pts[i]) || isnan(pts[i + 2])) {
					continue;
				}
				double dx = pts[i + 2] - pts[i], dy = pts[i + 3] - pts[i + 1], px = x + 0.5 - pts[i], py = y + 0.5 - pts[i + 1];
				double len2 = dx * dx + dy * dy, t = len2 > 0 ? (px * dx + py * dy) / len2 : 0;
				t = t < 0 ? 0 : t > 1 ? 1 : t;
				double d = hypot(px - t * dx, py - t * dy);
				nearest = d < nearest ? d : nearest;
			}
			uint32_t c = BitmapData_getPixel32(gpu, x, y);
			bool shown = c != 0xFF205080u;
			drawn += shown;
			holes += !shown && nearest < width / 2 - 1;
			beyond += shown && nearest > width / 2 * 1.09 + 1;
			for (int s = 0; paint == NULL && shown && s < 24; s += 8) {
				int once = (int)(255 * (128 / 255.0) + ((0x205080u >> s) & 255) * (127 / 255.0) + 0.5);
				if (abs((int)((c >> s) & 255) - once) > 2) {
					twice++;
					break;
				}
			}
		}
	}
	bool bad = !ok || commands < 1 || drawn < 20 || holes > 0 || beyond > 0 || twice > 0;
	if (say || bad) {
		printf("%s, %g wide: taken %d, %d commands, %d pixels, %d holes, %d too far, %d not blended once\n", name, width, (int)ok, commands, drawn, holes,
			beyond, twice);
	}
	return bad;
}

static int polygon_lines(void)
{
	const double star[] = {80.2, 18.1, 112.7, 98.4, 27.3, 46.6, 133.1, 46.2, 47.8, 98.9, 80.2, 18.1};
	const double parts[] = {20, 20, 140, 100, NAN, NAN, 20, 100, 140, 20, 140.0004, 20, 141, 60};
	const double back[] = {30, 60, 120, 60, 40, 60, 40, 100};
	double curl[2 * 81];
	for (int i = 0; i <= 80; i++) {
		curl[2 * i] = 80 + (50 - i * 0.6) * cos(i * 0.35), curl[2 * i + 1] = 60 + (50 - i * 0.6) * sin(i * 0.35);
	}
	const double box[6] = {0.07, 0, 0, 0.07, 80, 60};
	int fails = 0;
	fails += polygon_line("a translucent star", star, 12, 2, NULL, true) + polygon_line("a translucent star", star, 12, 9, NULL, true);
	fails += polygon_line("two lines that cross", parts, 14, 6, NULL, true);
	fails += polygon_line("there and back", back, 8, 8, NULL, true);
	fails += polygon_line("a spiral", curl, 162, 3, NULL, true) + polygon_line("a spiral of steps shorter than the line is wide", curl, 162, 14, NULL, true);
	fails += polygon_line("a line painted with a gradient", star, 12, 9, poly_gradient("linear", box), true);
	uint32_t seed = 99;
	int wrong = 0;
	for (int round = 0; round < 400; round++) {
		double pts[24], x = 80, y = 60;
		for (int i = 0; i < 24; i += 2) {
			pts[i] = x, pts[i + 1] = y;
			seed = seed * 1664525u + 1013904223u;
			const double reach = round % 2 ? 60 : 7; /* long segments, and ones shorter than the line is wide */
			x += ((seed >> 8) % 1000 / 500.0 - 1) * reach, y += ((seed >> 18) % 1000 / 500.0 - 1) * reach;
		}
		wrong += polygon_line("a random line", pts, 24, 2 + round % 13, NULL, false);
	}
	printf("400 random lines, %d wrong\n", wrong);
	return fails + wrong;
}

static int check_gfx_polygons(int argc, char **argv)
{
	(void)argc, (void)argv;
	const double id[6] = {1, 0, 0, 1, 0, 0}, turned[6] = {0.9, 0.35, -0.35, 0.9, 30.3, -6.2}, large[6] = {6, 0, 0, 6, -300, -250};
	const double plain[8] = {1, 1, 1, 1, 0, 0, 0, 0}, tinted[8] = {0.5, 0.8, 1, 0.6, 20, 0, 0, 0};
	const double hill[] = {-20.3, 130, -20.3, 70.2, 18.7, 52.4, 47.1, 61.9, 80.6, 33.3, 121.2, 58.8, 180.4, 44.1, 180.4, 130};
	const double star[] = {80.2, 8.1, 112.7, 108.4, 27.3, 46.6, 133.1, 46.2, 47.8, 108.9};
	const double ring[] = {20.4, 15.3, 140.2, 22.1, 131.7, 104.6, 28.9, 98.2, 20.4, 15.3, NAN, NAN, 60.1, 40.2, 100.7, 44.4, 95.3, 80.6, 58.8, 76.9, 60.1, 40.2};
	const double at[6] = {1, 0, 0, 1, 3, 5}, tilted[6] = {1.4, 0.3, -0.3, 1.4, 2, 7}, box[6] = {0.07, 0, 0, 0.07, 80, 60}, slope[6] = {0.04, 0.03, -0.03, 0.04, 70, 60};
	const int hillN = (int)(sizeof hill / sizeof *hill), starN = (int)(sizeof star / sizeof *star), ringN = (int)(sizeof ring / sizeof *ring);
	int fails = 0;
	fails += polygons_case("a hill", hill, hillN, poly_solid(0x40C020, 1), NULL, id, plain, 1500, true, 12, 1);
	fails += polygons_case("a star that crosses itself", star, starN, poly_solid(0xFFC020, 1), NULL, id, plain, 1500, true, 20, 1);
	double nonZero[2 + sizeof star / sizeof *star] = {NAN, NAN};
	memcpy(nonZero + 2, star, sizeof star);
	fails += polygons_case("the non-zero rule", nonZero, starN + 2, poly_solid(0xFFC020, 1), NULL, id, plain, 1500, true, 20, 1);
	fails += polygons_case("a ring, turned", ring, ringN, poly_solid(0xFFC020, 1), NULL, turned, plain, 1500, true, 20, 1);
	fails += polygons_case("a ring, translucent, tinted", ring, ringN, poly_solid(0xFFC020, 0.5), NULL, id, tinted, 1500, true, 20, 2);
	fails += polygons_case("a ring much larger than the target", ring, ringN, poly_solid(0xFFC020, 1), NULL, large, plain, 1500, true, 20, 1);
	fails += polygons_case("a picture that repeats", hill, hillN, poly_picture(at, true), NULL, id, plain, 1500, true, 40, 40);
	fails += polygons_case("a picture that repeats, turned", ring, ringN, poly_picture(tilted, true), NULL, turned, plain, 1500, true, 400, 40);
	fails += polygons_case("a picture once", hill, hillN, poly_picture((const double[6]){6, 0, 0, 5, 20, 30}, false), NULL, id, plain, 1500, true, 60, 40);
	fails += polygons_case("a linear gradient", ring, ringN, poly_gradient("linear", box), NULL, id, plain, 1500, true, 40, 12);
	fails += polygons_case("a linear gradient, turned", ring, ringN, poly_gradient("linear", slope), NULL, id, plain, 1500, true, 40, 12);
	As3List *mixed = poly_gradient("linear", box), *repeated = poly_gradient("linear", box), *focal = poly_gradient("radial", box);
	List_push(mixed, any_num(0)), List_push(mixed, any_num(0)), List_push(mixed, any_bool(true));
	List_push(repeated, any_num(2)), List_push(repeated, any_num(0)), List_push(repeated, any_bool(false));
	List_push(focal, any_num(0)), List_push(focal, any_num(0.5)), List_push(focal, any_bool(false));
	fails += polygons_case("a gradient mixed as light", ring, ringN, mixed, NULL, id, plain, 1500, true, 40, 12);
	fails += polygons_case("a gradient that repeats", ring, ringN, repeated, NULL, id, plain, 1500, false, 0, 0);
	fails += polygons_case("a gradient with a focal point", ring, ringN, focal, NULL, id, plain, 1500, false, 0, 0);
	fails += polygons_case("a line around it", star, starN, NULL, poly_line_style(4, 0xFFFFFF, 1), id, plain, 1500, true, 0, 0);
	fails += polygons_case("a radial gradient", hill, hillN, poly_gradient("radial", box), NULL, id, plain, 1500, true, 60, 14);
	fails += polygons_case("a radial gradient, turned", ring, ringN, poly_gradient("radial", slope), NULL, id, plain, 1500, true, 60, 14);
	fails += polygon_lines();
	fails += polygons_case("too many triangles", ring, ringN, poly_picture(at, true), NULL, id, plain, 20, false, 0, 0);
	if (fails) {
		return 1;
	}
	printf("ok\n");
	return 0;
}
