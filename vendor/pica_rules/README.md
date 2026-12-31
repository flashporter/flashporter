# pica_shader_paths.py

Author: EstebanPdN (CitroGX)
Upstream: https://github.com/EstebanPdN/CitroGX, `tools/pica_shader_paths.py`
Revision: ba93822
Licence: MIT, [LICENSE](LICENSE)

Unchanged. It walks every way through a PICA200 vertex program (a DVLB file) and finds what stops a console though an emulator
runs it: two `mova` one after the other, an output written twice or not at all on some way, two blocks that end at the same
instruction, blocks nested too deep.

`tools/tests/test_stage3d3ds.py` puts every program through it that `platform/3ds/stage3d_pica.inc` makes of the cases' AGAL. It is
not part of a game.
