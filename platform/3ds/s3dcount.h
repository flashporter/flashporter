/* WHAT STAGE3D GIVES THE GPU, for runtime.log: how many triangles, through how long a vertex program, how many bytes of new
   pictures and buffers, and what of it the GPU's time is by the measurements of others. The GPU's time itself is in the "GPU drawing" line.

   The factors are CitroGX's (MIT, its book, chapter 10: 3,539 draws on a New 3DS): a pixel is 5.3 ns, a triangle costs as much as 27
   pixels, a corner through a vertex program of 130 instructions as much as 49. How many corners a triangle needs depends on its order
   (the GPU keeps some): one is counted here. What is left of the measured time is pixels, textures and lights. */
#pragma once
#include <stdint.h>
#include <stdio.h>

typedef struct {
	uint32_t draws, mixed, lit; /* of them mixed with the picture, and with lights for each pixel */
	uint32_t triangles;
	uint64_t work; /* triangles times the instructions of their vertex program */
	uint32_t textures, textureBytes, buffers, bufferBytes; /* made or changed */
} S3DCounts;

static float S3DCounts_ms(const S3DCounts *c)
{
	return ((float)c->triangles * 27.0f + (float)c->work * 49.0f / 130.0f) * 5.3f / 1e6f;
}

/* one line for so many frames; "" when Stage3D drew nothing. cpuDraws: draws that the GPU path refused */
static void S3DCounts_report(const S3DCounts *c, uint32_t frames, uint32_t cpuDraws, char *out, size_t size)
{
	out[0] = '\0';
	if (frames == 0 || (c->draws == 0 && cpuDraws == 0)) {
		return;
	}
	const float n = (float)frames;
	snprintf(out, size, "draws %.1f (mixed %.1f, lit for each pixel %.1f, left to the CPU %.1f), triangles %.0f with %.0f instructions a corner: about %.1f ms of the GPU; new textures %.1f (%.0f KB), buffers %.1f (%.0f KB)",
		(float)c->draws / n, (float)c->mixed / n, (float)c->lit / n, (float)cpuDraws / n, (float)c->triangles / n,
		c->triangles > 0 ? (float)c->work / (float)c->triangles : 0.0f, S3DCounts_ms(c) / n,
		(float)c->textures / n, (float)c->textureBytes / 1024.0f / n, (float)c->buffers / n, (float)c->bufferBytes / 1024.0f / n);
}
