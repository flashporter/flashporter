# FlashPorter architecture goals

**30 December 2026 · Engineering plan for the shared runtime**

The first priority is to keep a film or game moving through a scene change at its own Flash frame rate. Track the longest wait for a new frame, how often it happens and whether several waits occur together. Keep 8 ms as a long-term target for drawing. At 25 fps the whole frame has 40 ms and at 32 fps it has 31.25 ms. Input, scripts, audio, resource preparation and presentation share that time.

**Architecture objective.** A scene change should have a predictable cost. Work that can be prepared early should finish before use. Work that depends on the current script must see the right state immediately. The runtime should explain a missed frame, including the owner of the blocking work and why it could not be deferred. The following six goals describe the system we want to reach. All are proposals built on the mechanisms documented below.

## Architecture goals and responsibilities

| Goal | Decision the engine must make consistently | Evidence and experiments |
| --- | --- | --- |
| A. Explain a missed frame | Which dependency held up the next submission, and what remains unknown? | §4.1, §4.5, §4.10 |
| B. Share resource lifetimes | Who still needs this version, and when can its storage be reused? | §3, §4.2–4.4, §4.6 |
| C. Schedule work against the next frame | How much optional work can run before required work is due? | §4.3–4.4, §4.7, §4.10 |
| D. Update and draw only what changed | What can be reused while preserving every script read, event and view? | §4.2, §4.6, §4.8–4.9 |
| E. Preserve Flash semantics through compilation | What can the compiler prove and which operations must stay dynamic? | §2.5, §4.11 |
| F. Preserve contiguous memory across scene changes | Which allocation fits now, what would it displace, and when can the space safely return? | §4.5, §4.6, §4.10 |

### Which goals have evidence of a benefit?

| Goal | Evidence so far | Still required |
| --- | --- | --- |
| A · Measurement | Captured the longest game call. The matrix took 145 ms at 7440. A file operation took 314 ms at 7701. | Link worker and GPU waits to the same submission. Check overhead and physical hardware. |
| B · Resource lifetime | Tests cover imminent renewal under pressure, queue order, nonblocking optional handoff and release of stale entries. | Seven of fourteen lookups at Prowlies 7537 opened files. Ownership from prediction to last GPU reader remains open. |
| C · Scheduling | The visible-tile trial saw gaps of at least 200 ms rise from three to five. It stays off by default. | Verify a shared time budget against mandatory work and the following scene. |
| D · Display and reuse | Fixed stale colour after a bitmap swap at equal size and generation. A clipped matrix test now sends 52 rows instead of 118. | Show less drawing and transfer across whole scenes with equivalent pixels. |
| E · Compiler | Inspected existing paths and risks. No compiler cause established for these stalls. | A measured bottleneck and a switchable experiment preserving observable behaviour. |
| F · Memory | A controlled case packed one sheet instead of four when the actual allocation succeeded. Refusal still follows normal recovery. | Distinguish fragmentation from shortage in actual games and reproduce a gain under matched conditions. |

Acceptance requires fewer long gaps over full playback with preserved pictures, sound and input. Both films still exceed the 100 ms threshold. See §5.3–5.4 for conditions and counts.

### A. Follow a frame across the entire engine

**From independent measurements to an explanation.** Reuse the existing counters, samples, logs and reader. Give the frame loop, file worker, renderer and recovery paths a common way to record dependencies. The frame loop identifies a submission. Each producer records what it started, what it waited for and which completion allowed it to continue. The reader reconstructs the chain offline. Keep an unavailable measurement explicit. The normal build keeps its current cost profile.

**Completion criterion.** With overlapping reads, a cancelled request, a retry and a GPU wait, the report identifies the operation that delayed submission, counts nested time once and marks every missing link. Require the same interpretation from a host fixture and a supported device trace. Preserve legacy reports. Publish overhead and lost events separately. A new counter alone cannot close this goal.

### B. Give each resource version an owner from request to release

**From local queues to shared lifetime rules.** Keep file bytes, decoded pixels and GPU allocations in their current owners. Pass a small reference carrying identity and revision between them. Track the set of consumers and their playback epochs separately. A seek can remove one consumer without changing the bitmap. A script write can create a new revision while an old draw still reads the previous one. The renderer alone confirms GPU retirement. No queue may treat cancellation as proof that all readers have finished.

**Completion criterion.** Exercise a shared image through AS3, AVM1 and an ordinary game without exported hints. Demand arriving during preparation can adopt valid work. A late completion cannot overwrite a newer revision. Every charge is transferred or released exactly once, including on failure and restart. The system must work with a synchronous backend and with the 3DS worker.

### C. Schedule optional work against the next submission

**Who decides when to start?** The queues describe the next unit, deadline, estimated duration and cancellation point. The frame loop checks time left after mandatory work. Ask F whether the required storage is available. Start only when both checks pass. If time runs out before dispatch, return any unused reservation to F. If a job is in flight, cancellation detaches demand through B and storage stays live until the last reader finishes. Protect input, audio and required recovery. Report unavoidable overruns.

**Completion criterion.** Preparation cannot build an unbounded queue or move a pause to a later frame. Verify first-use latency, the longest interval, consecutive stalls, input and audio through overload and recovery under §6. Independently check F with optional work disabled. A scheduling improvement cannot establish that fragmentation was resolved.

### D. Carry changes from the display list to the last visible pixel

**From isolated caches to coherent updates.** The display layer describes mutations and affected dependencies. The renderer determines which version each recorded command reads, which regions it writes and when results become visible. The same rules apply to a synchronous script read, a reused filter surface and a second view. A change in a shared mask can affect a different branch. A translation need not regenerate local geometry. Preserve full traversal and ordered drawing when dependencies are unknown or incremental work costs more.

**Completion criterion.** Under moves, alias writes, reparenting, readback and memory pressure, match the reference path for event order, hit results, script-visible pixels and every view. Demonstrate less work before existing scene reuse and fewer redundant transfers or calculations on measured workloads. Track the cost of validation and retained memory. Never omit an effect to meet a time target.

### E. Make compiler optimizations auditable and reversible

**From individual rewrites to explicit semantic checks.** Introduce typed operation descriptions where the emitter already knows type and evaluation order. Carry null handling, conversions, observable side effects and reference writes through analysis. Explain a rejected optimization at the site that requested it. Keep generic execution when proof is incomplete. Compare one existing transformation at a time, then retire its duplicate after equivalence is established. Avoid a permanent second compiler pipeline.

**Completion criterion.** An optimization can be enabled, disabled or replaced without changing Flash behavior. Cover getters, exceptions, side effects and collection under pressure. Check generated C and execution results. Require separate evidence for any speed claim. AVM1 retains its own semantics and requires independent tests before adopting a corresponding optimization.

### F. Preserve contiguous memory across scene changes

**Priority.** Start with A in steps 1–2. Keep the existing goal letters for reference. Even with prediction disabled, a sequence of mandatory allocations can leave enough total memory and no usable block for the next draw. A timer cannot resolve this case.

**Responsibility.** Each allocator remains responsible for its own addresses. The shared runtime records demand across the managed heap, linear memory and both VRAM banks. B identifies the last owner and reader. F decides what fits, which span must remain available and which recovery action can satisfy that demand. C decides when optional work can run. The renderer confirms GPU completion. An expired reservation never authorizes recycling a block still in use.

**Completion criterion.** At unchanged capacity and quality, reproduce a placement failure on the current path. Demonstrate a safe alternative that serves the same required work and reduces stalls or emergency recovery through repeated transitions. Verify the improvement on an independent workload without increasing reloads, memory pressure elsewhere, missing pixels or audio failures. Keep unresolved cases visible by memory domain and request size. The evidence in §4.5 establishes a recurring problem. It does not yet establish how much can be prevented.

**Four decisions to implement.** §3.1 defines how long demand remains valid, §3.2 selects a rendering path, §3.3 shares remaining time and §3.4 protects the last usable span. See §5–6 for order and rollback criteria.

### How the goals work together

Consider two clips sharing a texture. One seeks away during a read. **B** keeps the remaining demand alive. **F** reports that a speculative texture would occupy the last usable span for a required sound. **C** defers that work even if the frame has time. A script then changes the bitmap. **D** preserves the previous draw and exposes the new pixels to the next read. **E** ensures the assignment executes once. If submission is late, **A** distinguishes a storage wait from a renderer wait. Repeat without speculation to isolate the cost of mandatory work. This is a proposed synthetic integration test.

**First delivery.** Follow one request from both a prediction and a live miss through a retry to first draw with the current policies. Start with P01 and P07, then connect P02–P03. Compare the same sequence in a controlled host case and the two permitted films where applicable. Keep unobserved paths open. Use §4 for the eleven evidence areas, §5 for the order of experiments and §6 for playback and visual checks.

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

- **Identity.** Key the source by asset and content generation. Key each derivative by the inputs that affect its pixels, including grid level, cell, format, scale, sampling and alpha handling. Share a read only across variants with identical source bytes. Merge equivalent requests and promote the earliest live deadline.
- **Consumers.** Record the clip instance, playback epoch, first required frame, expected last use and confidence for each consumer. On seek, branch or restart, detach obsolete consumers. Keep shared work if another consumer still needs it. Track playback changes separately from bitmap mutation and cache eviction.
- **Publication.** Relate the existing stages from first hint or live demand to read, decode, conversion and residency. A validated hit can bypass work. The [prepared page check](../platform/3ds/gpu.c#L1616) already tests `Embed_epoch`. This cache epoch does not identify which clips still need the page after a branch. Check the destination, source generation and remaining consumers before publishing. Keep partial results private. Release cancelled reservations once and permit retry on actual demand. Keep existing GPU retirement rules.
- **Miss.** The current display list is authoritative. Promote work in flight, take over unstarted work when safe or use the existing correct synchronous path. Record the blocking reason and time. Never drop a layer, lower quality, skip script execution, delay input or insert a loading pause to make a metric look better.

**Example.** Suppose a transition needs 150 ms of divisible preparation over 50 earlier frames. That requires 3 ms per frame on average. Work backwards from first use to reserve time for conversion, upload and any required GPU synchronization, then derive the latest safe read start. Check that old and new scenes fit together. If the job cannot fit, report the deficit as time, bytes or contiguous space. Moving the same stall to an earlier frame fails the goal.

### 3.1 When must a resource be ready? · B, A

**Current decision.** [SwfClip](../tools/as2c/lib/flash/display/SwfClip.as#L339) announces upcoming placements through [SwfCharacter](../tools/as2c/lib/flash/display/SwfCharacter.as#L324). [Embed_soon](../flash/flash.c#L3633) distinguishes imminent and speculative requests. Promotion resets age. A repeated imminent request now renews a waiting or ready entry in place. A speculative hint cannot extend its lifetime. [Expiry](../flash/flash.c#L3614) can reclaim even ready imminent entries under pressure. Prowlies 9530 opened 30 files. The last hints for 18 expired at 9459. The 71 frames elapsed after eviction. The 106,901 µs spent in those 18 lookups set no guaranteed saving.

**Proposed shared record.** Start by observing the bounded table described in §3. Leave the bytes in the existing queues. Assign each field a producer and a decision it can inform.

| Producer | Fields | Decision |
| --- | --- | --- |
| Timeline or actual consumer | Playback epoch, expected first and last use, last confirmation, confidence | Select the earliest live demand. Leave unknown times unset. |
| Asset cache | Asset identity, content generation, tile, format, readers | Share identical source reads. Keep different pixel results separate. |
| File worker | Request and slot generation, remaining read and decode work, ready bytes | Take over useful work or cancel at a safe handoff. |
| Renderer | Completed rows, remaining transfer, last GPU reader | Use a valid page or finish missing work. Wait for GPU completion before release. |
| Memory owner and trace | Bank, alignment, charged bytes, measured preparation cost | Estimate when preparation should start and whether two revisions can coexist. |

**Limit of the first change.** The §4.3 checks cover a repeated imminent hint. They do not yet track its consumer across playback epochs. If there was no repeat, increasing the expiry threshold does not test renewal. If the engine discovered demand early and then forgot it, retain the use time without retaining the pixels and retry close enough to demand to cover preparation cost. Keep worker passes separate from Flash frame numbers. Preserve on-demand loading for dynamic content with unknown timing. A full table must not lose a mandatory reader.

**Acceptance.** As in the priority trial, a reorder can speed up one scene and delay another. At fixed capacity compare 7537 and 9530, two consumers, a seek and a return. Reduce opens and waits at demand without increasing wasted bytes, reloads in the next scene or severe stalls.

### 3.2 Which decision selected the expensive rendering path? · D, A, F

**Two workloads at the same frame.** The five Waterlollies submission gaps at 7440 were 42, 52, 775, 513 and 41 ms. The 513 ms run spent 144,838 µs in a single matrix call. Six calls in the 41 ms run totalled 59 µs. The decision behind this difference remains unknown. [Surface selection](../tools/as2c/lib/flash/display/DisplayObject.as#L1924) already supports tiled drawing, a conditional retry with smaller pieces and a [large colour matrix exception](../tools/as2c/lib/flash/display/DisplayObject.as#L2219).

**Decision sequence.** Track the same object and content revision from filter entry to the final draw command. Record each exit reason before changing selection.

1. Was the cached result valid? Identify changes in the source, mask, scale, clipping, filter sequence or target. Did a stillness threshold select a new CPU bake?
2. Was GPU execution eligible? Separate unsupported semantics, target type, [matrix command exhaustion](../flash/gpu.c#L1943), insufficient overlap and scratch refusal. Record requested dimensions, simultaneous surfaces and the first failed piece.
3. Vary only the first decision that failed. If space was limiting, compare existing piece sizes at identical scale. If earlier pieces already emitted commands, prevent duplicate contributions. Retain the correct fallback when the full result cannot be produced.
4. If CPU execution is required, measure identical input rectangles, pixel formats and effect parameters. Share an intermediate only after validating every input, reader and revision.

**Acceptance.** Reproduce both selections at 7440. Measure the persistently expensive filter at 7683 separately. Compare the first and final outputs with nested masks, translucent edges, a refused surface and a same-frame pixel write. Reject shifting CPU cost into GPU waits, dropping an effect or lowering scale.

### 3.3 What can start before the next submission? · C, B, F

The [3DS frame loop](../platform/flash/main_3ds.c#L1529) checks the previous update and checks time again before GPU preparation. A [read batch](../flash/flash.c#L3801) may attempt six items in one call. [Preparation](../platform/3ds/gpu.c#L1543) uses two slots and row strips. At [page consumption](../platform/3ds/gpu.c#L1657), [take_prepared](../platform/3ds/gpu.c#L1609) can finish every remaining strip. A started page may still block a draw.

**Proposed decision.** Have the frame loop read a common clock before each step. Deduct outstanding mandatory work and a margin from time remaining. Each queue reports the cost, space requirement and latest start time of its next bounded piece. Start the most urgent eligible piece that fits both limits. Measure again before the next piece. With uncertain estimates, preserve mandatory work and defer new speculation. Avoid counting parallel file work again as a main-thread wait.

**Worked example.** At 25 fps, a 40 ms period with 5 ms of game work, 8 ms of drawing, 4 ms of audio and other obligations and a 5 ms margin leaves at most 18 ms for optional work initially. If the first item takes 12 ms, at most 6 ms remain. A non-interruptible 7 ms speculative job waits. Exclude already elapsed game time from outstanding obligations. These numbers are illustrative. At 32 fps the period is 31.25 ms.

**First experiment.** Exhaust slack after the first file poll. Verify that the second item waits, mandatory demand succeeds and the queue resumes in the next suitable frame without a catch-up burst. Repeat after one texture strip. Inspect the 188.70 ms draw at 7171 with 5,184 KiB uploaded. Measure conversion, transfer and waits separately. Count bytes prepared, used and discarded. Roll back if mandatory work is delayed or a new stall appears in the next scene.

### 3.4 When should the last usable span be protected? · F, B, C

**Separate two decisions.** A [real allocation retry](../as3/as3gc.c#L2688) during [urgent packing](../flash/flash.c#L674) can avoid unnecessary compression. This leaves the earlier layout decision unexplained. Record memory history from the start. Require the evidence in §4.5.3 before the first live trial changing admission for one optional request.

1. **Describe demand.** Report the use interval, alignment, charged size including overhead and eligible banks of a surface or audio buffer. Assess the managed heap, linear memory and both VRAM banks separately. Exclude pages with outstanding GPU readers.
2. **Replay the decision.** Suppose a 1 MiB aligned span is needed soon. Would a small allocation really split the last usable span? Replay mandatory allocations alone as a control. If deferral cannot help, leave the scheduler unchanged. Distinguish shortage, alignment, fragmentation and unexplained failure.
3. **Choose the smallest intervention.** If only optional work causes the conflict, defer it until it fits. If mandatory work also creates a split, try the first-placement experiment in §4.5.4. An address the allocator cannot select is a simulation result. Avoid new fixed pools and moving live blocks.
4. **Release protection.** Clear temporary holds on cancellation, scene change or successful allocation. Timeout cannot free a buffer still being read. Record stranded space and other work delayed by wrong predictions.

**Acceptance.** Reproduce an actual failed demand at fixed capacity. Retain `@pack_fit` and `@pack_no_fit`. With delayed GPU completion, audio demand, repeated cuts and return to an earlier scene, compare urgent recovery time, largest aligned spans, reloads and final live bytes. Require an independent workload to reproduce a gain before changing general placement policy.

**Source review for §3.1–3.4.** `16b1ea9395bd81c1d8e9e5111f344abefedbaa39` with working changes, 1,590 source files and 278,975 lines. Source digest `b3bf4550de07e0082faf18ea778b1ef8ee9f599d79a0d2b516a05648c32bbeba`. All four proposals apply to the shared engine. Film names and frame numbers identify measurements and regression cases only.

## 4. Evidence and experiments for the six architecture goals

**How to refresh this review.** Use the [repository scanner](../tools/architecture_scan/README.md) and follow [AGENTS.md](../AGENTS.md). Record the commit and source digest from `summary.json`. Inspect the affected implementations, callers, build flags, tests and trial records. The original review at `fb77133` covered 1,570 source, test and build files before adding the scanner. Counts are historical. Every §4 heading identifies a specific investigation. Its number stays stable even if a goal is met or an experiment is rejected.

**How the proposals fit together.** First connect the evidence (§4.1). The display layer owns identity and changes (§4.2), the resource queues own requests (§4.3) and the renderer owns pixels and completion (§4.6). Memory admission (§4.5) answers whether work fits. Time admission (§4.7) answers whether it can start now. Both must agree before extra predictions (§4.4) consume resources. Required playback retains its existing fallback. A game without a timeline index can still use the other changes.

**Decision rule.** A passing existing test closes only the case it covers. If a proposal duplicates that behavior, remove the duplicate. Keep a wider goal open until its end-to-end criteria have evidence across the relevant producers, consumers and backends. A negative experiment can rule out one implementation while leaving several viable designs. Record what the result actually establishes.

**Before adding a target.** Record the revision, existing definition and caller, active platforms, a relevant test and the smallest failing or unmeasured case. Check alternative names, diagnostic builds, platform fallbacks, bundled code and earlier trials. Distinguish implemented behavior from conditional code, past observations and open hypotheses. A failed search alone leaves a question open. Recheck affected claims, callers and test expectations when the source changes. If the current path meets the criterion, retire the proposal and keep its regression test.

### 4.1 Link recorded stalls to the work that delayed submission

**Problem.** At Prowlies 7537, GPU time improved while the interval grew. A frame total cannot tell whether the CPU was decoding an image, waiting for a worker or reconstructing a resource evicted a frame earlier.

**Existing coverage.** [FramePace](../platform/common/framepace.h#L19) retains intervals and lets long updates through the detail quota. [runtime_log.py](../tools/runtime_log.py#L187) already reports interval peaks, consecutive stalls and missing coverage. [Parser tests](../tools/tests/test_runtime_log.py#L37) cover a run across two blocks. Preserve the existing phase, upload, worker, strip and memory counters. A slow frame can still contain several reads, collections and uploads with no way to match their causes.

**Design.** Add fixed-size event buffers to the frame loop, worker and renderer. Record monotonic time, frame, thread, request, generation, parent operation, byte count and reason. Correlate script, collection, allocation, decode, conversion, submission and completion. Use per-thread spans to separate work from waits and show which dependency delayed presentation. Record unknown causes and dropped records explicitly. Never infer a device execution time from a CPU wait alone.

**First difference to prove.** In [the existing report](../tools/runtime_log.py), link one submission to a blocked consumer, its outstanding request and the work that released it. A background read that finished without blocking must not increase attributed wait. Test two overlapping reads with only one on the path to that submission. Keep the ordinary timing run separate. Use numeric IDs, preallocated buffers and deferred export.

**Existing instruments.** [FLASH_WORK](../flash/work.h) and [speed_check.py](../tools/speed_check.py) count PC work and estimate costs. [AS3_ALLOC_STATS](../as3/allocstats.c#L73) aggregates by source site in the [host report](../platform/flash/host_main.c#L716). [GPU timers](../platform/3ds/gpu_profile.h) are [sampled](../platform/flash/main_3ds.c#L1307) over the last 60 frames of a normal window or controlled by the test script. Preserve [gpu_samples](../tools/as2c/tests/c/checks_gpu_samples.c#L12). Separate estimates, sampled timings and complete intervals.

**Logging can block.** The [64 KiB log](../platform/flash/main_3ds.c#L1153) uses [AsyncLog](../platform/3ds/asynclog.c#L158). A full buffer can [drain on the calling thread](../platform/3ds/asynclog.c#L119). Setup failure can fall back to ordinary file I/O. Keep existing logs and play recordings intact. Test the proposed trace with a slow sink and a full buffer. Require an explicit loss count and no producer-side file write. Measure drain time before attributing any stall to logging.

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

**Reader correction.** The [writer](../platform/flash/main_3ds.c#L1651) uses [FramePace_detail](../platform/common/framepace.h#L19). After 20 detail lines, work of 34–99 ms no longer qualifies but 100 ms or more still does. [frame_pace](../tools/as2c/tests/c/checks_platform.c#L11) already checks this. The [reader’s warning](../tools/runtime_log.py#L235) now distinguishes possible omissions at 34–99 ms from a confirmed difference against a complete end count. [The reader test](../tools/tests/test_runtime_log.py#L232) keeps a 100 ms entry after 20 ordinary lines and covers equal counts, missing detail and a truncated ending.

### 4.2 Close identity gaps in display cache keys

**Problem.** A translation can trigger repeated geometry work. Conversely, editing a shared bitmap through an alias can leave an apparently unchanged object with stale cached pixels. SM63 showed the value of reusing stable shape rows. The engine has two ways to decide when reuse is correct, and they do not share their answer.

**In the tree.** `as3_shown`, `_movedAt` and `_insideAt` already distinguish movement from content changes. [BitmapData](../flash/flash.c#L736) already assigns a serial and updates a pixel generation. The [native command cache](../flash/gpu.c#L4776) compares both. [Bitmap.sigOf](../tools/as2c/lib/flash/display/Bitmap.as#L74) mixes [the generation](../flash/gpu.c#L5399), dimensions and smoothing into a number. That contribution cannot distinguish two same-sized bitmaps at equal generations. The filtered parent actually reused stale pixels when its child changed source.

**Implemented correction.** `@bitmap_filter_swap` returned red instead of blue. The bitmapData setter now checks exact reference equality. On replacement, `bitmapSourceChanged` invalidates filter and mask keys on the object, its ancestor chain and direct mask owner. It detaches layers used in the current frame to preserve recorded reads. Storage from earlier frames remains reusable. There is no new object field. Reassignment of the same source still resets smoothing. Replacement cost depends on ancestor depth. Detached swaps followed by reparenting, timeline masks with multiple owners and generation wrap still need independent tests.

| Change | Recompute | Keep if still valid |
| --- | --- | --- |
| Parent moves | World transforms, affected bounds and clipping | Local geometry and source pixels |
| Pixel edit or shared mask mutation | Affected regions and every dependent result | Unrelated branches and source assets |
| Reparent, reorder or remove | Old and new ancestor bounds, composition and hit order | Independent decoded resources |

Route script setters, timeline placement, native writes and shared views through the same invalidation rules. A reused ID, counter wrap or unobservable write invalidates affected entries conservatively. Compare against full recomputation before letting a cache skip work.

#### 4.2.1 Proving when cached data is still valid

**What worked.** [Alter’s hit-box cache](../audit/DENENENLER.md#L223) reused previous measurements until the display change log indicated an affected object. Frame time fell from 122 to 60 ms in that 64 MB Azahar trial. Keep the full recomputation path when change history is incomplete.

**Where it failed.** [Choosing the filter scale again on every frame](../audit/DENENENLER.md#L256) allowed fluctuating free memory to change the interpretation of an already rendered image. At frame 2600 of The Last of the Dashkin the scene appeared at half size. Storing the scale with the image fixed that case.

**What changes.** Each cache records which inputs produced its result. A memory policy may evict that result or request another variant. It may never reinterpret the existing pixels. Keep [kept_filter](../tools/as2c/tests/c/checks_bitmap.c#L2424) and [T_HitBoxKept](../tools/as2c/tests/cases/T_HitBoxKept.as). `@bitmap_filter_swap` checks equal-size replacement, an alias write and translation. `@bitmap_mask_swap` changes a sibling mask within one frame and verifies the first output remains intact.

**Control the swap test.** [Assigning bitmapData](../tools/as2c/lib/flash/display/Bitmap.as#L29) resets smoothing even for the same image. [T_BitmapSmoothing](../tools/as2c/tests/cases/T_BitmapSmoothing.as#L16) covers that behavior. Keep smoothing false, match dimensions and generations, and vary identity and pixel content. Repeat with the original object as a control. A changed smoothing flag could hide a cache failure. For Battle Panic K0364, separate backing-store reuse from actual writes (§4.6).

### 4.3 Track demand across the file worker, image cache and renderer

**Latest observation and next experiment.** At 9530 the last hint for 18 of 30 images expired at 9459. See §5.4. The 71 frames measure time from expiry to demand, not age at eviction. `soon_expire` checks the age of imminent entries (`likely == false`), including ready buffers. Speculative entries follow a separate reclamation path. The last hint proves neither worker completion nor which limit was active. Do not simply raise the 64-frame threshold.

1. Link the first and last renewal, predicted use, last consumer, occupancy and byte pressure to the same request. Keep the worker clock separate from Flash frames.
2. At fixed capacity replay normal playback, a seek and an image shared by two clips. Record the current decision first. Vary only renewal timing for requests with a known use time and a live consumer. Never protect a cancelled branch.
3. Compare opens and waits at demand, wasted resident bytes, reloads in the next scene and the longest gaps. Reject a gain that displaces another required request or increases memory pressure.

**Problem.** Lume once reloaded an entire room because the visible set exceeded a fixed tile count. A file queue cannot see that a decoded image is expensive to reconstruct or still referenced by a recorded draw.

**Proposed change.** Connect [worker slots](../flash/readahead.c#L359), [image requests](../flash/flash.c#L3519) and [prepared pages](../platform/3ds/gpu.c#L1543) in observation mode using section 3. Keep the existing paths for priority, cancellation and handoff. When two clips need the same file, leaving one clip should detach its demand while the other retains its place. A late result after the last cancellation must release its bytes exactly once. Test those two decisions before changing the victim order.

**Ownership constraint.** A worker produces private bytes. Only the owning thread changes live Flash objects. Reuse the existing handoff and serial fallback. Check the consumer and generation again at publication. If the decoded size is unknown, cap the work or decline speculation. Account for compressed input and decoded output during overlap and transfer each charge with its buffer.

The file worker has 96 slots, a 2 MiB ready-data policy and a 1 MiB on-disk file limit. `aheadTick` advances once per screen-loop pass. An unrefreshed slot survives age 45 and expires on pass 46 (about 0.77 s at 60 Hz). A loading slot is marked for cancellation. Renewing the request before completion clears that flag. The 50-frame lookahead spans 2 s at 25 fps.

The 192-entry image queue uses `Gpu_frameNo`. At capacity, unread predictions without a refresh for more than 64 frames can now yield a slot. Repeating an unread speculative prediction refreshes its age. Only that speculative sweep preserves ready buffers by construction. Under slot or byte pressure, expiry can remove imminent entries older than 64 frames. Otherwise scan when the oldest possible imminent age exceeds 3,600 frames. A renewed head no longer hides an older entry behind it. Neither threshold is a guaranteed lifetime. With the worker running, `soon_read(false)` examines at most six positions starting at the first unread entry. Ready entries and speculative entries skipped under memory pressure still consume positions. A call can refresh fewer than six files. Trace actual refreshes before attributing a missing file to expiry.

**In the tree.** The [worker](../flash/readahead.c#L183) reads and unpacks outside its lock. Cancellation can discard the result after a read without interrupting the file call. `LOAD_IDLE` requires 320 KiB of headroom. For other requests [makeRoom](../flash/readahead.c#L162) may release ready data when the 2 MiB threshold is reached. Charging actual size after decoding allows an overshoot. A full [slot table](../flash/readahead.c#L359) separately now selects the oldest unrefreshed slot that is not being loaded. The old search stopped at the first eligible slot and could discard a newer request. Test byte pressure and slot pressure independently.

**Separate experiments.** First trace misses as unpredicted, rejected, queued, in flight, expired or evicted. Hold capacity and ordering constant while testing shared ownership. If an imminent request is still displaced, compare the current selection with the least urgent eligible consumer group using time left after decode and conversion. Change byte admission in a separate trial. Preserve the serial path and prevent circular waits.

**First change · renewal.** `@soon_renew` showed that an imminent ready entry and a pending one, both confirmed at age 63, disappeared at 65 under slot pressure. `@soon_renew_idle` showed that the renewed head also disappeared without pressure. `Embed_soon` now preserves position and storage on repeated imminent requests. Each expiry sweep keeps a bound on the oldest remaining imminent age. A speculative hint cannot protect an abandoned imminent entry. The 64 and 3,600 frame limits are unchanged.

**Timeline.** `@transition_revisit` showed that the old `SwfCharacter.look` and `soon` guards could suppress another placement until a display eviction. Coalesce repeat notices for 14 frames. Once the 50-frame lookahead no longer fits within the 64-frame allowance, a later placement can announce demand again. `@transition_horizon` covers ages 14 and 15, a speculative notice and counter wrap. No timer renews abandoned work. Reuse `_told` and `_looked` so the object layout stays unchanged. An eviction advances the stamp beyond the coalescing window even within a frame. Check the cost of revisiting branches and how often a repeat reaches the queue. This does not identify a particular clip or guarantee that the worker still has the bytes.

**Source check.** `16b1ea9395bd81c1d8e9e5111f344abefedbaa39` plus working changes, digest `d132d2cc31f31b2a263d0d0d02031daa438d89f11a2fb55d957c47edfbb25354`. Only the independent Stage3D implementation and its test changed since the matrix scan.

#### 4.3.1 Deciding which request should survive

**What worked.** [Lume rooms with more than 48 tiles](../audit/DENENENLER.md#L211) reloaded even visible tiles every frame. Protecting recently drawn tiles removed that eviction cycle. [Worker handoff](../audit/DENENENLER.md#L155) and `d7a38b4` let the cache take an eligible buffer once and discard superseded work.

**Where it failed.** [Six entries per poll](../audit/DENENENLER.md#L163) still left stale entries ahead of urgent work. [Increasing one confirmed preload’s allowance to 2 MiB](../audit/DENENENLER.md#L134) passed the synthetic case but left a 130 ms file operation at Prowlies 2918. The run’s worst game update rose to 280 ms. The allowance was reverted. The exact reason for that miss remains unknown. This limit was separate from the worker’s ready-byte policy.

**First comparison.** Hold capacity and ordering fixed. In [aheadTake](../flash/readahead.c#L507) a caller can wait for an active read. In [aheadOpen](../flash/readahead.c#L633) a failed handoff may lead to a synchronous open. Separate that wait from a new read and a decode. Preserve [soon_expiry](../tools/as2c/tests/c/checks_bitmap.c#L569) and the [queue structure check](../tools/tests/test_gpu_frame_start.py#L42). Change victim ordering only after cancellation and ownership pass.

**Archive check · cold loads and saves.** In Don’t Escape K0474 frame 606 and K0429 frame 600 the work periods were 1,798 and 1,799 ms. Both recorded 220 file reads in 1,594 ms and two save operations in 131 ms. The file time overlaps the enclosing callback. It does not isolate disk latency. Capture source ID, request time, queue wait, read, unpack and handoff separately from save I/O. Preserve save ordering. Replay these sequences at the same memory limit and check the stream errors from section 1.2 independently.

### 4.4 Find dependencies missed by current lookahead

**Problem.** Reading the next image alone may leave its mask, child clip or filtered surface unprepared. In a game the next room can change on the last input event.

**In the tree.** [SwfClip](../tools/as2c/lib/flash/display/SwfClip.as#L326) advances a bounded window. [SwfCharacter](../tools/as2c/lib/flash/display/SwfCharacter.as#L204) already follows nested uses and reduced grids. [AVM1](../as3/avm1.c#L5932) also predicts placements, including likely activity in stopped clips. [Placement records](../tools/swftimeline/export_timeline.py#L630) carry timing and transforms. Deferred filter parsing already avoids constructing every future filter.

**Conditional extension.** Compare the existing hints to actual first use by mask, child, filter margin and visible cell. Separate a missing hint from one lost after dispatch (§4.3) or started too late (§4.7). Only recurring predictable omissions justify an extra use-window index alongside `timeline.bin`. First derive one missing dependency in memory. Serialize it only if the benefit exceeds scan, storage and load costs. Validate content and version. Use current lookahead on stale or absent data. Bound cycles and stop at unknown script branches. Sound hints may request bytes only.

First compare predictions with the actual draws without changing scheduling. Measure missed dependencies, unused bytes and lead time by resource type. Reconcile the predicted transform and clip with the live display list before selecting a variant. In an interactive scene, cancel predictions for paths the player left and protect the new visible set immediately.

**Audio has its own preparation path.** [Media3ds_frame](../platform/3ds/media.c#L1197) already scans eligible ADPCM sounds [in sequence](../platform/3ds/media.c#L349). The [reader](../platform/3ds/media.c#L176) prioritizes playing sounds. Demand for the pending sound can [wait for its read](../platform/3ds/media.c#L400). Measure this and actual first use before adding timeline hints. Preserve [AVM1 lookahead](../tools/as2c/tests/c/checks_avm1_places.c#L607) separately from the AS3 test. Hints must never start playback.

#### 4.4.1 Predicting the work a transition needs

**What worked.** [Indexing filter records](../audit/DENENENLER.md#L117) allowed a clip with 151 filters in 250 frames to defer parsing until use. The second window’s peak fell to 37 ms. The exporter also gained smaller image variants in `c75175d`. [An intermediate grid](../audit/DENENENLER.md#L169) reduced the peak in the 1741–1800 window from 104.89 to 65.95 ms.

**Where it failed.** Scanning four frames at a time alone moved a 77 ms spike from frame 61 to 65. Equal frame counts do not imply equal work. In the grid trial the number of draws over 8 ms rose from 317 to 329 of 2,399. The local win left a broader regression.

**What changes.** Test whether an extra dependency would have reached its consumer on time. Extend [T_SwfLookAhead](../tools/as2c/tests/cases/T_SwfLookAhead.as) and [filter_index](../tools/as2c/tests/c/checks_filter_index.c) with a branch change. Count missed dependencies, unused bytes and displaced stalls through the next scene. If all missing images already had timely hints, keep the exporter unchanged.

**Archive check · prediction eligibility.** Two similar Don’t Escape bursts do not prove the same 220 assets were loaded or that they were predictable. Compare request identities against placement and branch events in observation mode. Report how many bytes were knowable early enough and still fit before first use. Never speculate on saves or execute script-dependent reads ahead of their decision point.

### 4.5 Memory placement, fragmentation and recovery across the runtime (F)

**Problem.** A failed allocation says little about which action would help. Enough free bytes may be split across holes, a future release may still be in flight, or the whole live set may exceed capacity. The four snapshots in §4.5.2 cannot tell us which earlier placement we could safely change.

**Source review.** Revision `fb7713339cebe0d9b77ba3fc72daaaeeaa6c33a2`, working tree `source_sha256` = `7cc21f0d6c90f80628d9e65c6cd38c3af8d43a5aff5f6bc3904b225871dc32ab`. The scan covered 1,572 sources. The changed Stage3D path is included below. These sources establish the current baseline. Historical log entries may come from other builds.

**Existing mechanisms to preserve.** The target is to find and remove a measured conflict between decisions. Keep the following implementations as the baseline in every comparison.

| Area | What the engine already does | Limit to test |
| --- | --- | --- |
| Managed heap | [Two-ended heap](../as3/as3gc.c#L558), [poolTight](../as3/as3gc.c#L207), [joined pages](../platform/common/joined.h#L112) and small recovery allocations | Does a linear fallback leave enough space for sound, textures and the next recovery list? Preserve `heap_region`, `gc_tight`, `gc_pool_holes` and `joined`. |
| Shared pictures and filters | [Small images share pages](../platform/3ds/gpu.c#L397). [filterPool](../flash/gpu.c#L1116) reuses suitable idle surfaces. [move_surface](../platform/3ds/gpu.c#L3083) can hand a matching target to another bitmap. | A target handoff has size, format and ordering conditions. It cannot establish that an ordinary texture page can change owners. Keep [surface_reused](../tools/as2c/tests/c/checks_stereo.c#L367). |
| Linear texture memory | On an eligible failure in the 32–256 KiB range with sufficient free bytes, [tex_init_as](../platform/3ds/gpu.c#L866) can [release a fitting idle page](../platform/3ds/gpu.c#L634) and retry `C3D_TexInit`. [Retirement](../platform/3ds/gpu.c#L570) delays freeing replaced textures until the next GPU frame. | The allocator chooses the next address. Check which block is returned and whether the evicted page must immediately be rebuilt. The 2–4 MiB requests below lie outside this specific rule. Keep [tile_thrift](../tools/as2c/tests/c/checks_masks.c#L465). |
| VRAM | [Bank selection](../platform/3ds/gpu.c#L2449) protects space for large canvases. [VramShift_run](../platform/3ds/gpu.c#L5409) moves surfaces. [surfaces_promised](../platform/3ds/gpu.c#L5457) reserves large targets from the command list. [Target retirement](../platform/3ds/gpu.c#L2668) is separate. | Compare the promised surfaces with actual readers across two frames. Free spans in separate banks cannot be added together to satisfy one allocation. Keep `vram_shift`. |
| Recovery | [Idle packing](../flash/flash.c#L540), `linear_give`, `linear_compact`, `textures_sink` and [forced collection backoff](../platform/flash/main_3ds.c#L1499) already respond to pressure. | Did they actually satisfy the same pending request? Count bytes copied, displaced reads and latency through the next scene. |

**Preserve the allocator guard.** [NeverFull_hold](../platform/flash/main_3ds.c#L1083) runs for linear memory and VRAM bank A. [The failure record](../platform/common/never_full.h) describes six failures in 30 Waterlollies runs when an empty free list let the library issue occupied addresses again. Preserve the 16-byte hold and the alignment gap it relies on. Exclude them from usable capacity. Run [never_full](../tools/as2c/tests/c/checks_gc.c#L174) and check that near exhaustion a new allocation never overlaps live data. Keep the unresolved 64 MB page loss in §4.10 separate.

**Separate page-boundary protection.** [OnePage_block](../platform/common/onepage.h#L13) protects the first bytes of allocation records against crossing a page after remapping. The [3DS wrappers](../platform/3ds/onepage.c#L14) are selected by the [link step](../tools/port.py#L3005). Keep [one_page](../tools/as2c/tests/c/checks_gc.c#L205) alongside `never_full`. The former addresses writes across remapped pages, the latter guards against reissuing live memory. Neither proves the cause of a new failure.

**Existing history and its limits.** The [heap map](../platform/flash/main_3ds.c#L368) captures a layout. [MemProbe](../platform/common/memprobe.h) temporarily allocates and releases blocks to estimate the largest fit. Preserve [mem_largest](../tools/as2c/tests/c/checks_platform.c#L84). Tag probe activity separately and respect concurrent audio use. The optional [PORT_LINEAR_CHECK](../platform/3ds/linearcheck.c#L19) already watches up to 2,048 blocks with a circular history of 8,192 events. The [allocation hook](../platform/3ds/linearcheck.c#L123) returns on failure before logging a successful take. Mode 2 removes the extra guard, while size rounding and diagnostic overhead remain.

**Missing evidence.** Existing address history can explain corruption. The reviewed paths do not provide a complete replay across the heap, linear and VRAM domains. Compare the [diagnostic wrappers](../tools/port.py#L3004) with the ordinary build. Extend capture to include refused requests, requested and actual sizes, owner transfers and delayed releases. Do not infer a successful reservation from a probe. A general pool or replacement allocator remains conditional on §4.5.3.

**Additional consumers.** [Stage3D `s3d_tex_drop`](../platform/3ds/stage3d_pica.inc) has independent texture eviction and [vertex buffers](../platform/3ds/stage3d_pica.inc) that can retry after eviction. [Speculative sound](../platform/3ds/media.c#L369) uses direct linear allocation while [requested sound](../platform/3ds/media.c#L425) can use renderer recovery. Count these paths in the same domain with separate owners. A 2D warning count misses other failures. Compare a texture-only trace with one containing a sound request and a delayed vertex buffer release.

**Check the caller before attributing a failure.** [Gpu3ds_linearAlloc](../platform/3ds/gpu.c#L818) logs the label `sound` on failure. Both [media](../platform/3ds/media.c#L425) and the [last heap fallback](../platform/flash/main_3ds.c#L554) call it. Record the actual initiating owner and allocation chain. The label alone cannot establish an audio failure.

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

The 86 warnings came from 21 logs in 14 folders. This subset is included in the first row. The [renderer](../platform/3ds/gpu.c#L807) limits detailed messages to eight per process. A warning can recur for one resource. KB rounding and alignment also matter. These counts describe recorded linear-memory failures only. They cannot be extrapolated to the managed heap, VRAM or all allocation attempts.

**Recheck by size.** Matched all 817 rows in `Bellek.csv` to their original lines and verified the file digests of all 154 warning-bearing logs against `Kosular.csv`. The following counts include fragmentation signals only. Each row is a separate view of the archive. Do not add the rows.

| Scope | 32–256 KB | 257–1023 KB | ≥1024 KB | Signals | Logs | Folders |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Entire archive | 455 | 23 | 109 | 587 | 137 | 22 |
| Excluding SM63 | 153 | 23 | 109 | 285 | 92 | 21 |
| Non-Away3D, `autotest=0` | 39 | 10 | 37 | 86 | 21 | 14 |
| `Linear KB=12288` | 107 | 13 | 23 | 143 | 36 | 10 |

SM63 accounts for 302 of 587 signals, all in the first size band. Excluding it still leaves 285 across 21 folders. The 12 MiB group has 224 warnings in total, including 74 shortages and seven unknowns. All 143 fragmentation signals in that group came from automated runs. Keep the memory configuration and input mode visible. The four large examples below used larger linear heaps. They cannot stand in for a 12 MiB test.

**Fixture selection.** Add K0369 (256 KB requested, 1,127 free, 242 largest), K0371 (512, 2,050, 460) and K0385 (2,048, 5,172, 1,762) from the 12 MiB group. The first and third were labelled `texture`. K0371 was labelled `sound` and needs owner confirmation. Size alone cannot prove that a historical build ran the current page-selection rule.

| Replay fixture | Requested KB | Total free KB | Largest KB |
| --- | ---: | ---: | ---: |
| Happy Wheels K0346 | 4096 | 8535 | 2067 |
| Hack Slash Crawl K0351 | 4096 | 10455 | 2103 |
| Battle Panic K0364 | 2048 | 9139 | 1539 |
| You Only Live Once K0461 | 2048 | 11405 | 1726 |

**Keep the three failure paths separate.** These snapshots can test classification. Reproducing the original layout requires a fresh allocation trace with addresses represented by arena offsets, alignment, pins, releases and GPU completion.

1. **Managed heap.** [Joined pages](../platform/common/joined.h) remap free pages after an ordinary allocation fails. Live objects keep their addresses. [One run in 24](../audit/DENENENLER.md#L68) left no space for a 3 KB collector list. Preserve the small-block reserve of 16 requests of 8,200 bytes and [bounded recovery metadata](../audit/DENENENLER.md#L67). Test allocation of the recovery list when memory is nearly exhausted. The earlier [64 KB fallback cutoff](../audit/DENENENLER.md#L320) also stranded a 58 KB request in SM63 despite space in linear memory. Do not reintroduce that cutoff.
2. **Linear texture memory.** [Unconditional eviction of a fitting cold page](../audit/DENENENLER.md#L151) was rejected. Draw time at Prowlies 4080 peaked at 198.13 ms, the credits drifted visually and Waterlollies 7434 reached 760 ms of game work. The contribution of each cause remains unresolved. Preserve [guarded selection](../audit/DENENENLER.md#L153). The existing [linear_compact](../platform/3ds/gpu.c#L758) can discard textures at a safe frame boundary and rebuild them on demand, with a 300-render-frame cooldown. Measure the following uploads and missed draws before making it more frequent.
3. **VRAM.** Keep the 256 KiB surface guard from section 4.5.1. The rejected 64 KiB VRAM reservation experiment changed how much space render targets claimed. It was independent of the SM63 heap fallback cutoff. Test both banks with a delayed final reader and never count an occupied span as available.

#### 4.5.3 From a warning to a decision

**Step 2 · Reconstruct the existing run.** Start from a known layout or a complete snapshot. Record a monotonic sequence, domain, bank, stable allocation ID, offset, requested and actual size, alignment, owner, pins, reservations, release request, last CPU use and GPU completion. Link each retry to its original demand. Include allocations outside the texture cache, in particular audio and heap fallback. Report gaps, unknown owners and unobserved ranges. Exclude an incomplete interval from policy comparisons.

**Validate before comparing.** Replay the recorded order under the same capacity, guards and alignment. Check live ranges, reservation totals, accepted and refused requests, and largest usable spans against checkpoints. A mismatch is a replay defect or missing evidence. Do not rank alternatives on it. The archive rows test classification only. A fixed trace can compare layouts, but a different eviction may change later requests. Stop at that divergence or model the dependent work explicitly and verify it in a live run.

**Classify each failed attempt.** Use actual charged bytes in the eligible domain or bank. Subtract other reservations once. Account for alignment and allocator overhead. Recheck the same request at confirmed release events.

| Observed state | Decision before changing placement |
| --- | --- |
| Incomplete history or a usable aligned span already exists | Check eligibility, limits, metadata and attribution. Keep unexplained failures open. |
| A pending reader or reservation prevents a fit | Identify the specific release that restores a fit. Measure the wait. Test lifetime or reservation handling first. |
| Even the minimum simultaneous required set exceeds capacity | Record the deficit. Revisit overlapping lifetimes or the representation. A different placement cannot recover the missing bytes. |
| Total usable bytes suffice but no eligible span fits | Reproduce the split in replay. Identify the earlier decision that separated the free spans and test §4.5.4. |

Count each original demand once and report its retries, cumulative blocked time and final outcome separately. Attribute a stall only when the delayed demand actually blocks the frame.

**Step 5A · Test a cross-owner conflict.** [prepared_room](../platform/3ds/gpu.c#L1501) already checks linear headroom and [sink_waiting](../platform/3ds/gpu.c#L5185) protects a VRAM retry for four frames. Keep [the retry test](../tools/tests/test_gpu_frame_start.py#L157). Look for an actual case where the local checks pass but an optional texture consumes the last aligned linear span needed by a known sound request. First replay that order with current cache limits. Then change only the decision to postpone that texture until a confirmed release. Track live and pinned bytes without double counting, unused reservations and time to first use for both consumers. If no such conflict survives the existing checks, close this experiment. GPU retirement stays with the renderer.

**Step 5A · Required work alone.** Always repeat with optional preparation disabled. Compare against the current allocator with preparation disabled too. Include a large required surface outside the [32–256 KiB selection guard](../platform/3ds/gpu.c#L866). Test the original placement against one different first placement under §4.5.4. Run this branch even if the cross-owner test finds no conflict.

**Step 5B · Optional linear suballocator.** Proceed only if placement still causes repeatable failures at the same live demand after 5A. Simulate a capped region for one measured class of compatible texture pages. Compare release and reallocation with direct reassignment inside that region. Require matching format, extent, alignment and usage, no remaining reader, completed GPU work, fresh contents and one valid path to release the backing block. A subrange must never reach a system free routine. Return empty regions under pressure. Count the capacity stranded in partly used regions and measure the largest span still available to unrelated allocations. Reject the experiment if it merely shifts failures to sound, heap fallback or larger textures.

**Exit or stop.** Keep prediction, quality, compaction frequency and total memory fixed. Compare peak and consecutive gaps, reload bytes, storage writes, emergency attempts, small allocation failures, missing layers and pixels through the following scene. A warning count alone cannot qualify a change. If the baseline wins, keep it. Steps 6–8 consume the verified accounting and lifetime checks even when both policy trials are rejected.

#### 4.5.4 Can a different first placement prevent the failure?

**Control case for the replay.** Use a 1 MiB arena with four 256 KiB slots, no overhead and 256 KiB alignment. Allocate long, short, long, short. Release the two short allocations. A 512 KiB request fails despite 512 KiB free. With the same arrival and release order, place long allocations from one end and short allocations from the other. Two adjacent slots become available. No live block moves. Repeat with one short block still pinned, then with three long blocks. Both controls must reject the request until sufficient space returns. This example tests the model only.

**Real decision.** Find a split in a current trace. At the first allocation that creates the split, record which alternatives the allocator could actually select. Try one rule using only information available at allocation, such as ownership through the current frame. Keep the region shared and test wrong lifetime estimates. If the system allocator offers no placement choice, mark the result as a simulation bound. Only consider 5B if its capped region can implement the tested choice within the existing budget. No hindsight, fixed partition per game or relocation of live data.

**Independent check.** Choose a second workload before tuning and keep it out of policy selection. Cover different request sizes, repeated cuts and a return to the old scene. Compare the original and candidate under identical limits within each pair. Report unique failed demands, blocked milliseconds, largest aligned spans, peak and consecutive frame gaps, recovery and reloads by owner. Check final live bytes after the same releases. Reject on missing layers, stale pixels, audio or input regressions, a leak or a stall shifted to another consumer. If only the synthetic case improves, keep the current allocator and leave F open.

### 4.6 Preserve canvas revisions while reducing full transfers

**Problem.** A small edit can trigger a full canvas transfer. A queued draw followed by a write and a read in the same frame can also expose the wrong revision. Lower transfer volume alone cannot fix the ordering error.

**In the tree.** [Changed-tile uploads](../platform/3ds/gpu.c#L2041), [pre-write snapshots](../flash/gpu.c#L177), aliases and ordered playback already cover distinct cases. [canvas_write](../flash/gpu.c#L2760) calls `canvas_now`, which may require a readback, then records a replacement covering the whole canvas. [Prepared pages](../platform/3ds/gpu.c#L1616) already check `Embed_epoch`, name, location and dimensions before adoption.

**First difference to prove.** Preserve the three `cpuState` values in §2.4. With [draw_orders](../tools/as2c/tests/c/checks_draw_orders.c#L114), isolate the [reported stale read](../audit/OPEN_WORK.md) from transfer cost. Require the old draw to see the old pixels and the script to read all preceding writes in order. Fall back to ordered software execution when exact readback cannot be guaranteed. Only then trial a smaller replacement for one known edit. Record readback and upload bytes separately.

**Existing test boundary.** [canvas_read](../tools/as2c/tests/c/checks_gpu.c#L633) already compares multiple readers and target configurations. [store_rows](../tools/as2c/tests/c/checks_bitmap.c#L3116) exercises [recovery in strips](../flash/bitmap_store.h#L303) when a whole image cannot fit. Extend these cases with a pending draw and a mutation between recovery and publication. Distinguish a changed pixel from a changed storage representation.

Extend the existing changed-tile path and `canvas_write`. Merge dirty rectangles, expand to tile and sampling boundaries and compare expected partial and full costs. Unknown coverage forces a full update. Clear only regions confirmed uploaded for the matching revision. Check readback values as well as final screenshots.

**Conditional work ahead of use.** [TileJob_run](../platform/3ds/gpu.c#L1676) already splits large conversions and waits for completion. [Gpu3ds_prefetch](../platform/3ds/gpu.c#L1543) already advances strips. If the trace shows a repeated first-use join, move one eligible band earlier with a fixed byte allowance. Publish on the render thread only after completion and a matching source revision. Cancel between bands on a stale revision. Measure wasted preparation, cache flushes and remaining wait before adding another format.

Verify each variant byte for byte against the serial path, including edge tiles, clipping, transparency and reduced pages. Recheck mappings after eviction. If a conversion cannot be interrupted safely, estimate its whole cost before starting it as background work.

#### 4.6.1 Transferring the right region of the right revision

**What worked.** [Copying changed bounds and uploading changed 8×8 tiles](../audit/DENENENLER.md#L262) raised Waterlollies playback speed from 70% to 78% over its first 1,860 frames. [Clipping page dimensions](../audit/DENENENLER.md#L164) cut a transition’s uploads from 4,787 to 2,811 KB. Retain both paths for known coverage.

**Where it failed.** [Larger readbacks](../audit/DENENENLER.md#L165) improved a window near 1320, yet a later scene spilled 33 pictures to storage and stalled for 321 ms. Earlier reclamation helped in repeat runs. Separately, [the original draw-order test](../audit/DENENENLER.md#L203) disabled aliasing and hid stale reads. Restoring aliases exposed five failures in 1,500 sequences. The fixes addressed those cases. Same-frame reads still have open cases.

**What changes.** Track ownership and outstanding transfers per revision. Keep aliases enabled when testing [changed tiles](../tools/as2c/tests/c/checks_masks.c#L367). Compare the script-visible pixel, the previously submitted image and the new image separately. Track temporary storage and spills through the following scene.

**Archive check · what the counter means.** Battle Panic K0364 has 12 reports totaling 9,556 pictures, including 7,446 in one report. The [current log](../platform/flash/flash_port.c#L2650) uses [BitmapData_storeUrgent](../flash/bitmap_store.h#L278). Both [views](../flash/bitmap_store.h#L213) and [pictures](../flash/bitmap_store.h#L249) can reuse a matching `storeGen` and increment `gone` without calling `store_write`. The historical lines establish neither physical writes nor distinct images. Separately count logical evictions, reused slots, write calls, bytes, restores and blocking time. Test an unchanged second eviction followed by a mutation. Verify the archived build before interpreting its internals.

### 4.7 Share the time left before submission across optional work

**Problem.** Reads, uploads and collection can each appear affordable in isolation yet overrun a frame together. Uncontrolled catch-up work can move a pause into the next scene.

**In the tree.** The [frame loop](../platform/flash/main_3ds.c#L1527) already runs idle packing, checks whether the previous update took less than one third of the period before `Embed_readAhead` and requires under 4 ms elapsed at the safe point before GPU preparation. Direct `Embed_ahead` and `Embed_now` requests still reach the worker separately. Preserve urgent requests and expiry refreshes when optional work stops. [GC pacing](../as3/as3gc.c#L5712) remains independent until §4.10 clears its safety conditions.

**Distinguish CPU ownership and time.** [Bundled job code](../vendor/engine/platform/jobs_backend.h#L98) has a worker claim. No caller of that API was found in the shared Flash execution path. On supported hardware [pixel_split](../platform/flash/main_3ds.c#L179) signals the helper, executes part locally and waits. The [file worker](../flash/readahead.c#L299) is launched separately. Measure contention and join time before changing thread policy. Holding a worker slot says nothing about how much of the current frame is left.

**New decision.** Offer one remaining-time estimate to the existing queues. Start with a single optional strip after a file poll. Log whether it would still fit after the poll actually finished. Compare this prediction with the next submission before enforcing it. Keep deadlines and age as tie breakers among eligible jobs. Required input, script, audio, visible draws and emergency recovery retain their order and may overrun the estimate. Report the overrun.

> Optional time = max(0, time to submission − estimated remaining mandatory work − safety margin)

Estimate remaining mandatory work from recent high percentiles by stage and scene complexity. Start conservatively without history. Avoid counting nested work twice. Before every optional chunk recheck time, memory, queue depth and upload bytes. Stop when any limit is reached. After an overrun reduce speculation, record the cause and recompute deadlines. Never accumulate unused time as credit for a later burst. Preserve audio sync, input polling and script order.

At 30 fps the period is about 33.3 ms. If 12 ms have elapsed, 13 ms of mandatory work remain and the margin is 4 ms, at most 4.3 ms are available. A non-interruptible 5 ms conversion must wait unless required now. This example sets no fixed quotas for other games.

#### 4.7.1 Controlling the combined cost of optional work

**What worked.** [Strip preparation](../audit/DENENENLER.md#L156) allowed a partially prepared page to finish on demand. A border test went from 64 incorrect texels to zero after clamping. In a [combined trial](../audit/DENENENLER.md#L158), counts of draws over 8 ms fell from 1,454 to 1,397 and from 432 to 430. These figures describe an intermediate build.

**Where it failed.** In that same trial the draw peaks rose from 157.94 to 160.14 ms and from 134.49 to 142.30 ms. The counters reported only 19 prepared pages used per film. Multiple changes landed together, so neither the hit rate nor a single cause follows from those counts. The [current loop](../platform/flash/main_3ds.c#L1531) gates two tasks with a previous-frame estimate. It cannot reserve the remaining time for all mandatory work.

**What changes.** Trial a shared clock budget with fixed cache and reservation settings. Measure started, consumed and discarded work in bytes and microseconds. Recheck remaining slack after every chunk. Pair [frame pacing checks](../tools/as2c/tests/c/checks_platform.c#L7) with an overload and recovery test. Reject a lower mean if repeat runs show a worse peak or a new stall cluster.

**Archive check · consecutive stalls.** Away3D Sponza K0006 recorded consecutive submission intervals of 6,248 and 10,513 ms at 223 and 224. Their combined duration was 16,761 ms. Preserve both intervals and the surrounding work. A scheduler can defer optional work. An indivisible mandatory operation over budget needs separate profiling and its own fix. Test the scheduler with prediction disabled before adding new hints.

### 4.8 Avoid repeated visits to unchanged display branches

**Problem.** A single moving sprite can cause repeated traversal of stable siblings. An off-stage clip can retain images or continue receiving events. Visibility, reachability and playback state have different meanings in Flash.

**In the tree.** [DisplayObjectContainer](../tools/as2c/lib/flash/display/DisplayObjectContainer.as#L575) retains outlines of stable children, and [point queries](../tools/as2c/lib/flash/display/DisplayObjectContainer.as#L156) already prune candidates. [SwfClip](../tools/as2c/lib/flash/display/SwfClip.as#L128) caches stable runs and backs off when rebuilding them does not pay. These mechanisms can still spend time visiting children to establish that a cache is valid.

**Already skipped at a later stage.** [Gpu_sceneAgain](../flash/gpu.c#L4738) compares eligible command lists after recording. [The renderer](../platform/3ds/gpu.c#L5876) invalidates reuse on conditions including a new Stage3D frame or changed views. [lower_same](../platform/3ds/gpu.c#L5710) handles the lower screen separately. Keep [scene_again](../tools/as2c/tests/c/checks_stereo.c#L123). Count tree visits and command generation even on a retained frame. Claim only the work removed before those existing checks.

**Proposed change.** Count visits for validation separately from actual updates and drawing. If unchanged siblings dominate, use §4.2 to merge overlapping changed roots for one container. Recompute world transforms downwards and bounds upwards. Follow cross-branch masks and invalidate both old and new extents. Compare visited nodes against today’s cached implementation and results against full traversal. Only consider command reuse if validation savings survive its bookkeeping cost.

Flush pending changes before synchronous bounds, coordinate or hit queries. A spatial index can narrow hit candidates after profiling, but must preserve depth order and exact masked tests. Keep timeline events, listener lifetimes and script execution independent of culling. Fall back to a full traversal on unknown dependencies or when updating most nodes costs more than rebuilding.

#### 4.8.1 Separating scene updates from object lifetime

**What worked.** [Local outlines](../audit/DENENENLER.md#L224) agreed with recomputation across 25 changes. That entry records no Azahar speed measurement. [Hit queries](../audit/DENENENLER.md#L240) can skip branches outside the point. These are narrower than a complete incremental scene update.

**Where it failed.** [Changing the collector’s estimate](../audit/DENENENLER.md#L233) left Hack Slash Crawl growing. Advancing detached clips kept their children reachable. Before the [off-stage playback change](../audit/DENENENLER.md#L234), memory reached 403 MB at frame 787 on PC. After it, memory stayed at 28–36 MB through 1,500 frames. Suppressing all off-stage behavior could also break a script that brings a clip back.

**What changes.** Use revision tracking from step 3 to decide which branches to recompute. Keep playback, event delivery and reachability independent. Extend [T_Outline](../tools/as2c/tests/cases/T_Outline.as) and [T_UnderPoint](../tools/as2c/tests/cases/T_UnderPoint.as) with a reparented child and a shared mask. Compare node visits, event order, hit results and memory after repeated removal and re-entry.

**Archive check · script versus traversal.** Samorost 1 K0482 at 3621 and K0421 at 3783 recorded 1,675 and 1,869 ms in `enterFrame`, with zero logged file and save operations and 0 KB uploaded. Record listener and native call spans as well as nodes visited. An expensive callback does not by itself justify skipping a scene branch or an event.

### 4.9 Verify when two passes can share an intermediate result

**In the tree.** [bigBlur](../tools/as2c/lib/flash/display/DisplayObject.as#L2120) already avoids repeating a blur for each strip. [blur_bands](../flash/filters.c#L1091) splits suitable CPU work. [Filter keys](../tools/as2c/lib/flash/display/DisplayObject.as#L1714) and [temporary surfaces](../flash/gpu.c#L1116) already provide reuse. Two shadows in one frame may have different inputs. Equal buffer dimensions prove only that storage could fit.

**Shadow processing.** At Waterlollies 7683 a narrow capture separated eight filter calls. Two shadows took 28,988 and 95,997 µs. Earlier row splitting covered the blur. The same worker now also builds the shifted alpha plane at 32,768 pixels or more. For the final blend, only an exact in-place mapping or a separate input copy qualifies. Initialize the shared reciprocal table before dispatch. The serial fallback remains available. `@transition_shadow` compares every pixel with the lower half processed first in eight cases. It does not measure hardware timing.

**Proposed change.** Annotate one recorded chain in [flash/gpu.c](../flash/gpu.c) with source revisions, read and write bounds, sampling margins, destination dependencies and final readers. Replay in the same order. For two shadows test whether the alpha calculation before tinting is identical. If it is, compute just that result once and composite each shadow at its original position. If the second consumes the first, or any input is uncertain, keep both calculations. Require fewer measured passes at equal pixels and bounded storage before expanding the analysis.

**Ordering constraints.** Preserve read-after-write, write-after-read and write-after-write ordering. Destination-dependent blending, readback and uncertain aliases require barriers. Reuse storage only after the last reader finishes. On unsupported operations or analysis overflow, replay the original commands. Keep execution order and backend fixed in this experiment.

**Multiple views.** [Gpu_surfaceReplayed](../flash/gpu.c#L4889) already marks surfaces that [must be redrawn](../platform/3ds/gpu.c#L4814) for another view. Extend [surface_reused](../tools/as2c/tests/c/checks_stereo.c#L367) to two objects sharing a temporary surface, stereo and the lower screen. Compare each view independently. A successful first-eye comparison cannot authorize removal of the second draw.

Audit the existing `_filterKey`, `_filterSrcKey` and `_filterLocKey` in [DisplayObject](../tools/as2c/lib/flash/display/DisplayObject.as). All three are built on `sigOf` (section 4.2). Capture the source subtree and mask generations, filter chain and parameters, bounds, pixel alignment, transform, scale, clip, colour and blend dependencies. Include destination state if the result depends on it. Bypass reuse for untracked mutations or live readback. Charge retained surfaces to the same memory budget as textures.

The [trial log](../audit/DENENENLER.md) records that faster approximate blurs were declined because they moved the pixels away from Flash Player 32.

For a cache miss, split only operations with known input margins, as `blur_bands` does. Give each band the neighbouring pixels required by all passes. Compare shadows, blur edges, transparent pixels and masks with serial output. A moving child or changed mask must invalidate the result before the next draw, even if the parent did not move.

#### 4.9.1 Reusing passes while preserving Flash output

**What worked.** [Reusing a blur across strips](../audit/DENENENLER.md#L263) reduced filter time in the Happy Wheels setup frame from roughly 6,000 to 1,426 ms. [Stable mask and filter results](../audit/DENENENLER.md#L213) could also survive multiple frames. The reusable unit depends on which inputs remain unchanged.

**Where it failed.** An older low-memory path silently omitted effects, invalidating its timing as a visual baseline. [Approximate blur proposals](../audit/DENENENLER.md#L242) were declined because they risked drifting from Flash Player 32. Their speedup was never measured. [Playing canvas commands early](../audit/DENENENLER.md#L248) alone slowed Hack Slash Crawl because repeated GPU waits were costly. [canvas_leaves](../flash/gpu.c#L2713) lets eligible canvases switch to the CPU after a mid-frame read.

**What changes.** Require explicit input revisions, destination dependencies and last readers for each pass. First preserve the serial calculation and share only identical intermediates. Use [blur_strips](../tools/as2c/tests/c/checks_bitmap.c#L2755) with two shadows, nested masks, forced memory pressure and readback. Compare pass counts, effect presence, pixels and temporary bytes before changing execution order.

**Archive check · Stage3D attribution.** At Sponza 224 the log reported 10,487 ms of game work and 18.41 ms of measured draw work. Separate scene preparation, native Stage3D work, command recording and GPU waits before proposing a pass change. The draw counter alone cannot account for all 3D work. Compare this demo within its own backend.

### 4.10 Explain recovery attempts before considering a GC policy change

**Problem.** A burst of temporary objects can trigger collection at the same time as image preparation. Repeating a collection that recovered little space can add a pause without satisfying a native texture allocation.

**In the tree.** The collector has young objects, minor collections, incremental marking and lazy sweeping. [Safe-point pacing](../as3/as3gc.c#L5712) already considers growth and free space. [The frame loop](../platform/flash/main_3ds.c#L1499) increases the interval between repeated forced collections and can skip an unproductive one. Keep those decisions as the control. The existing counters cannot by themselves tell which phase made a specific failed allocation succeed.

**Recovery already has stages.** The [hook registration](../platform/flash/flash_port.c#L989) connects [collector retries](../as3/as3gc.c#L2031) to [image recovery](../platform/flash/flash_port.c#L2628). A [failed large allocation](../as3/as3gc.c#L2347) can skip an unproductive search independently of the frame-loop delay. Preserve [gc_dry](../tools/as2c/tests/c/checks_gc.c#L1697). Record phase order, skipped attempts, and the domain of the final allocation. Credit recovery only when the original request fits.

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

**Check the actual call order.** [Method emission](../tools/as2c/emit_classes.py#L99) applies rectangle and XML rewrites before [site_caches calls bool_sites](../tools/as2c/emit_opt.py#L50). The numeric-list pass has a separate guard for methods containing `try`. Compare inputs at the same point in that pipeline, including a method with an exception handler. Preserve [T_PushRect](../tools/as2c/tests/cases/T_PushRect.as) and [T_NullAsLocal](../tools/as2c/tests/cases/T_NullAsLocal.as). A match on raw expression text can disappear by the time the pass runs.

For `enemies[i].x += speed`, evaluate the receiver and index once, as `stable_target` does now. Direct access requires a proven layout and field semantics. Preserve bounds, null errors, numeric coercion, getters, setters and overrides. Use the generic operation when evidence is insufficient, including mixed arrays, dynamic properties and AVM1 prototype changes. Test AVM1 separately before applying any equivalent specialization there. Compare generated code size and memory as well as script time.

#### 4.11.1 Specializing only where behavior is proven

**What worked.** In `518acb1`, [hoist_num_lists](../tools/as2c/emit_opt.py#L351) cached repeated list lookups in numeric loops. It restricts the transformation to suitable loops and guards against aliasing and growth. [T_NumLoopHoist](../tools/as2c/tests/cases/T_NumLoopHoist.as) is a regression example. No general speedup for typed IR follows from this pass.

**Where it failed.** The [structural replacements in step C](../audit/DENENENLER.md#L284) lost the Level Up! match and covered only one of five Boolean sites. Preserving source information then broke [T_NullAsLocal](../tools/as2c/tests/cases/T_NullAsLocal.as). [Introducing a temporary for string or untyped operands](../audit/DENENENLER.md#L287) also broke concatenations and several tests. A syntactic match alone did not establish equivalent evaluation and conversion behavior. The exact cause of each failure needs its own reproducer.

**What changes.** Run typed analysis beside the old pass and compare matched sites before changing emitted code. For each site prove evaluation order, conversions, aliasing and barrier requirements. Retain the old path on uncertain sites. Require all five Boolean cases, the Level Up! case, null handling and a side-effecting index evaluated once before retiring the corresponding pass.

**Archive check · deciding when to specialize.** Both Don’t Escape and Samorost 1 had long callbacks. Only the former pair showed heavy file work. Before selecting a compiler optimization, separate native calls, storage and waits from time inside generated code. Require a recurring expensive operation with the same semantics on both paths. No archived callback total proves dynamic dispatch was the bottleneck.

## 5. Delivery milestones and regression experiments

**Delivery order.** Start A and F by following the same request from first hint to first draw and allocation outcome. Link P01 and P07 with P02–P03, extending P04–P08 as needed. Report overhead, losses and unknowns. Retain §4.1.3 requirements for retiring probes. The order below governs changes to engine decisions. Numbers 1–12 are stable references to evidence and experiments. If a hypothesis fails and the current path meets the requirement, keep it and proceed.

**First decision after the replays.** Start with why the expensive path was selected. At matched inputs and fixed capacities, capture both a fast and a slow occurrence. For 7440 record the existing filter eligibility, surface refusal and CPU fallback decisions. For 7537 and 9530 record which predicted tiles survived, when a required read took over and which pixels were uploaded. Use the same program and instrumentation in both runs. Separate results by path, input area, cache state and available contiguous space. A different path at the same frame is evidence about selection, not a timing comparison of that operation. Then change one decision and run the same scene plus the complete film. Reject a faster local result if severe gaps, consecutive stalls or correctness regress. Defer compiler work until a measured bottleneck warrants it.

| Order and decision | Goal and experiment | Expected benefit and risk | Evidence to proceed |
| --- | --- | --- | --- |
| 1. Resource lifetime and use time | §3.1 · B, A · 1–4, read order in 6 | Very high potential, medium risk | When one consumer seeks away the other receives the data. An earlier draw retains old pixels and a later read sees the edit. No leak or double release. |
| 2. Rendering path selection | §3.2 · D, A · 1, 3, correctness in 6 | Very high potential, medium risk | Identify the first refusal or recomputation decision at matched inputs. Preserve output within existing surface limits. Defer placement changes to phase 4 if space is limiting. |
| 3. Shared time budget | §3.3 · C, B · 7, then 8 | High potential, medium risk | Stop after one poll or strip under the same memory policy. Preserve mandatory work, seeks, loops and recovery from overload. Test new predictions separately. |
| 4. Contiguous space and placement | §3.4 · F, B, C · 5 and transfer in 6 | Very high potential, high risk | Test one deferral decision, then first placement if needed. Keep capacity fixed. Leave policies disabled without independent workload validation. |
| 5. Render reuse | D · 9–10 | High potential, high risk | Demonstrate less traversal, drawing or transfer for one valid branch or intermediate. Match recomputation after mutation. |
| 6. Compiler specialization | E · 11 | Unknown benefit, high risk | Start only with a measured script bottleneck. Match generic and specialized behavior. |

Benefit and risk are prioritization estimates. Before budgeting, complete recording and simulation in experiment 5 and read safety in experiment 6. Hold allocation policy and transfer sizes fixed in experiment 7 to isolate scheduling from placement. Experiment 12 is conditional and outside the sequence. After verifying a fix for the 64 MB page loss, check whether collection still delays the original request before considering it.

**Safe rollout.** Keep the original path selectable until the relevant checks below and in §6 pass. Switch one policy at a time. A measurement path can ship independently of a policy change. Broader validation still follows the approval rule in §6.3.

**Before retrying a previous experiment**, link its record and name the changed assumption, the one variable to change and the failure the regression test must catch. Preserve a baseline using the previous input and memory mode. If an old failure cannot be reproduced, record what is missing. Compare the affected scene and the rest of the run, including visual output. Append the decision, build IDs and evidence to the trial log, including rejected variants.

**Steps 1–2 · Start A and F together.** Missing details in 23 of 35 logs can hide the most expensive operation. Link frame timing to allocation and release events from the start. The 285 fragmentation signals outside SM63 justify a cross-game investigation. Replay recovery under unchanged limits before choosing any policy.

**Steps 3–8 · Control transition work.** Establish identity and ownership before changing admission. Run both branches of 5A. Step 5B can stop at simulation. Keep current read-ahead and strip preparation as the baseline. Address stale reads before shrinking transfers. Test time budgeting before adding any new predictions. Compare each live change on both complete films.

**Steps 9–12 · Reduce recurring costs.** Measure traversal, render passes and script time separately. Only specialize proven hot operations. Keep reference writes on the current path until barrier coverage is verified. Profile GC from the start. A collector policy trial is conditional on explaining and reproducing the rare 64 MB page loss and verifying a fix. Compare it with the same program and allocation trace.

| Step | Remaining decision | Depends on | Test and acceptance evidence |
| --- | --- | --- | --- |
| 1 | §4.1 · Link a blocked frame to its request | — | Begin with P01, P07 and the relevant P02–P03 links. Track 1A–1D in §4.1.3 per probe. Account for reads at 7537 and compare 4811 with 7683. Report unknowns, drops, memory cost and timing overhead. Keep incomplete coverage open. |
| 2 | §4.5 · Validate the allocation replay | 1 | Check the four large snapshots and three 12 MiB cases in §4.5.2, archive totals (587 + 223 + 7 and 86 + 7 + 7) and size bands. Reproduce a 3 KB recovery request under pressure. Replay a fresh trace with pins, alignment, GC retries and final outcomes. Keep the allocator unchanged and reconcile every checkpoint (§4.5.3). |
| 3 | §4.2 · Identify stale hits on bitmap replacement | 1 | Move a parent, edit a shared bitmap, replace a mask, reuse an ID and force wraparound. Compare with full recomputation. A pure translation must keep valid local geometry. |
| 4 | §4.3 · Retain shared demand across cancellation | 1–3 | Extend the [threaded worker harness](../tools/tests/test_readahead.py). Check ages 45 and 46, renewal during cancellation, a full table where the first eligible slot is newer than the oldest and six positions containing skipped entries. Exercise the 50-frame lookahead, promotion, duplicate consumers, stale completion, failed decode and retry. Verify one buffer owner and bounded memory after repeated cuts. |
| 5 | §4.5 · Test admission and placement separately | 2–4 | Replay fragmented banks, alternating large and small surfaces, pinned pages and delayed GPU completion. Reproduce the allocation sequence at 7440. Test required work alone even when 5A finds no optional conflict. No live overwrite, leaked reservation or retry loop. Keep guards intact. Count stranded bytes, audio failures and heap fallback. Check the next scene for reloads, missing pixels and longer gaps. Gate 5B on §4.5.4. |
| 6 | §4.6 · Verify read order and shrink one canvas transfer | 3–4, also 5 for transfers | Force cancellation between strips, mutation before publication, worker off/on and a cold cache. Require identical pixels and no stale result. Recheck 2704, 4080, 4811, 7537 and 7683 with surrounding frames. Exercise draw, write, scroll and read in one frame. Verify exact pixels and fewer transferred bytes for a small edit. |
| 7 | §4.7 · Recheck slack after a file poll | 1, 4, simulation in 5, read order in 6 | Simulate a clock jump, an expensive frame following a cheap one, overload and recovery. Verify mandatory work runs, queues remain bounded and optional work resumes without a burst. |
| 8 | §4.4 · Prove a missing dependency before indexing | 4, 7 | Replay nested loops, seeks, restart, a scripted branch and an absent index. Match the original event, input and sound sequence. Record prediction coverage without altering draws. Enable hints only after a bounded trial shows a net gain with no new stalls. |
| 9 | §4.8 · Reduce measured validation visits | 1, 3 | Move one child in a large static tree, reparent it and query a masked hit immediately. Match full traversal for bounds, hits, events and pixels. Count nodes visited and rebuilt. |
| 10 | §4.9 · Prove one intermediate is identical | 3, 5, 6, 9 | Replay nested masks, two shadows, translucent edges, target changes and forced overflow. Compare serial pixels, pass count and peak scratch. Mutating an input must invalidate the next result. |
| 11 | §4.11 · Compare one text pass with structural analysis | 1, 3 | Compare generic and specialized output for mixed arrays, overrides, nulls, exceptions, side effects and collection under stress. Check emitted C, traces, code size, script time and Flash behavior. Preserve existing reference stores. Require matching decisions at all five Boolean sites before changing emitted C. |
| 12 | §4.10 · Conditional marking trial after page-loss fix | 1, 2, 5, 7 | Measure first. Keep policy changes disabled until the rare 64 MB page loss is explained. Stress short-lived allocations, old-to-young writes, weak listeners and cancelled jobs. Compare survivors, finalizers, peak heap and longest pause. Reject deferred growth across repeated scene changes. An explanation alone is insufficient. Reproduce the loss and verify the fix first. |

**Rollback.** Reproduce each failure with the old and new paths under identical inputs. Disable the failing policy and its dependents if behavior differs, memory grows without a bound or a repeatable stall worsens. Save the smallest reproducer and the full trace. An optimization is complete only when the target cost falls without moving the delay elsewhere.

### 5.1 Decisions from the source review

The inventory at `fb7713339cebe0d9b77ba3fc72daaaeeaa6c33a2`, `source_sha256` = `107e7f68bd8155e6d83ce0271f07ef0a0fb089665e6f7803495ff5e750569d4a`, included the newer Stage3D changes. These checks refine the steps above. They do not establish a speedup.

**A and F first.** Follow [the failure decision](../platform/3ds/gpu.c#L783) through `linearScattered`, [compaction](../platform/3ds/gpu.c#L758), subsequent reload and the submission that actually waited. The flag tests total space. It does not consult the largest-block probe. [libctru](https://github.com/devkitPro/libctru/blob/master/libctru/source/allocator/linear.cpp) can return a block when its tracking node cannot be allocated. The installed ARM library calls `malloc(20)` for that node after a successful fit. [FlashPorter wraps malloc](../platform/3ds/onepage.c#L14). Record which allocation failed if observed. Otherwise keep the cause unknown. Separate measurement traffic from demand and missing information from zero. [Perfetto](https://perfetto.dev/docs/concepts/buffers) distinguishes overwritten history from discarded new data. Use a loss counter per writer and reject incomplete comparisons.

**Control for step 2.** At a 4 KiB search resolution, a 512 KiB demand with 512 KiB free and 252 KiB measured is ambiguous. Reproduce both three holes of 252, 132 and 128 KiB and a single 512 KiB span with injected rollback on the demand and first probe. Only the second retry fits. Check an uninterrupted control too. Of the 587 signals, 28 have a reported gap of 1–4 KiB and 559 a larger one. Keep all as signals. No polling of the allocator on each draw. Before 5B measure capacity stranded in [separate pools](https://gpuopen-librariesandsdks.github.io/VulkanMemoryAllocator/html/custom_memory_pools.html). For [cube maps](https://github.com/devkitPro/citro3d/blob/master/source/texture.c) validate all six allocations, address compatibility and rollback.

**B and D before moving work.** Force a 129th buffer and 33rd texture retirement with the final GPU reader delayed in [Stage3D](../platform/3ds/stage3d_pica.inc). Check the immediate release paths on full queues against [queue completion](https://github.com/devkitPro/citro3d/blob/master/source/renderqueue.c). This is an unverified risk. As in [Addressables](https://docs.unity3d.com/Packages/com.unity.addressables@1.21/manual/AddressableAssetsAsyncOperationHandle.html), distinguish detaching one consumer from finishing the operation. Instrument a bounded read before [Gpu_cpuReads](../flash/gpu.c#L2740). Compare its intersection with the modified area as in [Ruffle](https://github.com/ruffle-rs/ruffle/blob/master/core/src/bitmap/bitmap_data.rs). Preserve full synchronization for aliases and unknown bounds until equivalence is proven.

**C and E.** [The frame loop](../platform/flash/main_3ds.c#L1529) already rechecks time before GPU work. Step 7 tests the remaining gap inside [the batch of up to six](../flash/flash.c#L3801). Expire the budget after item one, preserve required reads and measure the next scene. Distinguish a ready poll from a [blocking handoff](../flash/readahead.c#L507), also a risk in [Godot](https://docs.godotengine.org/en/stable/tutorials/io/background_loading.html). Step 11 compares decisions before altering generated code. Preserve branches and exceptions as explicit inputs as in [Ruffle AVM2](https://github.com/ruffle-rs/ruffle/blob/master/core/src/avm2/optimizer.rs). Require all five sites and observable behavior, including GC barriers.

### 5.2 What the first implementation establishes

**Capture and attribution.** The [diagnostic build](../docs/FRAME_TRACE.md) now exports bounded main and file-worker histories at shutdown or terminal freeze. The decoder checks continuity, links actual waits and separates exclusive work from unobserved gaps. The latest image queue state can predate the window. An image tag or path tag is a correlation hint only. Continue to require explicit order and slot for worker attribution. The ordinary build omits these hooks. Preserve the existing log. Legacy records, resource release history, filter revisions, physical presentation and audio drift still need independent evidence.

**First measurement.** In the diagnostic Prowlies run (program prefix `f4a762a3`, 64 MB, speed 100, no periodic dumps), 34 of 11,340 intervals reached 100 ms. The peak was 267 ms at 7537. The main pass lasted 249,966 µs including 198 µs outside recorded operations. The render call took 102,888 µs. The explicit worker wait took 1,006 µs. Three failed handoffs preceded packed lookups totalling 74,943 µs inclusive. Four worker decodes returned the compressed size. This alone cannot explain why. Check the added decoder outcome and last hint before changing placement or scheduling. This run predates the full-table fix. Do not compare the instrumented timing to a release as a speedup.

**Ownership and placement.** The worker fixture covers cancellation, renewal, failed open, ready rejection, a blocking handoff and a full queue. Retain the newer request when another eligible slot is older. Keep current-frame and loading entries protected. Shared ownership across clips, byte admission and the six-position refresh remain open. The [bank history checker](../tools/memory_replay.py) validates supplied offsets, reservations, pins, releases and retries. Its [controls](../tools/tests/test_memory_replay.py) distinguish shortage, alignment, splits and unexplained failures. The seven archived rows establish warning classification only. No real bank history has yet been reconciled. Keep the system allocator and require this evidence before 5B.

**Review snapshot.** The follow-up scan recorded 1,584 source files and 275,334 lines, digest `270314697d739ce6538073cf3a369555e3be6ee5602d55d5f98a237444543094`. The 28 changes include independent Stage3D work. No Stage3D validation is implied.

### 5.3 Results from the long replays and decisions on recovery

**F and A, Waterlollies.** The sparse trace in build `0f742a94` covered Flash frames 1–14699 without losses. There were 18 large-block recoveries. The 234,604-byte request at frame 7690 took 310,851 µs. Six retries failed. Three packing passes took 229,754 µs in total, and returning a picture to its file took 57,818 µs. The next retry succeeded. Packing could have helped the last retry. Neither a causal attribution to the last release nor fragmentation follows from those events. The separate 459 ms game interval at 7789 had no recorded file reads. The 62 ms collection at 7433 explains only part of the 464 ms game interval there. An absence of large-block retries cannot rule out an allocation burst or a filter.

**Changed assumption.** Earlier work stopped after eight consecutive unproductive packing attempts and kept a 512 KiB packing spare for later sheets. Both are still needed. A *successful* compression can also be wasted if an earlier release already made room. Like [SQLite's heap release](https://www.sqlite.org/c3ref/release_memory.html) and [allocation retry](https://github.com/sqlite/sqlite/blob/master/src/malloc.c), distinguish the amount released from a successful allocation. During step 2 only, accumulate actual immediate drops. After at least the charged demand has been released, try the existing zeroing heap allocator before replenishing the spare. Stop on a real fit. Limit these intermediate searches to four per batch, retain the original retry across banks and all fallback steps. No live block moves. Deferred drops during marking, shared pixels and GPU readers do not count. `@pack_fit` failed first with four sheets and now needs one. It checks every pixel and every allocated byte. `@pack_no_fit` forces the heap to refuse the next request and verifies that the batch continues. Keep testing repeated requests and the cost of a missing spare before promotion.

**B and C, Prowlies.** In `1b102a22` the six likely tiles of `_swf/1974` at 7537 were predicted at 7487. Four were still queued, spanning 96,284 µs of lookups. Two were ready. A file can also be ready but compressed if allocation failed during worker decode. The consumer now probes and takes a ready stream under one lock during optional work. A miss cannot start a blocking file open in that path. Required loads retain their fallback. The separate `PORT_VISIBLE_AHEAD` trial only reorders existing requests for the clipped grid until the next tick. In `a7a3a97a` three lookups still opened files and one handoff waited 12,130 µs. The pass went from 250,751 to 228,486 µs, but gaps of at least 200 ms went from three to five. Leave this flag off. The source tree changed during builds, including independent Stage3D work. These runs do not isolate that flag.

**Measurement contract.** Use [the trace guide](../docs/FRAME_TRACE.md). Inspect `recovery_paths` before changing a policy. Costs partition the observed parent, including nested retries. A sparse capture cannot establish a bank layout or diagnose every gap. Keep clocks separate when cross-core publication is impossible. Trace the shared synchronous collection entry, including calls from image release. Pair full-run tails with a narrow capture of the same program at the worst transition. Compare the same assets and record instrumentation settings separately.

| Diagnostic replay, 64 MB, speed 100 | Intervals | ≥100 ms | ≥200 ms | Largest gap (frame) | Largest draw |
| --- | ---: | ---: | ---: | --- | ---: |
| Prowlies `1b102a22` | 11,340 | 33 | 3 | 286 ms (9530) | 159.45 ms |
| Prowlies `a7a3a97a` | 11,340 | 29 | 5 | 285 ms (9530) | 149.76 ms |
| Waterlollies `0f742a94` | 14,700 | 57 | 6 | 529 ms (7789) | 137.69 ms |
| Waterlollies `32b9980c`, profile every frame | 14,700 | 59 | 4 | 323 ms (7683) | 113.09 ms |
| Waterlollies `3fdd1b89`, parallel shadow rows | 14,700 | 59 | 4 | 775 ms (7440) | 130.58 ms |
| Waterlollies `1b99614d`, peak capture | 14,700 | 59 | 4 | 513 ms (7440) | 137.19 ms |
| Prowlies `c1798f3b`, peak capture | 11,340 | 31 | 2 | 285 ms (9530) | 164.49 ms |
| Waterlollies `88afd888`, matrix trial | 14,700 | 58 | 6 | 278 ms (7683) | 188.70 ms |
| Prowlies `13adddf4`, matrix trial | 11,340 | 31 | 2 | 302 ms (9530) | 157.00 ms |

**Decision at the earlier checkpoint.** In `32b9980c` the 26 recorded recoveries contained no urgent packing. At 7690 a different 235,872-byte request took 64,814 µs including 55,146 µs in synchronous collection. This does not exercise the early fit. The 7683 slow line has 128.7 ms in filters inside 216 ms of game time. Investigate that path before tuning the collector. The queue builds matched 115 and 148 previous host top-screen samples with the same assets. No whole-film pixel guarantee, hardware result or release speedup follows. Require a controlled repeat with matching source, unchanged bank capacities and an actual packing event before declaring a recovery win.

### 5.4 Separate the longest game call, draw and submission gap

**A · What the earlier window missed.** At 7683 the two shadow calls fell from 28,988 and 95,997 µs to 19,382 and 70,172 µs in two captures. But the largest gap rose from 323 to 775 ms. At 7440 the game used 695 ms, made 12,196 KiB and entered urgent recovery. A faster filter did not establish smoother playback. `peak_trace` now retains the longest completed main-thread game call without choosing a window in advance. The two peak runs covered frames 1–14699 and 1–11339 with zero lost records for their winners. They omit worker history and GPU playback. The separate submission log covers the complete run. `compare --check-peaks` checks coverage, counts at 100 and 200 ms, consecutive long gaps and the maximum when interval data is present.

**D and F · Waterlollies.** Frame 7440 again led at 513 ms. The 463,272 µs game call contains 217,359 µs across 48 bitmap draws, 144,838 µs in one colour matrix, 54,653 µs collecting and 34,529 µs across ten copies. These are exclusive times. There were no recorded file reads. At 7701 one file operation occupied 314 of 320 game ms. The largest draw was elsewhere, at 6079 with 1,804 KiB uploaded. Keep the three paths separate. For 7440, verify surface size and why the pass ran on the CPU before changing the GPU eligibility rules. For 7701, distinguish card access, decoding and memory recovery inside the file call. For 6079, capture the conversion and transfer costs before changing residency.

**B and C · Prowlies.** The longest game call was 157,734 µs at 7537. Fourteen packed lookups accounted for 115,094 µs outside their children. Seven opened files. The one handoff took 8,075 µs. Three of the six likely tiles still required an open and three were ready. Worker history is absent in this mode. The largest gap at 9530 included 29 file operations taking 127 ms and 130 ms of GPU playback including waits. The maximum draw was at 4080 with seven commands and 1,518 KiB uploaded. Trace the path of each required tile from prediction to consumption. Extra predictions or a larger queue alone cannot establish readiness.

**Change under test.** The CPU colour matrix already used fixed-point tables and parallel rows. Clip both rectangles before a shifted self-copy, group the four outputs for each input byte and fold the rounding bias into one table. Reuse only the preceding identical ARGB result in the same row. No surface survives the call. `@transition_matrix` formerly dispatched 118 rows for 52 writable rows. Eight cases check every output pixel, clipping, opacity, reversed bands and shifted copies. The separate PC kernel comparison matched 160 generated inputs. Keep the independent checks on the following scene and both films.

**Evidence limits.** Diagnostic Azahar builds use `PORT_FRAME_TRACE` and per-frame profiling in the peak runs. The mean draw times were 3.155 and 1.661 ms. There were 1,372 and 399 draws over 8 ms. On the PC, 263 stage and 263 top-screen samples matched the earlier build with the same assets before the matrix change. These samples do not cover every frame, Flash Player, hardware timing, audio or input parity. Concurrent edits and scheduling prevent a controlled attribution across builds.

**Review snapshot.** Revision `16b1ea9395bd81c1d8e9e5111f344abefedbaa39` with working changes, 1,589 source files and 278,763 lines, digest `56ea0b1c1e9d77fc66be341496c8f0256702a2b20a0da09ab0ac14e98c3db93f`. The change from the preceding scan is confined to `flash/filters.c`. Separate Stage3D changes since the peak runs are outside the scope of these checks.

**Full replay after the CPU change.** Waterlollies `88afd888` measured 41 ms at 7440. Six calls at the matrix entry totalled just 59 µs. The previous single expensive call did not recur. This run cannot quantify the CPU change. The worst draw moved to 7171, with 5,184 KiB uploaded across a frame with 99 commands. Although the longest gap fell to 278 ms, six intervals reached 200 ms, up from four. The two adjacent long gaps remain. Do not promote this as a playback win. Reproduce both paths with the same build, recording the reason a filter stayed on the GPU or fell back, then compare the same input rectangle on the CPU. The existing stage-colour exception already protects some large matrices after eight still frames. Verify surface eligibility and refusals before expanding it.

**Prowlies `13adddf4`.** The maximum gap increased from 285 to 302 ms at 9530. The two counts stayed at 31 and 2. The detailed line covers 269 ms of work, a different interval. The 30 tagged lookups opened files. Their last hints were expired for 18, superseded for 11 and refused for one. All 18 expiry events were at 9459, 71 frames before consumption. The associated lookups totalled 106,901 µs including child calls. The worker history before the window is unknown. At 7537 game work rose from 158 to 242 ms while GPU playback went from 88 to 11 ms. Fewer reads alone do not establish a win. Both comparisons failed `--check-peaks`. They used different capture modes and builds, so they flag regressions for reproduction without identifying a causal change.

Both host films completed. The new build matched all 526 sampled PNGs against the previous build, 263 stage and 263 top-screen images including the final samples. This tests regression against that build, with no independent Flash reference. Both diagnostic programs were built with identical Stage3D source (`9703d0d3` prefix). Later independent edits are outside these runs. Neither film passed the 100 ms gap check. The table records one full run per build. The three paired repeats required by §6.2 are outstanding.

### 5.5 Repeated imminent demand at fixed capacity

The queue and the timeline changes in §4.3 passed the focused renewal cases. One trial grew each character by two counters. In Waterlollies it changed 16 of 296 host PNG samples. The first difference in the random sequence appeared at step 105 with a matching clock. Discard that layout. The cause of the sequence change remains uncertain. Reusing the existing fields restored all 526 sampled PC images against the matrix build (every 100 frames plus the final frame, top and stage). This is a regression check against that build.

| Diagnostic Azahar build | Intervals | ≥100 / ≥200 ms, previous → current | Longest interval, ms | Draws >8 ms | Maximum draw, ms |
| --- | ---: | --- | --- | --- | --- |
| Prowlies `567fc3bb` | 11,340 | 31 / 2 → 27 / 2 | 302 → 279 at 9530 | 417 → 407 | 157 → 136.09 |
| Waterlollies `a501086b` | 14,700 | 58 / 6 → 56 / 4 | 278 → 234 at 5171 | 1,426 → 1,340 | 188.70 → 116.70 |

Both detailed trace pairs decoded without loss. At 9530 all 30 tagged requests still opened files. The same 18 expired at 9459 (104,158 µs inclusive in the later lookups), 11 were superseded and one was refused. At 7440 collection took 19,865 µs and six filter entries took 104 µs outside children. The 5171 game call went from 8 to 182 ms, including 11 ms of file work in the new run. The Prowlies window ending at 8160 went from 27.28 to 95.32 ms maximum draw. Both peak comparisons and both 100 ms gates failed. Repeat these windows before attributing the changes. Each build had one full run at 64 MB and 100% speed. Other runtime changes and scheduling preclude a causal comparison.

**AVM1 boundary.** [tell_places](../as3/avm1.c#L5903) checks an ID bit before [movie_soon](../platform/flash/flash_port.c#L63) can reach `SwfCharacter`. [Two bitmaps](../as3/avm1.h#L137) keep speculation and imminent placements separate until the [periodic reset](../as3/avm1.c#L7448) at 500 advances. In an isolated host replay, IDs 2794, 2795 and 2802 were announced at host step 9393, requested at 9443, suppressed at 9453 and requested again at 9503. The two placement records were 60 timeline frames apart (10075 and 10135). All 230 host PNGs matched. This establishes suppression on PC. The mapping to individual Azahar opens is unproven. Before changing this policy, reproduce a 60-frame revisit with the real callback, a nested cycle, a stopped clip and a speculative repeat. Preserve the once-only callback contract in [avm1_ahead](../tools/as2c/tests/c/checks_avm1_places.c#L607) for existing clients. Test renewal for consumers that explicitly accept it. Measure the number of forwarded requests, actual handoffs and opens at fixed capacities.

**Review.** `16b1ea9395bd81c1d8e9e5111f344abefedbaa39` with working changes, 1,590 source files, 279,249 lines, digest `bd83c7ab9487dc6d300f5d94f53298a78917fe019be36ef361a00a127dd74dd2`. Eight source changes since the priority review cover the queue, timeline bridge, decoder and tests.

## 6. How to decide whether playback improved

### 6.1 Focused checks

Run from the engine root with explicit `--check` prefixes. Keep empty selections invalid. Preserve [the transition checks](../tools/as2c/tests/c/checks_transitions.c). The [PC and web implementation](../flash/readahead.c#L667) uses ordinary file open and close. It does not run the 3DS queue. Host image tests and Python source checks therefore cannot establish threaded expiry, cancellation or blocking time. The [pthread fixture](../tools/tests/readahead/worker.c) exercises actual queue code with controlled decoding. It cannot measure 3DS scheduling.

For §4.5 also preserve the [heap and exhaustion checks](../tools/as2c/tests/c/checks_gc.c) and [page selection](../tools/as2c/tests/c/checks_masks.c#L465). The commands below run existing checks. The replay tool checks supplied histories in a single bank. Complete game allocation histories, cross-queue admission and a suballocator remain unverified. Add a failing focused case before a runtime fix and keep it after the change.

```powershell
python tools/as2c/tests/run_tests.py --check transition_ --check soon_ --check frame_pace --check bitmap_matrix --check vram_shift
python tools/as2c/tests/run_tests.py --check never_full --check heap_region --check gc_tight --check gc_pool_holes --check joined --check tile_thrift --check surface_reused --check one_page --check mem_largest
python tools/as2c/tests/run_tests.py --check gpu_samples --check scene_again --check canvas_read --check store_rows --check avm1_ahead
python tools/as2c/tests/run_tests.py --check bitmap_filter_swap --check bitmap_mask_swap --check pack_fit --check pack_no_fit
python -B -m unittest tools.tests.test_runtime_log tools.tests.test_gpu_frame_start tools.tests.test_compare_pictures
python -B -m unittest tools.tests.test_frame_trace tools.tests.test_trace_export tools.tests.test_probe_history tools.tests.test_readahead tools.tests.test_memory_replay tools.tests.test_run_selection
```

### 6.2 Timing pass

Regenerate affected ActionScript builds and verify the PC reference first. Compare at least three paired fresh launches of each film, alternating build order with identical inputs, emulator settings, cache policy and audio. Use `realtime 1`, `--mode 64 --speed 100 --every 0` and complete playback. Record build identifiers and keep all runs, including the slowest. Check log continuity, final frame, interval count and sound drift. Report startup separately.

Use the actual log paths with the [log analyzer](../tools/runtime_log.py). The 100 ms threshold is a target and the current results still fail it.

```powershell
python tools/runtime_log.py summary Waterlollies.log --check-gaps 14700 100
python tools/runtime_log.py summary Prowlies.log --check-gaps 11340 100
python tools/runtime_log.py compare before/Waterlollies.log after/Waterlollies.log --check-peaks
python tools/runtime_log.py compare before/Prowlies.log after/Prowlies.log --check-peaks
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
