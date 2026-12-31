# A PICA200 in software

Author: EstebanPdN (CitroGX)
Upstream: https://github.com/EstebanPdN/CitroGX, `host/pica.hpp`, `pica_parts.hpp`, `pica.cpp`, `pica_vertex.cpp`, `pica_pixel.cpp`
Revision: ba93822
Licence: MIT, [LICENSE](LICENSE)

Changed in two points, marked `FlashPorter:` in the files. The alpha of the procedural texture is here, because citro2d hands the strength
of its tint to the combiners through it (after 3dbrew's register list and citro3d's `proctex.c`). Shadow maps are drawn and read (`shade`
and `light` in `pica_pixel.cpp`), after 3dbrew's register list and what Azahar does; no console was compared with that part.
It takes the register writes that the 3DS's GPU takes, runs the vertex program, and writes the picture into memory with
the chip's own number sizes: 24-bit floats, colours cut to 8 bits at each corner, filter weights of 6 bits, texel counters of 16.
Its author compared it with the memory of a New 3DS. It says when a draw needs something that it does not have: the lights for each
pixel, the procedural texture's colours, geometry programs, gas, cube textures.

`tools/tests/test_pica_pictures.py` and `test_gpu_pictures.py` draw with it. It is not part of a game.

It adds 1/512 of a level to a corner's colour before it cuts it, so a constant that is too small by less than that (citro2d's 1/255) looks
right here and is dark on a console.
