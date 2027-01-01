# libctru, citro3d and citro2d for tests on a computer

| Folder | Upstream | Revision | Licence |
| --- | --- | --- | --- |
| `libctru` | https://github.com/devkitPro/libctru | b6a1487 | zlib, [LICENSE](libctru/LICENSE) |
| `citro3d` | https://github.com/devkitPro/citro3d | 9f21cf7 | zlib, [LICENSE](citro3d/LICENSE) |
| `citro2d` | https://github.com/devkitPro/citro2d | 147b02a | zlib, [LICENSE](citro2d/LICENSE) |

Unchanged, and only the files that `tools/tests/test_gpu_pictures.py` compiles: of libctru the GPU's part and the headers it needs, of
citro2d `base.c`. `citro2d/source/render2d_shbin.h` is citro2d's own vertex program, assembled with picasso (d522455).

A game never uses this folder: it is built with devkitPro's libraries. Another revision there than here can draw in another way.
