/* Four bytes at any address (little end first), one instruction on the 3DS.
 *
 * NO ACCESS OF OURS GOES OVER THE END OF A PAGE. A block can be made of pages that do not lie side by side in the real memory
 * (platform/common/joined.h). The console's processor looks both pages up; Azahar goes on in the real memory behind the first one, and
 * an inflated file changed the first bytes of other blocks (Bite Jacker, Hack Slash Crawl, Relic of War, Happy Wheels, 64 MB,
 * 2026-12-24). With such blocks turned off there, a game ended in Azahar with 12 MB free that a console plays on with. So the compiler
 * makes no unaligned access (-mno-unaligned-access: tools/port.py CONSOLE_ARCH), and the few hot places use these two.
 */
#ifndef FLASHPORTER_WORDS_H
#define FLASHPORTER_WORDS_H
#include <stdint.h>
#include <string.h>

static inline uint32_t as3_load4(const void *p)
{
	uint32_t v;
#if defined(__3DS__)
	if (((uintptr_t)p & 4095u) <= 4092u) {
		__asm__("ldr %0, %1" : "=r"(v) : "m"(*(const uint8_t(*)[4])p));
		return v;
	}
#endif
	memcpy(&v, p, 4);
	return v;
}

static inline void as3_store4(void *p, uint32_t v)
{
#if defined(__3DS__)
	if (((uintptr_t)p & 4095u) <= 4092u) {
		__asm__("str %1, %0" : "=m"(*(uint8_t(*)[4])p) : "r"(v));
		return;
	}
#endif
	memcpy(p, &v, 4);
}
#endif
