/* Pictures and tile maps in relief (relief.h). */
#include "relief.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* THE DEPTH FILES (tools/port.py depth_file): "DPTH", u16 width, u16 height of a frame, u32 frames, u32 the place of each frame and the
   end; a frame is a raw deflate stream of its rows, each pixel as the difference to what its neighbours (left, above)
   promise. A frame of no bytes: there is no depth map */
enum { FILES = 32, FRAMES = 6, NAME = 48 };
static struct { char name[NAME]; int w, h, frames; } files[FILES]; /* frames 0: there is no such file */
static int fileCount;
/* the frames that were read last */
static struct { uint32_t key; uint8_t *values; uint32_t asked; } kept[FRAMES];
static uint32_t keptAsks;
/* the file that was read last stays open: a film asks for its next frame again and again, and to open a file takes the
   console longer than to read one of these */
static FILE *openFile;
static int openIs = -1;

static void path_of(char *path, size_t room, const char *name)
{
	snprintf(path, room, "%s/_depth/%s.depth", Embed_root, name);
}

static int file_of(const char *name)
{
	for (int i = 0; i < fileCount; i++)
		if (strcmp(files[i].name, name) == 0) {
			return i;
		}
	if (fileCount == FILES || strlen(name) >= NAME) {
		return -1;
	}
	char path[512], magic[4];
	uint16_t size[2];
	uint32_t frames;
	int i = fileCount++;
	strcpy(files[i].name, name);
	path_of(path, sizeof path, name);
	FILE *f = fopen(path, "rb");
	if (f == NULL) {
		return i;
	}
	if (fread(magic, 4, 1, f) == 1 && memcmp(magic, "DPTH", 4) == 0 && fread(size, sizeof size, 1, f) == 1 && fread(&frames, sizeof frames, 1, f) == 1) {
		files[i].w = size[0], files[i].h = size[1], files[i].frames = (int)(frames & 0xFFFF);
	}
	fclose(f);
	return i;
}

static bool frame_read(uint32_t key, uint8_t *out)
{
	const int file = (int)(key >> 16), frame = (int)(key & 0xFFFF), w = files[file].w, h = files[file].h;
	uint32_t at[2];
	if (openIs != file) {
		char path[512];
		if (openFile != NULL) {
			fclose(openFile);
		}
		path_of(path, sizeof path, files[file].name);
		openFile = fopen(path, "rb");
		openIs = openFile != NULL ? file : -1;
	}
	FILE *f = openFile;
	if (f == NULL) {
		return false;
	}
	uint8_t *z = NULL;
	bool ok = fseek(f, 12 + 4L * frame, SEEK_SET) == 0 && fread(at, sizeof at, 1, f) == 1 && at[1] > at[0] && (z = malloc(at[1] - at[0])) != NULL &&
		fseek(f, (long)at[0], SEEK_SET) == 0 && fread(z, at[1] - at[0], 1, f) == 1 && as3_inflate_into(z, at[1] - at[0], out, (size_t)w * (size_t)h);
	free(z);
	for (int y = 0; ok && y < h; y++) {
		uint8_t *row = out + (size_t)y * (size_t)w;
		const uint8_t *up = y > 0 ? row - w : NULL;
		for (int x = 0; x < w; x++) {
			int l = x > 0 ? row[x - 1] : up != NULL ? up[x] : 0, u = up != NULL ? up[x] : l, c = x > 0 && up != NULL ? up[x - 1] : u;
			int high = l > u ? l : u, low = l > u ? u : l;
			row[x] = (uint8_t)(row[x] + (c >= high ? low : c <= low ? high : l + u - c));
		}
	}
	return ok;
}

static const uint8_t *frame_values(uint32_t key)
{
	int old = 0;
	for (int i = 0; i < FRAMES; i++) {
		if (kept[i].values != NULL && kept[i].key == key) {
			kept[i].asked = ++keptAsks;
			return kept[i].values;
		}
		if (kept[i].asked < kept[old].asked) {
			old = i;
		}
	}
	const size_t size = (size_t)files[key >> 16].w * (size_t)files[key >> 16].h;
	free(kept[old].values);
	kept[old].values = malloc(size);
	if (kept[old].values != NULL && !frame_read(key, kept[old].values)) {
		free(kept[old].values);
		kept[old].values = NULL;
	}
	kept[old].key = key, kept[old].asked = ++keptAsks;
	return kept[old].values;
}

bool Relief_picture(const char *name, int frame, int w, int h, float farthest, float nearest)
{
	int file = Stereo_maxShift > 0 && name != NULL ? file_of(name) : -1;
	if (file < 0 || frame < 0 || frame >= files[file].frames || files[file].w != w || files[file].h != h) {
		return false;
	}
	Stereo_picture(&(StereoDepth){.key = (uint32_t)file << 16 | (uint32_t)frame, .values = frame_values, .w = w, .h = h, .farthest = farthest, .nearest = nearest});
	return true;
}

bool Relief_part(const char *name, int frame, int w, int h, int x, int y, float farthest, float nearest)
{
	int file = Stereo_maxShift > 0 && name != NULL ? file_of(name) : -1;
	if (file < 0 || frame < 0 || frame >= files[file].frames || w <= 0 || h <= 0) {
		return false;
	}
	Stereo_picture(&(StereoDepth){.key = (uint32_t)file << 16 | (uint32_t)frame, .values = frame_values, .w = w, .h = h, .farthest = farthest,
		.nearest = nearest, .across = files[file].w, .down = files[file].h, .x = x, .y = y});
	return true;
}

float Relief_shiftAt(const char *name, int frame, int x, int y, float farthest, float nearest, float none)
{
	int file = name != NULL ? file_of(name) : -1;
	if (file < 0 || frame < 0 || frame >= files[file].frames) {
		return none;
	}
	const uint8_t *v = frame_values((uint32_t)file << 16 | (uint32_t)frame);
	if (v == NULL) {
		return none;
	}
	x = x < 0 ? 0 : x >= files[file].w ? files[file].w - 1 : x;
	y = y < 0 ? 0 : y >= files[file].h ? files[file].h - 1 : y;
	return farthest + (nearest - farthest) * v[(size_t)y * (size_t)files[file].w + (size_t)x] / 255.0f;
}

bool Relief_shifts(const char *name, int frame, float farthest, float nearest, float *out, int count)
{
	int file = name != NULL ? file_of(name) : -1;
	if (file < 0 || frame < 0 || frame >= files[file].frames || files[file].w * files[file].h != count) {
		return false;
	}
	const uint8_t *v = frame_values((uint32_t)file << 16 | (uint32_t)frame);
	if (v == NULL) {
		return false;
	}
	for (int i = 0; i < count; i++) {
		out[i] = farthest + (nearest - farthest) * v[i] / 255.0f;
	}
	return true;
}

/* A MAP, ROOM BY ROOM */
enum { TILES = 400, BLOCKS = 12 };
typedef struct Block {
	const void *map;
	const BitmapData *sheet;
	int bx, by, count;
	int16_t tiles[TILES]; /* its tiles as they were drawn */
	BitmapData *picture;
	bool empty;
	uint32_t asked;
} Block;
static Block blocks[BLOCKS];
static uint32_t asks;

/* the depth map of room bx, by: its key; false: it has none, *w x *h is still the size of a room */
static bool room_of(const Relief *r, int bx, int by, uint32_t *key, int *w, int *h)
{
	int file = r->depth != NULL ? file_of(r->depth) : -1, frame = r->first + by * r->across + bx;
	if (file < 0 || files[file].frames == 0) {
		return false;
	}
	*w = files[file].w, *h = files[file].h;
	*key = (uint32_t)file << 16 | (uint32_t)frame;
	return frame >= 0 && frame < files[file].frames && frame_values(*key) != NULL;
}

static void compose(const Relief *r, Block *b, int across, int down)
{
	b->empty = true;
	if (r->sheet == NULL || r->tileW <= 0 || r->tileH <= 0 || across <= 0 || down <= 0) {
		return;
	}
	const int w = across * r->tileW, h = down * r->tileH, sheetAcross = r->sheet->width / r->tileW, count = sheetAcross * (r->sheet->height / r->tileH);
	const uint32_t *px = BitmapData_pixelsNow(r->sheet);
	for (int i = 0; i < across * down; i++)
		b->empty = b->empty && (b->tiles[i] <= 0 || b->tiles[i] >= count);
	if (b->empty) {
		return;
	}
	if (b->picture == NULL || b->picture->width != w || b->picture->height != h) {
		b->picture = BitmapData_new(w, h, true, 0);
	}
	/* (written, so that the pixels are its own and the GPU asks for them again) */
	BitmapData_setPixel32(b->picture, 0, 0, 0xFF000000u);
	BitmapData_setPixel32(b->picture, 0, 0, 0);
	uint32_t *out = BitmapData_pixelsNow(b->picture);
	for (int ty = 0; ty < down; ty++)
		for (int tx = 0; tx < across; tx++) {
			const int t = b->tiles[ty * across + tx];
			const uint32_t *from = t > 0 && t < count ? px + (size_t)(t / sheetAcross * r->tileH) * (size_t)r->sheet->width + t % sheetAcross * r->tileW : NULL;
			for (int y = 0; y < r->tileH; y++) {
				uint32_t *to = out + (size_t)(ty * r->tileH + y) * (size_t)w + tx * r->tileW;
				if (from != NULL) {
					memcpy(to, from + (size_t)y * (size_t)r->sheet->width, (size_t)r->tileW * sizeof *to);
				} else {
					memset(to, 0, (size_t)r->tileW * sizeof *to);
				}
			}
		}
}

static Block *block_of(const Relief *r, int bx, int by, int across, int down)
{
	int16_t now[TILES];
	for (int y = 0, i = 0; y < down; y++)
		for (int x = 0; x < across; x++, i++) {
			int col = bx * across + x, row = by * down + y;
			now[i] = (int16_t)(col < r->cols && row < r->rows ? r->tile(r->map, col, row) : 0);
		}
	Block *b = NULL, *oldest = &blocks[0];
	for (int i = 0; i < BLOCKS && b == NULL; i++) {
		if (blocks[i].map == r->map && blocks[i].sheet == r->sheet && blocks[i].bx == bx && blocks[i].by == by) {
			b = &blocks[i];
		} else if (blocks[i].asked < oldest->asked) {
			oldest = &blocks[i];
		}
	}
	const int count = across * down;
	if (b == NULL || b->count != count || memcmp(b->tiles, now, (size_t)count * sizeof *now) != 0) {
		b = b != NULL ? b : oldest;
		b->map = r->map, b->sheet = r->sheet, b->bx = bx, b->by = by, b->count = count;
		memcpy(b->tiles, now, (size_t)count * sizeof *now);
		compose(r, b, across, down);
	}
	b->asked = ++asks;
	return b;
}

/* a room without a depth map: one value. (A room that only moves would leave a gap beside the next one) */
static const uint8_t *flat_values(uint32_t key)
{
	static const uint8_t none[1];
	(void)key;
	return none;
}

void Relief_draw(BitmapData *dst, const Relief *r, int x, int y)
{
	int w = 10 * r->tileW, h = 10 * r->tileH;
	uint32_t key = 0;
	room_of(r, 0, 0, &key, &w, &h);
	const int across = w / r->tileW, down = h / r->tileH;
	if (across < 1 || down < 1 || across * down > TILES) {
		return;
	}
	for (int by = 0; by * down < r->rows; by++)
		for (int bx = 0; bx * across < r->cols; bx++) {
			const int px = x + bx * w, py = y + by * h;
			if (px <= -w || py <= -h || px >= dst->width || py >= dst->height) {
				continue;
			}
			const Block *b = block_of(r, bx, by, across, down);
			if (b->empty) {
				continue;
			}
			const int32_t was = Stereo_enter(0);
			StereoDepth d = {.w = w, .h = h, .level = r->floor, .block = true};
			if (Stereo_maxShift > 0 && room_of(r, bx, by, &key, &w, &h)) {
				d.key = key, d.values = frame_values, d.farthest = r->farthest, d.nearest = r->nearest;
			} else {
				d.values = flat_values, d.across = d.down = 1, d.farthest = d.nearest = r->floor;
			}
			Stereo_picture(&d);
			BitmapData_copyPixels(dst, b->picture, Rectangle_new(0, 0, w, h), Point_new(px, py), true);
			Stereo_lie();
			Stereo_leave(was);
		}
}

/* the room at a pixel of the map: x, y become the place in it */
static bool room_at(const Relief *r, int *x, int *y, uint32_t *key, int *w, int *h)
{
	int file = r->depth != NULL ? file_of(r->depth) : -1;
	if (file < 0 || files[file].frames == 0 || *x < 0 || *y < 0 || *x >= r->cols * r->tileW || *y >= r->rows * r->tileH) {
		return false;
	}
	const int bx = *x / files[file].w, by = *y / files[file].h;
	*x %= files[file].w, *y %= files[file].h;
	return room_of(r, bx, by, key, w, h);
}

float Relief_at(const Relief *r, int x, int y)
{
	uint32_t key;
	int w, h;
	if (!room_at(r, &x, &y, &key, &w, &h)) {
		return r->floor;
	}
	return r->farthest + (r->nearest - r->farthest) * (float)frame_values(key)[y * w + x] / 255.0f;
}

bool Relief_on(const Relief *r, int x, int y, int w, int h)
{
	uint32_t key;
	int rw, rh, cx = x + w / 2, cy = y + h / 2; /* (the room its middle lies in) */
	if (Stereo_maxShift <= 0 || !room_at(r, &cx, &cy, &key, &rw, &rh)) {
		return false;
	}
	Stereo_picture(&(StereoDepth){.key = key, .values = frame_values, .w = w, .h = h, .farthest = r->farthest, .nearest = r->nearest, .level = r->floor, .across = rw, .down = rh, .x = cx - w / 2, .y = cy - h / 2});
	return true;
}

/* one column: how far up from the foot (its last row) to where it is nearest. key: that height in 1/16 of a pixel */
enum { COLUMN = 256 };
static const uint8_t *column(uint32_t key)
{
	static uint8_t values[COLUMN];
	for (int i = 0; i < COLUMN; i++) {
		float up = ((float)(COLUMN - 1 - i) + 0.5f) * 16.0f / (float)key;
		values[i] = i == COLUMN - 1 ? 0 : up >= 1 ? 255 : (uint8_t)(up * 255.0f);
	}
	return values;
}

void Relief_stand(int w, int h, int foot, float feet, float rise, float nearest)
{
	if (!(rise > 0) || !isfinite(feet) || !isfinite(rise) || !isfinite(nearest)) {
		return;
	}
	float top = (feet - nearest) / rise;
	if (Stereo_maxShift > 0 && isfinite(top) && top >= 1 && top <= 1.0e8f) {
		uint32_t key = (uint32_t)(top * 16.0f);
		if (key > 0) {
			Stereo_picture(&(StereoDepth){.key = key, .values = column, .w = w, .h = h, .farthest = feet, .nearest = nearest, .level = feet, .across = 1, .down = COLUMN, .y = COLUMN - 1 - foot});
		}
	}
}
