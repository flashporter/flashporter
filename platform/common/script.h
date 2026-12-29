/* Scripted input for tests: the same file format drives the PC runner (--script)
 * and the 3DS program (sdmc:/3ds/<game>/autotest.txt).
 *
 *   # comment
 *   <frame> btn A down         console button (A B X Y L R ZL ZR UP DOWN LEFT RIGHT SELECT START)
 *   <frame> btn A up
 *   <frame> touch 160 120      stylus down at lower-screen pixel x y
 *   <frame> touch up
 *   <frame> circle 0.5 -1.0    Circle Pad position (x y, each -1..1; mapped to the direction buttons at 0.5)
 *   <frame> stick 0.5 -1.0     the Circle Pad's position only (no buttons; x right, y up): what a recorded play has
 *                              next to the console's own CPAD_* buttons; a game's port/ reads it (PortHooks_circle)
 *   seed 0.25                  FlxG.globalSeed start value (0..1)
 *   slider 0.8                 3D slider (0..1)
 *   freeze 600                 3DS only: stop advancing after this frame (the picture stays)
 *   random 12345               Math.random's seed (translated games; a recorded play, below)
 *   <frame> clock 16683        getTimer() at that frame, in ms: a recorded play replays the time
 *                              steps the person had, so the game does exactly what it did then
 *   <frame> do <command>       a command for the program itself, given to Script_doHook when the
 *                              frame comes (translated Flash programs: platform/flash/flash_port.c
 *                              Flash_command: set / call / ifis / ifnot / log on AS3 names, or on
 *                              _root.name in an AS2 movie: do set _root.episode 2). Tests
 *                              that drive a game from inside (tests/crawl_translated.py)
 *
 *   <frame> steps 17 16 17     the clock of that frame and the next ones, each as ms since the frame before
 *   date 1796270000000         the wall clock (new Date()) at the start, ms since 1970: it goes on with getTimer()
 *   <frame> away 1796270900000 the game lost the focus and got it back before that frame; the wall clock then
 *   record 1                   3DS only: this run is recorded as a person's play (to test the recording)
 *   <frame> check 0badcafe     the game's state before that frame (Script_stateFn): the first difference is told
 *
 * A RECORDED PLAY (platform/common/playlog.c): when a translated game runs on the 3DS without autotest.txt, every
 * change of the buttons and the stylus, the clock of every frame, the wall clock and Math.random's seed go to
 * sdmc:/3ds/<game>/plays/<number>/play.txt, in this format, next to the save files as they were at the start.
 * tools/plays.py plays it again on the PC or in Azahar, says whether the same thing happened, and makes a test of
 * it: what a person found once is tried again as often as needed without playing it again.
 */
#ifndef FLASHPORTER_SCRIPT_H
#define FLASHPORTER_SCRIPT_H
#include <stdbool.h>
#include <stdint.h>

typedef struct ScriptState {
	uint32_t buttons;
	bool touching;
	int touchX, touchY;
	float circleX, circleY;
	bool clockSet;      /* a `clock` line came: getTimer() is clockMs from this frame on */
	int32_t clockMs;
	bool away;          /* an `away` line came for this frame: the caller tells the game and clears it */
} ScriptState;

extern double Script_seed;    /* < 0 = not set */
extern float Script_slider;   /* < 0 = not set */
extern uint32_t Script_freeze; /* 0 = not set */
extern int64_t Script_random;  /* "random N": Math.random's seed; < 0 = not set */
/* "realtime 1": the console runs the game on its real clock, as when a person plays (frames are
   dropped when it is slow, the game sees the real time step); the script's frame numbers count the
   game's frames. Default: one game frame per screen frame on a fixed clock (the PC runner's frames). */
extern bool Script_realtime;
/* "record 1": the console records this run as a person's play (platform/3ds/plays.h), to test the recording itself */
extern bool Script_record;
/* "gpu_prof 1": the 3DS GPU player measures its CPU time by eye and kind of work (runtime.log line
   "gpu play CPU"). Off by default: the measuring itself costs about 1 ms a frame (KingdomGen, Azahar) */
extern bool Script_gpuProf;
#ifdef PORT_FRAME_TRACE
/* "frame_trace FIRST LAST BUILD INPUT" selects an inclusive zero-based frame range.
   BUILD and INPUT are nonzero experiment identifiers assigned by the runner. */
extern uint32_t Script_traceFirst, Script_traceLast, Script_traceBuild, Script_traceInput, Script_recovery, Script_peak;
#endif

extern int64_t Script_date;    /* "date N": As3_dateStart; < 0 = not set */
/* the game's state as a number (flash_port.h Flash_stateHash), compared at `check` lines; NULL: not compared */
extern uint32_t (*Script_stateFn)(void);
extern uint32_t Script_checks, Script_differs; /* `check` lines compared; those that differed */
extern uint32_t Script_differsAt;              /* the frame of the first that differed */

/* returns the number of events, or -1 when the file cannot be opened */
int Script_load(const char *path);
/* applies every event with event.frame <= frame that was not applied yet */
void Script_apply(uint32_t frame, ScriptState *state);
/* receives the text after "do" of each `do` line when its frame comes; NULL = such lines are ignored */
extern void (*Script_doHook)(const char *command);
/* called with the frame's clock value when a clock/steps event is applied, before its `do` commands run */
extern void (*Script_clockHook)(int32_t clockMs);

#endif
