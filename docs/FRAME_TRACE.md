# Diagnosing a slow frame

Use the normal runtime log for complete runs. Locate a gap first. Use a separate diagnostic build and replay the same input with a narrow window around that frame. This capture changes memory layout and timing. It cannot serve as release evidence.

## Record a window

Add `-DPORT_FRAME_TRACE` to `PORT_CFLAGS` for the diagnostic build only. Use a fresh output folder and the usual game build procedure. Include one line in the input script, before its events.

```text
frame_trace 7534 7539 256538154 155860325
```

The four decimal unsigned integers specify the first and last Flash frame (zero-based, inclusive), a nonzero build label and a nonzero input label. The labels are caller supplied. Keep a manifest of the exact executable, script without this directive, game, assets, settings and saves. Change the input label if any playback condition changes. Retain the full hashes, since equal integer labels alone cannot establish identity. Use the same labels in both producer files. A diagnostic executable without the directive does not start recording. Ordinary builds compile out the hooks.

To record recovery over a longer interval, replace the line with `heap_trace 1 14699 16204457 8605039` and substitute the actual bounds and labels. Choose one directive. The producer checks the sequence of every Flash frame and keeps only the first and last frame as anchors, plus the selected recovery, retry, reclamation, synchronous collection, fallback, pressure and compaction operations. Main mask 2 denotes this sparse history. Mask 4 signals a coverage error. Worker mask 0 contains no coverage assertion. Check losses even for a sparse run. Do not use a sparse history to compare frame costs or infer the absence of file reads.

For a spike that moves between runs, use `peak_trace 7400 7950 16204457 8605039` with the actual bounds and labels. The two halves of the existing main ring alternate between the current game call and the longest completed one. No record copy is required. Main mask 8 retains only the first longest `Flash_frame` in the requested interval. Every frame in the interval must run. A missing frame fails coverage. A winner exceeding 512 records fails strict decoding, even if a shorter frame would have fit. Narrowing the interval cannot repair a single oversized winner.

Peak mode includes CPU copy and draw sites in GCC builds, filter sites and the actual main-thread handoff wait. The line numbers refer to the matching source version. The worker ring is intentionally empty. No overlap estimate is possible. Use the ordinary log to find long submission intervals, including slow safe points or GPU work outside the game call. Use a full window with worker tracing to study one of those intervals. The peak can move with diagnostic overhead. A peak file is ineligible for paired frame comparisons.

Run well past the last selected frame. The PC runner exports `frame_trace.bin` into its output directory. The console writes the main file and `frame_worker.bin` in the game data directory on normal exit or after the terminal test freeze, before the log signals completion. The Azahar farm collects both. Abrupt termination may leave no capture. Avoid mixing files from different runs.

```powershell
python -B tools/runtime_log.py trace run/frame_trace.bin --worker run/frame_worker.bin --strict
python -B tools/runtime_log.py trace run/frame_trace.bin --worker run/frame_worker.bin --assets path/to/game/assets --strict --json
python -B tools/runtime_log.py trace after/frame_trace.bin --against before/frame_trace.bin --strict
python -B tools/runtime_log.py trace old.log --legacy
```

Check both worker joins separately before comparing main files. The comparison pairs only the `Flash_frame` call, excluding safe point, submission and worker time. To investigate an entire display pass, inspect `passes` and the matching `spans`. The legacy importer recovers known fields only. Legacy records have no coverage proof and always fail strict mode.

## Interpret the evidence

* One main ring holds 1,024 records. The single 3DS reader has 512 more. Each operation takes two 48-byte records, so the arrays occupy 48 KiB and 24 KiB. Each producer overwrites its oldest record and counts losses. No file writes, formatting or dynamic allocation occur in the ring writer. Each file has an 80-byte little-endian FPTR v1 header, records and an Adler-32 trailer. See [the producer](../platform/common/frame_capture.h) and [decoder](../tools/frame_trace.py).
* Reject incomplete sequences, losses, malformed nesting, gaps in selected Flash frames or mismatched sessions. Narrow the window on overflow. A job queued before the start may have no worker record. A missing completion cannot be charged to a wait. Session tags can collide.
* Times are wall microseconds. A parent includes its children. Sum exclusive costs within the same producer only. The pass shows time from the first recorded start to the last recorded end. It separately reports gaps between operations. Time through submission starts at the safe point and ends at the return from submitting. A repeated display can lack the safe point. Use the runtime log for intervals between submissions. Neither clock establishes when the physical display changed.
* The main handoff measures an actual wait. A worker job may precede it or overlap other useful work. File identity uses order plus one and slot plus one. The path tag is only a correlation hint. Check for collisions. A ready handoff can still contain compressed bytes. Check `unpack_reason`, `wanted_bytes` and the returned size before assuming the work was completed. Older files omit these fields. An open measures only opening the stream. A packed lookup may read, inflate, create raw pixels or fall through to another representation. Unknown outcomes are intentional.
* With `--assets`, use the exact asset tree for the executable. The decoder only names a unique tag match in that tree. It relates delivery and open records through their enclosing lookup. A last hint may predate the trace. It cannot establish that a queue entry survived. A handoff whose worker finished outside the permitted wait interval fails strict joining. Preserve same-thread timing, leave overlap unknown and rerun.
* When an imminent request ages out, `expired_pending` (16) means it was still waiting in the image queue. `expired_ready` (17) means the queue released its ready buffer. The original `expired` (7) does not distinguish the two. Neither label gives the worker state. `stale_prediction` is an unrefreshed guess removed at capacity. `superseded` means an imminent request took the last predicted slot. `budget` means a ready prediction was released for space. `unavailable` means the initial readiness check missed and a subsequent check found a settled slot or no slot. `peek_failed` and `cache_miss` mean a failed header probe or an unsuccessful attempt to retain the result. None of these image decisions proves why the file worker failed. Preserve the generic `dropped` label on old files.
* `renewed_pending` (14) and `renewed_ready` (15) record a fresh imminent request for an existing queue entry. The hint frame is the latest confirmation. Pending means the image queue still needs data. Ready means it held a buffer at confirmation. Neither state proves a later handoff, continuing ownership by a particular clip or uninterrupted worker residency. A later expiration replaces the last hint. Older traces retain their original codes.
* In GCC builds a full window records filter calls at the line of their profiling macro in the matching source revision. Nesting includes collections during a filter. For a separate, higher overhead run, `-DPROF_EVERY=1` adds drawing categories to each slow line on the console.
* `canvas_read` is a GPU canvas read back into its bitmap. `colour_bounds` is `getColorBoundsRect`, reading back included when it is nested in it.
* An `upload` nested in another `upload` is one page of a picture in pages: its generation is the page. The parent's own time is then what was not spent in a page, such as the search for the picture's inked part.
* `sync_collection` wraps the shared immediate collector. Its detail marks an incremental cycle being finished. The returned count is KiB freed. A cancelled call completed no collection. Older `forced_collection` covered only two big-block paths. A successful `reclaim` means the hook reported progress. Look for the actual retry and its result. A `heap_retry` with detail 1 tries the waiting heap block after an immediate release within packing. It is included in the reclaim time. It does not measure a separate pass.
* `-DPORT_VISIBLE_AHEAD` is a separate queue-order experiment, disabled by default. A renewal with the high bit set in detail promotes an already queued visible tile for this display pass. Compare identical sources and assets with and without that flag. Record the whole-run tail and any additional waits.
* The allocation hooks cover selected requests. No complete live allocator map, hardware GPU timer or audible playback timestamp is inferred. Keep existing logs and probes until each replacement has been checked.

## Compare a transition across builds

1. Record the executable and asset hashes, region, input script, clock, memory mode, capture mode, profile frequency and any screenshots. Use the same build and capture settings to reproduce path changes first. Keep independent edits visible in the report.
2. Use the complete submission log to locate stalls and the peak trace to find the longest game call. A peak trace omits the worker and GPU player. A normal window can contain several passes. Match the frame, pass, site, dimensions and number of operations before comparing costs. Keep unavailable dimensions unknown. A single 145 ms matrix invocation and six calls totalling 59 µs are different workloads.
3. For a tagged read, count all `image_reads` in the JSON report. The console shows a subset. Group by last hint, last hint frame, delivery and opens. A hint can precede the capture. The difference between expiry and demand is neither queue age nor worker time. An open inside a lookup is a child operation. Do not add it to inclusive lookup time. Keep the legacy file counter separate.
4. Compare both full logs and the following scene. A smaller maximum can accompany more severe stalls. Check the expected interval count for each script. Use 14700 for Waterlollies and 11340 for Prowlies in the recorded runs. A missing tail, excluded interval or failed check must remain visible. A strict trace pass by itself says nothing about smoothness.

```powershell
python -B tools/runtime_log.py summary after/runtime.log --check-gaps 14700 100
python -B tools/runtime_log.py compare before/runtime.log after/runtime.log --check-peaks
```

See [the decision and measurements](MIMARI_HEDEFLER.md#54-separate-the-longest-game-call-draw-and-submission-gap) for the limits of the replay comparisons.

## Validate a memory history

`python -B tools/memory_replay.py history.json` checks a supplied history for one domain and bank starting empty. Use integer bytes and microseconds. Example with a release blocked by a reader:

```json
{
  "header": {"domain":"linear","bank":0,"capacity":4096,"base":0,"initial":"empty","count":6,"lost":0},
  "events": [
    {"seq":1,"us":1,"op":"take","id":1,"owner":"texture","requested":4096,"charged":4096,"alignment":128,"offset":0},
    {"seq":2,"us":2,"op":"pin","id":1,"reader":"gpu"},
    {"seq":3,"us":3,"op":"release","id":1},
    {"seq":4,"us":4,"op":"take","id":2,"owner":"sound","requested":3072,"charged":3072,"alignment":128,"offset":null},
    {"seq":5,"us":8,"op":"complete","id":1,"reader":"gpu"},
    {"seq":6,"us":9,"op":"take","id":2,"owner":"sound","requested":3072,"charged":3072,"alignment":128,"offset":0}
  ]
}
```

A failed attempt has an explicit null offset. Retry with the same identity. Use a new ID after release. A reserved take uses `"reserved":true` and becomes live via `commit` without another charge. A `check` row supplies free bytes, alignment and largest usable span. The final largest span is unaligned. A fit restored on release describes the observed layout only. It does not prove the caller waited. A failed request with a usable span remains unexplained. No first-fit or alternative allocation policy is assumed. Do not convert a warning or partial FPTR file into a fabricated full history.

Run the focused tests with a C11 compiler and pthreads on the path. A skip means the threaded queue was not exercised.

```powershell
python -B -m unittest tools.tests.test_frame_trace tools.tests.test_trace_export tools.tests.test_probe_history tools.tests.test_readahead tools.tests.test_memory_replay
python -B tools/as2c/tests/run_tests.py --check frame_trace --check embed_soon --check soon_ --check mem_largest --check pack_fit --check pack_no_fit
```
