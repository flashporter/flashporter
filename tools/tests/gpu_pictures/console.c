/* The parts of a 3DS that citro3d, citro2d and platform/3ds/gpu.c ask for, on this computer: memory at the console's own
   addresses, the queue of the GPU's jobs, the two screens' pictures. The jobs are done by a PICA200 in software (pica_c.cpp). */
#define _GNU_SOURCE
#include <3ds.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include "console.h"

void chip_open(void);
void chip_map(uint32_t address, void *bytes, uint32_t size);
bool chip_job(const uint32_t words[8]);

#define LINEAR_AT 0x30000000u /* OS_FCRAM_VADDR */
#define LINEAR_PHYSICAL 0x20000000u
#define VRAM_AT 0x1F000000u
#define VRAM_PHYSICAL 0x18000000u
#define VRAM_BANK 0x300000u
u32 __ctru_linear_heap = LINEAR_AT, __ctru_linear_heap_size = 32u << 20;

/* ---- memory: three heaps, blocks in the order of their addresses, the first hole that fits ---- */
typedef struct Block { u32 at, size; struct Block *next; } Block;
typedef struct { u32 from, size; Block *first; } Heap;
static Heap linear = {LINEAR_AT, 32u << 20}, bank[2] = {{VRAM_AT, VRAM_BANK}, {VRAM_AT + VRAM_BANK, VRAM_BANK}};

static void *heap_take(Heap *h, size_t size, size_t align)
{
	size = (size + 0x7F) & ~(size_t)0x7F, align = align < 0x80 ? 0x80 : align;
	u32 at = h->from;
	Block **b = &h->first;
	for (;; b = &(*b)->next) {
		at = (u32)((at + align - 1) & ~(align - 1));
		if (at + size <= (*b != NULL ? (*b)->at : h->from + h->size)) {
			Block *made = malloc(sizeof *made);
			*made = (Block){at, (u32)size, *b};
			*b = made;
			return (void *)(uintptr_t)at;
		}
		if (*b == NULL) {
			return NULL;
		}
		at = (*b)->at + (*b)->size;
	}
}

static Block **heap_find(Heap *h, const void *p)
{
	Block **b = &h->first;
	while (*b != NULL && (*b)->at != (u32)(uintptr_t)p) {
		b = &(*b)->next;
	}
	return b;
}

static void heap_give(Heap *h, void *p)
{
	Block **b = heap_find(h, p), *gone = *b;
	if (gone == NULL) {
		if (p != NULL) {
			printf("a block given back that nobody has: %p\n", p);
			exit(1);
		}
		return;
	}
	*b = gone->next;
	free(gone);
}

static u32 heap_free(const Heap *h)
{
	u32 left = h->size;
	for (const Block *b = h->first; b != NULL; b = b->next) {
		left -= b->size;
	}
	return left;
}

void *linearMemAlign(size_t size, size_t align) { return heap_take(&linear, size, align); }
void *linearAlloc(size_t size) { return heap_take(&linear, size, 0x80); }
void linearFree(void *p) { heap_give(&linear, p); }
u32 linearSpaceFree(void) { return heap_free(&linear); }
size_t linearGetSize(void *p) { Block *b = *heap_find(&linear, p); return b != NULL ? b->size : 0; }
static Heap *bank_of(const void *p) { return &bank[(u32)(uintptr_t)p >= VRAM_AT + VRAM_BANK]; }
void *vramMemAlignAt(size_t size, size_t align, vramAllocPos pos)
{
	void *p = (pos & VRAM_ALLOC_A) != 0 ? heap_take(&bank[0], size, align) : NULL;
	return p == NULL && (pos & VRAM_ALLOC_B) != 0 ? heap_take(&bank[1], size, align) : p;
}
void *vramAlloc(size_t size) { return vramMemAlignAt(size, 0x80, VRAM_ALLOC_ANY); }
void *vramAllocAt(size_t size, vramAllocPos pos) { return vramMemAlignAt(size, 0x80, pos); }
void vramFree(void *p) { heap_give(bank_of(p), p); }
u32 vramSpaceFree(void) { return heap_free(&bank[0]) + heap_free(&bank[1]); }
size_t vramGetSize(void *p) { Block *b = *heap_find(bank_of(p), p); return b != NULL ? b->size : 0; }

u32 osConvertVirtToPhys(const void *p)
{
	const u32 a = (u32)(uintptr_t)p;
	return a >= LINEAR_AT && a < LINEAR_AT + linear.size ? a - LINEAR_AT + LINEAR_PHYSICAL :
		a >= VRAM_AT && a < VRAM_AT + 2 * VRAM_BANK ? a - VRAM_AT + VRAM_PHYSICAL : 0;
}

/* ---- the GPU's jobs: one is done each time the program waits for the GPU, as late as can be, so a texture that the program
   changes too early shows it ---- */
#define JOBS 8
static u32 jobs[JOBS][8];
static int jobCount;
void gxCmdQueueInterrupt(GSPGPU_Event irq);

Result gspSubmitGxCommand(const u32 command[8])
{
	if (jobCount == JOBS) {
		printf("more jobs than the console's queue takes\n");
		exit(1);
	}
	memcpy(jobs[jobCount++], command, sizeof jobs[0]);
	return 0;
}

static ThreadFunc onEvent[GSPGPU_EVENT_MAX];
static void *onEventArg[GSPGPU_EVENT_MAX];
void gspSetEventCallback(GSPGPU_Event id, ThreadFunc cb, void *data, bool oneShot) { onEvent[id] = cb, onEventArg[id] = data; }

GSPGPU_Event gspWaitForAnyEvent(void)
{
	static const GSPGPU_Event done[5] = {GSPGPU_EVENT_DMA, GSPGPU_EVENT_P3D, GSPGPU_EVENT_PSC0, GSPGPU_EVENT_PPF, GSPGPU_EVENT_PPF};
	if (jobCount == 0) {
		for (int i = GSPGPU_EVENT_VBlank0; i <= GSPGPU_EVENT_VBlank1; i++) {
			if (onEvent[i] != NULL) {
				onEvent[i](onEventArg[i]);
			}
		}
		return GSPGPU_EVENT_VBlank0;
	}
	u32 job[8];
	memcpy(job, jobs[0], sizeof job);
	memmove(jobs[0], jobs[1], sizeof jobs[0] * (size_t)--jobCount);
	const u32 kind = job[0] & 0xFF;
	if (kind == 0) {
		memcpy((void *)(uintptr_t)job[2], (const void *)(uintptr_t)job[1], job[3]);
	} else if (!chip_job(job)) {
		printf("a job that the GPU does not know: %08x\n", job[0]);
		exit(1);
	}
	gxCmdQueueInterrupt(done[kind]);
	return done[kind];
}
void gspWaitForEvent(GSPGPU_Event id, bool nextEvent) { while (gspWaitForAnyEvent() != id && jobCount > 0) { } }
void Console_finish(void) { while (jobCount > 0) { gspWaitForAnyEvent(); } }
Result GSPGPU_FlushDataCache(const void *p, u32 size) { return 0; }
Result GSPGPU_InvalidateDataCache(const void *p, u32 size) { return 0; }

/* ---- the screens ---- */
static u8 *shown[2][2];
u8 *gfxGetFramebuffer(gfxScreen_t screen, gfx3dSide_t side, u16 *width, u16 *height)
{
	if (width != NULL) { *width = 240; }
	if (height != NULL) { *height = screen == GFX_TOP ? 400 : 320; }
	return shown[screen][side];
}
GSPGPU_FramebufferFormat gfxGetScreenFormat(gfxScreen_t screen) { return GSP_BGR8_OES; }
void gfxScreenSwapBuffers(gfxScreen_t screen, bool stereo) { }
void gfxSwapBuffersGpu(void) { }
bool gfxIsWide(void) { return false; }
bool gfxIs3D(void) { return false; }

/* ---- the rest of libctru that they call ---- */
u64 svcGetSystemTick(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return (u64)t.tv_sec * SYSCLOCK_ARM11 + (u64)t.tv_nsec * (SYSCLOCK_ARM11 / 1000) / 1000000;
}
void svcSleepThread(s64 ns) { }
void svcBreak(UserBreakType why) { printf("svcBreak\n"); abort(); }
void LightLock_Lock(LightLock *lock) { }
void LightLock_Unlock(LightLock *lock) { }
void aptHook(aptHookCookie *cookie, aptHookFn fn, void *param) { }
void aptUnhook(aptHookCookie *cookie) { }
bool aptMainLoop(void) { return true; }
double osTickCounterRead(const TickCounter *c) { /* ms */ return (double)c->elapsed / CPU_TICKS_PER_MSEC; }

static void memory_at(u32 at, u32 physical, u32 size)
{
	void *p = mmap((void *)(uintptr_t)at, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE | MAP_NORESERVE, -1, 0);
	if (p != (void *)(uintptr_t)at) {
		printf("this computer gives no memory at %08x\n", at);
		exit(1);
	}
	chip_map(at, p, size);
	chip_map(physical, p, size);
}

void Console_open(void)
{
	chip_open();
	memory_at(LINEAR_AT, LINEAR_PHYSICAL, linear.size);
	memory_at(VRAM_AT, VRAM_PHYSICAL, 2 * VRAM_BANK);
	for (int i = 0; i < 4; i++) {
		shown[i / 2][i % 2] = linearAlloc(240 * 400 * 4);
	}
}
