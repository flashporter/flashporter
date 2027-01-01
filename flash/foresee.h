/* WHAT A GAME WILL ASK FOR NEXT, learned from a play. A film's timeline tells its next pictures, and they are read before their frame comes
 * (Embed_soon). A game's code tells nothing: the pictures and fonts of a new scene were read when it began, by the game's thread, 0.15 to 0.4 s
 * in one frame (Fear Less!, Super Mario 63, Anodyne; Azahar, 2027-01-01). But a game asks for the same files in the same order in each play.
 *
 * tools/port.py check plays the game's recordings on the PC and writes that order to assets/foresee.txt: a scene is a run of files that were first
 * asked for shortly after each other. When the first file of a scene is asked for, the files of the scene after it are told to the reader in the
 * background. A wrong guess costs a read that nobody waits for: no file is shown, or waited for, because it is here.
 *
 *   assets/one.png        a picture (the name that Embed_bitmapData takes)
 *   @system 64            a font and its size
 *                         an empty line: the next scene
 *   --                    another play: its first scene does not follow the last one above
 */
#ifndef FLASH_FORESEE_H
#define FLASH_FORESEE_H
#include <stdbool.h>
#include <stddef.h>

typedef void (*ForeseeTell)(const char *line);

/* takes the text (copied); tell: is given each line of a scene that will come. False: nothing in it, or no memory */
bool Foresee_learn(const char *text, size_t length, ForeseeTell tell);
void Foresee_forget(void);
/* the program begins: the first scene comes */
void Foresee_begin(void);
/* the program asks for this now */
void Foresee_asked(const char *line);

/* the engine's side: foresee.txt of the game, if it has one (path); the pictures go to Embed_soon, the fonts to TextField_fontAhead */
void Foresee_open(const char *path);
void Foresee_picture(const char *embedName);
void Foresee_font(const char *name, int size);
/* PC: writes "frame line" for each (tools/port.py makes foresee.txt of it). NULL: no more */
void Foresee_record(const char *path);
#endif
