# FlashPorter architecture goals

**30 December 2026 · Engineering plan for the shared runtime**

**Priority.** Keep scene changes moving at the original Flash rate. Reduce gaps ≥200 ms first, then ≥100 ms. Track 8 ms separately as a long-term draw target. Both films still fail the playback checks. Latest peak gaps were 267 ms in Prowlies and 241 ms in Waterlollies (§5.11).

## 1. Current work

**Why stalls remain.** We optimized individual operations before checking whether their results were needed on that frame. A preload can displace a ready page. Packing can consume time before any memory becomes reusable. At Prowlies 9530, removing 18 reopens still left 130 ms of GPU playback. At Waterlollies 7683, filters took 88.8 ms and the frame uploaded 2,068 KB. Whether any filter or upload repeated unchanged work remains open.

**Start with file reads at Prowlies 7537.** The last run logged 127 ms of file work and 88 ms of GPU playback beside a 267 ms gap. Do not add them. The file counter runs from the end of the previous game call to the end of this one, so it includes reads made by the previous frame's drawing. It also counts decoding, fonts and waits for the worker. GPU playback includes waits for the GPU and the screen. An earlier [capture of 7537](../audit/DENENENLER.md#L399) held 157.7 ms of game time with seven opens in fourteen lookups. Identify which requests actually blocked the frame before changing the queue. Use film names and frames only to reproduce the shared engine behavior.

**The two films use different players.** Tests and the trial log show Prowlies in the [AVM1 player](../as3/avm1.c) and Waterlollies in [SwfClip](../tools/as2c/lib/flash/display/SwfClip.as). Confirm it with the `avm1` field of the game parts line, which should be zero in Waterlollies. Both share display objects, filters, the image queue and the renderer. A change in one player cannot move the other film's numbers, so a shared rule needs a case on both paths.

| Order | Decision to check | What would settle it |
| --- | --- | --- |
| 1 · Images (B, C) | Was the page never predicted, refused, still loading, evicted or required for the first time? | Follow the same page, scale and version from notice to first draw. Separate worker reads from synchronous opens. Compare 9530 and 9443. Retest two consumers, a seek and displaced pages at 5452. |
| 2 · Drawing (D, B) | Did the shadow need recomputing? Did its pixels need uploading? | Trace the decision in `DisplayObject.renderFiltered`, where a kept result, a first CPU copy, a bake or the GPU is chosen. A trace of the passes comes too late. Compare Waterlollies 7683 with 8389 only if both took the same path. Repeat unchanged, change one input and read back in three separate runs, since a readback moves a canvas to the CPU. Check source, mask, transform, bounds and parameters. Measure passes and bytes separately. |
| 3 · Memory (F, C) | Could the action free a suitable span in time? | Reproduce the sizes and layout at 5164 and 7859. Record the bank, pins, marking, actual releases, retry result and later reads. Classify with §4.5. |

**What the trace cannot answer yet.** Row 1 would end in “unknown” with today's records (§4.1):

- No event marks a page that was already shown and then dropped, by `SwfCharacter` or by the renderer. “Evicted” and “needed for the first time” look alike.
- An ordinary read does not clear the last queue state. In a host test a page read at frame 100 was still reported as expired at frame 300. The last hint counts only for the first read after it.
- A worker job queued before the window leaves no record, although requests come up to 50 frames ahead.
- The open is timed separately. Reading, inflating and converting are one number.
- Filter events hold a source line and a time. They name no object, input or kept result. Uploads name no asset.

### Five questions for each slow frame (A)

1. **What ran?** Separate the submission gap, game work, draw, file and GPU waits. Count nested time once.
2. **Who requested it and why?** Record the caller, resource version and the decision that selected this path.
3. **Was the work necessary?** Check the previous result and the first input that invalidated it. Identify any ready data displaced and when it was next needed.
4. **Was it due now?** Locate the first reader and the earliest safe start. Check whether optional work delayed a required read, upload or collection.
5. **Where did the cost go?** Compare nearby frames, the next scene and both full films at fixed capacity. Check pixels, sound and input before accepting the change.

**Check for displaced work.** Between the first and last builds Waterlollies 7821 fell from 227 to 44 ms while 7826 rose from 30 to 175 ms. Check draw identity before claiming that the cost moved. Compiler work (E) stays on hold until script cost is measured.

### When to change the architecture

| Evidence from the same request and resource version | Action |
| --- | --- |
| The owner already had enough information but used stale state, discarded needed work or scheduled it too soon. | Reproduce the decision in a failing regression test. Correct it at the existing owner. Keep capacity and unrelated policies fixed. |
| The result was required and current state justified the work. | Measure the unavoidable part separately. Compare the existing fast and fallback paths on equivalent inputs. Optimize only the measured operation. |
| The owner cannot distinguish two cases requiring different decisions. | Show both cases and the missing fact, its producer and lifetime. Check existing stamps, hooks and readers first. Extend the smallest shared interface that can carry the fact. |
| The trace cannot tell these cases apart. | Keep the cause open. Reuse §4.1 instrumentation and fill only the missing observation. Do not change policy on this evidence. |

### Proposals from the source review

These come from reading the engine at `62954d4`. None has been tried on the films. They do not change the order above. For each one the code shows the behavior and leaves its share of the gaps unknown.

| Proposal | What the code does now | What would reject it |
| --- | --- | --- |
| 1. Record three facts before the next capture: page read, page dropped and the last worker outcome. | See the list above. | The new records add measurable time to an ordinary frame, or 7537 can be explained without them. |
| 2. Let requests to the worker, and their renewal, pass the one-third gate. | Only `soon_read` sends predicted pages to the worker, inside `Embed_readAhead`, behind the [gate](../platform/flash/main_3ds.c#L1531). Slots keep ageing on every screen pass. After a slow update the worker is idle when it is needed most. | Requests at the slow frames were already queued in time, or more reads compete with required ones. |
| 3. Run optional work after submission, or in screen passes where no Flash frame is due. | Collection steps, idle packing, `Embed_readAhead` and `Gpu3ds_prefetch` all run [before the due frame](../platform/flash/main_3ds.c#L1525). Below 60 fps the loop has passes without a Flash frame, and none of this work uses them. | The safe point is a small part of the recurring gaps. Input latency, sound feeding or the Old 3DS worker suffers. |
| 4. Compare cache inputs exactly. | `sigOf` folds position, scale and change counts into one weighted sum. Moving a child from (173, 0) to (0, 131) under a filter keeps the sum, and the child stays drawn at its old place [measured on the PC]. | An exact comparison costs more than the draws it saves. The wrong picture still needs a fix. |
| 5. After a failed texture, check whether it fits before the next recovery step. | One failure arms a collection, moves to VRAM, eviction of the largest textures and `linear_compact`. None asks whether the [failed request](../platform/3ds/gpu.c#L783) would fit now. | The steps rarely run together, or one step is never enough. |
| 6. Upload only the written part of a canvas and drop surface passes that nothing reads. | [`canvas_write`](../flash/gpu.c#L2760) records a replacement of the whole canvas for one pixel. A blurred object outside a rectangular mask left 74 surface commands and none on the stage [measured on the PC]. | Neither occurs in the two films. Count both on the PC first. |
| 7. Show a new filtered object from the GPU first and make the CPU copy later, one per frame. | The first draw of a filter with a computable key goes to the CPU, except for the large stage blurs of `stageBlur`. A still mask is made again on the CPU at its ninth equal draw, with no limit per frame. | The trace shows other causes at 7683, such as a refused surface. |
| 8. List exported pictures above the handoff limit. | The exporter allows 1024×512 pixels, 2 MiB unpacked. `Embed_accept` refuses more than 1 MiB, so such a page is read again when it is drawn. | No such file is used near a recurring gap. |

Before proposing a new subsystem, show why the existing owner and a narrower interface correction both fail the same regression case. Record the rejected alternative, affected callers, correctness constraints and rollback. Close a local defect separately from the wider goal.

Use the [source review](../tools/architecture_scan/README.md), [trial log](../audit/DENENENLER.md) and [open issues](../audit/OPEN_WORK.md) before retrying an idea. Record the changed assumption, caller, selected path, competing demand, rejected alternative and the test that could disprove the diagnosis.

## 2. Existing constraints

### 2.1 Shared responsibilities

| Layer | Current responsibility | Constraint for changes |
| --- | --- | --- |
| [Timeline exporter](../tools/swftimeline/export_timeline.py) | Produces shared images, texts and buttons. AS3 placements go to `timeline.bin`. AVM1 placements go to C tables through [avm1c.py](../tools/avm1/avm1c.py). | Derive hints from content. Keep game names and specific frame numbers out of decisions. An index beside `timeline.bin` alone would not reach an AVM1 film. |
| [SwfClip](../tools/as2c/lib/flash/display/SwfClip.as), [SwfCharacter](../tools/as2c/lib/flash/display/SwfCharacter.as) | Look ahead up to 50 frames, extending the range by at most four per played frame. A jump restarts it, so the lead is four frames after a cut and grows by about three per frame. Predict the first frame of nested clips and reduced grids. | Playback determines the actual object, transform and visible cells. The lookahead is a prediction. It does not wrap at the end of a loop, and a stopped AS3 clip predicts nothing. |
| [AVM1 player](../as3/avm1.c) | `look_ahead` also covers 50 frames, but names all of them at the first played frame and one new frame after that. `tell_likely` hints at the next frame with a placement when a clip is stopped. | It feeds the same image queue. A change to the queue has to serve both players. |
| [File worker](../flash/readahead.c), [image cache](../flash/flash.c) | Read and decompress files, then hand off eligible buffers of up to 1 MiB unpacked through `aheadOffer` and `Embed_accept`. Files above 1 MiB on disk are refused by the worker. | On New 3DS hardware the worker has core two, below the pixel helper's priority. On Old 3DS hardware it shares the game's core. File slots, queued image names and decoded buffers have different owners and limits. Charge each live allocation once. The worker also discards ready files for space if they were not requested in the current pass, whatever their priority. |
| [Display list](../flash/gpu.c), [3DS renderer](../platform/3ds/gpu.c) | Record and replay draws. `Gpu3ds_prefetch` can prepare 32-row strips in two slots for eligible 256-square RGBA pages. It runs only where the linear heap is 16 MB or less, as on a 64 MB console, only for the first page of a picture and never for pages drawn at reduced size. | `flash/gpu.c` decides which bitmap gets, keeps or loses a surface. The renderer allocates and retires. Preparation needs eight Flash frames per page, so it cannot cover a cut that needs many pages. |
| [Stage3D](../platform/3ds/stage3d_pica.inc) | Allocates, converts and frees its own textures, buffers and targets, mostly during ActionScript draw calls. | It shares linear memory and VRAM with the 2D renderer. The recovery steps of §4.5 cannot see or release its blocks, and its work is counted as game time with 0 KB uploaded. The two films do not test it. |
| [Frame loop](../platform/flash/main_3ds.c), [filters](../flash/filters.c), [tile jobs](../platform/common/tilejobs.h) | A helper on New 3DS hardware, also on core two, shares pixel calculations: large texture pages, blurs, smoothed draws and colour matrices. The caller waits for both bands. | Keep the serial fallback. Concurrent work within a frame can still block submission. The file worker, video decoder and sound guard share core two with the helper. Optional work runs before the due frame, so it lengthens that gap. |

### 2.2 Configuration and framework boundaries

[Schema validation](../tools/game_schema.py) warns on unknown top-level fields and rejects unknown keys under `3ds.touch`. Preserve existing ports, hooks and Flixel defaults. Keep engine decisions independent of game names.

### 2.3 API evidence and execution boundaries

The [registry builder](../tools/api_registry/build.py) combines definitions, the missing API inventory, generated reports and test references. Keep `implemented`, `partial`, `stub`, `unsupported` and `platform-limited` distinct in [flash_api.json](../tools/api_registry/flash_api.json), where the `api` test checks that an `implemented` class has a source with its members, not that it has a behavior test. 134 of the 292 implemented classes have none. The [compatibility report](../tools/api_report.py) does not read those statuses yet. It lists the missing API inventory and each game's generated report. Require a behavior test before promoting a stub. Preserve diagnostics for unsupported operations. Prediction must never run ActionScript, dispatch events, start sound, advance random state or trigger saves. Keep the AS3 runtime and collector usable without the Flash layer.

### 2.4 BitmapData state and cache validity

Keep this table aligned with `BitmapData_check` in [flash.c](../flash/flash.c) and the access macros in [flash.h](../flash/flash.h). Test builds always define `FLASH_BITMAP_CHECK`. `--check bitmap_matrix` compares nine operations. `run_tests.py pool` runs `bitmap_check`, which proves that the checker rejects an impossible state.

| State | Invariant or required action |
| --- | --- |
| Storage | Width and height are nonnegative. At most one of `pixels`, `packed` and `viewPixels` is present. ETC1 storage excludes those three and a solid fill. A lazy bitmap can have no CPU buffer, nor can one whose pixels were given back (`away`). With the collector on, every block a bitmap names is still live. |
| Views and ownership | `viewOf` and `viewPixels` agree. `viewPacked` requires a view. Keep referenced storage live. Detach shared storage before mutation. |
| Tracking | Nonzero `pack.slot` and `viewSlot` point back to this bitmap at slot minus one. Moving a list entry also updates its owner. |
| CPU and GPU access | For `gpuAuto`, `cpuState` is 0 for stale, 1 for synchronized or 2 for newer CPU data. Use the existing read, settle, materialize and write paths. Preserve deferred colour transforms and copy-on-write. A write after a command has read state 2 replays the list and sends the whole canvas again. |
| Reuse and disposal | Check identity and generation at publication and use. A recorded draw may still reference a disposed bitmap. Retire its backing store only after its last consumer finishes. |

### 2.5 Compiler maintenance · Adım C

Keep [compiler passes](../tools/as2c/emit_opt.py) unchanged for this investigation. A compiler change could reach the ActionScript of Waterlollies only, since Prowlies uses the AVM1 player. A structural `push_rect` rewrite lost the Level Up! case. An early `conv` replacement caught only one of five Boolean sites and retaining its source broke `T_NullAsLocal`. The emitter now keeps the origin of a read in `E.val`. With it a trial `conv` produced the same C on the whole test corpus. Require matching sites, evaluation order, barriers and behavior before retrying.

Two passes no longer match the text the emitter writes. [`name_search` and `push_numbers`](../tools/as2c/emit.py#L1587) found nothing in 313 calls over the test corpus. Each pass needs a test that it still applies, because output tests cannot notice its absence.

## 3. Goals and evidence

| Goal | Decision the engine must make consistently | Evidence and experiments |
| --- | --- | --- |
| A. Explain a missed frame | Which dependency held up the next submission, and what remains unknown? | §4.1, §4.5, §4.10 |
| B. Share resource lifetimes | Who still needs this version, and when can its storage be reused? | §4.2–4.4, §4.6 |
| C. Schedule work against the next frame | How much optional work can run before required work is due? | §4.3–4.4, §4.7, §4.10 |
| D. Update and draw only what changed | What can be reused while preserving every script read, event and view? | §4.2, §4.6, §4.8–4.9 |
| E. Preserve Flash semantics through compilation | What can the compiler prove and which operations must stay dynamic? | §2.5, §4.11 |
| F. Preserve contiguous memory across scene changes | Which allocation fits now, what would it displace, and when can the space safely return? | §4.5, §4.6, §4.10 |

## 4. Existing mechanisms and lessons

These numbers match the scanner topics. Only §1 sets the work order.

### 4.1 Frame attribution and permanent diagnostics

**Capture and attribution.** The [diagnostic build](../docs/FRAME_TRACE.md) now exports bounded main and file-worker histories at shutdown or terminal freeze. The decoder checks continuity, links actual waits and separates exclusive work from unobserved gaps. The latest image queue state can predate the window and survives an ordinary read (§1). An image tag or path tag is a correlation hint only. Continue to require explicit order and slot for worker attribution. The ordinary build omits these hooks. Preserve the existing log. Legacy records, resource release history, filter revisions, physical presentation and audio drift still need independent evidence.

The history is partial. The [trial log](../audit/DENENENLER.md) preserves findings from removed probes. Local patch scripts and saved diagnostic runs from the two films also preserve the labels below. They are outside Git. There is no complete revision history for edits removed before commit. Treat these as recovered examples. Do not count duplicated logs as independent measurements or use a diagnostic peak as a release timing.

| ID and historical evidence | Permanent measurement | Regression case and expected answer |
| --- | --- | --- |
| P01 · `GAMECOST`, `times`, `FP_PROBE` | Separate submission interval, safe point, script, stage, file, filter, collection, GPU submission and waits. Keep parent IDs for nested calls. | Replay a 12 ms stage with a 5 ms read inside it. Report 12 ms inclusive and 7 ms outside the read. Keep the largest stall even after the text log quota fills. |
| P02 · `req`, `now`, `ready`, `embeded`, `focus` | Trace prediction, priority, queue position, bytes, acceptance, first use and removal reason. Distinguish the worker slot, image cache and resident texture. | Refresh on pass 45, expire an unrefreshed slot on 46, evict a ready image and request it again. Identify which layer lost it and when. |
| P03 · `FILECOST`, `texcost` read field | Identify the asset, dimensions, source, bytes and thread. Split synchronous file access, worker read, unpack, bitmap restore and handoff wait. | Serve the same image from disk, a worker buffer and a packed copy. Only actual disk reads count as I/O. Count a restore nested in upload once. |
| P04 · `TEXCOST`, `texcost`, `costnow`, `box` | Per upload record bitmap serial and revision, palette, format, storage flags, dirty bounds, page, bytes, full or patch path, CPU conversion and submission time. | Two uploads in one draw must remain separate. In the Waterlollies 7171 probe, 1,536 KiB took 22.299 ms and 120 KiB took 16.303 ms. Rank by cost as well as bytes. |
| P05 · `HALFCOST`, `halftrace`, `hcost`, `FOLD` | Capture source transform, intermediate target scale, final screen scale, grid candidates, occupied cells, chosen level and rejection reason. | Reproduce Prowlies 8428 with a 1× intermediate surface and 0.5× final display. Explain the choice on that frame and the next. Count converted pages as at Waterlollies 2367. |
| P06 · `ftype`, `flag`, `focus` | Name each draw, mask, blur and shadow, its bounds, blur radii, quality, inner, knockout and hide flags, smoothing, blend, backend, cache result and fallback. | Distinguish the two shadows at Waterlollies 7683. Show per-pass cost, skipped work and worker join time. Count a cache hit separately from a missing effect. |
| P07 · `times`, large surface root-path probe | Correlate allocation size and alignment, free bytes and largest aligned span by bank, pins, compaction, packing, eviction, GC phase, retry and outcome. Reuse [root paths](../as3/as3gc.c) only in a separate stopped diagnostic. | Reproduce sufficient total space with no fitting span. Distinguish fragmentation, exhaustion and in-flight use. At 7440 separate capture and ordinary runs. The tool follows globals and the stack, although its own heading says otherwise. A path cannot prove a leak. |
| P08 · `media load`, `media play` | In [media.c](../platform/3ds/media.c) separate asset loading, playback request, lock wait and return. Associate the sound ID and triggering frame without recording audio. | Start a cold sound, replay it warm and reuse its slot. Attribute the wait to the right generation. A returned call does not establish when sound reached the speaker. |

**Prove replacement.** For each ID require a deterministic test, an observed trace or controlled reproduction, the expected answer from the report and a measured overhead comparison. Measure peak and p99 gaps, memory, drops, upload counts and output parity per mode under section 6. Keep the normal build as the timing reference. Use [Azahar sampling](../tools/azahar/azahar_profile.py) for relative shares only. A temporary probe can be retired when the permanent path answers its question without editing source. Mark unresolved cases open.

For each new diagnostic question, extend an existing event or register a new one with an owner, unit, trigger, retention policy and a failing test. If a one-off investigation is unavoidable, record its purpose, patch reference, sample, limitations and replacement status in the trial log before removing it. Keep internal names, file paths and raw pointers out of shared fixtures.

### 4.2–4.4 Image identity, queues and prediction

| Topic | Prior result and constraint |
| --- | --- |
| 4.2 · Cache identity | Equal size and generation can hide a source swap. Setting `Bitmap.bitmapData` is fixed. A replaced `Shape`, `Sprite` or `TextField` of equal change count still shows the old picture under a filter or mask (PR #368 changes this), and so does a child whose move keeps the weighted sum [both measured on the PC]. `scale9Grid` is in no key. Preserve bitmap and mask swap tests. Recomputing scale from free memory once displayed a cached scene at half size. Keep the recorded scale. |
| 4.3 · Queue ownership | A 2 MiB allowance left a 130 ms read at 2918. Prioritizing visible tiles increased gaps ≥200 ms from three to five. Keep both changes off. A refused, dropped or failed request is not asked again by the queue. The player asks again only when it looks at a new placement. |
| 4.4 · Prediction | Scanning four frames at once moved a 77 ms stall from 61 to 65. Count useful pages, expired work and displaced reads. `SwfCharacter.now` asks for the half grid and every full cell of a tiled picture, never for its quarter overview, although a distant draw may need only that. The box of a one-page picture without a reduced copy needs its file, so a bounds query can read it on the game's thread. |

### 4.5 Allocation failure and fragmentation

| Area | What the engine already does | Limit to test |
| --- | --- | --- |
| Managed heap | [Two-ended heap](../as3/as3gc.c#L558), [poolTight](../as3/as3gc.c#L207), [joined pages](../platform/common/joined.h#L112) and small recovery allocations | Does a linear fallback leave enough space for sound, textures and the next recovery list? Preserve `heap_region`, `gc_tight`, `gc_pool_holes` and `joined`. The collector also holds 5 MB of reserves and refills them in 256 KB pieces between frames. Include them in any replay. |
| Shared pictures and filters | [Small images share pages](../platform/3ds/gpu.c#L397). [filterPool](../flash/gpu.c#L1116) reuses suitable idle surfaces. [move_surface](../platform/3ds/gpu.c#L3083) can hand a matching target to another bitmap. | A target handoff has size, format and ordering conditions. It cannot establish that an ordinary texture page can change owners. `gfx_canvas_handed` and `gfx_canvas_series` test the handoff policy. The renderer's own conditions have no running test. [surface_reused](../tools/as2c/tests/c/checks_stereo.c#L367) tests something else, a surface painted twice for the second view. |
| Linear texture memory | On an eligible failure in the 32–256 KiB range with sufficient free bytes, [tex_init_as](../platform/3ds/gpu.c#L866) can [release a fitting idle page](../platform/3ds/gpu.c#L634) and retry `C3D_TexInit`. [Retirement](../platform/3ds/gpu.c#L570) delays freeing replaced textures until the next GPU frame. | The allocator chooses the next address. Check which block is returned and whether the evicted page must immediately be rebuilt. At 64 MB whole textures of 512 KiB and more are tried once and then cut into squares. The command buffer grew from 256 to 512 KiB for every game in `3bd35f8`. Check on which side of it each build of §5.11 lies. Keep [tile_thrift](../tools/as2c/tests/c/checks_masks.c#L465). |
| VRAM | [Bank selection](../platform/3ds/gpu.c#L2449) protects space for large canvases. [VramShift_run](../platform/3ds/gpu.c#L5409) moves surfaces. [surfaces_promised](../platform/3ds/gpu.c#L5457) reserves large targets from the command list. [Target retirement](../platform/3ds/gpu.c#L2668) is separate. | Compare the promised surfaces with actual readers across two frames. Free spans in separate banks cannot be added together to satisfy one allocation. Keep `vram_shift`. |
| Recovery | [Idle packing](../flash/flash.c#L540), `linear_give`, `linear_compact`, `textures_sink` and [forced collection backoff](../platform/flash/main_3ds.c#L1499) already respond to pressure. Idle packing goes by age and runs without pressure. A heap block without room walks [twelve steps](../as3/as3gc.c#L2031): packing again, dropping kept filter, mask and timeline pictures not yet drawn in this frame, packing, returning files and writing pictures to the card. | Did they actually satisfy the same pending request? Count bytes copied, displaced reads and latency through the next scene. |

**Preserve the allocator guard.** [NeverFull_hold](../platform/flash/main_3ds.c#L1083) runs for linear memory and VRAM bank A. [The failure record](../platform/common/never_full.h) describes six failures in 30 Waterlollies runs when an empty free list let the library issue occupied addresses again. Preserve the 16-byte hold and the alignment gap it relies on. Exclude them from usable capacity. Run [never_full](../tools/as2c/tests/c/checks_gc.c#L174) and check that near exhaustion a new allocation never overlaps live data. Keep the unresolved 64 MB page loss in §4.10 separate.

**What worked.** [Reassembling scattered heap pages](../audit/DENENENLER.md#L42) let SM63 reach frame 6000 in a 64 MB Azahar replay that had stopped at 4117. [Restricting best-fit eviction](../audit/DENENENLER.md#L153) to fragmentation protected busy pages and excluded the wrong memory domain. Keep these as separate mechanisms. A heap improvement cannot guarantee a VRAM allocation.

**Where it failed.** At [Waterlollies 2773](../audit/DENENENLER.md#L135), 3,976 KiB was free but the largest block was 446 KiB. Broad splitting avoided allocation failures yet the draw peak reached 160.28 ms. [Reserving VRAM down to 64 KiB](../audit/DENENENLER.md#L159) cleared a warning but Prowlies 4080 reached 184.35 ms and mismatch at 10300 rose by 10.18 percentage points. The 256 KiB threshold was restored. The warning alone did not reveal the downstream cost or the cause of the image difference.

The [replay checker](../tools/memory_replay.py) validates supplied histories for one bank. For linear memory a recorder exists in [linearcheck.c](../platform/3ds/linearcheck.c). With `-DPORT_LINEAR_CHECK=2` it keeps the last 8,192 takes and releases of every owner with address, size and caller, and leaves the layout unchanged. It lacks failed requests, alignment, frame numbers and an export. Keep capacity, alignment and quality fixed. Reproduce the original sequence with optional work on and off. A snapshot alone cannot explain the earlier placement decision.

| Observed state | Decision before changing placement |
| --- | --- |
| Incomplete history or a usable aligned span already exists | Check eligibility, limits, metadata and attribution. Keep unexplained failures open. |
| A pending reader or reservation prevents a fit | Identify the specific release that restores a fit. Measure the wait. Test lifetime or reservation handling first. |
| Even the minimum simultaneous required set exceeds capacity | Record the deficit. Revisit overlapping lifetimes or the representation. A different placement cannot recover the missing bytes. |
| Total usable bytes suffice but no eligible span fits | Reproduce the split in replay. Identify the earlier decision that separated the free spans. |

Count each original demand once and report its retries, cumulative blocked time and final outcome separately. Attribute a stall only when the delayed demand actually blocks the frame.

### 4.6–4.11 Rendering, scheduling, collection and compilation

| Topic | Prior result and constraint |
| --- | --- |
| 4.6 · Canvas transfer | Larger readbacks helped one window but a later scene wrote 33 images to storage and stalled for 321 ms. Check same-frame reads with aliasing enabled. [draw_orders](../tools/as2c/tests/c/checks_draw_orders.c) skips lost reads and never scrolls, so the two open orders in [OPEN_WORK](../audit/OPEN_WORK.md) need fixed cases of their own. |
| 4.7 · Optional work | A previous-frame estimate already gates preparation. It covers the game call only and leaves out the safe point and GPU playback. Only 19 prepared pages were used per film in one mixed trial. With two slots, eight frames per page and no reduced pages this is close to what the design allows. Check actual use and time spent before expanding it. |
| 4.8 · Tree traversal | Detached clips kept advancing. Test reparenting, immediate hits, event order and masks before skipping a branch. |
| 4.9 · Render reuse | Dropping effects invalidated a low-memory comparison. The faster blurs of PR 333 and 339 were declined. Other approximations are in use: nine samples at most per GPU pass and reduced scale on small stages, checked by `gfx_filter_gpu` and `stack_filter`. CPU and GPU pixels differ, so require exact pixels within one path and a picture check when the path changes. Preserve both views. |
| 4.10 · Collection | Earlier collection cannot merge separated holes. Keep changes to collector pacing, barriers and sweep on hold until the rare 64 MB page loss is reproduced and its fix verified. Its only record is [one clause](../audit/DENENENLER.md#L243) without a game, frame or test. `one_page`, `weak_full_young`, `gc_live_gone`, `mark_lost` and `never_full` cover rare losses fixed around that time. Repeat those runs first. If nothing is lost, the hold has no open case left. |
| 4.11 · Compiler | See §2.5. No compiler cause has been demonstrated for these stalls. |

## 5. Evidence behind the decisions

**5.1–5.3 · Scope.** The archive covers 1,434 logs from 90 game and demo folders. Builds and inputs differ. Use these for reproductions only. Exclude error paths such as EOF #2030 and decompression #2058 from timing comparisons. Keep the original failure. The allocation tests `pack_fit` and `pack_no_fit` distinguish a successful retry from merely releasing bytes.

The archive is outside Git. IDs such as `K0346` refer to rows in the local `Azahar-Arsiv.zip` snapshot. `Kosular.csv` maps IDs to paths relative to the emulator’s `sdmc/3ds` directory and file hashes. `Kanit.csv` contains selected source lines. `Bellek.csv` lists allocation warnings and `YavasKareler.csv` holds the detailed frame rows. Keep the original units and field names. The files span different builds, inputs and memory settings. These observations select regression cases. They cannot establish current failure rates, a hardware baseline or causation.

### 5.4 Separate the longest game call, draw and submission gap

In an earlier Waterlollies run the largest gap at 7440 was 513 ms with no logged reads. One file operation took 314 ms at 7701. The largest draw was at 6079. `peak_trace` keeps the longest completed main-thread game call. Check submission intervals and draws separately. Never add a nested call twice.

### 5.5–5.10 Changes protected by tests

| Ref. | Keep | Regression |
| --- | --- | --- |
| 5.5–5.6 | AVM1 can renew imminent demand without replaying optional grids or unseen overviews. Reissuing them cost 45 extra opens at 5452. The AS3 path still reissues optional pictures when a placement returns more than 14 frames later. | `avm1_ahead_revisit`, `transition_overview`, `soon_renew` |
| 5.7 | Limit CPU blur from 32,768 pixels to the affected area with fractional taps and the original stride. Compare masks against exact reference pixels. | `transition_sparse_blur`, `transition_mask_runs` |
| 5.8 | Placement refreshes existing imminent entries without copying the ready buffer. At 9530 the same 18 reopens disappeared in three builds. | `soon_placed` |
| 5.9 | A full collection recovering at least 3 MiB clears a stale poor result. Retain backoff for repeated poor results. | `gc_poor_reset` |
| 5.10 | Finish active marking before new urgent packing in that shortcut. At 5171 three passes had consumed 78.5 ms before collection. | `gc_pack_marking` |

### 5.11 Full replays in Azahar

Azahar at 64 MB and 100% speed, one run per build, 11,340 Prowlies and 14,700 Waterlollies intervals, none excluded. Counts are inclusive at 100 and 200 ms. Draw is the time of `Gpu3ds_render` alone. It leaves out `Gpu3ds_prepare`, waits and all drawing done in the game call. Draw times exclude repeated frames. The gap includes other work. Compare the same frames as well as the worst frame.

| Film and change | Build | ≥100 / ≥200 ms | Longest gap and frame | Draws >8 ms | Mean / max draw ms |
| --- | --- | --- | --- | --- | --- |
| Prowlies, baseline | `567fc3bb` | 27 / 2 | 279 at 9530 | 407 | 1.651 / 136.09 |
| + AVM1 and filters | `188c4f3a` | 28 / 2 | 280 at 9530 | 412 | 1.666 / 152.93 |
| + placement | `82051f69` | 26 / 1 | 254 at 7537 | 422 | 1.679 / 145.27 |
| Prowlies, reset history | `ca24ec6a` | 31 / 1 | 237 at 7537 | 427 | 1.689 / 149.92 |
| + finish marking | `b4588f69` | 29 / 2 | 267 at 7537 | 426 | 1.674 / 148.02 |
| Waterlollies, baseline | `a501086b` | 56 / 4 | 234 at 5171 | 1340 | 3.060 / 116.70 |
| + AVM1 and filters | `4a11e9ee` | 51 / 3 | 252 at 5173 | 1323 | 3.067 / 128.69 |
| + placement | `6616754e` | 62 / 5 | 450 at 7693 | 1444 | 3.157 / 160.03 |
| Waterlollies, reset history | `409e5f95` | 57 / 3 | 251 at 7683 | 1334 | 3.110 / 139.46 |
| + finish marking | `14b97ab2` | 61 / 2 | 241 at 7683 | 1404 | 3.105 / 128.30 |

The final two Waterlollies runs traced heap recovery through frame 14699. Prowlies targeted 9530. Test compilation overlapped the intermediate Prowlies run. The final pair ran sequentially without other builds.

**Decision.** Keep the regression cases. Both final builds failed the 100 ms gate and per-window peak comparison with the baseline. Summing only the part above 100 ms per gap gives 1,140 → 978 ms for Prowlies and 2,204 → 2,102 ms for Waterlollies, while counts at that threshold rose in both. The 526 PC stage and top-screen samples at 100-frame intervals and endpoints and the final Azahar top and bottom images matched their respective controls. This leaves intervening pixels, Flash reference parity, audio and hardware unverified.

### 5.12 Recurring gaps

For each final gap ≥100 ms, check the same frame in all five builds in §5.11. Sum only the part of each final gap above 100 ms. Recurrence identifies a replay case. It cannot establish the cause.

| Film | Final gaps ≥100 ms | Present in all five | Excess at those recurring frames | Total excess | Share of total excess |
| --- | ---: | ---: | ---: | ---: | ---: |
| Prowlies | 29 | 19 | 851 ms | 978 ms | 87% |
| Waterlollies | 61 | 38 | 1,556 ms | 2,102 ms | 74% |

These shares measure excess time in the final run. Potential savings remain unknown. Each build ran once. Start with recurrent frames, then compare variable cases under the same build and input.

**Source review.** `62954d4875031eefa914b0b9e3fa4425080cefbe` from a clean Linux checkout, 1,590 sources, 279,809 lines. Digest `648cbe73f9f01e9142a23789ab2e1128d61ee1658c76821bf206f01a66087013`.

## 6. How to decide whether playback improved

### 6.1 Focused checks

Run from the engine root with explicit `--check` prefixes. Each start builds all tests again, so give all prefixes in one command. A run without any match fails. One wrong prefix beside a valid one is ignored without a message. Compare the printed list with the command. Preserve [the transition checks](../tools/as2c/tests/c/checks_transitions.c). The [PC and web implementation](../flash/readahead.c#L667) uses ordinary file open and close. It does not run the 3DS queue. Host image tests and Python source checks therefore cannot establish threaded expiry, cancellation or blocking time. The [pthread fixture](../tools/tests/readahead/worker.c) exercises actual queue code with controlled decoding. It cannot measure 3DS scheduling.

For §4.5 also preserve the [heap and exhaustion checks](../tools/as2c/tests/c/checks_gc.c) and [page selection](../tools/as2c/tests/c/checks_masks.c#L465). The commands below run existing checks. The replay tool checks supplied histories in a single bank. Complete game allocation histories, cross-queue admission and a suballocator remain unverified. Add a failing focused case before a runtime fix and keep it after the change.

```powershell
python tools/as2c/tests/run_tests.py --check transition_ --check soon_ --check embed_soon --check embed_ahead --check avm1_ahead --check frame_pace --check frame_trace --check bitmap_matrix --check bitmap_filter_swap --check bitmap_mask_swap --check gpu_samples --check scene_again --check canvas_read --check store_rows --check gfx_filter_still --check mask_still --check gfx_canvas_handed --check gfx_canvas_series --check surface_reused --check vram_shift --check tile_thrift --check never_full --check heap_region --check gc_tight --check gc_pool_holes --check gc_poor_reset --check gc_pack_marking --check joined --check one_page --check mem_largest --check pack_fit --check pack_no_fit
python tools/as2c/tests/run_tests.py T_SwfTiles T_SwfLookAhead T_SwfFilters T_SwfTimeline T_LayerMask
python tools/as2c/tests/run_tests.py --3ds-compile
python -B -m unittest tools.tests.test_runtime_log tools.tests.test_gpu_frame_start tools.tests.test_compare_pictures
python -B -m unittest tools.tests.test_frame_trace tools.tests.test_trace_export tools.tests.test_probe_history tools.tests.test_readahead tools.tests.test_memory_replay tools.tests.test_run_selection
```

`test_gpu_frame_start` searches the source text and runs nothing. `test_readahead` is skipped without gcc or cc, and `--3ds-compile` without devkitPro. No command here compiles [main_3ds.c](../platform/flash/main_3ds.c) or runs [gpu.c](../platform/3ds/gpu.c). Build one film, with and without the trace, after changing them. To test a decision in either file, move it to a shared header in `platform/common` first, as `vramroom.h` and `framepace.h` did.

### 6.2 Timing pass

Regenerate affected ActionScript builds and verify the PC reference first. Compare at least three paired fresh launches of each film, alternating build order with identical inputs, emulator settings, cache policy and audio. With the [Azahar runner](../tools/azahar/azahar_farm.py) use `--mode 64 --speed 100 --every 0`, set `--frames` to the film's length and raise `--longest` above its duration. The runner writes `realtime 1`. Record build identifiers and keep all runs, including the slowest. Check log continuity, final frame and interval count. A scripted run takes the sound's position from the game clock, so it cannot show drift. Report startup separately.

Use the actual log paths with the [log analyzer](../tools/runtime_log.py). The 100 ms threshold is a target and the current results still fail it.

```powershell
python tools/runtime_log.py summary Waterlollies.log --check-gaps 14700 100
python tools/runtime_log.py summary Prowlies.log --check-gaps 11340 100
python tools/runtime_log.py compare before/Waterlollies.log after/Waterlollies.log --check-peaks
python tools/runtime_log.py compare before/Prowlies.log after/Prowlies.log --check-peaks
```

For each run report the gap counts and peaks in §5.11, excess in §5.12, effective Flash fps, longest consecutive stalls, blocking reads, conversion and wait times, uploaded bytes and memory peaks. Compare the same scene windows as well as whole-film totals. Investigate any worse peak or new cluster before enabling a change. Repeat ambiguous runs and retain the evidence. A gain in one film cannot cancel a regression in the other.

Report lost film time as well. Every picture is shown and the loop makes up at most one period, so after a stall streamed sound stays ahead of the picture until the clip stops or jumps. Sum the intervals and subtract frames × period.

The log analyzer prints neither p99 nor the 10 s count. For p99, sort the positive submission intervals and take rank ceil(0.99 × count), starting at 1. Count gaps of at least 100 ms by their start time in a sliding 10 s window excluding its right endpoint. The draw counter covers one fewer sample in each log. Use its own denominator for draw rates. On the 60 Hz loop an undisturbed film at 24 or 25 fps alternates gaps of about 33 and 50 ms, so its p99 cannot fall below about 50 ms. Keep the raw timings, capture logs, input scripts and build identifiers together for future comparisons.

Reproduce the defect in a failing test, change one decision and keep the regression. Roll back a reproducible slowdown, unbounded growth or changed output. A local fix can pass its test while the full replay still fails.

### 6.3 Visual pass and release criteria

An earlier Azahar comparison against PC showed increased mismatch in 20 of 147 Waterlollies samples and 10 of 114 Prowlies samples. Keep these independent of the PC-to-PC comparison in §5.11.

Use separate capture runs with `--every 100`. Substitute the matching PC, before and after directories below. Repeat with `--frames 11340` for Prowlies. Require complete sample sets and zero increase in mismatch per sample. Inspect changed pixels even when the aggregate score is unchanged. Capture consecutive frames around the cuts, including 2800 and 8300. Compare masks, edges, colour, layer order and animation timing. Sampling alone cannot prove parity between samples.

```powershell
python tools/pictures/compare_pictures.py sequence --pc PC --before BEFORE/frames --after AFTER/frames --frames 14700 --every 100
```

1. Preserve pixels, playback order, controls and sound throughout. Resolve the existing image regressions before claiming visual parity.
2. Eliminate gaps of 200 ms or longer in both complete replays. Then eliminate gaps of 100 ms or longer and check frame pacing against each film’s own period. Continue tracking the worst draw against 8 ms.
3. Keep initial Azahar measurements limited to these two films. After visual review and approval for broader testing, follow the [porting guide](PORTING_GUIDE.md) for full tests, all-game builds, interactive cases and hardware verification. Report the actual coverage with every result.
