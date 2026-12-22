/* The sound backend of the platform (platform/3ds/media.c: NDSP; platform/host/media.c: silent, timing
   only), used by flash/sound_backend.c. SOUND_COMPLETE: FlashMediaBackend_finished, polled every frame. */
#ifndef FLASHPORTER_FLASH_MEDIA_H
#define FLASHPORTER_FLASH_MEDIA_H
#include "../as3/as3.h"

/* ---- backend interface (implemented in platform/) ----------------------- */
/* music on/off (sounds whose embed name contains "/music/" or "music") and master volume 0..1;
   after changing either, call FlashMediaBackend_refreshMix() */
extern bool FlashMediaBackend_musicEnabled;
extern Number FlashMediaBackend_masterVolume;
/* ... and of the player's own setting (port_hooks.h PortHooks_volumes): 0..1 for the long sounds (MUSIC_FROM_MS and longer, or by the
   name above) and for all others */
#define FLASH_MUSIC_FROM_MS 30000
extern Number FlashMediaBackend_musicVolume, FlashMediaBackend_effectsVolume;
/* what a sound is multiplied by: named: its name says that it is music */
Number FlashMediaBackend_kindVolume(bool named, Number lengthMs);
void FlashMediaBackend_refreshMix(void);
int FlashMediaBackend_load(const char *embedName, Number *lengthMs);
/* a sound the program made: `read` gives its 16-bit samples (the channels' taken in turn) a part at a time, from
   `first` on; a sample is one value of each channel. Copied. It is given back some time after it has played (a program
   that plays it again makes it again). -1: no room */
typedef void (*FlashPcmRead)(void *from, uint32_t first, int16_t *out, uint32_t samples);
int FlashMediaBackend_fromPcm(FlashPcmRead read, void *from, uint32_t samples, int channels, uint32_t rate, Number *lengthMs);
int FlashMediaBackend_play(int soundId, Number startTimeMs, int32_t loops, Number volume, Number pan);
void FlashMediaBackend_stop(int voice);
void FlashMediaBackend_setTransform(int voice, Number volume, Number pan);
Number FlashMediaBackend_position(int voice);
/* true once the voice has played to the end of its last loop */
bool FlashMediaBackend_finished(int voice);

#endif
