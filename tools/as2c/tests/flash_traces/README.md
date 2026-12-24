# Programs recorded in Adobe AIR

`cases/NAME.as` and `cases/NAME.txt` are 116 test programs of [swf2es](https://github.com/swf2es/swf2es) (commit bebcb2eb0,
`tests/player/scripts` and `tests/player/references/NAME/trace.txt`) as they are there, with what each traced when that project
ran it in Adobe AIR's player. swf2es is under the Apache License 2.0: `docs/SWF2ES_LICENSE.txt`. Nothing in the files was changed;
`run_traces.py` gives the classes other names only in the copies it builds.

    python tools/as2c/tests/flash_traces/run_traces.py                  all, against known.json
    python tools/as2c/tests/flash_traces/run_traces.py --diff 10 bevel  where one differs from Flash

Most of them do not match yet. `known.json` holds how many lines of each do, counted on the PC with gcc. A change that lowers a count
fails; one that raises it says so, and `--write` records it.

A line counts when it stands at the same place and is the same. So one extra line early in a program makes the rest wrong, and a low
count alone does not say how much is missing: look with `--diff`.

Left out: programs whose SWF swf2es builds with its own tools (timelines, AVM1), those with one line of output, and those for
Stage3D, shaders, workers, cameras, sound samples and certificates.
