/* Files read ahead of time: the pictures a game will likely need are read on worker threads of
   their own while the game goes on. Ported from Super Mario 63 3DS's source/readahead.c (2026-12-19).
   The main thread asks with aheadWant(); aheadTake() / aheadOpen() hand back what is ready and
   fall back to a normal fopen otherwise. The 3DS starts workers; elsewhere every call passes
   straight through to fopen. */
#ifndef FLASH_READAHEAD_H
#define FLASH_READAHEAD_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

/* how soon it is needed (wanted again by streams every frame). LOAD_FRAME: this very frame will ask for it, with others:
   the worker takes the LAST one wanted, so that it comes from the end while the game's thread reads from the start */
enum { LOAD_FRAME, LOAD_NOW, LOAD_SOON, LOAD_LATER, LOAD_IDLE };

void aheadInit(void);
void aheadExit(void);
bool aheadRunning(void);
/* read it ahead; a path already wanted keeps its place, with the lower prio */
void aheadWant(const char *path, int prio);
/* Promote only an existing current-frame job until the next screen tick. */
bool aheadPromote(const char *path);
/* the same; token: whose it is, for aheadNextReady */
void aheadWantFor(const char *path, int prio, void *token);
/* the files with a token that are there: the next place after `from` (-1: the first), -1: no more. aheadLeave: that one waits there until it is opened, it is not told
   again. aheadForgetTokens: their owners are gone */
int aheadNextReady(int from, void **token);
void aheadLeave(int place);
void aheadForgetTokens(void);
/* it has been read */
bool aheadReady(const char *path);
/* Transfer a ready file directly to the image queue without waiting. */
bool aheadOffer(const char *path, const char *name);
/* ready, failed or not queued any more (false while queued or loading): Embed_readAhead waits for this */
bool aheadSettled(const char *path);
/* the first n bytes of one that is ready; it stays */
bool aheadPeek(const char *path, void *to, size_t n);
/* its bytes, if it was read ahead (waits while a worker is reading it): the caller frees them. False if
   it wasn't wanted, or couldn't be read */
bool aheadTake(const char *path, void **data, size_t *size);
/* once a frame: what has not been wanted for a while is let go */
void aheadTick(void);
int aheadState(const char *path); /* 0 not in the table, 1 waits, 2 being read, 3 there, 4 failed */
/* lets go of all that was not wanted on this frame */
void aheadForget(void);
/* fopen(path, "rb"), from memory if it was read ahead; close with aheadClose() */
FILE *aheadOpen(const char *path);
/* Optional work consumes only a ready memory stream. Never wait or reopen on disk. */
FILE *aheadOpenReady(const char *path);
void aheadClose(FILE *f);
/* how many files were taken ready and how many were not, and bytes held */
void aheadStats(int *hits, int *misses, size_t *held);

/* is this the frame for Embed_readAhead (flash.h)? Where the game's thread reads the files, only one with time to spare: the last one
   took under a third of its time. With a worker always: to ask it and to take what it has unpacked costs next to nothing. The heavy
   scenes, whose every frame is over that third, got none of their pictures ahead, and the game's thread read each one itself when
   it was shown, 5 to 9 ms a frame (littleFoot, Azahar, 2026-12-31) */
static inline bool ReadAhead_now(bool worker, double gameMs, double period)
{
	return worker || gameMs * 3 < period;
}

/* flash.c: a .argb file's bytes, unpacked on the worker's thread (work: as3_inflate_work() bytes of its own) */
enum UnpackReason { UNPACK_NONE, UNPACK_PLAIN, UNPACK_DONE, UNPACK_INVALID, UNPACK_LIMIT, UNPACK_NO_ROOM, UNPACK_DECODE };
typedef struct { enum UnpackReason reason; size_t wanted; } EmbedUnpack;
uint8_t *Embed_unpackWith(uint8_t *file, size_t *size, void *work, void *(*take)(size_t), EmbedUnpack *info);
uint8_t *Embed_unpackFile(uint8_t *file, size_t *size, void *work);

/* the PC has no reader: a test puts one here */
typedef struct AheadInstead {
	void (*want)(const char *path, int prio, void *token);
	int (*state)(const char *path);
	int (*nextReady)(int from, void **token);
	void (*leave)(int place);
	bool (*offer)(const char *path, const char *name);
	bool (*peek)(const char *path, void *to, size_t n);
} AheadInstead;
extern const AheadInstead *aheadInstead;

#endif
