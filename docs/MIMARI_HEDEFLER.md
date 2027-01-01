# FlashPorter architecture goals

**30 December 2026 · Engineering plan for the shared runtime**

**Priority.** Keep scene changes moving at the original Flash rate. Reduce gaps ≥200 ms first, then ≥100 ms. Track 8 ms separately as a long-term draw target. Before the queue of finished frames the longest gaps were 267 ms in Prowlies and 241 ms in Waterlollies (§5.11). With it the whole films had none over 60 ms in Azahar (§5.13). A real console is not measured yet.

## 1. Current work

**What ended the stalls of the films.** The engine makes the frames ahead of the screen and shows them from a queue at the film's own pace (§4.12, measured in §5.13). Single operations are no longer the first place to look for a film that stalls. Look at the `made ahead:` line first: did frames wait, how many, and what limited them?

**What the queue does not solve.** A game that reads the player on every frame cannot run ahead. Its long frames still need the questions below and §4.1–4.11.

**The two films use different players.** Tests and the trial log show Prowlies in the [AVM1 player](../as3/avm1.c) and Waterlollies in [SwfClip](../tools/as2c/lib/flash/display/SwfClip.as). Confirm it with the `avm1` field of the game parts line, which should be zero in Waterlollies. Both share display objects, filters, the image queue and the renderer. A change in one player cannot move the other film's numbers, so a shared rule needs a case on both paths.

| Order | Decision to check | What would settle it |
| --- | --- | --- |
| 1 · Real console | Do the films hold their pace on a New 3DS and on an old one? §5.14 only estimates the GPU. | The Dev Loop log of one whole film on each: gaps, `made ahead:`, sound against picture by ear. |
| 2 · Packed size | A painted scene packs to about 250 KB a frame, so 10 MB hold about 30 frames there. | A coder that also looks at the picture before it, measured on the same frames for size and time. |
| 3 · Images (B, C) | Was the page never predicted, refused, still loading, evicted or required for the first time? | Follow the same page, scale and version from notice to first draw. Only for games outside the queue. |

**What the trace cannot answer yet.** Row 3 would end in “unknown” with today's records (§4.1):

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
| 2. Run optional work after submission, or in screen passes where no Flash frame is due. | Collection steps, idle packing, `Embed_readAhead` and `Gpu3ds_prefetch` all run [before the due frame](../platform/flash/main_3ds.c#L1574). Below 60 fps the loop has passes without a Flash frame, and none of this work uses them. | The safe point is a small part of the recurring gaps. Input latency, sound feeding or the Old 3DS worker suffers. |
| 3. Compare cache inputs exactly. | `sigOf` folds position, scale and change counts into one weighted sum. Moving a child from (173, 0) to (0, 131) under a filter keeps the sum, and the child stays drawn at its old place [measured on the PC]. | An exact comparison costs more than the draws it saves. The wrong picture still needs a fix. |
| 4. After a failed texture, check whether it fits before the next recovery step. | One failure arms a collection, moves to VRAM, eviction of the largest textures and `linear_compact`. None asks whether the [failed request](../platform/3ds/gpu.c#L784) would fit now. | The steps rarely run together, or one step is never enough. |
| 5. Upload only the written part of a canvas and drop surface passes that nothing reads. | [`canvas_write`](../flash/gpu.c#L2824) records a replacement of the whole canvas for one pixel. A blurred object outside a rectangular mask left 74 surface commands and none on the stage [measured on the PC]. | Neither occurs in the two films. Count both on the PC first. |
| 6. List exported pictures above the handoff limit. | The exporter allows 1024×512 pixels, 2 MiB unpacked. `Embed_accept` refuses more than 1 MiB, so such a page is read again when it is drawn. | No such file is used near a recurring gap. |

Two more are in the engine since 31 December. Requests to the worker pass the one-third gate ([`ReadAhead_now`](../flash/readahead.h)). A new filtered object of 16,384 pixels or more is drawn by the GPU first and gets its kept CPU picture after eight equal frames, one object a frame ([`FILTER_AT_ONCE`](../tools/as2c/lib/flash/display/DisplayObject.as)).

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
| 4.2 · Cache identity | Equal size and generation can hide a source swap. Setting `Bitmap.bitmapData` is fixed. So is a replaced `Shape`, `Sprite` or `TextField` of equal change count (`T_KeptPicture`). A child whose move keeps the weighted sum still shows the old picture [measured on the PC]. `scale9Grid` is in no key. Preserve bitmap and mask swap tests. Recomputing scale from free memory once displayed a cached scene at half size. Keep the recorded scale. |
| 4.3 · Queue ownership | A 2 MiB allowance left a 130 ms read at 2918. Prioritizing visible tiles increased gaps ≥200 ms from three to five. Keep both changes off. A refused, dropped or failed request is not asked again by the queue. The player asks again only when it looks at a new placement. |
| 4.4 · Prediction | Scanning four frames at once moved a 77 ms stall from 61 to 65. Count useful pages, expired work and displaced reads. `SwfCharacter.now` asks for the half grid and every full cell of a tiled picture, never for its quarter overview, although a distant draw may need only that. The box of a one-page picture without a reduced copy needs its file, so a bounds query can read it on the game's thread. |

### 4.5 Allocation failure and fragmentation

| Area | What the engine already does | Limit to test |
| --- | --- | --- |
| Managed heap | [Two-ended heap](../as3/as3gc.c#L558), [poolTight](../as3/as3gc.c#L207), [joined pages](../platform/common/joined.h#L112) and small recovery allocations | Does a linear fallback leave enough space for sound, textures and the next recovery list? Preserve `heap_region`, `gc_tight`, `gc_pool_holes` and `joined`. The collector also holds 5 MB of reserves and refills them in 256 KB pieces between frames. Include them in any replay. |
| Shared pictures and filters | [Small images share pages](../platform/3ds/gpu.c#L398). [filterPool](../flash/gpu.c#L1121) reuses suitable idle surfaces. [move_surface](../platform/3ds/gpu.c#L3237) can hand a matching target to another bitmap. | A target handoff has size, format and ordering conditions. It cannot establish that an ordinary texture page can change owners. `gfx_canvas_handed` and `gfx_canvas_series` test the handoff policy. The renderer's own conditions have no running test. [surface_reused](../tools/as2c/tests/c/checks_stereo.c#L367) tests something else, a surface painted twice for the second view. |
| Linear texture memory | On an eligible failure in the 32–256 KiB range with sufficient free bytes, [tex_init_as](../platform/3ds/gpu.c#L867) can [release a fitting idle page](../platform/3ds/gpu.c#L635) and retry `C3D_TexInit`. [Retirement](../platform/3ds/gpu.c#L571) delays freeing replaced textures until the next GPU frame. | The allocator chooses the next address. Check which block is returned and whether the evicted page must immediately be rebuilt. At 64 MB whole textures of 512 KiB and more are tried once and then cut into squares. The command buffer grew from 256 to 512 KiB for every game in `3bd35f8`. Check on which side of it each build of §5.11 lies. Keep [tile_thrift](../tools/as2c/tests/c/checks_masks.c#L465). |
| VRAM | [Bank selection](../platform/3ds/gpu.c#L2493) protects space for large canvases. [VramShift_run](../platform/3ds/gpu.c#L5568) moves surfaces. [surfaces_promised](../platform/3ds/gpu.c#L5616) reserves large targets from the command list. [Target retirement](../platform/3ds/gpu.c#L2719) is separate. | Compare the promised surfaces with actual readers across two frames. Free spans in separate banks cannot be added together to satisfy one allocation. Keep `vram_shift`. |
| Recovery | [Idle packing](../flash/flash.c#L542), `linear_give`, `linear_compact`, `textures_sink` and [forced collection backoff](../platform/flash/main_3ds.c#L1548) already respond to pressure. Idle packing goes by age and runs without pressure. A heap block without room walks [twelve steps](../as3/as3gc.c#L2031): packing again, dropping kept filter, mask and timeline pictures not yet drawn in this frame, packing, returning files and writing pictures to the card. | Did they actually satisfy the same pending request? Count bytes copied, displaced reads and latency through the next scene. |

**Preserve the allocator guard.** [NeverFull_hold](../platform/flash/main_3ds.c#L1101) runs for linear memory and VRAM bank A. [The failure record](../platform/common/never_full.h) describes six failures in 30 Waterlollies runs when an empty free list let the library issue occupied addresses again. Preserve the 16-byte hold and the alignment gap it relies on. Exclude them from usable capacity. Run [never_full](../tools/as2c/tests/c/checks_gc.c#L174) and check that near exhaustion a new allocation never overlaps live data. Keep the unresolved 64 MB page loss in §4.10 separate.

**What worked.** [Reassembling scattered heap pages](../audit/DENENENLER.md#L42) let SM63 reach frame 6000 in a 64 MB Azahar replay that had stopped at 4117. [Restricting best-fit eviction](../audit/DENENENLER.md#L154) to fragmentation protected busy pages and excluded the wrong memory domain. Keep these as separate mechanisms. A heap improvement cannot guarantee a VRAM allocation.

**Where it failed.** At [Waterlollies 2773](../audit/DENENENLER.md#L136), 3,976 KiB was free but the largest block was 446 KiB. Broad splitting avoided allocation failures yet the draw peak reached 160.28 ms. [Reserving VRAM down to 64 KiB](../audit/DENENENLER.md#L160) cleared a warning but Prowlies 4080 reached 184.35 ms and mismatch at 10300 rose by 10.18 percentage points. The 256 KiB threshold was restored. The warning alone did not reveal the downstream cost or the cause of the image difference.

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
| 4.10 · Collection | Earlier collection cannot merge separated holes. Keep changes to collector pacing, barriers and sweep on hold until the rare 64 MB page loss is reproduced and its fix verified. Its only record is [one clause](../audit/DENENENLER.md#L248) without a game, frame or test. `one_page`, `weak_full_young`, `gc_live_gone`, `mark_lost` and `never_full` cover rare losses fixed around that time. Repeat those runs first. If nothing is lost, the hold has no open case left. |
| 4.11 · Compiler | See §2.5. No compiler cause has been demonstrated for these stalls. |

### 4.12 Finished frames wait for the screen

**Why.** Two weeks of work on single operations moved stalls from one frame to another. The load is real: a film draws a new scene in one frame, and that frame costs more than its time. The frames around it cost far less. So the program runs ahead of the screen while it can, the finished pictures wait in a queue, and a thread shows them at the film's own pace. A heavy frame then takes frames out of the queue instead of time on the screen.

| Part | Where | What it does |
| --- | --- | --- |
| Rules of the queue | `platform/common/framequeue.h` | Which picture is shown, packed, unpacked or dropped now. No console calls, so the PC checks it (`@framequeue`). |
| Pace | `FrameQueue_show` in `framequeue.h` | When the program is behind and less than 1.5 s of pictures wait, each picture stays up to a third longer: the missing time is spread over many frames. Later the pictures go up to 20 % faster until the sound is reached, and the change of speed is eased. |
| Picture coder | `platform/common/framecode.h` | Packs a finished screen without loss (`@framecode`). |
| Buffers and the showing thread | `platform/3ds/framelead.h` | Four raw sets in 2D, three in 3D, the rest packed in 32 KB pages of the heap: 5 MB while more than 6 MB stay free, up to 10 MB only while 13 MB do. The thread packs in slices and shows a due frame between two of them. It rests while the game wants the same core for its helper, but not when the next picture has to be unpacked soon (`FrameQueue_mayRest`). |
| Work shared by two cores | `platform/common/rowshare.h` | A job over rows is cut into parts and each core takes the next one, so the game never waits for a helper whose core is busy with packing. |
| Sound | `platform/3ds/media.c`, `Media3ds_lead` | A sound is made ready with its frame and let go when that frame is shown. |
| Who may run ahead | `Flash_hears` in `platform/flash/flash_port.c`, `nativeHears` in the library | Nothing in the program can notice the player now. Any listener for input, a visible button, an input text, a network answer or a port hook closes the queue. |
| A film | `"3ds": {"film": true}` in `port.json` | Its buttons (scene, pause) do not close the queue. `swf2game.py` sets it from Flashpoint's "theatre" library. |

**Limits.**

* The queue helps while the average frame is cheaper than its time. A stretch that stays over it for longer than what waits still slows down. `made ahead:` in the runtime log gives the least and most frames that waited.
* It takes memory that the program does not need now and gives it back when the program is short (`Lead_lent`).
* What the player presses in a film is answered a moment later. When the press led to another scene, the frames that waited are not shown (`Lead_skip`).
* A game that reads the player all the time gets nothing from the queue. Its long frames still need §4.1–4.11.

**How to check it.** The queue is on only with `realtime 1` in the script, in timing runs and in picture runs. The timing log says nothing about the pictures: in the first full run every picture lay on its side and every number was good. Look at pictures of a `realtime 1` run each time this part changes. After a skipped press the frame numbers of `flash intervals` run ahead by the frames that were not shown, so compare the interval, not only its number.

### 4.13 The console's GPU, and what the game does not wait for

**Azahar does not show the GPU's time.** It draws with the PC's graphics card and reports 0.3 ms for every frame. Kingdom took 21 ms on a New 3DS. A film can be smooth in Azahar and stand still on the console.

| Part | Where | What it does |
| --- | --- | --- |
| Cost of a frame | `platform/common/gpu_cost.h`, `PORT_CFLAGS=-DPORT_GPU_COST` | Counts pixels, triangles, vertices and texels in the draws. `runtime.log` gives the estimate for each frame, and the program waits as long as the console's GPU would. Diagnosis only, never a release. |
| Filters as fine as the screen | `DisplayObject.blurStep`, `filter_soft_run` in `flash/gpu.c` | A stage seen at half its size or less gets its filters at half the width and height, a wide blur at a quarter. Each sample of a blur is a whole layer for the GPU. |
| Sounds | `platform/3ds/media.c` | Only the reader thread opens and reads sound files. A start returns at once, and the reader starts the sound when it is there. |
| Saves | `NativeFile_scan`, `keptSaves` in `as3/as3rt.c` | What was written or read once is read from memory. A save that the folder has not is not looked for. |
| Fonts | `font_open` in `flash/text.c` | A font's file is read in one piece and its letters point into it. |
| The next scene of a game | `flash/foresee.h`, `tools/foresee.py` | `port.py check` writes the order in which its plays ask for pictures and fonts to `assets/foresee.txt`. The first file of a scene tells the reader the files of the next one. No game rule, no later answer to a press. |

**Rule.** The game's thread waits for no file that it can do without in this frame. Before a claim about a film's playback on the console, run it once with `PORT_GPU_COST`.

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

### 5.13 The queue of finished frames, whole films

Azahar, 64 MB, 100 % speed, each film from its first frame to its last, 2026-12-31. A gap is the time between two pictures on the screen, not the time that the program took. "Before" was measured only for two films.

| Film | Own interval | Frames | Before: over 60 / 100 / 200 ms, longest | Now: over 60 ms | Now: longest | Most behind the sound |
| --- | --- | --- | --- | --- | --- | --- |
| Prowlies at the River | 32 ms | 11299 | 101 / 29 / 2, 267 ms | 0 | 43 ms | 3 ms |
| Waterlollies | 40 ms | 14677 | 318 / 61 / 2, 241 ms | 0 | 54 ms | 284 ms |
| Last of the Dashkin | 40 ms | 8252 | not measured | 0 | 54 ms | 267 ms |
| Bitey of Brackenwood | 33 ms | 7639 | not measured | 0 | 37 ms | 0 ms |
| The YuYu | 33 ms | 7637 | not measured | 0 | 34 ms | 0 ms |
| littleFoot | 32 ms | 12201 | not measured | 0 | 58 ms | 563 ms |

* The first six intervals of each run, while the film opens, are left out. Prowlies has one of 90 ms among them.
* One frame of all is more than 45 % longer than its film's own interval (littleFoot, frame 11111). Up to 1 % of the frames of three films are 10 to 45 % longer: the pace is eased there on purpose.
* The runs differ a little. The run before this one had eight gaps of 60 to 78 ms in Waterlollies at 3077: the queue had run empty there once before without a gap. That place is made cheaper now (`flash/ink_bounds.h`: 53 to 29 ms a frame). littleFoot's 11088 to 11111 is the next one with little to spare.
* The program itself still takes up to 411 ms for a frame. The queue hides it, it does not remove it.
* "Behind the sound": the sounds are let go with their frame, so sound and picture stay together. The number is how far the film as a whole ran behind its clock before it caught up.
* Not measured: a real New or Old 3DS, the HOME menu and sleep in the middle of a film, sound against picture by ear.

### 5.14 The films with a GPU as slow as the console's

Azahar, 64 MB, 100 % speed, whole films, `PORT_CFLAGS=-DPORT_GPU_COST`, 2026-12-31. The program waits for the GPU as long as `gpu_cost.h` estimates for a New 3DS. This is an estimate in an emulator, no measurement of the console.

| Film | Own interval | Gaps over 45 % longer | Longest | Frames whose GPU time alone is over the interval, before / now |
| --- | --- | --- | --- | --- |
| Prowlies at the River | 32 ms | 0 | 35 ms | 0 / 0 |
| Waterlollies | 40 ms | 0 | 54 ms | not counted at the start, 374 after the first rule / 16 |
| Last of the Dashkin | 40 ms | 0 | 53 ms | 736 / 39 |
| Bitey of Brackenwood | 33 ms | 0 | 36 ms | 0 / 0 |
| The YuYu | 33 ms | 0 | 34 ms | 352 / 0 |
| littleFoot | 32 ms | 0 (11 before the fixes below) | 43 ms (92) | 1323 / 176 |

* littleFoot had 11 gaps at 11073 to 11108, the processor's and not the GPU's. A frame trace showed two causes. Pictures read ahead that found no room to be unpacked were let go after 45 frames and read again from the card where they were shown (16 to 23 ms): small files stay for 900 frames now. The glows of the night, new ones in every frame, were halved twice with three divisions a pixel (12 to 15 ms): one colour that is more and less clear needs none, with the same result. The six frames traced went from 272 to 211 ms together.
* One clean run was no proof: after those two fixes the gap came back in one play of four. The film's pictures had been converted before the converter made half-size copies. With the copies five plays in a row had none, and the queue came to that place with 24 to 37 frames, not 0 to 18. Repeat a film whose queue runs to zero, and run `port.py assets` when `build` warns.
* The counts of frames come from runs that were cut at the time limit, the same length before and after. The gaps come from whole films.
* An Old 3DS has the same GPU, but its processor and its one core for the game are not looked at here.

## 6. How to decide whether playback improved

### 6.1 Focused checks

Run from the engine root with explicit `--check` prefixes. Each start builds all tests again, so give all prefixes in one command. A run without any match fails. One wrong prefix beside a valid one is ignored without a message. Compare the printed list with the command. Preserve [the transition checks](../tools/as2c/tests/c/checks_transitions.c). The [PC and web implementation](../flash/readahead.c#L674) uses ordinary file open and close. It does not run the 3DS queue. Host image tests and Python source checks therefore cannot establish threaded expiry, cancellation or blocking time. The [pthread fixture](../tools/tests/readahead/worker.c) exercises actual queue code with controlled decoding. It cannot measure 3DS scheduling.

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
