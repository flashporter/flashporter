/* What platform/3ds/media.c uses of libctru, for a PC: the names and types of its public interface, nothing behind them
   but what media3ds.h writes down. Only for tools/tests/test_media3ds.py. */
#ifndef MEDIA3DS_3DS_H
#define MEDIA3DS_3DS_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int8_t s8;
typedef int16_t s16;
typedef int32_t s32;
typedef int64_t s64;
typedef int32_t Result;
typedef u32 Handle;
#define R_SUCCEEDED(r) ((r) >= 0)
#define R_FAILED(r) ((r) < 0)
#define U64_MAX UINT64_MAX
#define CUR_THREAD_HANDLE 0xFFFF8000u

typedef struct { u16 index; s16 history0, history1; } ndspAdpcmData;
typedef struct ndspWaveBuf {
	const void *data_vaddr;
	u32 nsamples;
	ndspAdpcmData *adpcm_data;
	u32 offset;
	bool looping;
	u8 status;
	u16 sequence_id;
	struct ndspWaveBuf *next;
} ndspWaveBuf;
enum { NDSP_WBUF_FREE, NDSP_WBUF_QUEUED, NDSP_WBUF_PLAYING, NDSP_WBUF_DONE };
typedef enum { NDSP_INTERP_POLYPHASE, NDSP_INTERP_LINEAR, NDSP_INTERP_NONE } ndspInterpType;
enum { NDSP_FORMAT_MONO_PCM16 = 5, NDSP_FORMAT_MONO_ADPCM = 9 };
typedef void (*ndspCallback)(void *data);
void ndspSetCallback(ndspCallback callback, void *data);
void ndspChnReset(int id);
void ndspChnSetInterp(int id, ndspInterpType type);
void ndspChnSetRate(int id, float rate);
void ndspChnSetFormat(int id, u16 format);
void ndspChnSetAdpcmCoefs(int id, u16 coefs[16]);
void ndspChnSetPaused(int id, bool paused);
void ndspChnSetMix(int id, float mix[12]);
bool ndspChnIsPlaying(int id);
u32 ndspChnGetSamplePos(int id);
void ndspChnWaveBufClear(int id);
void ndspChnWaveBufAdd(int id, ndspWaveBuf *buf);
Result DSP_FlushDataCache(const void *address, u32 size);

typedef struct Thread_tag *Thread;
typedef int LightEvent, LightLock, RecursiveLock;
typedef enum { RESET_ONESHOT } ResetType;
static inline void LightEvent_Init(LightEvent *e, ResetType t) { (void)t; *e = 0; }
static inline void LightEvent_Signal(LightEvent *e) { *e = 1; }
static inline void LightEvent_Wait(LightEvent *e) { *e = 0; }
static inline void LightLock_Init(LightLock *l) { *l = 0; }
static inline void LightLock_Lock(LightLock *l) { ++*l; }
static inline void LightLock_Unlock(LightLock *l) { --*l; }
static inline void RecursiveLock_Init(RecursiveLock *l) { *l = 0; }
static inline void RecursiveLock_Lock(RecursiveLock *l) { ++*l; }
static inline void RecursiveLock_Unlock(RecursiveLock *l) { --*l; }
static inline void __dmb(void) {}
/* no threads here: media.c then reads a stream's parts itself and has no guard */
static inline Thread threadCreate(void (*f)(void *), void *arg, size_t stack, int prio, int core, bool detached)
{
	(void)f, (void)arg, (void)stack, (void)prio, (void)core, (void)detached;
#ifdef MEDIA3DS_READER_IS_THE_CASE /* (the case does the reader's steps itself: case_no_wait.c) */
	return (Thread)(uintptr_t)8;
#else
	return NULL;
#endif
}
static inline Result threadJoin(Thread t, u64 ns) { (void)t, (void)ns; return 0; }
static inline void threadFree(Thread t) { (void)t; }
static inline Handle threadGetHandle(Thread t) { (void)t; return 0; }
static inline Result svcGetThreadPriority(s32 *prio, Handle h) { (void)h; *prio = 0x30; return 0; }
static inline Result svcSetThreadPriority(Handle h, s32 prio) { (void)h, (void)prio; return 0; }
static int sleeps;
static inline void svcSleepThread(s64 ns) { (void)ns, sleeps++; }
static inline Result APT_CheckNew3DS(bool *out) { *out = false; return 0; }
static inline Result APT_SetAppCpuTimeLimit(u32 percent) { (void)percent; return -1; }
#define SYSCLOCK_ARM11 268111856
u64 svcGetSystemTick(void);
void *linearAlloc(size_t size);
void linearFree(void *mem);
#endif
