#ifndef PORT_CLOCK3DS_H
#define PORT_CLOCK3DS_H
#include <3ds.h>

/* MILLISECONDS THAT NEVER GO BACK, for every time between two moments. osGetTime is the console's date and time: the system sets it
   right now and then, also backwards. On a real New 3DS it went back by 57 ms in a frame of Big Pixel Racing: the log said a frame of
   18446744073709551559 ms, and the loop, which takes any large step as 100 ms, let the game jump ahead (2026-12-31;
   tools/tests/test_console_clock.py) */
static inline u64 clock_ms(void)
{
	return (u64)((double)svcGetSystemTick() * (1000.0 / SYSCLOCK_ARM11));
}

#endif
