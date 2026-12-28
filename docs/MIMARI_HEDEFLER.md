# FlashPorter architecture goals

**28 December 2026 · Engineering plan for the shared runtime**

The first priority is to keep a film or game moving through a scene change at its own Flash frame rate. Track the longest wait for a new frame, how often it happens and whether several waits occur together. Keep 8 ms as a long-term target for drawing. At 25 fps the whole frame has 40 ms and at 32 fps it has 31.25 ms. Input, scripts, audio, resource preparation and presentation share that time.

**Next change.** Trace the lifetime of a requested image from its first prediction to its first draw. Start with late file reads, unexpected evictions and failed allocations. Use the trace to decide which work can move earlier.

**Reading guide.** Section 4 maps each problem to its design. Section 5 gives the implementation order, prerequisites and regression tests for all eleven systems. Section 6 defines how to measure playback.

## 1. What the measurements establish

Two complete, scripted Azahar replays per build, one per title, at 64 MB and 100% speed with `realtime 1`. The comparison uses the same isolated engine tree and inputs before and after the changes. These are individual runs. Use them to locate expensive transitions. Repeat them before drawing conclusions about variance or hardware.

| Metric, earlier → latest | Waterlollies | Prowlies at the River |
| --- | ---: | ---: |
| Complete intervals | 14,700 | 11,340 |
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

See the [trial log](../audit/DENENENLER.md), [open issues](../audit/OPEN_WORK.md) and [runtime log guide](../audit/RUNTIME_LOG.md). These measurements cover two films in Azahar. Other games and physical devices still need validation. The trial log confirms the interval and gap counts, the peak gaps, frame 4811 and the 7537 file and GPU times. The percentiles, the latest busiest 10 s, the peak draws, the 2704 figures, the earlier 7537 gap, the 7683 game time and upload and the two worst mismatch frames are recorded only here. The raw logs are not in the repository, so keep them with the next replay.

## 2. Existing architecture and constraints

### 2.1 Ownership across the engine

| Layer | Current responsibility | Constraint for changes |
| --- | --- | --- |
| [Timeline exporter](../tools/swftimeline/export_timeline.py) | Produces shared timeline and image data | Derive hints from content. Keep game names and specific frame numbers out of decisions. |
| [SwfClip](../tools/as2c/lib/flash/display/SwfClip.as), [SwfCharacter](../tools/as2c/lib/flash/display/SwfCharacter.as) | Look ahead up to 50 frames, extending the range by at most four per played frame. A jump restarts it. Predict nested placements and reduced grids. | Playback determines the actual object, transform and visible cells. The lookahead is a prediction. |
| [AVM1 player](../as3/avm1.c) | `look_ahead` also covers 50 frames, but names all of them at the first played frame and one new frame after that. `tell_likely` names the next scene of a clip that stands still. | It feeds the same image queue. A change to the queue has to serve both players. |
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

Add a bounded request table shared by the timeline, file worker, bitmap cache and renderer. Each stage retains ownership of its own storage. The table connects their decisions and accounts for outstanding work. Today each stage has a list of its own, keyed by file path or picture name: the worker's `Slot` states, `soonList` and the two `Prepared` strips. None records a consumer, a deadline or a playback epoch. Ordinary games can submit the same requests from a known asset dependency or a repeated draw without a timeline index.

- **Identity.** Key the source by asset and content generation. Key each derivative by the inputs that affect its pixels, including grid level, cell, format, scale, sampling and alpha handling. Share a source read across variants. Merge equivalent requests and promote the earliest live deadline.
- **Consumers.** Record the clip instance, playback epoch, first required frame, expected last use and confidence for each consumer. On seek, branch or restart, detach obsolete consumers. Keep shared work if another consumer still needs it. Track playback changes separately from bitmap mutation and cache eviction.
- **Publication.** Move through predicted → queued → reading → decoded → converted → resident. Skip stages only on a validated hit. Before publishing, recheck the generation, destination and remaining consumers. A partial texture stays private. Cancelled and failed jobs release reservations exactly once. Allow retry on real demand. Retire live resources after the last CPU reference and GPU completion.
- **Miss.** The current display list is authoritative. Promote work in flight, take over unstarted work when safe or use the existing correct synchronous path. Record the blocking reason and time. Never drop a layer, lower quality, skip script execution, delay input or insert a loading pause to make a metric look better.

**Example.** Suppose a transition needs 150 ms of divisible preparation over 50 earlier frames. That requires 3 ms per frame on average. Work backwards from first use to reserve time for conversion, upload and any required GPU synchronization, then derive the latest safe read start. Check that old and new scenes fit together. If the job cannot fit, report the deficit as time, bytes or contiguous space. Moving the same stall to an earlier frame fails the goal.

## 4. Eleven architecture changes for games and films

These are proposals. Each heading names a subsystem in the rollout order of section 5. The examples below are observations from the trial log and open issues in section 1. They identify workloads to reproduce. Their timings belong to different builds. **In the tree** marks the part of a design that main already has. Extend it instead of building a second one.

The exporter supplies possible future uses. AVM1, AS3 and the live display list supply actual demand. Both feed the same resource manager. It requests memory and schedules jobs. The scene graph selects what needs updating. The render graph preserves the order in which results become visible. The frame loop budgets optional work and the profiler observes every handoff. A game without an exported timeline still uses the other systems.

### 4.1 Performance profiler and regression reports

**Problem.** At Prowlies 7537, GPU time improved while the interval grew. A frame total cannot tell whether the CPU was decoding an image, waiting for a worker or reconstructing a resource evicted a frame earlier.

**Design.** Add fixed-size event buffers to the frame loop, worker and renderer. Record monotonic time, frame, thread, request, generation, parent operation, byte count and reason. Correlate script, collection, allocation, decode, conversion, submission and completion. Use per-thread spans to separate work from waits and show which dependency delayed presentation. Record unknown causes and dropped records explicitly. Never infer a device execution time from a CPU wait alone.

**In the tree.** `runtime.log` has every submission interval, slow frames split into safe point, game and GPU play, collector phases, uploads, worker and strip counters and the largest free video memory block per bank. No line names a request, an eviction or the reason for a wait.

Use numeric IDs and preallocated storage on the hot path. Export after playback or at a controlled diagnostic point. Extend [runtime_log.py](../tools/runtime_log.py) to report each slow interval with the blocking request, its previous eviction and the earliest point it could have started. Compare tracing on and off before using a profile as a timing baseline.

### 4.2 Dirty flags and generation tracking

**Problem.** A translation can trigger repeated geometry work. Conversely, editing a shared bitmap through an alias can leave an apparently unchanged object with stale cached pixels. SM63 showed the value of reusing stable shape rows. The engine has two ways to decide when reuse is correct, and they do not share their answer.

**In the tree.** Writes to a display object's place or content are logged by `as3_shown`. `DisplayObject` turns the log into two stamps, `_movedAt` and `_insideAt`, so hit boxes and container outlines survive a pure translation. Filtered, masked and run pictures use `sigOf` instead. It walks the subtree at every draw and mixes what it finds into one floating-point number. Change counts alone cannot tell two objects apart that were changed equally often, so the number also holds which bitmap, drawing or text it is (`T_KeptPicture`).

**Design.** Extend the existing bitmap generation in `BITMAP_WRITTEN` and the two display stamps. Pair a generation with the bitmap's `serial`, as `sigOf` does. Track local transform, geometry, content, filter and child-list revisions separately in the display layer. A flag schedules pending work. A revision identifies the value a cache consumed. Store only the revisions needed by each cache and measure the cost on small objects before expanding object layouts.

| Change | Recompute | Keep if still valid |
| --- | --- | --- |
| Parent moves | World transforms, affected bounds and clipping | Local geometry and source pixels |
| Pixel edit or shared mask mutation | Affected regions and every dependent result | Unrelated branches and source assets |
| Reparent, reorder or remove | Old and new ancestor bounds, composition and hit order | Independent decoded resources |

Route script setters, timeline placement, native writes and shared views through the same invalidation rules. A reused ID, counter wrap or unobservable write invalidates affected entries conservatively. Compare against full recomputation before letting a cache skip work.

### 4.3 Resource manager and asynchronous jobs

**Problem.** Lume once reloaded an entire room because the visible set exceeded a fixed tile count. A file queue cannot see that a decoded image is expensive to reconstruct or still referenced by a recorded draw.

**Design.** Implement the contract in section 3 first in observation mode. Expose request, promote, acquire, release and cancel operations to both runtimes. Each entry tracks next use, last access, consumers, pins, bytes by memory domain and measured rebuild cost. Protect current draws first. Among eligible victims prefer distant, cheap-to-reconstruct entries that release space in the required domain. Record the reason for every eviction and measure requests rebuilt soon afterwards.

Workers consume immutable job descriptions and produce private buffers. Publish completions through a bounded queue. Only the owning thread changes live Flash objects. A worker must never wait on the renderer while the renderer waits on that worker. Use the same state transitions for a serial fallback.

The file worker has 96 slots, a 2 MiB ready-data policy, a 1 MiB file eligibility limit and a retention interval of 45 passes of the screen loop. `aheadTick` runs once per pass, not once per Flash frame. At 60 Hz that is 0.75 s, about 19 frames of a 25 fps film, while a 50-frame prediction reaches 2 s ahead. The image queue has 192 entries. Imminent ones expire after 64 Flash frames when the queue or its memory is full and after 3,600 otherwise. Each call of `Embed_readAhead` asks the worker for the next six unread images and so refreshes them. Frames whose predecessor took a third of the period or more make no such call. A long busy stretch can therefore drop files that are still needed. Test that sequence before blaming it for a particular miss. Increasing all limits would also increase peak memory.

**In the tree.** The worker reads and unpacks outside its lock, takes a more urgent priority for a file already queued, can cancel a read and gives each buffer to the cache once. The 2 MiB limit is checked before a read and charged after it, so one unpacked file can exceed it. A full slot table drops the entry that has gone unwanted longest, whatever its priority.

Serve current demand first. Rank remaining reads by time left after estimated downstream work. Refresh deadlines as the window advances. Reserve decoded bytes before admission. On a full queue displace distant speculation first. Trace ineligible, unpredicted, rejected, queued, in-flight, expired and evicted misses separately.

### 4.4 Dependency graph for scenes and dynamic assets

**Problem.** Reading the next image alone may leave its mask, child clip or filtered surface unprepared. In a game the next room can change on the last input event.

**Design.** Represent clip placements, images, masks, filters and sound data as dependencies with first-use windows. Share repeated nodes by asset identity. Label mandatory and speculative edges separately. A sound dependency can request data only. Playback and events remain under script control. A branch change removes obsolete edges without cancelling shared assets.

`timeline.bin` already carries a version and each frame's placements, but no use windows. Generate a compact, versioned index of first and last uses, nested placements, masks, filter margins and candidate grid cells. Walk persistent placements and bound cycles. Stop at uncertain script-controlled branches. Stream the next windows from the index. Validate the content hash and fall back to runtime prediction on missing or stale data.

First compare predictions with the actual draws without changing scheduling. Measure missed dependencies, unused bytes and lead time by resource type. Reconcile the predicted transform and clip with the live display list before selecting a variant. In an interactive scene, cancel predictions for paths the player left and protect the new visible set immediately.

### 4.5 Memory allocation by lifetime and domain

**Problem.** A transition can have enough free memory in total and still fail to fit the next surface. Long-lived textures interleaved with scratch buffers make the largest free block unpredictable. In Battle Panic a single event also generated a large set of images. No allocator can make an unbounded live set fit.

**Design.** Use the existing pools in [as3gc.c](../as3/as3gc.c) for managed objects. Instrument allocation size, alignment, lifetime and failure reason before changing a size class. Introduce each native allocator separately and replay the same trace against the old policy.

**In the tree.** Filter surfaces come from a pool of size buckets (`filterPool`). Small pictures share texture pages. Freed textures wait for the next GPU frame and targets for two. `VramShift_run` closes holes between surfaces, `linear_compact` rebuilds scattered textures, `textures_sink` moves still ones to video memory and `surfaces_promised` reserves the surfaces of 256 KiB or more that a frame will draw. `BitmapData_packIdle` packs at the safe point within a pixel budget. The largest free block is found by probing, for the log and after a failure, not tracked.

| Allocation | Policy | Safe reuse point |
| --- | --- | --- |
| Frequent small native records | Slabs with size classes derived from traces | Owner returns a slot. Empty slabs can be returned. |
| Frame-local calculations | Frame arena for temporary values that cannot escape | All CPU consumers have finished. Never store asynchronous pointers here. |
| Conversion and transfer scratch | Bounded ring with completion tokens | Last worker and transfer complete. Defer speculation if the ring is full. |
| Texture and intermediate surfaces | Capped pool by dimensions, format, alignment and usage | Last reader and GPU complete. Clear any data the next owner could observe. |
| Large blocks and VRAM | Track aligned free spans per bank. Merge adjacent spans where supported. | Reuse only after release. Keep pinned addresses stable. |

Track heap, linear memory and each VRAM bank separately. For each domain report live bytes, pinned bytes within that total, unused reservations, total free space and the largest aligned free block. Simulate the overlap of the outgoing scene, incoming scene and temporary work before admitting a job. Two separate 64 KiB holes cannot hold a contiguous 128 KiB surface.

Derive reusable page sizes and pool caps from allocation traces. Recycle short-lived conversion buffers in a bounded ring after the last reader finishes. Return unused capacity under pressure. Preserve space for gameplay allocations. For variable surfaces, prefer a compatible idle block that leaves larger spans intact. Keep the current large-surface guard while testing. The earlier 64 KiB reservation experiment removed a warning but made Prowlies 4080 slower.

Reclaim finished scratch, abandoned requests, distant predictions and then unpinned reconstructible cache entries. Bound attempts per frame and back off after a failed reservation. Move packing to safe points in bounded steps. Keep emergency recovery available until allocation replay proves the new path safe. Count every emergency on the draw path as an unresolved stall risk.

### 4.6 CPU and GPU residency and incremental uploads

**Problem.** A small edit can trigger a full canvas transfer. A queued draw followed by a write and a read in the same frame can also expose the wrong revision. Lower transfer volume alone cannot fix the ordering error.

**Design.** Keep the three `cpuState` values in section 2.4. Track pending transfers separately by source revision, region and completion token. After a GPU write, sample the GPU copy directly when allowed. For a CPU read, resolve preceding writes in command order and fetch the required current pixels. Preserve a snapshot for earlier consumers before destructive writes. If an exact mid-frame read cannot be served, select the ordered software path before recording the affected sequence.

**In the tree.** A CPU bitmap's texture receives only its changed tiles (`BitmapData_changedSince`). `Gpu_sourceWritten` keeps a copy for draws recorded before a write. `canvas_write` still reads back and sends the whole canvas. [Open issues](../audit/OPEN_WORK.md) lists the rare read that gets the picture from before a draw.

Extend the existing changed-tile path and `canvas_write`. Merge dirty rectangles, expand to tile and sampling boundaries and compare expected partial and full costs. Unknown coverage forces a full update. Clear only regions confirmed uploaded for the matching revision. Check readback values as well as final screenshots.

Extend the strip path one format at a time. Conversion at first use already splits large pages into two tile-aligned bands (`TileJob_run`), but the frame waits for both. For work ahead of use, split CPU conversion into disjoint tile-aligned bands with immutable sources and reserved scratch space. Yield between bands when visible work arrives. Keep cache flushes, GPU commands and final publication on the rendering thread. Bound pending upload bytes separately from CPU scratch. Measure worker join time, transfer time and first-use waits individually.

Verify each variant byte for byte against the serial path, including edge tiles, clipping, transparency and reduced pages. Recheck mappings after eviction. If a conversion cannot be interrupted safely, estimate its whole cost before starting it as background work.

### 4.7 Frame budget scheduler

**Problem.** Reads, uploads and collection can each appear affordable in isolation yet overrun a frame together. Uncontrolled catch-up work can move a pause into the next scene.

**Design.** Give the frame loop a common queue of optional chunks with estimated duration, earliest use, resource requirements and cancellation point. Run required input, script, audio and visible work in the original order. Admit only jobs with satisfied prerequisites. Break ties by least spare time, then age. Reserve progress for memory safety. Promote indispensable collection to mandatory work and report the overrun when necessary.

The current loop checks the previous game time against one third of the frame period and the elapsed safe-point time against 4 ms before GPU preparation. The first check also gates `Embed_readAhead`, so busy frames request no upcoming files either. The collector paces its own marking, with a limit of 8 ms a step, and knows nothing of the other two. A quiet frame can precede a cut. Estimate the next submission deadline from the playback clock and measure elapsed work with a monotonic timer.

> Optional time = max(0, time to submission − estimated remaining mandatory work − safety margin)

Estimate remaining mandatory work from recent high percentiles by stage and scene complexity. Start conservatively without history. Avoid counting nested work twice. Before every optional chunk recheck time, memory, queue depth and upload bytes. Stop when any limit is reached. After an overrun reduce speculation, record the cause and recompute deadlines. Never accumulate unused time as credit for a later burst. Preserve audio sync, input polling and script order.

At 30 fps the period is about 33.3 ms. If 12 ms have elapsed, 13 ms of mandatory work remain and the margin is 4 ms, at most 4.3 ms are available. A non-interruptible 5 ms conversion must wait unless required now. This example sets no fixed quotas for other games.

### 4.8 Incremental scene graph

**Problem.** A single moving sprite can cause repeated traversal of stable siblings. An off-stage clip can retain images or continue receiving events. Visibility, reachability and playback state have different meanings in Flash.

**In the tree.** Containers keep the outline of their content and of the children that stand still. `getObjectsUnderPoint` skips branches whose box misses the point. `SwfClip` draws a run of unchanged children as one picture. Drawing still walks the rest of the visible tree in every frame.

**Design.** Start at [DisplayObjectContainer](../tools/as2c/lib/flash/display/DisplayObjectContainer.as) and [MovieClip](../tools/as2c/lib/flash/display/MovieClip.as). Deduplicate changed roots. Update world transforms from parent to child, then aggregate bounds from child to parent. Track mask dependencies across branches. Invalidate both previous and new screen extents on a move. Reuse local draw commands only if revisions, ordering and render context agree.

Flush pending changes before synchronous bounds, coordinate or hit queries. A spatial index can narrow hit candidates after profiling, but must preserve depth order and exact masked tests. Keep timeline events, listener lifetimes and script execution independent of culling. Fall back to a full traversal on unknown dependencies or when updating most nodes costs more than rebuilding.

### 4.9 Render graph and filter reuse

**Problem.** Happy Wheels repeated blur work across strips. Waterlollies showed a costly pair of shadows. Both have since been reduced: `bigBlur` blurs an object once for all strips, and large blurs and shadows run in two bands. Executing each draw independently still hides shared inputs, required ordering and the last use of temporary surfaces.

**Design.** Build a bounded list of passes from the existing recorder in [flash/gpu.c](../flash/gpu.c). Declare each pass’s input revisions, destination, write bounds, required margins and dependencies. For a masked shadow, resolve the source and mask in Flash order, compute the required alpha coverage, blur it, apply the shadow parameters and composite at the original depth. Derive the actual sequence from the recorded operations. Other filter chains can require another order.

Preserve read-after-write, write-after-read and write-after-write ordering. Destination-dependent blending, readback and uncertain aliases require ordering barriers. Reuse intermediate storage only for non-overlapping lifetimes after completion. Parallelize independent CPU passes first. Fuse passes or move work to the GPU only after testing rounding, premultiplied alpha and clipping. Keep an ordered replay path for unsupported chains or graph overflow.

Audit the existing `_filterKey`, `_filterSrcKey` and `_filterLocKey` in [DisplayObject](../tools/as2c/lib/flash/display/DisplayObject.as). All three are built on `sigOf` (section 4.2). Capture the source subtree and mask generations, filter chain and parameters, bounds, pixel alignment, transform, scale, clip, colour and blend dependencies. Include destination state if the result depends on it. Bypass reuse for untracked mutations or live readback. Charge retained surfaces to the same memory budget as textures.

The [trial log](../audit/DENENENLER.md) records that faster approximate blurs were declined because they moved the pixels away from Flash Player 32.

For a cache miss, split only operations with known input margins, as `blur_bands` does. Give each band the neighbouring pixels required by all passes. Compare shadows, blur edges, transparent pixels and masks with serial output. A moving child or changed mask must invalidate the result before the next draw, even if the parent did not move.

### 4.10 Allocation-aware garbage collection

**Problem.** A burst of temporary objects can trigger collection at the same time as image preparation. Repeating a collection that recovered little space can add a pause without satisfying a native texture allocation.

**Design.** The collector already has young objects, minor collections, incremental marking and lazy sweeping. It also paces its marking by free memory and by what a frame allocates, and begins earlier after memory ran short. The frame loop waits longer after a forced collection that freed little. Collector changes are held back in the [trial log](../audit/DENENENLER.md) until the rare lost pages at 64 MB are explained, so begin with measurements. Measure allocations since the previous safe point, survival, reclaimed bytes, dirty cards, marking backlog and pause duration by phase. Feed these estimates to the scheduler. Bound interruptible marking and sweep work, estimate indivisible phases as a whole and retain emergency collection when safety requires it.

Identify which allocator failed before asking the collector for space. A fragmented VRAM bank requires renderer action. Keep managed references rooted across pending jobs and release them on completion or cancellation at a safe point. Preserve write barriers, weak references, finalizer ordering and AVM1 and AS3 reachability. Keep the collector independent of Flash by exposing counters and a work allowance through the runtime.

### 4.11 Typed intermediate representation and specialization

**Problem.** In the recorded SM63 profile, script time was spread over many functions. The largest accounted for about 6% of the work. Repeated dynamic lookup, indexing and conversion across the generated program are candidates to measure.

**Design.** Build on [emit_types.py](../tools/as2c/emit_types.py), [emit_expressions.py](../tools/as2c/emit_expressions.py) and the migration in section 2.5. Carry the receiver type, nullability, element type, evaluation order, side effects and reference-store obligations on typed nodes. A field of a typed receiver is already a direct C access and an untyped one remembers its last class per site (`As3DynSite`). `Vector.<T>` types its reads, but its items live in the same `As3List` as those of an `Array`. Only pure number loops read the list directly (`hoist_num_lists`, a text pass). `E` in [emit_base.py](../tools/as2c/emit_base.py) carries the AS3 type, C type and kind of an expression, not nullability, order or effects. Start with field reads whose receiver type can be proven, then vector indexing, guarded calls and writes. For each site report the proof or why dynamic dispatch remains necessary.

For `enemies[i].x += speed`, evaluate the receiver and index once, as `stable_target` does now. Direct access requires a proven layout and field semantics. Preserve bounds, null errors, numeric coercion, getters, setters and overrides. Use the generic operation when evidence is insufficient, including mixed arrays, dynamic properties and AVM1 prototype changes. Test AVM1 separately before applying any equivalent specialization there. Compare generated code size and memory as well as script time.

## 5. Implementation order and regression tests

Use the numbered rows as the default integration order. The dependency column lists the earlier steps whose behavior the change relies on. Section 4 uses the same numbers. Prepare isolated tests in advance. Introduce one policy at a time, keep an internal switch for comparisons and retain the previous safe path until the evidence in the last column and section 6 passes.

**First delivery, steps 1–4.** Trace real demand and prove identity before changing which resources are requested. Run predictions without affecting playback. Test asynchronous jobs with fixed caps. Keep new speculative scheduling disabled by default until step 7. The read-ahead and strip preparation in main stay as the baseline.

**Transition work, steps 5–7.** Establish which allocations can coexist, then prove which copies are current, then enable optional jobs under one budget. Compare each policy independently on the complete films.

**Recurring costs, steps 8–11.** Reduce scene and rendering work before retuning collection against the new allocation pattern. Integrate compiler changes last so a changed program does not obscure runtime comparisons. Compiler fixtures and profiling can begin at step 1.

| Step | Problem → change | Depends on | Test and acceptance evidence |
| --- | --- | --- | --- |
| 1 | Unexplained pauses → profiler | — | Correlate prediction, queue, read, decode, allocation, eviction, upload, draw and retirement by request and frame. Report lost records and tracing overhead. Explain each blocking read at 7537 and compare 4811 with 7683. |
| 2 | Stale results or redundant work → versioned invalidation | 1 | Move a parent, edit a shared bitmap, replace a mask, reuse an ID and force wraparound. Compare with full recomputation. A pure translation must keep valid local geometry. |
| 3 | Duplicate or late loads → resource manager and file jobs | 1, 2 | Exercise the 45-pass expiry against the 50-frame lookahead, saturation, promotion, duplicate consumers, stale completion, failed decode and retry. Verify one buffer owner and bounded memory after repeated cuts. |
| 4 | Missing scene inputs → dependency index and live hints | 3 | Replay nested loops, seeks, restart, a scripted branch and an absent index. Match the original event, input and sound sequence. Record prediction coverage without altering draws. |
| 5 | Allocation failures → pools and reservations | 1, 3 | Replay fragmented banks, alternating large and small surfaces, pinned pages and a delayed GPU completion. Reproduce the allocation sequence at 7440. No live overwrite, leaked reservation or retry loop. |
| 6 | Redundant transfers and stale reads → residency and strips | 2, 3, 5 | Force cancellation between strips, mutation before publication, worker off/on and a cold cache. Require identical pixels and no stale result. Recheck 2704, 4080, 4811, 7537 and 7683 with surrounding frames. Exercise draw, write, scroll and read in one frame. Verify exact pixels and fewer transferred bytes for a small edit. |
| 7 | Bursts of optional work → frame scheduler | 1, 3–6 | Simulate a clock jump, an expensive frame following a cheap one, overload and recovery. Verify mandatory work runs, queues remain bounded and optional work resumes without a burst. |
| 8 | Excess traversal → incremental scene graph | 1, 2 | Move one child in a large static tree, reparent it and query a masked hit immediately. Match full traversal for bounds, hits, events and pixels. Count nodes visited and rebuilt. |
| 9 | Repeated effects → ordered render passes | 2, 5, 6, 8 | Replay nested masks, two shadows, translucent edges, target changes and forced overflow. Compare serial pixels, pass count and peak scratch. Mutating an input must invalidate the next result. |
| 10 | Collection spikes → allocation-aware pacing | 1, 5, 7 | Stress short-lived allocations, old-to-young writes, weak listeners and cancelled jobs. Compare survivors, finalizers, peak heap and longest pause. Reject deferred growth across repeated scene changes. |
| 11 | Repeated dynamic operations → typed specialization | 1, 10 for reference stores | Compare generic and specialized output for mixed arrays, overrides, nulls, exceptions, side effects and collection under stress. Check emitted C, traces, code size, script time and Flash behavior. |

**Rollback.** Reproduce each failure with the old and new paths under identical inputs. Disable the failing policy and its dependents if behavior differs, memory grows without a bound or a repeatable stall worsens. Save the smallest reproducer and the full trace. An optimization is complete only when the target cost falls without moving the delay elsewhere.

## 6. How to decide whether playback improved

### 6.1 Focused checks

Run from the engine root. Use explicit `--check` prefixes in PowerShell. Keep an empty selection an error. Extend the [transition checks](../tools/as2c/tests/c/checks_transitions.c) and the log and image tests for the new failure cases in section 5. These commands cover existing checks only. The file worker is compiled for the 3DS alone and every call to it is empty on the PC, so no check here runs its slots, limits or expiry. Step 3 needs a host build of it first.

```powershell
python tools/as2c/tests/run_tests.py --check transition_ --check soon_ --check frame_pace --check bitmap_matrix --check vram_shift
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
