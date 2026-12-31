# A PICA200 in software

Author: EstebanPdN (CitroGX)
Upstream: https://github.com/EstebanPdN/CitroGX, `host/pica.hpp`, `pica_parts.hpp`, `pica.cpp`, `pica_vertex.cpp`, `pica_pixel.cpp`
Revision: ba93822
Licence: MIT, [LICENSE](LICENSE)

Unchanged. It takes the register writes that the 3DS's GPU takes, runs the vertex program, and writes the picture into memory with
the chip's own number sizes: 24-bit floats, colours cut to 8 bits at each corner, filter weights of 6 bits, texel counters of 16.
Its author compared it with the memory of a New 3DS. It says when a draw needs something that it does not have: the lights for each
pixel, the procedural texture, geometry programs, gas and shadow textures, cube textures.

`tools/tests/test_pica_pictures.py` draws with it. It is not part of a game.

It adds 1/512 of a level to a corner's colour before it cuts it, so a constant that is too small by less than that (citro2d's 1/255) looks
right here and is dark on a console.
