/* platform/3ds/media.c on a PC, with an NDSP that only writes down what it is told. A case (case_*.c next to this file)
   includes it, plays sounds and looks at what each channel got; it prints what is wrong and returns 1.
   Run by tools/tests/test_media3ds.py. */
#ifdef _WIN32 /* (its malloc is aligned to 16 already) */
#include <stdlib.h>
#define aligned_alloc(alignment, size) malloc(size)
#endif
#include "platform/3ds/media.c"

#define DSP_CHANNELS 24
typedef struct {
	float mix[12];
	ndspWaveBuf *queued[2]; /* the last two buffers given to it */
	int added;
} DspTold;
static DspTold told[DSP_CHANNELS];

void ndspSetCallback(ndspCallback callback, void *data) { (void)callback, (void)data; }
void ndspChnReset(int id) { memset(&told[id], 0, sizeof told[id]); }
void ndspChnSetInterp(int id, ndspInterpType type) { (void)id, (void)type; }
void ndspChnSetRate(int id, float rate) { (void)id, (void)rate; }
void ndspChnSetFormat(int id, u16 format) { (void)id, (void)format; }
void ndspChnSetAdpcmCoefs(int id, u16 coefs[16]) { (void)id, (void)coefs; }
static bool paused[DSP_CHANNELS];
void ndspChnSetPaused(int id, bool on) { paused[id] = on; }
void ndspChnSetMix(int id, float mix[12]) { memcpy(told[id].mix, mix, sizeof told[id].mix); }
bool ndspChnIsPlaying(int id) { return told[id].added > 0; }
u32 ndspChnGetSamplePos(int id) { (void)id; return 0; }
void ndspChnWaveBufClear(int id) { told[id].added = 0; }
void ndspChnWaveBufAdd(int id, ndspWaveBuf *buf)
{
	buf->status = NDSP_WBUF_QUEUED;
	told[id].queued[told[id].added++ & 1] = buf;
}
Result DSP_FlushDataCache(const void *address, u32 size) { (void)address, (void)size; return 0; }
static u64 tickNow = SYSCLOCK_ARM11, tickStep; /* one second; a case may let it go on at each look */
u64 svcGetSystemTick(void) { return tickNow += tickStep; }
/* as the console's: a block starts at a multiple of 16 */
void *linearAlloc(size_t size) { return aligned_alloc(16, (size + 15) & ~(size_t)15); }
void linearFree(void *mem) { free(mem); }
void *Gpu3ds_linearAlloc(size_t bytes) { return linearAlloc(bytes); }

const char *Embed_root = ".";
const char *as3_embed_rel(const char *name) { return name; }
void as3_embed_path(char *out, size_t room, const char *name, const char *suffix) { snprintf(out, room, "%s%s", name, suffix); }
void as3_gc_skip_root(const void *start, size_t bytes) { (void)start, (void)bytes; }
Number FlashMediaBackend_kindVolume(bool named, Number lengthMs) { (void)named, (void)lengthMs; return 1; }
