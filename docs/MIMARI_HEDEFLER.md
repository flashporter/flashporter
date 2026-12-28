# FlashPorter architecture goals

**29 December 2026 · Engineering plan for the shared runtime**

The first priority is to keep a film or game moving through a scene change at its own Flash frame rate. Track the longest wait for a new frame, how often it happens and whether several waits occur together. Keep 8 ms as a long-term target for drawing. At 25 fps the whole frame has 40 ms and at 32 fps it has 31.25 ms. Input, scripts, audio, resource preparation and presentation share that time.

**First deliverable.** Extend the existing frame and allocation logs (P01 and P07) so a peak can be followed back to a request and its retries. Replay allocation decisions offline before testing any change in placement. The first decision may be to keep the current allocator.

**Reading guide.** For each subsystem section 4 identifies working code, an unresolved question and the smallest comparison that could settle it. Use §4.5.3 for the memory decision and section 5 for the order of experiments. Section 6 defines the playback checks.

## 1. What the measurements establish

Two complete, scripted Azahar replays per build, one per title, in simulated 64 MB mode and 100% speed with `realtime 1`. The comparison uses the same isolated engine tree and inputs before and after the changes. These are individual runs. Use them to locate expensive transitions. Repeat them before drawing conclusions about variance or hardware.

| Metric, earlier → latest | Waterlollies | Prowlies at the River |
| --- | ---: | ---: |
| Complete intervals | 14,700 | 11,340 |
| Draws in the timing windows | 14,699 | 11,339 |
| Gaps ≥100 ms | 69 → 54 | 35 → 26 |
| Gaps ≥200 ms | 12 → 2 | 4 → 3 |
| Peak gap, ms | 375 → 281 | 253 → **263** |
| 99th percentile gap, ms | 78 → 70 | 57 → 54 |
| Most gaps ≥100 ms in any 10 s | 8 → 5 | 9 → 8 |
| Peak draw, ms | 167.74 → 135.01 | 176.52 → 129.82 |

A gap runs from one new Flash frame submission to the next. It includes pacing and waits. The 60 Hz refresh loop can repeat the previous picture. Physical scanout is outside the measurement. A slow-frame line starts at a different point. File reads can occur inside stage work and the GPU play period includes waits. Do not add overlapping times.

### 1.1 Transitions to reproduce

- **Waterlollies 7683.** A diagnostic build measured 179.6 ms in filters, including two shadows. With the changes, the normal replay still spent 202 ms in game work and uploaded 1,958 KB. Inspect the next ten frames too. Frame 4811 regressed from 94 to 183 ms with only 1 ms of file time. Track texture reuse, format choice and GPU waits there.
- **Prowlies 2704 and 7537.** At 2704, reduced pages had been waiting behind speculative work. File reads fell from 25 to 8 and the gap fell from 209 to 132 ms. At 7537 the gap rose from 242 to 263 ms. GPU play fell from 108 to 87 ms, while 23 reads took 126 ms. Determine whether each file was never requested, queued late, evicted or still decoding. The aggregate cannot distinguish these cases.
- **Waterlollies 7440.** A separate screenshot replay recorded an unsuccessful large allocation, emergency packing and 662 ms of stage work. The uninterrupted run spent 5 ms on the stage at that frame. Reproduce with a fixed allocation trace before attributing the difference to the capture, the collector or fragmentation. A failed contiguous allocation can occur even when total free bytes look adequate.

**Visual status remains open.** All 265 PC top-screen samples matched the earlier PC output. In the separate 100-frame Azahar sampling pass, the mismatch against the same PC reference increased in 20 of 147 and 10 of 114 samples respectively. The largest increases were at 2800 and 8300. Preserve these cases. A correct conversion kernel alone cannot guarantee the renderer chose the same source, texture format or fallback.

See the [trial log](../audit/DENENENLER.md), [open issues](../audit/OPEN_WORK.md) and [runtime log guide](../audit/RUNTIME_LOG.md). These measurements cover two films in Azahar. Other games and physical devices still need validation. The trial log confirms the interval and gap counts, the peak gaps, frame 4811 and the 7537 file and GPU times.

The 28 December replay archive `Gecis.zip` is outside the repository. The table was checked against its four timing logs (`-once.log` for the earlier build, plain `.log` for the later build). Use `Goruntu.csv` for the separate image comparison. The [Azahar runner](../tools/azahar/azahar_farm.py) simulates a 64 MB console by limiting the two heaps to 56,328 KB combined. All four logs report `new3ds=1` and a 98,304 KB application region. This setup does not measure Old 3DS thread scheduling.

For p99, sort the positive submission intervals and take rank ceil(0.99 × count), starting at 1. Count gaps of at least 100 ms by their start time in a sliding 10 s window excluding its right endpoint. The draw counter covers one fewer sample in each log. Use its own denominator for draw rates. Keep the raw timings, capture logs, input scripts and build identifiers together for future comparisons.

### 1.2 Evidence from the Azahar archive

The 29 December review covered files dated 2–28 December 2026. Of 1,474 files, 18 belonged to the two films and the engine test folder, 19 lacked a standard header and three were identical copies within a title. The remaining 1,434 logs cover 90 title and demo folders. There were 708 Away3D logs and 726 others. Of the latter, 109 had `autotest=0` across 40 folders. This is the main comparison group below. It includes short runs and other animations. Only six files contain direct submission intervals, all from Away3D.

The archive is outside Git. IDs such as `K0346` refer to rows in the local `Azahar-Arsiv.zip` snapshot. `Kosular.csv` maps IDs to paths relative to the emulator’s `sdmc/3ds` directory and file hashes. `Kanit.csv` contains selected source lines. `Bellek.csv` lists allocation warnings and `YavasKareler.csv` holds the detailed frame rows. Keep the original units and field names. The files span different builds, inputs and memory settings. These observations select regression cases. They cannot establish current failure rates, a hardware baseline or causation.

**Correctness before timing.** Big Pixel Racing reported EOF error #2030 in K0423 and K0003. Relic of War reported decompression error #2058 in K0463 and K0437. Track these separately from stalls. Verify the input, stream position, expected size and actual bytes returned without logging payloads. If one run takes an error path, exclude that pair from speed claims and keep it as a correctness failure. No link to the prefetcher has been established.

## 2. Existing architecture and constraints

### 2.1 Ownership across the engine

| Layer | Current responsibility | Constraint for changes |
| --- | --- | --- |
| [Timeline exporter](../tools/swftimeline/export_timeline.py) | Produces shared timeline and image data | Derive hints from content. Keep game names and specific frame numbers out of decisions. |
| [SwfClip](../tools/as2c/lib/flash/display/SwfClip.as), [SwfCharacter](../tools/as2c/lib/flash/display/SwfCharacter.as) | Look ahead up to 50 frames, extending the range by at most four per played frame. A jump restarts it. Predict nested placements and reduced grids. | Playback determines the actual object, transform and visible cells. The lookahead is a prediction. |
| [AVM1 player](../as3/avm1.c) | `look_ahead` also covers 50 frames, but names all of them at the first played frame and one new frame after that. `tell_likely` hints at the next frame with a placement when a clip is stopped. | It feeds the same image queue. A change to the queue has to serve both players. |
| [File worker](../flash/readahead.c), [image cache](../flash/flash.c) | Read and decompress files, then hand off eligible buffers of up to 1 MiB unpacked through `aheadOffer` and `Embed_accept`. | On New 3DS hardware the worker has core two, below the pixel helper's priority. On Old 3DS hardware it shares the game's core. File slots, queued image names and decoded buffers have different owners and limits. Charge each live allocation once. |
| [Display list](../flash/gpu.c), [3DS renderer](../platform/3ds/gpu.c) | Record and replay draws. `Gpu3ds_prefetch` can prepare 32-row strips in two slots for eligible 256-square RGBA pages. It runs only where the linear heap is 16 MB or less, as on a 64 MB console. | Only the renderer can publish a texture, change a mapping or retire a GPU allocation. |
| [Frame loop](../platform/flash/main_3ds.c), [filters](../flash/filters.c), [tile jobs](../platform/common/tilejobs.h) | A helper on New 3DS hardware, also on core two, shares pixel calculations: large texture pages, blurs, smoothed draws and colour matrices. The caller waits for both bands. | Keep the serial fallback. Concurrent work within a frame can still block submission. |

### 2.2 Configuration and framework boundaries

[Schema validation](../tools/game_schema.py) protects existing `port.json` files. Keep unknown top-level fields as warnings. An unknown key inside `3ds.touch` is an error today. A new optional timeline index must work without a per-game switch or migration. Version the index independently. Keep input, state and lower-screen customization in the existing hooks and layer configuration. Preserve the existing Flixel defaults while moving implicit assumptions about buttons, cursors and library discovery behind explicit interfaces when touched.

### 2.3 API evidence and execution boundaries

The [registry builder](../tools/api_registry/build.py) combines definitions, the missing API inventory, generated reports and test references. Keep `implemented`, `partial`, `stub`, `unsupported` and `platform-limited` distinct in [flash_api.json](../tools/api_registry/flash_api.json), where the `api` test checks the evidence for each. The [compatibility report](../tools/api_report.py) does not read those statuses yet. It lists the missing API inventory and each game's generated report. Require a behavior test before promoting a stub. Preserve diagnostics for unsupported operations. Prediction must never run ActionScript, dispatch events, start sound, advance random state or trigger saves. Keep the AS3 runtime and collector usable without the Flash layer.

### 2.4 BitmapData state and cache validity

Keep this table aligned with `BitmapData_check` in [flash.c](../flash/flash.c) and the access macros in [flash.h](../flash/flash.h). Exercise the rules with `-DFLASH_BITMAP_CHECK` and `--check bitmap_matrix`.

| State | Invariant or required action |
| --- | --- |
| Storage | Width and height are nonnegative. At most one of `pixels`, `packed` and `viewPixels` is present. ETC1 storage excludes those three and a solid fill. A lazy bitmap can have no CPU buffer, nor can one whose pixels were given back (`away`). With the collector on, every block a bitmap names is still live. |
| Views and ownership | `viewOf` and `viewPixels` agree. `viewPacked` requires a view. Keep referenced storage live. Detach shared storage before mutation. |
| Tracking | Nonzero `pack.slot` and `viewSlot` point back to this bitmap at slot minus one. Moving a list entry also updates its owner. |
| CPU and GPU access | For `gpuAuto`, `cpuState` is 0 for stale, 1 for synchronized or 2 for newer CPU data. Use the existing read, settle, materialize and write paths. Preserve deferred colour transforms and copy-on-write. |
| Reuse and disposal | Check identity and generation at publication and use. A recorded draw may still reference a disposed bitmap. Retire its backing store only after its last consumer finishes. |

### 2.5 Compiler maintenance · Adım C

Keep evaluation order and write barriers explicit when migrating optimizations in [emit_opt.py](../tools/as2c/emit_opt.py) from C text to typed nodes. The earlier structural `push_rect` attempt lost the Level Up! case. Reproduce it and establish ordered temporaries before retrying. Replacing `bool_sites` with a structural `conv` caught one of its five places, and making `conv` keep its source broke `T_NullAsLocal`. Both were taken back. Cover nested functions, dynamic lookups, XML and Boolean conversions before retiring a text pass. Compare emitted C and behavior for each migration. Split files when dependencies shrink. Prepare these tests independently. Integrate specialization at step 11.

## 3. One request from prediction to display

**Proposed link between existing queues.** Keep the worker’s `Slot`, the image cache’s `soonList` and the renderer’s two `Prepared` slots as owners of their respective state. File names, priorities and local ages already support reuse. Add bounded records linking these entries to each consumer, its deadline and its playback epoch. First observe the current decisions. Only a verified link may later affect cancellation or promotion. A game without an exported timeline can register demand from a known dependency or a repeated draw.

- **Identity.** Key the source by asset and content generation. Key each derivative by the inputs that affect its pixels, including grid level, cell, format, scale, sampling and alpha handling. Share a source read across variants. Merge equivalent requests and promote the earliest live deadline.
- **Consumers.** Record the clip instance, playback epoch, first required frame, expected last use and confidence for each consumer. On seek, branch or restart, detach obsolete consumers. Keep shared work if another consumer still needs it. Track playback changes separately from bitmap mutation and cache eviction.
- **Publication.** Relate the existing stages from first hint or live demand to read, decode, conversion and residency. A validated hit can bypass work. The [prepared page check](../platform/3ds/gpu.c#L1600) already tests `Embed_epoch`. This cache epoch does not identify which clips still need the page after a branch. Check the destination, source generation and remaining consumers before publishing. Keep partial results private. Release cancelled reservations once and permit retry on actual demand. Keep existing GPU retirement rules.
- **Miss.** The current display list is authoritative. Promote work in flight, take over unstarted work when safe or use the existing correct synchronous path. Record the blocking reason and time. Never drop a layer, lower quality, skip script execution, delay input or insert a loading pause to make a metric look better.

**Example.** Suppose a transition needs 150 ms of divisible preparation over 50 earlier frames. That requires 3 ms per frame on average. Work backwards from first use to reserve time for conversion, upload and any required GPU synchronization, then derive the latest safe read start. Check that old and new scenes fit together. If the job cannot fit, report the deficit as time, bytes or contiguous space. Moving the same stall to an earlier frame fails the goal.

## 4. What remains to be done in eleven subsystems

**Scope of the review.** The baseline is the shared source at `7e46c7a`, the tests linked below and the recorded trials. Existing code establishes what is implemented. A test name identifies coverage to preserve or extend. Neither establishes current playback speed or parity. Section numbers identify subsystems. Section 5 orders the experiments.

**How the proposals fit together.** First connect the evidence (§4.1). The display layer owns identity and changes (§4.2), the resource queues own requests (§4.3) and the renderer owns pixels and completion (§4.6). Memory admission (§4.5) answers whether work fits. Time admission (§4.7) answers whether it can start now. Both must agree before extra predictions (§4.4) consume resources. Required playback retains its existing fallback. A game without a timeline index can still use the other changes.

**Decision rule.** Reproduce the gap with the current implementation and the named test first. If it already passes, keep the mechanism and close that item unless a different failing case is documented. For a performance claim, identify the operation that must get cheaper and count any work displaced into later frames. Past timings come from different builds. Conditional experiments can be dropped independently.

### 4.1 Link recorded stalls to the work that delayed submission

**Problem.** At Prowlies 7537, GPU time improved while the interval grew. A frame total cannot tell whether the CPU was decoding an image, waiting for a worker or reconstructing a resource evicted a frame earlier.

**Existing coverage.** [FramePace](../platform/common/framepace.h#L19) retains intervals and lets long updates through the detail quota. [runtime_log.py](../tools/runtime_log.py#L187) already reports interval peaks, consecutive stalls and missing coverage. [Parser tests](../tools/tests/test_runtime_log.py#L37) cover a run across two blocks. Preserve the existing phase, upload, worker, strip and memory counters. A slow frame can still contain several reads, collections and uploads with no way to match their causes.

**Design.** Add fixed-size event buffers to the frame loop, worker and renderer. Record monotonic time, frame, thread, request, generation, parent operation, byte count and reason. Correlate script, collection, allocation, decode, conversion, submission and completion. Use per-thread spans to separate work from waits and show which dependency delayed presentation. Record unknown causes and dropped records explicitly. Never infer a device execution time from a CPU wait alone.

**First difference to prove.** In [the existing report](../tools/runtime_log.py), link one submission to a blocked consumer, its outstanding request and the work that released it. A background read that finished without blocking must not increase attributed wait. Test two overlapping reads with only one on the path to that submission. Keep the ordinary timing run separate. Use numeric IDs, preallocated buffers and deferred export.

#### 4.1.1 What the temporary diagnostics measured

The history is partial. The [trial log](../audit/DENENENLER.md) preserves findings from removed probes. Local patch scripts and saved diagnostic runs from the two films also preserve the labels below. They are outside Git. There is no complete revision history for edits removed before commit. Treat these as recovered examples. Do not count duplicated logs as independent measurements or use a diagnostic peak as a release timing.

Use the first column as stable references for migration tests. The old labels are evidence of what we could observe. The last two columns specify the proposed replacement and its test. A frame number or asset name may select a diagnostic capture. Neither may change gameplay or the optimization policy.

| ID and historical evidence | Permanent measurement | Regression case and expected answer |
| --- | --- | --- |
| P01 · `GAMECOST`, `times`, `FP_PROBE` | Separate submission interval, safe point, script, stage, file, filter, collection, GPU submission and waits. Keep parent IDs for nested calls. | Replay a 12 ms stage with a 5 ms read inside it. Report 12 ms inclusive and 7 ms outside the read. Keep the largest stall even after the text log quota fills. |
| P02 · `req`, `now`, `ready`, `embeded`, `focus` | Trace prediction, priority, queue position, bytes, acceptance, first use and removal reason. Distinguish the worker slot, image cache and resident texture. | Refresh on pass 45, expire an unrefreshed slot on 46, evict a ready image and request it again. Identify which layer lost it and when. |
| P03 · `FILECOST`, `texcost` read field | Identify the asset, dimensions, source, bytes and thread. Split synchronous file access, worker read, unpack, bitmap restore and handoff wait. | Serve the same image from disk, a worker buffer and a packed copy. Only actual disk reads count as I/O. Count a restore nested in upload once. |
| P04 · `TEXCOST`, `texcost`, `costnow`, `box` | Per upload record bitmap serial and revision, palette, format, storage flags, dirty bounds, page, bytes, full or patch path, CPU conversion and submission time. | Two uploads in one draw must remain separate. In the Waterlollies 7171 probe, 1,536 KiB took 22.299 ms and 120 KiB took 16.303 ms. Rank by cost as well as bytes. |
| P05 · `HALFCOST`, `halftrace`, `hcost`, `FOLD` | Capture source transform, intermediate target scale, final screen scale, grid candidates, occupied cells, chosen level and rejection reason. | Reproduce Prowlies 8428 with a 1× intermediate surface and 0.5× final display. Explain the choice on that frame and the next. Count converted pages as at Waterlollies 2367. |
| P06 · `ftype`, `flag`, `focus` | Name each draw, mask, blur and shadow, its bounds, blur radii, quality, inner, knockout and hide flags, smoothing, blend, backend, cache result and fallback. | Distinguish the two shadows at Waterlollies 7683. Show per-pass cost, skipped work and worker join time. Count a cache hit separately from a missing effect. |
| P07 · `times`, large surface root-path probe | Correlate allocation size and alignment, free bytes and largest aligned span by bank, pins, compaction, packing, eviction, GC phase, retry and outcome. Reuse [root paths](../as3/as3gc.c) only in a separate stopped diagnostic. | Reproduce sufficient total space with no fitting span. Distinguish fragmentation, exhaustion and in-flight use. At 7440 separate capture and ordinary runs. A path from globals omits stack roots and cannot prove a leak. |
| P08 · `media load`, `media play` | In [media.c](../platform/3ds/media.c) separate asset loading, playback request, lock wait and return. Associate the sound ID and triggering frame without recording audio. | Start a cold sound, replay it warm and reuse its slot. Attribute the wait to the right generation. A returned call does not establish when sound reached the speaker. |

#### 4.1.2 Capture without editing the engine

Keep `runtime.log`, its existing summary and comparison commands, [frame pacing](../platform/common/framepace.h), sampled drawing timers, `gpu_dump` and the existing GC and allocation diagnostics. Add one shared interface for PC and 3DS producers. Expose its choices through the test script and runner in a profiling-capable build. Switching frame ranges, thresholds, asset IDs or categories within that build must require no source edits or recompilation. Record the effective configuration and any unavailable hooks.

| Proposed mode | Capture policy |
| --- | --- |
| Release | Keep the ordinary timing baseline and existing warnings. Disable new detailed events before computing arguments. No additional buffer allocation, per-call clock reads or file writes for disabled probes. |
| Profiling | Collect lightweight counters and bounded history. Trigger on a long interval, allocation failure, fallback or repeated reload. Retain a configurable lead-in and tail. Mark missing history if the ring wrapped. |
| Diagnostic | Replay a selected range with detailed event categories, object or request filters and exact sampling settings. Capture expensive heap snapshots or command dumps separately. |

**Event contract.** Use a versioned companion trace. Its header records build ID, input identity, backend, hardware mode, heap limits, clock frequency, sampling, capture mode and buffer capacities. Distinguish the screen pass, Flash frame, submission and draw sequence. Assign request IDs before the resource manager exists. Carry the ID and generation across thread handoffs, retries and cancellation. Record a separate operation ID and parent or dependency ID. A reused pointer is never a stable identity.

**Cost and failures.** Reserve fixed bytes per producer at startup. Use single-writer rings with sequence numbers and publish only complete records. No allocation, formatting, blocking lock, file access or forced GPU synchronization inside the event writer. A full or unavailable buffer can lose evidence, never a frame. Report missing sequences, disjoint clocks, unmatched spans and truncated tails. Read unknown length-delimited records safely. Keep the ordinary summary usable with old, absent or corrupt traces. Incomplete evidence must never pass a coverage check.

**Analysis.** Extend the existing log reader with frame, resource history and before/after views. Follow explicit dependencies across threads and distinguish wall time, CPU work, waiting and overlap. Pair baseline and candidate by the same scripted occurrence. Show the earliest observed request, actual dispatch, first use, eviction and next use. Label an inferred start as an estimate. Where the chain breaks, report the last known event and what is missing. The historical 23 reads at Prowlies 7537 do not establish 23 blocking misses.

#### 4.1.3 Step 1 delivery and retirement of temporary probes

1. **1A · Preserve evidence.** Store small anonymized fixtures with the parser tests. Map each legacy label, unit, trigger, missing field and expected answer to P01–P08. The local review found 21 distinct log labels across 24 mappings. Some labels serve several questions. Preserve the meaning of the old output, including the different `TEXCOST` and `texcost` layouts. Keep unavailable history explicitly unknown.
2. **1B · Build the recorder and reader.** Implement P01 first with a fake clock. Test nested and overlapping operations, duplicate IDs across sessions, ring wrap, failed allocation, cancellation, a dropped end event, corrupt records and old logs. Verify hot-path constraints with the recorder disabled and enabled.
3. **1C · Connect existing producers.** After P01, attach P07 to allocation and recovery. Add P02–P03 at both players, the file worker and the image cache, P04–P06 at conversion and draw sites and P08 at media boundaries. Observe current decisions without changing policy. Each later subsystem adds its own events. Step 1 must work before steps 2–12 exist.
4. **1D · Prove replacement.** For each ID require a deterministic test, an observed trace or controlled reproduction, the expected answer from the report and a measured overhead comparison. Measure peak and p99 gaps, memory, drops, upload counts and output parity per mode under section 6. Keep the normal build as the timing reference. Use [Azahar sampling](../tools/azahar/azahar_profile.py) for relative shares only. A temporary probe can be retired when the permanent path answers its question without editing source. Mark unresolved cases open.

For each new diagnostic question, extend an existing event or register a new one with an owner, unit, trigger, retention policy and a failing test. If a one-off investigation is unavoidable, record its purpose, patch reference, sample, limitations and replacement status in the trial log before removing it. Keep internal names, file paths and raw pointers out of shared fixtures.

#### 4.1.4 From peak counters to a chain of events

**What worked.** [Separate peak-frame IDs](../audit/DENENENLER.md#L116) revealed that the window ending at 2400 had its worst draw at 2367 and its worst game update at 2351. [Temporary page timers](../audit/DENENENLER.md#L126) then attributed 52.10 of 54.74 ms at 2367 to 17 pages. Preserve the separate counters and the ability to identify individual pages.

**Where it failed.** Pairing maxima from one window can invent a bottleneck that never occurred. The temporary counters were removed. The ordinary run cannot explain which request caused a given wait. Stopping Azahar to sample functions also changes elapsed time, as [the profiling notes](../docs/PORTING_GUIDE.md#L920) explain.

**What changes.** Join events using a submission, request and operation ID. Keep the normal run for timing. In a replay with peaks on different frames, require the report to keep them separate and identify nested page costs without counting them twice. A missing link must produce an explicit unknown.

**Archive check · preserving the worst frame.** Of the 109 logs in section 1.2, 89 had timing windows. In 35 the peak game update reached at least one second. In 23 of those 35 even the largest detailed `game` field was below one second. Excluding files with incomplete slow-frame lines leaves 19 of 31. Happy Wheels K0346 reported 8,551 ms in the first 600-frame window and at most 17 ms in the detailed rows. The watchdog reported six seconds without progress at frame 340. The exact peak frame cannot be inferred from that warning.

The [current detail rule](../platform/common/framepace.h#L19) already admits work periods of 100 ms or longer after 20 lines. Preserve it. Test a long update after quota exhaustion, an end-of-run truncation and a missing event. Retain the peak frame and a bounded history independently of text output. Reconcile summary and detail using frame IDs. Flag missing coverage even when the timings look good.

### 4.2 Close identity gaps in display cache keys

**Problem.** A translation can trigger repeated geometry work. Conversely, editing a shared bitmap through an alias can leave an apparently unchanged object with stale cached pixels. SM63 showed the value of reusing stable shape rows. The engine has two ways to decide when reuse is correct, and they do not share their answer.

**In the tree.** `as3_shown`, `_movedAt` and `_insideAt` already distinguish movement from content changes. [BitmapData](../flash/flash.c#L733) already assigns a serial and updates a pixel generation. The [native command cache](../flash/gpu.c#L4776) compares both. [Bitmap.sigOf](../tools/as2c/lib/flash/display/Bitmap.as#L72) mixes [the generation](../flash/gpu.c#L5399), dimensions and smoothing into a number. That contribution cannot distinguish two same-sized bitmaps at equal generations. Other invalidation paths may still prevent a stale hit.

**Proposed change.** Start with a bitmap swap beneath one cached filter. Trace the invalidation and compare with an uncached draw. If the old result survives, add an exact identity and generation check at that cache boundary. Reuse the current stamps for geometry. Split a revision only where two independent inputs demonstrably cause incorrect hits or repeated rebuilds. Measure object size and lookup cost before extending the scheme.

| Change | Recompute | Keep if still valid |
| --- | --- | --- |
| Parent moves | World transforms, affected bounds and clipping | Local geometry and source pixels |
| Pixel edit or shared mask mutation | Affected regions and every dependent result | Unrelated branches and source assets |
| Reparent, reorder or remove | Old and new ancestor bounds, composition and hit order | Independent decoded resources |

Route script setters, timeline placement, native writes and shared views through the same invalidation rules. A reused ID, counter wrap or unobservable write invalidates affected entries conservatively. Compare against full recomputation before letting a cache skip work.

#### 4.2.1 Proving when cached data is still valid

**What worked.** [Alter’s hit-box cache](../audit/DENENENLER.md#L223) reused previous measurements until the display change log indicated an affected object. Frame time fell from 122 to 60 ms in that 64 MB Azahar trial. Keep the full recomputation path when change history is incomplete.

**Where it failed.** [Choosing the filter scale again on every frame](../audit/DENENENLER.md#L256) allowed fluctuating free memory to change the interpretation of an already rendered image. At frame 2600 of The Last of the Dashkin the scene appeared at half size. Storing the scale with the image fixed that case.

**What changes.** Each cache records which inputs produced its result. A memory policy may evict that result or request another variant. It may never reinterpret the existing pixels. Extend [kept_filter](../tools/as2c/tests/c/checks_bitmap.c#L2122) and [T_HitBoxKept](../tools/as2c/tests/cases/T_HitBoxKept.as) with an equal-size bitmap swap, an alias write and a parent translation. Verify both invalidation and valid reuse.

**Archive check · identifying rebuilds.** The 9,556 picture transfers in Battle Panic K0364 count operations. The log lacks a stable link across spill, reload and reuse. Use bitmap serial, revision and playback epoch to count distinct images, repeated transfers of unchanged content and real mutations separately. A recycled address must never make two images look identical.

### 4.3 Track demand across the file worker, image cache and renderer

**Problem.** Lume once reloaded an entire room because the visible set exceeded a fixed tile count. A file queue cannot see that a decoded image is expensive to reconstruct or still referenced by a recorded draw.

**Proposed change.** Connect [worker slots](../flash/readahead.c#L272), [image requests](../flash/flash.c#L3452) and [prepared pages](../platform/3ds/gpu.c#L1527) in observation mode using section 3. Keep the existing paths for priority, cancellation and handoff. When two clips need the same file, leaving one clip should detach its demand while the other retains its place. A late result after the last cancellation must release its bytes exactly once. Test those two decisions before changing the victim order.

**Ownership constraint.** A worker produces private bytes. Only the owning thread changes live Flash objects. Reuse the existing handoff and serial fallback. Check the consumer and generation again at publication. If the decoded size is unknown, cap the work or decline speculation. Account for compressed input and decoded output during overlap and transfer each charge with its buffer.

The file worker has 96 slots, a 2 MiB ready-data policy and a 1 MiB on-disk file limit. `aheadTick` advances once per screen-loop pass. An unrefreshed slot survives age 45 and expires on pass 46 (about 0.77 s at 60 Hz). A loading slot is marked for cancellation. Renewing the request before completion clears that flag. The 50-frame lookahead spans 2 s at 25 fps.

The 192-entry image queue uses `Gpu_frameNo`. Under slot or byte pressure, expiry can remove imminent entries older than 64 frames. Otherwise the age check runs when the head is older than 3,600 frames. Neither threshold is a guaranteed lifetime. With the worker running, `soon_read(false)` examines at most six positions starting at the first unread entry. Ready entries and speculative entries skipped under memory pressure still consume positions. A call can refresh fewer than six files. Trace actual refreshes before attributing a missing file to expiry.

**In the tree.** The worker reads and unpacks outside its lock, takes a more urgent priority for a file already queued, can cancel a read and gives each buffer to the cache once. The 2 MiB limit is checked before a read and charged after it, so one unpacked file can exceed it. When all slots are occupied, `aheadWant` stops at the first slot in array order that is neither loading nor requested this pass. It does not compare the ages of all eligible slots. With no eligible slot the request is declined.

**Separate experiments.** First trace misses as unpredicted, rejected, queued, in flight, expired or evicted. Hold capacity and ordering constant while testing shared ownership. If an imminent request is still displaced, compare the current selection with the least urgent eligible consumer group using time left after decode and conversion. Change byte admission in a separate trial. Preserve the serial path and prevent circular waits.

#### 4.3.1 Deciding which request should survive

**What worked.** [Lume rooms with more than 48 tiles](../audit/DENENENLER.md#L211) reloaded even visible tiles every frame. Protecting recently drawn tiles removed that eviction cycle. [Worker handoff](../audit/DENENENLER.md#L155) and `d7a38b4` let the cache take an eligible buffer once and discard superseded work.

**Where it failed.** [Six entries per poll](../audit/DENENENLER.md#L163) still left stale entries ahead of urgent work. [Increasing one confirmed preload’s allowance to 2 MiB](../audit/DENENENLER.md#L134) passed the synthetic case but left a 130 ms file operation at Prowlies 2918. The run’s worst game update rose to 280 ms. The allowance was reverted. The exact reason for that miss remains unknown. This limit was separate from the worker’s ready-byte policy.

**What changes.** Admit and evict by live consumers, deadline and reconstruction cost. Replay the same capacity with changed ordering first. Use P02–P03 to distinguish a late request, stale eviction, slow decode and duplicate read. [soon_expiry](../tools/as2c/tests/c/checks_bitmap.c#L569) covers the image queue. Verify worker expiry separately before changing either limit.

**Archive check · cold loads and saves.** In Don’t Escape K0474 frame 606 and K0429 frame 600 the work periods were 1,798 and 1,799 ms. Both recorded 220 file reads in 1,594 ms and two save operations in 131 ms. The file time overlaps the enclosing callback. It does not isolate disk latency. Capture source ID, request time, queue wait, read, unpack and handoff separately from save I/O. Preserve save ordering. Replay these sequences at the same memory limit and check the stream errors from section 1.2 independently.

### 4.4 Find dependencies missed by current lookahead

**Problem.** Reading the next image alone may leave its mask, child clip or filtered surface unprepared. In a game the next room can change on the last input event.

**In the tree.** [SwfClip](../tools/as2c/lib/flash/display/SwfClip.as#L326) advances a bounded window. [SwfCharacter](../tools/as2c/lib/flash/display/SwfCharacter.as#L199) already follows nested uses and reduced grids. [AVM1](../as3/avm1.c#L5932) also predicts placements, including likely activity in stopped clips. [Placement records](../tools/swftimeline/export_timeline.py#L630) carry timing and transforms. Deferred filter parsing already avoids constructing every future filter.

**Conditional extension.** Compare the existing hints to actual first use by mask, child, filter margin and visible cell. Separate a missing hint from one lost after dispatch (§4.3) or started too late (§4.7). Only recurring predictable omissions justify an extra use-window index alongside `timeline.bin`. First derive one missing dependency in memory. Serialize it only if the benefit exceeds scan, storage and load costs. Validate content and version. Use current lookahead on stale or absent data. Bound cycles and stop at unknown script branches. Sound hints may request bytes only.

First compare predictions with the actual draws without changing scheduling. Measure missed dependencies, unused bytes and lead time by resource type. Reconcile the predicted transform and clip with the live display list before selecting a variant. In an interactive scene, cancel predictions for paths the player left and protect the new visible set immediately.

#### 4.4.1 Predicting the work a transition needs

**What worked.** [Indexing filter records](../audit/DENENENLER.md#L117) allowed a clip with 151 filters in 250 frames to defer parsing until use. The second window’s peak fell to 37 ms. The exporter also gained smaller image variants in `c75175d`. [An intermediate grid](../audit/DENENENLER.md#L169) reduced the peak in the 1741–1800 window from 104.89 to 65.95 ms.

**Where it failed.** Scanning four frames at a time alone moved a 77 ms spike from frame 61 to 65. Equal frame counts do not imply equal work. In the grid trial the number of draws over 8 ms rose from 317 to 329 of 2,399. The local win left a broader regression.

**What changes.** Test whether an extra dependency would have reached its consumer on time. Extend [T_SwfLookAhead](../tools/as2c/tests/cases/T_SwfLookAhead.as) and [filter_index](../tools/as2c/tests/c/checks_filter_index.c) with a branch change. Count missed dependencies, unused bytes and displaced stalls through the next scene. If all missing images already had timely hints, keep the exporter unchanged.

**Archive check · prediction eligibility.** Two similar Don’t Escape bursts do not prove the same 220 assets were loaded or that they were predictable. Compare request identities against placement and branch events in observation mode. Report how many bytes were knowable early enough and still fit before first use. Never speculate on saves or execute script-dependent reads ahead of their decision point.

### 4.5 Reproduce allocation failures and coordinate memory decisions

**Problem.** A failed allocation says little about which action would help. Enough free bytes may be split across holes, a future release may still be in flight, or the whole live set may exceed capacity. The four snapshots in §4.5.2 cannot tell us which earlier placement we could safely change.

**Existing mechanisms to preserve.** The target is to find and remove a measured conflict between decisions. Keep the following implementations as the baseline in every comparison.

| Area | What the engine already does | Limit to test |
| --- | --- | --- |
| Managed heap | [Two-ended heap](../as3/as3gc.c#L555), [poolTight](../as3/as3gc.c#L204), [joined pages](../platform/common/joined.h#L112) and small recovery allocations | Does a linear fallback leave enough space for sound, textures and the next recovery list? Preserve `heap_region`, `gc_tight`, `gc_pool_holes` and `joined`. |
| Shared pictures and filters | [Small images share pages](../platform/3ds/gpu.c#L396). [filterPool](../flash/gpu.c#L1116) reuses suitable idle surfaces. [move_surface](../platform/3ds/gpu.c#L3067) can hand a matching target to another bitmap. | A target handoff has size, format and ordering conditions. It cannot establish that an ordinary texture page can change owners. Keep [surface_reused](../tools/as2c/tests/c/checks_stereo.c#L367). |
| Linear texture memory | On an eligible failure in the 32–256 KiB range with sufficient free bytes, [tex_init_as](../platform/3ds/gpu.c#L863) can [release a fitting idle page](../platform/3ds/gpu.c#L633) and retry `C3D_TexInit`. [Retirement](../platform/3ds/gpu.c#L569) delays freeing replaced textures until the next GPU frame. | The allocator chooses the next address. Check which block is returned and whether the evicted page must immediately be rebuilt. The 2–4 MiB requests below lie outside this specific rule. Keep [tile_thrift](../tools/as2c/tests/c/checks_masks.c#L425). |
| VRAM | [Bank selection](../platform/3ds/gpu.c#L2433) protects space for large canvases. [VramShift_run](../platform/3ds/gpu.c#L5392) moves surfaces. [surfaces_promised](../platform/3ds/gpu.c#L5440) reserves large targets from the command list. [Target retirement](../platform/3ds/gpu.c#L2652) is separate. | Compare the promised surfaces with actual readers across two frames. Free spans in separate banks cannot be added together to satisfy one allocation. Keep `vram_shift`. |
| Recovery | [Idle packing](../flash/flash.c#L539), `linear_give`, `linear_compact`, `textures_sink` and [forced collection backoff](../platform/flash/main_3ds.c#L1407) already respond to pressure. | Did they actually satisfy the same pending request? Count bytes copied, displaced reads and latency through the next scene. |

**Preserve the allocator guard.** [NeverFull_hold](../platform/flash/main_3ds.c#L1028) runs for linear memory and VRAM bank A. [The failure record](../platform/common/never_full.h) describes six failures in 30 Waterlollies runs when an empty free list let the library issue occupied addresses again. Preserve the 16-byte hold and the alignment gap it relies on. Exclude them from usable capacity. Run [never_full](../tools/as2c/tests/c/checks_gc.c#L174) and check that near exhaustion a new allocation never overlaps live data. Keep the unresolved 64 MB page loss in §4.10 separate.

**Decision to make.** The [heap map](../platform/flash/main_3ds.c#L354) and largest-block probes show the layout at selected moments. We found no general replay of allocations and releases across these domains in the reviewed code. Build and validate that capability first. A new slab allocator, frame arena, scratch ring or general texture pool has no independent place in the delivery order. Reopen one only for a measured allocation pattern that the existing mechanism cannot handle.

**Bound recovery.** Preserve emergency paths for required draws. Limit retries for optional work and retry only after a relevant release or change of demand. If live bytes alone exceed the domain limit, report the deficit. If a reader is still active, wait for its release or defer the optional job. Only a verified shortage of contiguous space justifies a placement experiment.

#### 4.5.1 Fitting a surface without displacing the next one

**What worked.** [Reassembling scattered heap pages](../audit/DENENENLER.md#L42) let SM63 reach frame 6000 in a 64 MB Azahar replay that had stopped at 4117. [Restricting best-fit eviction](../audit/DENENENLER.md#L153) to fragmentation protected busy pages and excluded the wrong memory domain. Keep these as separate mechanisms. A heap improvement cannot guarantee a VRAM allocation.

**Where it failed.** At [Waterlollies 2773](../audit/DENENENLER.md#L135), 3,976 KiB was free but the largest block was 446 KiB. Broad splitting avoided allocation failures yet the draw peak reached 160.28 ms. [Reserving VRAM down to 64 KiB](../audit/DENENENLER.md#L159) cleared a warning but Prowlies 4080 reached 184.35 ms and mismatch at 10300 rose by 10.18 percentage points. The 256 KiB threshold was restored. The warning alone did not reveal the downstream cost or the cause of the image difference.

**What changes.** Match each decision to the next allocation and its actual outcome. Preserve [joined](../tools/as2c/tests/c/checks_gc.c#L602) and [vram_shift](../tools/as2c/tests/c/checks_platform.c#L583) coverage. Include confirmed GPU releases, rebuilds, fallbacks and pixels in the comparison. Keep the current reservation threshold throughout §4.5.3.

#### 4.5.2 Fragmentation in the archive and safeguards for another attempt

Count each `LINEAR MEMORY FULL` warning once. Classify it using the reported KB values. A fragmentation signal means the largest reported block is smaller than the request while the total is sufficient. If total free space is below the request, classify a shortage even when the largest block is missing. Leave any unclassified case unknown.

| Scope | Warnings | Largest block too small, total sufficient | Total insufficient | Unknown |
| --- | ---: | ---: | ---: | ---: |
| All 1,434 logs | 817 | 587 | 223 | 7 |
| 109 non-Away3D logs with `autotest=0` | 100 | 86 | 7 | 7 |

The 86 warnings came from 21 logs in 14 folders. This subset is included in the first row. The [renderer](../platform/3ds/gpu.c#L804) limits detailed messages to eight per process. A warning can recur for one resource. KB rounding and alignment also matter. These counts describe recorded linear-memory failures only. They cannot be extrapolated to the managed heap, VRAM or all allocation attempts.

| Replay fixture | Requested KB | Total free KB | Largest KB |
| --- | ---: | ---: | ---: |
| Happy Wheels K0346 | 4096 | 8535 | 2067 |
| Hack Slash Crawl K0351 | 4096 | 10455 | 2103 |
| Battle Panic K0364 | 2048 | 9139 | 1539 |
| You Only Live Once K0461 | 2048 | 11405 | 1726 |

**Keep the three failure paths separate.** These snapshots can test classification. Reproducing the original layout requires a fresh allocation trace with addresses represented by arena offsets, alignment, pins, releases and GPU completion.

1. **Managed heap.** [Joined pages](../platform/common/joined.h) remap free pages after an ordinary allocation fails. Live objects keep their addresses. [One run in 24](../audit/DENENENLER.md#L68) left no space for a 3 KB collector list. Preserve the small-block reserve of 16 requests of 8,200 bytes and [bounded recovery metadata](../audit/DENENENLER.md#L67). Test allocation of the recovery list when memory is nearly exhausted. The earlier [64 KB fallback cutoff](../audit/DENENENLER.md#L320) also stranded a 58 KB request in SM63 despite space in linear memory. Do not reintroduce that cutoff.
2. **Linear texture memory.** [Unconditional eviction of a fitting cold page](../audit/DENENENLER.md#L151) was rejected. Draw time at Prowlies 4080 peaked at 198.13 ms, the credits drifted visually and Waterlollies 7434 reached 760 ms of game work. The contribution of each cause remains unresolved. Preserve [guarded selection](../audit/DENENENLER.md#L153). The existing [linear_compact](../platform/3ds/gpu.c#L757) can discard textures at a safe frame boundary and rebuild them on demand, with a 300-render-frame cooldown. Measure the following uploads and missed draws before making it more frequent.
3. **VRAM.** Keep the 256 KiB surface guard from section 4.5.1. The rejected 64 KiB VRAM reservation experiment changed how much space render targets claimed. It was independent of the SM63 heap fallback cutoff. Test both banks with a delayed final reader and never count an occupied span as available.

#### 4.5.3 From a warning to a decision

**Step 2 · Reconstruct the existing run.** Start from a known layout or a complete snapshot. Record a monotonic sequence, domain, bank, stable allocation ID, offset, requested and actual size, alignment, owner, pins, reservations, release request, last CPU use and GPU completion. Link each retry to its original demand. Include allocations outside the texture cache, in particular audio and heap fallback. Report gaps, unknown owners and unobserved ranges. Exclude an incomplete interval from policy comparisons.

**Validate before comparing.** Replay the recorded order under the same capacity, guards and alignment. Check live ranges, reservation totals, accepted and refused requests, and largest usable spans against checkpoints. A mismatch is a replay defect or missing evidence. Do not rank alternatives on it. The archive rows test classification only. A fixed trace can compare layouts, but a different eviction may change later requests. Stop at that divergence or model the dependent work explicitly and verify it in a live run.

**Step 5A · Coordinate one decision.** Suppose a speculative strip takes the last span needed by a known allocation in the same memory domain. With identical cache limits, compare the current order against delaying that strip until a confirmed release. Give the request one reservation owner. Count pinned bytes within live bytes and unused reservations separately. Charge each buffer once across transfers. Observe the decision first, then change only admission of that job. The renderer retains control of GPU retirement. Keep this rule only if it prevents the recorded recovery without starving sound, gameplay or the next scene.

**Step 5B · Optional linear suballocator.** Proceed only if placement still causes repeatable failures at the same live demand after 5A. Simulate a capped region for one measured class of compatible texture pages. Compare release and reallocation with direct reassignment inside that region. Require matching format, extent, alignment and usage, no remaining reader, completed GPU work, fresh contents and one valid path to release the backing block. A subrange must never reach a system free routine. Return empty regions under pressure. Count the capacity stranded in partly used regions and measure the largest span still available to unrelated allocations. Reject the experiment if it merely shifts failures to sound, heap fallback or larger textures.

**Exit or stop.** Keep prediction, quality, compaction frequency and total memory fixed. Compare peak and consecutive gaps, reload bytes, storage writes, emergency attempts, small allocation failures, missing layers and pixels through the following scene. A warning count alone cannot qualify a change. If the baseline wins, keep it. Steps 6–8 consume the verified accounting and lifetime checks even when both policy trials are rejected.

### 4.6 Preserve canvas revisions while reducing full transfers

**Problem.** A small edit can trigger a full canvas transfer. A queued draw followed by a write and a read in the same frame can also expose the wrong revision. Lower transfer volume alone cannot fix the ordering error.

**In the tree.** [Changed-tile uploads](../platform/3ds/gpu.c#L2025), [pre-write snapshots](../flash/gpu.c#L177), aliases and ordered playback already cover distinct cases. [canvas_write](../flash/gpu.c#L2760) calls `canvas_now`, which may require a readback, then records a replacement covering the whole canvas. [Prepared pages](../platform/3ds/gpu.c#L1600) already check `Embed_epoch`, name, location and dimensions before adoption.

**First difference to prove.** Preserve the three `cpuState` values in §2.4. With [draw_orders](../tools/as2c/tests/c/checks_draw_orders.c#L114), isolate the [reported stale read](../audit/OPEN_WORK.md) from transfer cost. Require the old draw to see the old pixels and the script to read all preceding writes in order. Fall back to ordered software execution when exact readback cannot be guaranteed. Only then trial a smaller replacement for one known edit. Record readback and upload bytes separately.

Extend the existing changed-tile path and `canvas_write`. Merge dirty rectangles, expand to tile and sampling boundaries and compare expected partial and full costs. Unknown coverage forces a full update. Clear only regions confirmed uploaded for the matching revision. Check readback values as well as final screenshots.

**Conditional work ahead of use.** [TileJob_run](../platform/3ds/gpu.c#L1660) already splits large conversions and waits for completion. [Gpu3ds_prefetch](../platform/3ds/gpu.c#L1527) already advances strips. If the trace shows a repeated first-use join, move one eligible band earlier with a fixed byte allowance. Publish on the render thread only after completion and a matching source revision. Cancel between bands on a stale revision. Measure wasted preparation, cache flushes and remaining wait before adding another format.

Verify each variant byte for byte against the serial path, including edge tiles, clipping, transparency and reduced pages. Recheck mappings after eviction. If a conversion cannot be interrupted safely, estimate its whole cost before starting it as background work.

#### 4.6.1 Transferring the right region of the right revision

**What worked.** [Copying changed bounds and uploading changed 8×8 tiles](../audit/DENENENLER.md#L262) raised Waterlollies playback speed from 70% to 78% over its first 1,860 frames. [Clipping page dimensions](../audit/DENENENLER.md#L164) cut a transition’s uploads from 4,787 to 2,811 KB. Retain both paths for known coverage.

**Where it failed.** [Larger readbacks](../audit/DENENENLER.md#L165) improved a window near 1320, yet a later scene spilled 33 pictures to storage and stalled for 321 ms. Earlier reclamation helped in repeat runs. Separately, [the original draw-order test](../audit/DENENENLER.md#L203) disabled aliasing and hid stale reads. Restoring aliases exposed five failures in 1,500 sequences. The fixes addressed those cases. Same-frame reads still have open cases.

**What changes.** Track ownership and outstanding transfers per revision. Keep aliases enabled when testing [changed tiles](../tools/as2c/tests/c/checks_masks.c#L327). Compare the script-visible pixel, the previously submitted image and the new image separately. Track temporary storage and spills through the following scene.

**Archive check · recovery cost.** K0364 reported 12 batches of pictures written to storage, totalling 9,556 transfers. One line alone listed 7,446. Neither a unique image count nor a link to a particular slow frame is available. Record storage writes, reopens, conversions, uploads and waits under the same generation. A smaller GPU footprint must not conceal repeated reconstruction.

### 4.7 Share the time left before submission across optional work

**Problem.** Reads, uploads and collection can each appear affordable in isolation yet overrun a frame together. Uncontrolled catch-up work can move a pause into the next scene.

**In the tree.** The [frame loop](../platform/flash/main_3ds.c#L1433) already runs idle packing, checks whether the previous update took less than one third of the period before `Embed_readAhead` and requires under 4 ms elapsed at the safe point before GPU preparation. Direct `Embed_ahead` and `Embed_now` requests still reach the worker separately. Preserve urgent requests and expiry refreshes when optional work stops. [GC pacing](../as3/as3gc.c#L5628) remains independent until §4.10 clears its safety conditions.

**New decision.** Offer one remaining-time estimate to the existing queues. Start with a single optional strip after a file poll. Log whether it would still fit after the poll actually finished. Compare this prediction with the next submission before enforcing it. Keep deadlines and age as tie breakers among eligible jobs. Required input, script, audio, visible draws and emergency recovery retain their order and may overrun the estimate. Report the overrun.

> Optional time = max(0, time to submission − estimated remaining mandatory work − safety margin)

Estimate remaining mandatory work from recent high percentiles by stage and scene complexity. Start conservatively without history. Avoid counting nested work twice. Before every optional chunk recheck time, memory, queue depth and upload bytes. Stop when any limit is reached. After an overrun reduce speculation, record the cause and recompute deadlines. Never accumulate unused time as credit for a later burst. Preserve audio sync, input polling and script order.

At 30 fps the period is about 33.3 ms. If 12 ms have elapsed, 13 ms of mandatory work remain and the margin is 4 ms, at most 4.3 ms are available. A non-interruptible 5 ms conversion must wait unless required now. This example sets no fixed quotas for other games.

#### 4.7.1 Controlling the combined cost of optional work

**What worked.** [Strip preparation](../audit/DENENENLER.md#L156) allowed a partially prepared page to finish on demand. A border test went from 64 incorrect texels to zero after clamping. In a [combined trial](../audit/DENENENLER.md#L158), counts of draws over 8 ms fell from 1,454 to 1,397 and from 432 to 430. These figures describe an intermediate build.

**Where it failed.** In that same trial the draw peaks rose from 157.94 to 160.14 ms and from 134.49 to 142.30 ms. The counters reported only 19 prepared pages used per film. Multiple changes landed together, so neither the hit rate nor a single cause follows from those counts. The [current loop](../platform/flash/main_3ds.c#L1437) gates two tasks with a previous-frame estimate. It cannot reserve the remaining time for all mandatory work.

**What changes.** Trial a shared clock budget with fixed cache and reservation settings. Measure started, consumed and discarded work in bytes and microseconds. Recheck remaining slack after every chunk. Pair [frame pacing checks](../tools/as2c/tests/c/checks_platform.c#L7) with an overload and recovery test. Reject a lower mean if repeat runs show a worse peak or a new stall cluster.

**Archive check · consecutive stalls.** Away3D Sponza K0006 recorded consecutive submission intervals of 6,248 and 10,513 ms at 223 and 224. Their combined duration was 16,761 ms. Preserve both intervals and the surrounding work. A scheduler can defer optional work. An indivisible mandatory operation over budget needs separate profiling and its own fix. Test the scheduler with prediction disabled before adding new hints.

### 4.8 Avoid repeated visits to unchanged display branches

**Problem.** A single moving sprite can cause repeated traversal of stable siblings. An off-stage clip can retain images or continue receiving events. Visibility, reachability and playback state have different meanings in Flash.

**In the tree.** [DisplayObjectContainer](../tools/as2c/lib/flash/display/DisplayObjectContainer.as#L575) retains outlines of stable children, and [point queries](../tools/as2c/lib/flash/display/DisplayObjectContainer.as#L156) already prune candidates. [SwfClip](../tools/as2c/lib/flash/display/SwfClip.as#L128) caches stable runs and backs off when rebuilding them does not pay. These mechanisms can still spend time visiting children to establish that a cache is valid.

**Proposed change.** Count visits for validation separately from actual updates and drawing. If unchanged siblings dominate, use §4.2 to merge overlapping changed roots for one container. Recompute world transforms downwards and bounds upwards. Follow cross-branch masks and invalidate both old and new extents. Compare visited nodes against today’s cached implementation and results against full traversal. Only consider command reuse if validation savings survive its bookkeeping cost.

Flush pending changes before synchronous bounds, coordinate or hit queries. A spatial index can narrow hit candidates after profiling, but must preserve depth order and exact masked tests. Keep timeline events, listener lifetimes and script execution independent of culling. Fall back to a full traversal on unknown dependencies or when updating most nodes costs more than rebuilding.

#### 4.8.1 Separating scene updates from object lifetime

**What worked.** [Local outlines](../audit/DENENENLER.md#L224) agreed with recomputation across 25 changes. That entry records no Azahar speed measurement. [Hit queries](../audit/DENENENLER.md#L240) can skip branches outside the point. These are narrower than a complete incremental scene update.

**Where it failed.** [Changing the collector’s estimate](../audit/DENENENLER.md#L233) left Hack Slash Crawl growing. Advancing detached clips kept their children reachable. Before the [off-stage playback change](../audit/DENENENLER.md#L234), memory reached 403 MB at frame 787 on PC. After it, memory stayed at 28–36 MB through 1,500 frames. Suppressing all off-stage behavior could also break a script that brings a clip back.

**What changes.** Use revision tracking from step 3 to decide which branches to recompute. Keep playback, event delivery and reachability independent. Extend [T_Outline](../tools/as2c/tests/cases/T_Outline.as) and [T_UnderPoint](../tools/as2c/tests/cases/T_UnderPoint.as) with a reparented child and a shared mask. Compare node visits, event order, hit results and memory after repeated removal and re-entry.

**Archive check · script versus traversal.** Samorost 1 K0482 at 3621 and K0421 at 3783 recorded 1,675 and 1,869 ms in `enterFrame`, with zero logged file and save operations and 0 KB uploaded. Record listener and native call spans as well as nodes visited. An expensive callback does not by itself justify skipping a scene branch or an event.

### 4.9 Verify when two passes can share an intermediate result

**In the tree.** [bigBlur](../tools/as2c/lib/flash/display/DisplayObject.as#L2120) already avoids repeating a blur for each strip. [blur_bands](../flash/filters.c#L1023) splits suitable CPU work. [Filter keys](../tools/as2c/lib/flash/display/DisplayObject.as#L1714) and [temporary surfaces](../flash/gpu.c#L1116) already provide reuse. Two shadows in one frame may have different inputs. Equal buffer dimensions prove only that storage could fit.

**Proposed change.** Annotate one recorded chain in [flash/gpu.c](../flash/gpu.c) with source revisions, read and write bounds, sampling margins, destination dependencies and final readers. Replay in the same order. For two shadows test whether the alpha calculation before tinting is identical. If it is, compute just that result once and composite each shadow at its original position. If the second consumes the first, or any input is uncertain, keep both calculations. Require fewer measured passes at equal pixels and bounded storage before expanding the analysis.

**Ordering constraints.** Preserve read-after-write, write-after-read and write-after-write ordering. Destination-dependent blending, readback and uncertain aliases require barriers. Reuse storage only after the last reader finishes. On unsupported operations or analysis overflow, replay the original commands. Keep execution order and backend fixed in this experiment.

Audit the existing `_filterKey`, `_filterSrcKey` and `_filterLocKey` in [DisplayObject](../tools/as2c/lib/flash/display/DisplayObject.as). All three are built on `sigOf` (section 4.2). Capture the source subtree and mask generations, filter chain and parameters, bounds, pixel alignment, transform, scale, clip, colour and blend dependencies. Include destination state if the result depends on it. Bypass reuse for untracked mutations or live readback. Charge retained surfaces to the same memory budget as textures.

The [trial log](../audit/DENENENLER.md) records that faster approximate blurs were declined because they moved the pixels away from Flash Player 32.

For a cache miss, split only operations with known input margins, as `blur_bands` does. Give each band the neighbouring pixels required by all passes. Compare shadows, blur edges, transparent pixels and masks with serial output. A moving child or changed mask must invalidate the result before the next draw, even if the parent did not move.

#### 4.9.1 Reusing passes while preserving Flash output

**What worked.** [Reusing a blur across strips](../audit/DENENENLER.md#L263) reduced filter time in the Happy Wheels setup frame from roughly 6,000 to 1,426 ms. [Stable mask and filter results](../audit/DENENENLER.md#L213) could also survive multiple frames. The reusable unit depends on which inputs remain unchanged.

**Where it failed.** An older low-memory path silently omitted effects, invalidating its timing as a visual baseline. [Approximate blur proposals](../audit/DENENENLER.md#L242) were declined because they risked drifting from Flash Player 32. Their speedup was never measured. [Playing canvas commands early](../audit/DENENENLER.md#L248) alone slowed Hack Slash Crawl because repeated GPU waits were costly. [canvas_leaves](../flash/gpu.c#L2713) lets eligible canvases switch to the CPU after a mid-frame read.

**What changes.** Require explicit input revisions, destination dependencies and last readers for each pass. First preserve the serial calculation and share only identical intermediates. Use [blur_strips](../tools/as2c/tests/c/checks_bitmap.c#L2453) with two shadows, nested masks, forced memory pressure and readback. Compare pass counts, effect presence, pixels and temporary bytes before changing execution order.

**Archive check · Stage3D attribution.** At Sponza 224 the log reported 10,487 ms of game work and 18.41 ms of measured draw work. Separate scene preparation, native Stage3D work, command recording and GPU waits before proposing a pass change. The draw counter alone cannot account for all 3D work. Compare this demo within its own backend.

### 4.10 Explain recovery attempts before considering a GC policy change

**Problem.** A burst of temporary objects can trigger collection at the same time as image preparation. Repeating a collection that recovered little space can add a pause without satisfying a native texture allocation.

**In the tree.** The collector has young objects, minor collections, incremental marking and lazy sweeping. [Safe-point pacing](../as3/as3gc.c#L5628) already considers growth and free space. [The frame loop](../platform/flash/main_3ds.c#L1407) increases the interval between repeated forced collections and can skip an unproductive one. Keep those decisions as the control. The existing counters cannot by themselves tell which phase made a specific failed allocation succeed.

**Open now, blocked later.** During steps 1–2 link the requesting domain, each recovery phase, elapsed time, usable span before and after, and the original retry result. Distinguish release of a texture via a dead bitmap from a collection that frees only managed bytes. Keep emergency recovery available. Only after the 64 MB page loss is explained and a fix verified may a trial vary one interruptible marking allowance using §4.7. Preserve rooting, write barriers, weak references, finalizer order and AVM1 and AS3 reachability. Keep renderer details outside the collector.

#### 4.10.1 Checking what a collection can recover

**What worked.** [Scanning only bitmap reference fields](../audit/DENENENLER.md#L239) reduced Battle Panic pauses from 105–170 to 32–68 ms. [Backing off after a fruitless search](../audit/DENENENLER.md#L89) stopped repeating a full search for each small image. Keep the reference map and the existing backoff in `43e9964`.

**Where it failed.** [Collecting young objects earlier](../audit/DENENENLER.md#L97) cannot join disjoint holes because it does not move live blocks. [Barrier and sweep changes](../audit/DENENENLER.md#L243) were deferred for small gains while rare page loss on 64 MB remained unexplained. In the [7913 trial](../audit/DENENENLER.md#L158), a 50 ms longest collection pause coincided with a 341 ms game update and urgent packing of five images. The log cannot assign the entire delay to GC.

**What changes.** Keep policy changes on hold. First record failing domain, requested span, bytes recovered per phase and whether the original request then succeeded. Check [bitmap reference coverage](../tools/tests/test_bitmap_refs.py) and [gc_dry](../tools/as2c/tests/c/checks_gc.c#L1707). After resolving page loss, compare pacing alone with the same allocation trace and verify survivors and finalizer order.

**Archive check · recovery inside a frame.** SM63 K0339 at 6463 and Battle Panic K0364 at 714 both reported no room for a pool chunk. The recorded game times were 5,599 and 14,441 ms. The longest individual collection pauses were 87 and 187 ms. These maxima cannot establish total GC time. Group all attempts by the original allocation and record inclusive and exclusive time, recovered bytes and final result. Investigate this during step 2 even while collector policy is frozen.

### 4.11 Prove a specific optimization before replacing its text pass

**Problem.** In the recorded SM63 profile, script time was spread over many functions. The largest accounted for about 6% of the work. Repeated dynamic lookup, indexing and conversion across the generated program are candidates to measure.

**In the tree.** [E](../tools/as2c/emit_base.py#L9) already carries C text, AS3 and C types and expression kind. [The emitter](../tools/as2c/emit_expressions.py#L29) already generates direct accesses where types allow and caches dynamic sites. [stable_target](../tools/as2c/emit.py#L634) protects evaluation order for assignments. [Numeric list loops](../tools/as2c/emit_opt.py#L351) already have a guarded fast path. Typed vector reads still use shared list storage.

**Proposed change.** Choose one existing text pass, such as [bool_sites](../tools/as2c/emit_opt.py#L143). Record matched sites and reasons for rejection in the current pass and in a parallel analysis carrying nullability, evaluation order, conversions, effects and reference obligations. Emit unchanged C during the comparison. Explain every mismatch before replacing that pass. An equivalent migration is a maintenance result. A speed claim additionally requires a measured hot operation that still uses the generic path and a separate benchmark.

For `enemies[i].x += speed`, evaluate the receiver and index once, as `stable_target` does now. Direct access requires a proven layout and field semantics. Preserve bounds, null errors, numeric coercion, getters, setters and overrides. Use the generic operation when evidence is insufficient, including mixed arrays, dynamic properties and AVM1 prototype changes. Test AVM1 separately before applying any equivalent specialization there. Compare generated code size and memory as well as script time.

#### 4.11.1 Specializing only where behavior is proven

**What worked.** In `518acb1`, [hoist_num_lists](../tools/as2c/emit_opt.py#L351) cached repeated list lookups in numeric loops. It restricts the transformation to suitable loops and guards against aliasing and growth. [T_NumLoopHoist](../tools/as2c/tests/cases/T_NumLoopHoist.as) is a regression example. No general speedup for typed IR follows from this pass.

**Where it failed.** The [structural replacements in step C](../audit/DENENENLER.md#L284) lost the Level Up! match and covered only one of five Boolean sites. Preserving source information then broke [T_NullAsLocal](../tools/as2c/tests/cases/T_NullAsLocal.as). [Introducing a temporary for string or untyped operands](../audit/DENENENLER.md#L287) also broke concatenations and several tests. A syntactic match alone did not establish equivalent evaluation and conversion behavior. The exact cause of each failure needs its own reproducer.

**What changes.** Run typed analysis beside the old pass and compare matched sites before changing emitted code. For each site prove evaluation order, conversions, aliasing and barrier requirements. Retain the old path on uncertain sites. Require all five Boolean cases, the Level Up! case, null handling and a side-effecting index evaluated once before retiring the corresponding pass.

**Archive check · deciding when to specialize.** Both Don’t Escape and Samorost 1 had long callbacks. Only the former pair showed heavy file work. Before selecting a compiler optimization, separate native calls, storage and waits from time inside generated code. Require a recurring expensive operation with the same semantics on both paths. No archived callback total proves dynamic dispatch was the bottleneck.

## 5. Implementation order and regression tests

The rows are decisions in the default investigation order. Dependencies refer to evidence and interfaces from earlier steps. Keep the baseline when a proposed change cannot demonstrate a gain. For each trial record one changed variable, a counterexample and the cost that must fall. Keep the previous path selectable until the last column and section 6 pass.

**Before retrying a previous experiment**, link its record and name the changed assumption, the one variable to change and the failure the regression test must catch. Preserve a baseline using the previous input and memory mode. If an old failure cannot be reproduced, record what is missing. Compare the affected scene and the rest of the run, including visual output. Append the decision, build IDs and evidence to the trial log, including rejected variants.

**Steps 1–2 · Reproduce stalls.** Missing details in 23 of 35 logs can hide the most expensive operation. Preserve that evidence first. Then classify failures and replay recovery under unchanged limits. The 86 fragmentation signals justify early investigation. They do not identify a safe eviction policy.

**Steps 3–8 · Control transition work.** Establish identity and ownership before changing admission. Step 5A tests one conflict. Step 5B is optional and can stop at simulation. Keep current read-ahead and strip preparation as the baseline. Address stale reads before shrinking transfers. Test time budgeting before adding any new predictions. Compare each live change on both complete films.

**Steps 9–12 · Reduce recurring costs.** Measure traversal, render passes and script time separately. Only specialize proven hot operations. Keep reference writes on the current path until barrier coverage is verified. Profile GC from the start. A collector policy trial is conditional on explaining and reproducing the rare 64 MB page loss and verifying a fix. Compare it with the same program and allocation trace.

| Step | Remaining decision | Depends on | Test and acceptance evidence |
| --- | --- | --- | --- |
| 1 | §4.1 · Link a blocked frame to its request | — | Complete 1A–1D in section 4.1.3. Track P01–P08 individually. Account for reads at 7537 and compare 4811 with 7683. Report unknowns, drops, memory cost and timing overhead. Keep incomplete coverage open. |
| 2 | §4.5 · Validate the allocation replay | 1 | Check all four snapshots in §4.5.2 and the archive totals (587 + 223 + 7 and 86 + 7 + 7). Reproduce a 3 KB recovery request under pressure. Replay a fresh trace with pins, alignment, GC retries and final outcomes. Keep the allocator unchanged. Check the baseline at every checkpoint before ranking any alternative (§4.5.3). |
| 3 | §4.2 · Identify stale hits on bitmap replacement | 1 | Move a parent, edit a shared bitmap, replace a mask, reuse an ID and force wraparound. Compare with full recomputation. A pure translation must keep valid local geometry. |
| 4 | §4.3 · Retain shared demand across cancellation | 1–3 | Build a host harness for the actual worker logic. Check ages 45 and 46, renewal during cancellation, a full table where the first eligible slot is newer than the oldest and six positions containing skipped entries. Exercise the 50-frame lookahead, promotion, duplicate consumers, stale completion, failed decode and retry. Verify one buffer owner and bounded memory after repeated cuts. |
| 5 | §4.5 · Test one admission conflict, then decide on suballocation | 2–4 | Replay fragmented banks, alternating large and small surfaces, pinned pages and a delayed GPU completion. Reproduce the allocation sequence at 7440. No live overwrite, leaked reservation or retry loop. Check the next scene for reloads, missing pixels and longer gaps. Keep guards intact. Count stranded bytes, audio failures and heap fallback. Stop at 5A if no placement problem remains. |
| 6 | §4.6 · Verify read order and shrink one canvas transfer | 3–5 | Force cancellation between strips, mutation before publication, worker off/on and a cold cache. Require identical pixels and no stale result. Recheck 2704, 4080, 4811, 7537 and 7683 with surrounding frames. Exercise draw, write, scroll and read in one frame. Verify exact pixels and fewer transferred bytes for a small edit. |
| 7 | §4.7 · Recheck slack after a file poll | 1, 4–6 | Simulate a clock jump, an expensive frame following a cheap one, overload and recovery. Verify mandatory work runs, queues remain bounded and optional work resumes without a burst. |
| 8 | §4.4 · Prove a missing dependency before indexing | 4, 7 | Replay nested loops, seeks, restart, a scripted branch and an absent index. Match the original event, input and sound sequence. Record prediction coverage without altering draws. Enable hints only after a bounded trial shows a net gain with no new stalls. |
| 9 | §4.8 · Reduce measured validation visits | 1, 3 | Move one child in a large static tree, reparent it and query a masked hit immediately. Match full traversal for bounds, hits, events and pixels. Count nodes visited and rebuilt. |
| 10 | §4.9 · Prove one intermediate is identical | 3, 5, 6, 9 | Replay nested masks, two shadows, translucent edges, target changes and forced overflow. Compare serial pixels, pass count and peak scratch. Mutating an input must invalidate the next result. |
| 11 | §4.11 · Compare one text pass with structural analysis | 1, 3 | Compare generic and specialized output for mixed arrays, overrides, nulls, exceptions, side effects and collection under stress. Check emitted C, traces, code size, script time and Flash behavior. Preserve existing reference stores. Require matching decisions at all five Boolean sites before changing emitted C. |
| 12 | §4.10 · Conditional marking trial after page-loss fix | 1, 2, 5, 7 | Measure first. Keep policy changes disabled until the rare 64 MB page loss is explained. Stress short-lived allocations, old-to-young writes, weak listeners and cancelled jobs. Compare survivors, finalizers, peak heap and longest pause. Reject deferred growth across repeated scene changes. An explanation alone is insufficient. Reproduce the loss and verify the fix first. |

**Rollback.** Reproduce each failure with the old and new paths under identical inputs. Disable the failing policy and its dependents if behavior differs, memory grows without a bound or a repeatable stall worsens. Save the smallest reproducer and the full trace. An optimization is complete only when the target cost falls without moving the delay elsewhere.

## 6. How to decide whether playback improved

### 6.1 Focused checks

Run from the engine root. Use explicit `--check` prefixes in PowerShell. Keep an empty selection an error. Extend the [transition checks](../tools/as2c/tests/c/checks_transitions.c) and the log and image tests for the new failure cases in section 5. These commands cover existing checks only. The file worker is compiled for the 3DS alone and every call to it is empty on the PC, so no check here runs its slots, limits or expiry. Step 4 needs a host build of it first.

For §4.5 also preserve the [heap and exhaustion checks](../tools/as2c/tests/c/checks_gc.c) and [page selection](../tools/as2c/tests/c/checks_masks.c#L425). The commands below run existing checks. They cannot validate the proposed trace replay, cross-queue admission or suballocator. Add a failing focused case before a runtime fix and keep it after the change.

```powershell
python tools/as2c/tests/run_tests.py --check transition_ --check soon_ --check frame_pace --check bitmap_matrix --check vram_shift
python tools/as2c/tests/run_tests.py --check never_full --check heap_region --check gc_tight --check gc_pool_holes --check joined --check tile_thrift --check surface_reused
python -m unittest tools.tests.test_runtime_log tools.tests.test_gpu_frame_start tools.tests.test_compare_pictures
```

### 6.2 Timing pass

Regenerate affected ActionScript builds and verify the PC reference first. Compare at least three paired fresh launches of each film, alternating build order with identical inputs, emulator settings, cache policy and audio. Use `realtime 1`, `--mode 64 --speed 100 --every 0` and complete playback. Record build identifiers and keep all runs, including the slowest. Check log continuity, final frame, interval count and sound drift. Report startup separately.

Use the actual log paths with the [log analyzer](../tools/runtime_log.py). The 100 ms threshold is a target and the current results still fail it.

```powershell
python tools/runtime_log.py summary Waterlollies.log --check-gaps 14700 100
python tools/runtime_log.py summary Prowlies.log --check-gaps 11340 100
```

Report section 1 metrics per run, effective Flash fps, longest consecutive stalls, blocking reads, conversion and wait times, uploaded bytes and memory peaks. Compare the same scene windows as well as whole-film totals. Investigate any worse peak or new cluster before enabling a change. Repeat ambiguous runs and retain the evidence. A gain in one film cannot cancel a regression in the other.

### 6.3 Visual pass and release criteria

Use separate capture runs with `--every 100`. Substitute the matching PC, before and after directories below. Repeat with `--frames 11340` for Prowlies. Require complete sample sets and zero increase in mismatch per sample. Inspect changed pixels even when the aggregate score is unchanged. Capture consecutive frames around the cuts, including 2800 and 8300. Compare masks, edges, colour, layer order and animation timing. Sampling alone cannot prove parity between samples.

```powershell
python tools/pictures/compare_pictures.py sequence --pc PC --before BEFORE/frames --after AFTER/frames --frames 14700 --every 100
```

1. Preserve pixels, playback order, controls and sound throughout. Resolve the existing image regressions before claiming visual parity.
2. Eliminate gaps of 200 ms or longer in both complete replays. Then eliminate gaps of 100 ms or longer and check frame pacing against each film’s own period. Continue tracking the worst draw against 8 ms.
3. Keep initial Azahar measurements limited to these two films. After visual review and approval for broader testing, follow the [porting guide](PORTING_GUIDE.md) for full tests, all-game builds, interactive cases and hardware verification. Report the actual coverage with every result.
