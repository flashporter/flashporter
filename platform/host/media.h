/* The PC audio backend's hooks for platform/flash/host_main.c (platform/host/media.c). */
#ifndef HOST_MEDIA_H
#define HOST_MEDIA_H
#include "../../flash/media.h"

/* every sound the program makes goes here too (host_main.c --songs); NULL: none */
extern void (*HostMedia_made)(FlashPcmRead read, void *from, uint32_t samples, int channels, uint32_t rate);
/* test hooks: plays of sounds whose embed name contains `part` ("": all) */
int HostMedia_plays(const char *part);

#endif
