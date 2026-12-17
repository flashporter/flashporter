/* The recorded plays kept on the SD card: <data folder>/plays/<number>/
 *
 *   play.txt      the recording (platform/common/script.h), its last line "# end" when the game was left as usual
 *   *.sol         the save files as they were when that play began
 *   problem.txt   only when something went wrong: a line for each thing, with its frame
 *   runtime.log, stderr.txt, crash.txt   put there when the game starts the next time (until then: in the data folder)
 *
 * Nothing is deleted: not a play, not a log (before 2026-12-17 the last 5 plays were kept, and 10 with a problem; a play
 * that was needed later was gone). The logs of a run without a folder (a test script's, or on a slow card) go to
 * <data folder>/logs/<number>_runtime.log ... tools/plays.py lists the plays, plays them again and makes tests of them. */
#ifndef FLASHPORTER_PLAYS_H
#define FLASHPORTER_PLAYS_H
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

/* before anything writes a log: the last run's log files go where they are kept. At every start, with a test script too */
void Plays_keepLogs(const char *dataRoot);
/* after it, before the game is opened: a new folder with the save files is made. NULL: no card */
FILE *Plays_begin(const char *dataRoot, uint32_t seed, int64_t dateMs, float slider);
/* A SLOW CARD: a nearly full one, on which the console looks for free room for ten seconds and more at every new file
   (a person's console, 2026-12-04: 12.6 s each; 37 s until a game began, 39 s and 13 s of it standing still while the
   recording and the log were begun). No play is recorded on it. ms: how long something new took to write;
   -> it is slow (remembered on the card, until it is fast again) */
bool Plays_slowCard(uint32_t ms);
/* something went wrong: a line in this play's problem.txt. kind: "crash", "error", "memory", "stuck", "marked" */
void Plays_problem(uint32_t frame, const char *kind, const char *text);

#endif
