/* Owned by the player's main translation unit. Each ring has one producer.
   Export only after the last frame, never from a tracing hook. */
#ifndef PLATFORM_COMMON_FRAME_CAPTURE_H
#define PLATFORM_COMMON_FRAME_CAPTURE_H
#include "frame_trace.h"
#ifdef PORT_FRAME_TRACE
#include <stdio.h>
#include <string.h>
#include "../../as3/plain.h"

enum { FT_CAPACITY = 1024, FT_HOST = 1, FT_3DS = 2 };
typedef char Ft_record_size_check[sizeof(FtEvent) == 48 ? 1 : -1];
FtCapture Ft_main;
static AS3_PLAIN FtEvent ftEvents[FT_CAPACITY];
static uint32_t ftSession;
#ifdef __3DS__
FtRing Ft_worker;
static AS3_PLAIN FtEvent ftWorkerEvents[512];
#endif

static void Ft_capture(uint64_t (*clock_fn)(void), uint32_t first, uint32_t last)
{
	memset(&Ft_main, 0, sizeof Ft_main);
	Ft_main.clock = clock_fn;
	Ft_main.first = Ft_main.expected = first;
	Ft_main.last = last;
	Ft_init(&Ft_main.ring, ftEvents, FT_CAPACITY);
	ftSession = clock_fn ? ((uint32_t)clock_fn() | 1u) : 0;
#ifdef __3DS__
	Ft_init(&Ft_worker, ftWorkerEvents, 512);
#endif
}

/* Main-thread game time only. Split the same storage between the current
   frame and the slowest completed frame. Worker events remain off. */
static void Ft_peak(void)
{
	Ft_main.peak = 1;
	Ft_init(&Ft_main.ring, ftEvents, FT_CAPACITY / 2);
	Ft_init(&Ft_main.best, ftEvents + FT_CAPACITY / 2, FT_CAPACITY / 2);
}

static void Ft_frame(uint32_t frame, uint32_t pass)
{
	Ft_main.frame = frame;
	Ft_main.ring.pass = pass;
	Ft_main.active = Ft_main.clock && frame >= Ft_main.first && frame <= Ft_main.last;
}

/* Adler-32 over the header and records to detect incomplete or damaged files. */
static int ft_write(FILE *file, const void *block, size_t size, uint32_t *sum)
{
	const unsigned char *p = block;
	uint32_t a = *sum & 65535, b = *sum >> 16;
	for (size_t i = 0; i < size; i++) {
		a = (a + p[i]) % 65521;
		b = (b + a) % 65521;
	}
	*sum = (b << 16) | a;
	return fwrite(block, 1, size, file) == size;
}

static int Ft_export(const FtRing *ring, uint32_t producer, const char *path, uint32_t backend, uint32_t build, uint32_t input,
	uint32_t heap, uint32_t linear, uint32_t hardware)
{
	Ft_main.active = 0;
	uint32_t mask = 1;
	if (Ft_main.peak && !producer) {
		ring = &Ft_main.best;
		mask = Ft_main.parent || Ft_main.gap || Ft_main.expected != Ft_main.last + 1 ? 4 : 8;
	} else if (Ft_main.recovery) {
		mask = Ft_main.gap || Ft_main.expected != Ft_main.last + 1 ? 4 : 2;
	}
	uint32_t header[] = {0x52545046, 1, 80, sizeof(FtEvent), backend, 1000000, build, input,
		Ft_main.first, Ft_main.last, heap, linear, 1, producer, producer ? 0 : mask, ring->capacity, ring->count,
		ring->lost, hardware, ftSession};
	FILE *f = fopen(path, "wb");
	if (!f) {
		return 0;
	}
	uint32_t sum = 1;
	int ok = ft_write(f, header, sizeof header, &sum);
	if (ok && ring->count) {
		const FtEvent *start = Ft_at(ring, 0);
		uint32_t n = (uint32_t)(ring->data + ring->capacity - start);
		if (n > ring->count) {
			n = ring->count;
		}
		ok = ft_write(f, start, n * sizeof *start, &sum);
		if (ok && ring->count > n) {
			ok = ft_write(f, ring->data, (ring->count - n) * sizeof *start, &sum);
		}
	}
	if (ok) {
		ok = fwrite(&sum, sizeof sum, 1, f) == 1;
	}
	return fclose(f) == 0 && ok;
}
#endif
#endif
