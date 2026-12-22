/* FLASH_PLAY=<file>: a play of an AS1/2 movie, written with the names of its clips. See movieplay.c. */
#ifndef FLASHPORTER_MOVIEPLAY_H
#define FLASHPORTER_MOVIEPLAY_H
#include "../common/script.h"

/* before each frame: puts the play's touches and buttons into `input`; false: the play stopped (it says why) */
bool Host_moviePlay(uint32_t frame, ScriptState *input, const char *out);

#endif
