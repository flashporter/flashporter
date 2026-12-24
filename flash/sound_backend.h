/* The sound backend as plain functions (no structs): what flash.media of the AS3 library
 * (tools/as2c/lib/flash/media, declared in tools/as2c/lib_native/flash/media/SoundBackend.as) calls.
 * Implemented in flash/sound_backend.c on top of the platform backend (flash/media.h: FlashMediaBackend_*;
 * platform/3ds/media.c: NDSP; platform/host/media.c: timing only). */
#ifndef FLASHPORTER_SOUND_BACKEND_H
#define FLASHPORTER_SOUND_BACKEND_H
#include "../as3/as3.h"

/* an embedded sound file (its embed path); -1 when it cannot be read */
int32_t SoundBackend_load(const char *embedName);
bool SoundBackend_exists(const char *embedName); /* the file (or its .dsp / .pcm) is there */
/* samples of a ByteArray (bits 8: unsigned, 16: signed, little-endian) as a sound that is played once (media.h fromPcm) */
int32_t SoundBackend_fromBytes(struct As3Bytes *b, uint32_t at, uint32_t bytes, int32_t bits, int32_t channels, int32_t rate);
/* the song of these bytes (a sound module) that port.py made ready, <assets>/_made/music/<their CRC-32>.dsp; -1: none
   (tools/as2c/players.py) */
int32_t SoundBackend_prepared(struct As3Bytes *b);
/* the PC program that makes them (platform/flash/host_main.c --songs): false: the player is to compute this one */
extern bool (*SoundBackend_skipSong)(uint32_t crc);
Number SoundBackend_length(int32_t sound); /* milliseconds */
/* a voice playing the sound, or -1 when none is free */
int32_t SoundBackend_play(int32_t sound, Number startTimeMs, int32_t loops, Number volume, Number pan);
void SoundBackend_stop(int32_t voice);
void SoundBackend_setTransform(int32_t voice, Number volume, Number pan);
/* a play from a file on the console (platform/flash/main_3ds.c): where a sound is and when it ends come from the game's clock, which is
   the recorded one, as platform/host/media.c does it on the PC: the sound chip is some frames before or after, and a game that asks it
   (ImmorTall draws a random number when its music ends) went another way in each run of the same recording */
extern bool SoundBackend_byGameClock;
Number SoundBackend_position(int32_t voice);
bool SoundBackend_finished(int32_t voice);
/* SoundMixer.soundTransform.volume: every sound */
void SoundBackend_setMasterVolume(Number volume);

#endif
