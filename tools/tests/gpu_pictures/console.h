#ifndef CONSOLE_H
#define CONSOLE_H
void Console_open(void);   /* before gfx, citro3d and citro2d */
void Console_finish(void); /* every job of the GPU that waits is done */
const char *chip_wrong(void);
#endif
