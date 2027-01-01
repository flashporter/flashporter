/* Pictures over each other: what is behind stays behind, what is half transparent is mixed, what is added is added, what is
   masked or clipped leaves the rest alone. */
#include "pica_pictures.h"

static BitmapData pictures[8];
static int wrong;

static BitmapData *plain(int i, uint32_t argb)
{
	BitmapData *b = &pictures[i];
	b->width = b->height = 8, b->solid = b->transparent = true, b->solidColor = argb, b->serial = ++pictures[7].serial;
	return b;
}

/* (a picture of one opaque colour has 16 bits a pixel, so up to 7 off) */
static void look(const char *name, int x, int r, int g, int b)
{
	replay(-1);
	paint_all(0x0A141EFFu);
	const u32 p = pixel(x, 30);
	if (abs((int)(p >> 24) - r) > 7 || abs((int)(p >> 16 & 255) - g) > 7 || abs((int)(p >> 8 & 255) - b) > 7) {
		printf("%s: %08x, wanted %d %d %d\n", name, (unsigned)p, r, g, b);
		wrong++;
	}
	s3dCmdCount = 0; /* (a new frame) */
	s3d_opaque_reset();
}

int main(void)
{
	BitmapData *red = plain(0, 0xFFC80000u), *blue = plain(1, 0xFF0000C8u), *half = plain(2, 0x4000FF00u);
	const How opaque = {0.5f, 1, 0, AGAL_CMP_LESS, 15, -1, true};
	How far = opaque, near = opaque, mix = opaque, add = opaque, green = opaque, clip = opaque;
	far.z = 0.75f, near.z = 0.25f;
	quad(red, opaque), quad(blue, far), look("behind", 30, 200, 0, 0);
	quad(red, opaque), quad(blue, near), look("before", 30, 0, 0, 200);
	near.depthMask = false;
	quad(blue, near), quad(red, opaque), look("before, but it leaves no depth", 30, 200, 0, 0);
	mix.z = 0.25f, mix.blendSource = 4, mix.blendDestination = 5;
	quad(red, opaque), quad(half, mix), look("a quarter mixed in", 30, 150, 64, 0);
	add.z = 0.25f, add.blendDestination = 1;
	quad(red, opaque), quad(blue, add), look("added", 30, 200, 0, 200);
	green.colorMask = 4; /* (Context3D.setColorMask: 1 red, 2 green, 4 blue, 8 alpha) */
	quad(blue, green), look("blue alone", 30, 10, 20, 200);
	clip.clipWidth = 32;
	quad(red, clip), look("in the scissor rectangle", 30, 200, 0, 0);
	quad(red, clip), look("beside the scissor rectangle", 34, 10, 20, 30);
	return wrong != 0;
}
