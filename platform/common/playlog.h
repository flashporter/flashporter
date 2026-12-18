/* A RECORDED PLAY, written (platform/common/script.h has the format and reads it back). The caller gives every
 * game frame's input and clock before the frame runs; the lines are put together here without printf: a frame costs
 * a few comparisons, and its clock at most 5 characters ("steps": the ms since the frame before, 60 frames to a line). */
#ifndef FLASHPORTER_PLAYLOG_H
#define FLASHPORTER_PLAYLOG_H
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

/* seed: Math.random's; dateMs: the wall clock's start (script.h `date`); slider: the 3D slider, 0..1 */
void PlayLog_begin(FILE *f, uint32_t seed, int64_t dateMs, float slider);
void PlayLog_frame(uint32_t frame, uint32_t buttons, bool touching, int x, int y, int32_t clockMs);
/* the Circle Pad's position (-1..1, x right, y up) at that frame, after PlayLog_frame: a line when it moved (script.h stick) */
void PlayLog_stick(uint32_t frame, float x, float y);
/* what the game's state is at that frame, before it runs (flash_port.h Flash_stateHash): a replay compares it */
void PlayLog_check(uint32_t frame, uint32_t state);
/* the game lost and got back the focus before that frame (the HOME menu, sleep); the wall clock goes on from dateMs */
void PlayLog_away(uint32_t frame, int64_t dateMs);
/* a line of its own ("# ..." or "freeze"): flushes the steps first */
void PlayLog_line(const char *line);
/* the clock steps not written yet go to the file (a crash, the HOME menu); the file itself is flushed too */
void PlayLog_flush(void);
/* the play ended as it should: the last line says so, and the file is closed */
void PlayLog_end(uint32_t frames);

#endif
