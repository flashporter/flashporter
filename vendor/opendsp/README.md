# OpenDSP

Author: Cellenseres
Upstream: https://github.com/Cellenseres/OpenDSP
Revision: 7302b7a75719ccf7ef915547a0d2a41a9becc17b (after v1.3.1)
Licence: BSD 2-Clause, [LICENSE](LICENSE). Its MP3 tables come from minimp3 (CC0).

A program for the 3DS's sound processor, written from scratch. It takes the place of Nintendo's, which every player had to
dump from a console (`sdmc:/3ds/dspfirm.cdc`). The dumped one is still used first (`platform/flash/main_3ds.c`, `sound_start`).

`opendsp.cdc.deflate` is the upstream file `firmware/opendsp.cdc`, unchanged but packed as raw deflate data:

- unpacked 222528 bytes, SHA-256 `0039935e1f4dc4962d7331f557a88c110beea3144276de1a477d4dec71c7e500`
- `tools/tests/test_opendsp.py` checks both, and what the console's dsp module looks at

It is the image without Ogg decoding. The upstream library links another one (`firmware/banked`), which also holds parts of
Opus and Tremor with licences of their own. Nothing here needs them: the translated games use libctru's ndsp alone.

A newer version, from a checkout of it:

```
python -c "import sys, zlib; c = zlib.compressobj(9, zlib.DEFLATED, -15, 9); sys.stdout.buffer.write(c.compress(open(sys.argv[1], 'rb').read()) + c.flush())" OpenDSP/firmware/opendsp.cdc > vendor/opendsp/opendsp.cdc.deflate
```

Then change the length in `platform/3ds/opendsp.h` and the SHA-256 here and in the test.
