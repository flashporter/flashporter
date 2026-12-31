/* WHITE STAYS WHITE. citro2d's vertex program multiplies the colour of a corner (four bytes, 0..255) by 1/255. The PICA200's
   numbers have 16 bits of fraction, and 1/255 cut to them is a little too small: 255 times it is 0.99999. The chip then cuts
   the colour of a corner to 8 bits, so 255 became 254 and every other level lost one too. A picture drawn without a tint came
   out a level too dark, with an alpha of 254: what lies below it shone through, and a canvas drawn into itself again and again
   lost a level each time. An emulator that rounds does not show it.
   The next number above has every level right, cut or rounded (tools/tests/c2d_colour).
   Found by CitroGX (EstebanPdN, 2026), which adds a quarter of a level to its colours for this. */
#ifndef FLASHPORTER_COLOUR_LEVEL_H
#define FLASHPORTER_COLOUR_LEVEL_H
#include <stdbool.h>
#include <stdint.h>

#define COLOUR_LEVEL_CUT 0x370101u  /* 1/255 as the assembler writes it: 7 bits of exponent (63 is 1), 16 of fraction */
#define COLOUR_LEVEL_FULL 0x370102u /* the next one */

/* a constant of a vertex program in libctru's order (float24Uniform_s.data): w is the upper 24 bits of the first word.
   false: this is not the constant */
static inline bool ColourLevel_raise(uint32_t data[3])
{
	if (data[0] >> 8 != COLOUR_LEVEL_CUT) {
		return false;
	}
	data[0] = (data[0] & 0xFFu) | COLOUR_LEVEL_FULL << 8;
	return true;
}
#endif
