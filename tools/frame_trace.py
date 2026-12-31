"""FPTR v1. Times are wall intervals on one producer, never inferred device time."""
import struct
import zlib
from pathlib import Path

HEADER = struct.Struct("<4s19I")
EVENT = struct.Struct("<Q10I")
FIELDS = ("magic version header_bytes record_bytes backend hz build input first last "
          "heap linear sampling producer mask capacity count lost hardware session").split()
KINDS = ("end", "stage", "safe", "read", "submit", "queue_wait", "draw", "allocation",
         "compact", "prepare", "collect", "handoff", "upload", "screen_wait",
         "flash_frame", "enter_frame", "avm1", "window", "after_stage", "packed_lookup", "read_ahead",
         "open", "allocation_attempt", "pressure", "request", "worker", "worker_io", "unpack", "delivery",
         "media_load", "media_play", "media_lock", "heap_fallback", "sound_buffer",
         "offer", "renew", "discard", "reject",
         "heap_recovery", "heap_retry", "reclaim", "forced_collection", "sync_collection", "filter", "copy_pixels", "draw_pixels", "canvas_read", "colour_bounds")
RESULTS = ("ok", "failed", "cancelled", "unknown")
MAX_BYTES = 16 * 1024 * 1024


def decode(raw):
    issues, spans = [], []
    report = {"issues": issues, "spans": spans}

    def bad(reason):
        issues.append(reason)
        return report

    if len(raw) < HEADER.size + 4:
        return bad("missing trace header or trailer")
    h = dict(zip(FIELDS, HEADER.unpack_from(raw)))
    if h.pop("magic") != b"FPTR" or h["version"] != 1:
        return bad("unknown trace format")
    if h["header_bytes"] != HEADER.size or h["record_bytes"] != EVENT.size:
        return bad("unsupported record size")
    if h["count"] > h["capacity"] or (not h["count"] and not h["producer"]) or h["first"] > h["last"]:
        return bad("empty or inconsistent capture")
    if h["hz"] != 1000000 or h["backend"] not in (1, 2) or h["sampling"] != 1:
        return bad("unsupported clock or sampling")
    if h["mask"] == 4:
        return bad("incomplete selected frame coverage")
    if h["producer"] not in (0, 1) or h["mask"] not in (0, 1, 2, 8) or (h["producer"] and (h["mask"] or h["backend"] != 2)):
        return bad("unsupported capture parameters")
    if len(raw) != HEADER.size + h["count"] * EVENT.size + 4:
        return bad("truncated or extra data")
    payload = memoryview(raw)[:-4]
    if zlib.adler32(payload) != struct.unpack_from("<I", raw, len(raw) - 4)[0]:
        return bad("trace checksum mismatch")
    report["header"] = h
    if h["lost"]:
        issues.append(f'{h["lost"]} events lost')
    stack = []
    prior = 0
    for expected, event in enumerate(EVENT.iter_unpack(payload[HEADER.size:]), h["lost"] + 1):
        tick, seq, frame, screen, op, parent, request, gen, kind, size, detail = event
        if seq != expected or tick < prior or not h["first"] <= frame <= h["last"]:
            return bad(f"sequence, time or frame mismatch at {seq}")
        prior = tick
        if kind >= len(KINDS):
            issues.append(f"unknown record kind {kind} at {seq}")
            continue
        if kind:
            if op != seq or parent != (stack[-1]["id"] if stack else 0):
                issues.append(f"missing or inconsistent parent at {seq}")
                # Resynchronize at an independent root following overwritten records.
                stack.clear()
                if op != seq or parent:
                    continue
            span = dict(name=KINDS[kind], frame=frame, screen=screen, start_us=tick, id=op,
                        parent=parent, request=request, generation=gen, bytes=size, detail=detail,
                        child_us=0)
            stack.append(span)
        else:
            if not stack or stack[-1]["id"] != op or detail >= len(RESULTS):
                issues.append(f"unmatched or invalid end at {seq}")
                continue
            span = stack.pop()
            if frame != span["frame"] or screen != span["screen"]:
                issues.append(f"span crossed frame or pass at {seq}")
            duration = tick - span["start_us"]
            span.update(inclusive_us=duration, exclusive_us=duration - span.pop("child_us"),
                        end_us=tick, result=RESULTS[detail], end_bytes=size)
            if span["name"] in ("delivery", "request", "offer", "renew", "discard", "reject", "open"):
                span["path_tag"] = span.pop("end_bytes") or None
                code = span["detail"]
                if span["name"] in ("delivery", "offer") and span["path_tag"]:
                    states = ("absent", "queued", "loading", "ready", "failed")
                    if code >= len(states):
                        issues.append(f"unknown queue state at {seq}")
                    else:
                        span["state"] = states[code]
                if span["name"] == "discard":
                    reasons = ("age", "forget", "slot", "room")
                    if not 1 <= code <= len(reasons):
                        issues.append(f"unknown discard reason at {seq}")
                    else:
                        span["reason"] = reasons[code - 1]
            if span["name"] == "sync_collection":
                span["finishing_mark"] = bool(span["detail"])
                span["freed_kib"] = span.pop("end_bytes")
            if span["name"] in ("filter", "copy_pixels", "draw_pixels"):
                span["site_line"] = span["detail"]
            if span["name"] in ("packed_lookup", "read") and span["detail"] & 0x80000000:
                states = ("unobserved", "asked", "likely", "shown", "squeeze", "dropped", "refused",
                          "expired", "stale_prediction", "superseded", "budget", "unavailable",
                          "peek_failed", "cache_miss", "renewed_pending", "renewed_ready",
                          "expired_pending", "expired_ready")
                state = (span["detail"] & 0x7fffffff) >> 1
                span["detail"] &= 1
                span["image_tag"] = span["request"]
                span["hint_frame"] = span.pop("end_bytes") - 1 if size else None
                if state >= len(states) or bool(state) != bool(size):
                    issues.append(f"invalid image hint at {seq}")
                else:
                    span["hint_state"] = states[state]
            if span["name"] == "reclaim":
                actions = ("offscreen", "restore_from_file", "pack_urgent", "pack_again", "store")
                span["action"] = actions[span["detail"]] if span["detail"] < len(actions) else "unknown"
            if span["name"] == "unpack" and request:
                reasons = ("unknown", "plain", "decoded", "invalid", "limit", "no_room", "decode_error")
                if request >= len(reasons) or (request <= 2) != (detail == 0):
                    issues.append(f"invalid decode result at {seq}")
                else:
                    span["unpack_reason"] = reasons[request]
                    span["wanted_bytes"] = gen
            if span["name"] in ("media_load", "media_play"):
                handle = span.pop("end_bytes")
                if span["name"] == "media_load":
                    span["sound_id"] = handle if detail == 0 else None
                else:
                    span["sound_id"] = span["request"] - 1 if span["request"] else None
                    if detail == 0:
                        span["voice_handle"] = handle
                        if span["detail"]:
                            span["voice_generation"], span["voice_slot"] = divmod(handle, span["detail"])
            if stack:
                stack[-1]["child_us"] += duration
            spans.append(span)
    if stack:
        issues.append(f"{len(stack)} unfinished operations")
    spans.sort(key=lambda s: s["id"])
    if h["mask"] & 1:
        frames = [s["frame"] for s in spans if s["name"] == "flash_frame" and not s["parent"]]
        if len(frames) != h["last"] - h["first"] + 1 or any(
                f != expected for expected, f in enumerate(frames, h["first"])):
            issues.append("missing Flash frames or duplicate/reordered frame IDs")
    if h["mask"] == 8:
        roots = [s for s in spans if not s["parent"]]
        if (len(roots) != 1 or roots[0]["name"] != "flash_frame" or roots[0]["result"] != "ok"
                or any(s["frame"] != roots[0]["frame"] or s["screen"] != roots[0]["screen"] for s in spans)):
            issues.append("expected one complete peak game frame")
        elif not issues:
            report["peak_game"] = roots[0]
    elif h["mask"] == 2:
        anchors = [s["frame"] for s in spans if s["name"] == "flash_frame" and not s["parent"]]
        if anchors != sorted({h["first"], h["last"]}):
            issues.append("missing heap trace boundary")
        report["recoveries"] = [s for s in spans if s["name"] == "heap_recovery"]
    elif not issues and not h["producer"]:
        report["passes"] = pass_costs(spans)
    if not issues and not h["producer"]:
        report["recovery_paths"] = recovery_paths(spans)
    return report


def recovery_paths(spans):
    """Split each recovery by operation, keeping any recursive request separate."""
    owners, rows = {}, []
    for s in spans:
        path = owners.get(s["parent"])
        if s["name"] == "heap_recovery":
            if path is not None:
                costs = path["cost_us"]
                costs["nested_recovery"] = costs.get("nested_recovery", 0) + s["inclusive_us"]
            path = {k: s[k] for k in ("frame", "id", "bytes", "result", "inclusive_us")}
            path.update(cost_us={}, failed_retries=0, batch_fit=False)
            rows.append(path)
        if path is None:
            continue
        owners[s["id"]] = path
        key = s.get("action", s["name"]) if s["name"] == "reclaim" else s["name"]
        costs = path["cost_us"]
        costs[key] = costs.get(key, 0) + s["exclusive_us"]
        if s["name"] == "heap_retry":
            if s["result"] == "failed":
                path["failed_retries"] += 1
            elif s["result"] == "ok" and s["detail"] == 1 and s["bytes"] == path["bytes"]:
                path["batch_fit"] = True
    return rows


def pass_costs(spans):
    """Partition observed wall time by deepest operation, separately per display pass."""
    groups = {}
    for s in spans:
        groups.setdefault((s["frame"], s["screen"]), []).append(s)
    rows = []
    for (frame, screen), operations in groups.items():
        costs = {}
        safe = submit = None
        opens = 0
        for s in operations:
            name = s["name"]
            costs[name] = costs.get(name, 0) + s["exclusive_us"]
            if name == "open":
                opens += 1
            if not s["parent"] and name == "safe":
                safe = s["start_us"]
            if not s["parent"] and name == "submit":
                submit = s["end_us"]
        elapsed = max(s["end_us"] for s in operations) - operations[0]["start_us"]
        rows.append(dict(frame=frame, screen=screen, opens=opens, elapsed_us=elapsed,
                         exclusive_us=costs, unattributed_us=elapsed-sum(costs.values()),
                         through_submit_us=submit-safe if safe is not None and submit is not None
                         and submit >= safe else None))
    return rows


def join_worker(main, worker):
    """The waiting consumer, not the length of a background job, determines blocked time."""
    issues = [f"{side}: {error}" for side, run in (("main", main), ("worker", worker))
              for error in run["issues"]]
    report = dict(main, issues=issues, waits=[], clock_conflicts=[])
    if issues:
        return report
    a, b = main["header"], worker["header"]
    if (a["producer"] != 0 or b["producer"] != 1 or not a["session"] or
            any(a[key] != b[key] for key in ("session", "input", "build", "first", "last", "hardware",
                                             "heap", "linear", "backend", "hz"))):
        issues.append("incompatible producer or session")
        return report
    jobs = {}
    for job in worker["spans"]:
        if job["name"] != "worker":
            continue
        key = job["request"], job["generation"]
        if key in jobs or 0 in key:
            issues.append(f"ambiguous worker identity {key}")
            return report
        jobs[key] = job
    report["worker_spans"] = worker["spans"]
    if a["mask"] == 8:
        if worker["spans"]:
            issues.append("peak trace cannot include worker events")
        return report
    for wait in main["spans"]:
        if wait["name"] != "handoff":
            continue
        key = wait["request"], wait["generation"]
        job = jobs.get(key)
        if not job or job["result"] != wait["result"]:
            issues.append(f"missing or inconsistent worker completion for {key}")
            continue
        # The lock requires publication inside this interval. Preserve the
        # same-thread duration but never clamp an impossible cross-core overlap.
        end = job["end_us"]
        if not wait["start_us"] <= end <= wait["end_us"]:
            skew = end - (wait["start_us"] if end < wait["start_us"] else wait["end_us"])
            issues.append(f"worker completion outside handoff for {key} by {skew} us")
            report["clock_conflicts"].append(dict(frame=wait["frame"], request=key[0], generation=key[1],
                                                  worker_id=job["id"], wait_us=wait["inclusive_us"],
                                                  outside_us=skew))
            continue
        report["waits"].append({"request": key[0], "generation": key[1], "frame": wait["frame"],
                                "wait_us": wait["inclusive_us"], "worker_id": job["id"],
                                "worker_overlap_us": job["end_us"] - max(wait["start_us"], job["start_us"])})
    return report


def image_tag(name):
    """Match the UTF-8 byte loop in embed_entry. A tag is not an identity."""
    value = 2166136261
    for byte in name.encode("utf-8"):
        value = ((value ^ byte) * 16777619) & 0xffffffff
    return value or 1


def link_images(report, assets):
    """Only associate a delivery with its enclosing lookup and exact job ID."""
    result = dict(report, issues=list(report["issues"]), image_reads=[])
    root = Path(assets)
    if not root.is_dir():
        result["issues"].append("missing asset directory")
        return result
    candidates = {}
    for path in root.rglob("*.argb"):
        name = path.relative_to(root).as_posix()
        candidates.setdefault(image_tag(name[:-5]), []).append(name)
    jobs = {(s["request"], s["generation"]): s for s in report.get("worker_spans", [])
            if s["name"] == "unpack"}
    children = {}
    for s in report["spans"]:
        children.setdefault(s["parent"], []).append(s)
    for s in report["spans"]:
        if "image_tag" not in s:
            continue
        matches = candidates.get(s["image_tag"], [])
        if len(matches) != 1:
            result["issues"].append(f'missing or ambiguous image tag {s["image_tag"]}')
        calls = children.get(s["id"], [])
        transfers = [op for op in calls if op["name"] == "delivery"]
        row = dict(asset=matches[0] if len(matches) == 1 else None, frame=s["frame"],
                   operation=s["id"], lookup_us=s["inclusive_us"], last_hint_frame=s["hint_frame"],
                   last_hint=s.get("hint_state"), opens=sum(op["name"] == "open" for op in calls),
                   delivery=None, request=None, generation=None, unpack=None)
        if len(transfers) == 1:
            take = transfers[0]
            pair = take["request"], take["generation"]
            row.update(delivery=take.get("state"), request=pair[0], generation=pair[1])
            if pair in jobs and 0 not in pair:
                job = jobs[pair]
                row.update(unpack=job.get("unpack_reason"), wanted_bytes=job.get("wanted_bytes"))
        elif transfers:
            result["issues"].append(f'ambiguous delivery for operation {s["id"]}')
        result["image_reads"].append(row)
    if not result["image_reads"] and not result["issues"]:
        result["issues"].append("no tagged image reads in this window")
    return result


def compare(before, after):
    """Compare only complete frame spans recorded for the same scripted range."""
    issues = [f"{side}: {error}" for side, run in (("before", before), ("after", after))
              for error in run["issues"]]
    out = {"issues": issues, "frames": []}
    if issues:
        return out
    a, b = before["header"], after["header"]
    for field in ("input", "backend", "hardware", "heap", "linear", "first", "last",
                  "sampling", "producer", "mask", "capacity"):
        if a[field] != b[field]:
            issues.append(f"unmatched {field}")
    if not a["mask"] & 1 or not a["input"] or not a["build"] or not b["build"]:
        issues.append("missing capture identity or frame coverage")
    if issues:
        return out
    out["builds"] = [a["build"], b["build"]]
    out["input"] = a["input"]
    for run in (before, after):
        if any(s["result"] != "ok" for s in run["spans"] if s["name"] == "flash_frame"):
            issues.append("incomplete Flash frame")
            return out
    def frames(run):
        return {s["frame"]: s["inclusive_us"] for s in run["spans"]
                if s["name"] == "flash_frame" and not s["parent"]}
    left, right = frames(before), frames(after)
    out["frames"] = [dict(frame=f, before_us=t, after_us=right[f], delta_us=right[f] - t)
                     for f, t in left.items()]
    return out


def read(path):
    try:
        with Path(path).open("rb") as f:
            raw = f.read(MAX_BYTES + 1)
    except OSError as exc:
        return {"issues": [str(exc)], "spans": []}
    if len(raw) > MAX_BYTES:
        return {"issues": ["trace exceeds reader limit"], "spans": []}
    return decode(raw)


def legacy(line):
    """Read only fields established by recovered probes. Old lines cannot prove coverage."""
    import re
    from decimal import Decimal

    def us(ms):
        return int(Decimal(ms) * 1000)

    fields = line.split()
    if not fields or len(line) > 4096:
        return None
    label = fields[0]
    row = {"complete": False, "label": label}
    if label == "GAMECOST":
        match = re.match(r"GAMECOST (\d+) (\d+) ms\b", line)
        if not match:
            return None
        row.update(frame=int(match[1]), game_us=us(match[2]))
    elif label == "times":
        match = re.match(r"times (\d+) gap (\d+):", line)
        if not match:
            return None
        row.update(frame=int(match[1]), gap_us=us(match[2]))
        for key, value in re.findall(r"\b([a-zA-Z_]\w*)=(\d+(?:\.\d+)?)\b", line):
            if key != "gap":
                row[key + "_us"] = us(value)
    elif label in ("req", "now", "ready"):
        match = re.fullmatch(r"\w+ (\d+) \S+ (?:(\d+)/)?(\d+) (\d+)", line.strip())
        if not match or (label == "ready") != bool(match[2]):
            return None
        row.update(frame=int(match[1]), queue_count=int(match[3]), queue_bytes=int(match[4]))
        if match[2]:
            row["queue_index"] = int(match[2])
    elif label in ("embeded", "focus"):
        if len(fields) != (3 if label == "embeded" else 8) or not re.fullmatch(r"\d+", fields[1]):
            return None
        row["frame"] = int(fields[1])
        if label == "focus" and re.fullmatch(r"\d+", fields[3]):
            row["width"] = int(fields[3])
    elif label in ("FILECOST", "TEXCOST", "HALFCOST"):
        prefix = r"f(\d+) " if label == "FILECOST" else r"frame(\d+) rendered\d+ "
        match = re.match(label + " " + prefix + r"(\d+)us\b", line)
        if not match:
            return None
        row.update(frame=int(match[1]), elapsed_us=int(match[2]))
    elif label in ("texcost", "halftrace", "hcost", "costnow", "box", "FOLD", "ftype", "flag"):
        if len(fields) < 4 or not re.fullmatch(r"\d+", fields[1]):
            return None
        row["frame"] = int(fields[1])
        for name, key, convert in [("ms", "elapsed_us", us), ("read", "read_us", us),
                                   ("patch", "patch", int), ("fold", "fold", int),
                                   ("shown", "shown_scale", float), ("q", "quality", int),
                                   ("ko", "knockout", int)]:
            number = r"\d+" if convert is int else r"\d+(?:\.\d+)?"
            pattern = f"({number}) ms" if name == "ms" and label == "costnow" else f"{name} ({number})"
            match = re.search(r"(?:^|\s)" + pattern + r"(?=\s|$)", line)
            if match:
                row[key] = convert(match[1])
        required = {"box": "patch", "FOLD": "shown_scale", "ftype": "quality", "flag": "knockout"}
        if required.get(label, "elapsed_us") not in row:
            return None
    elif line.startswith("root path to a live BitmapData (only globals followed; the stack is not)"):
        row.update(label="root path to a live BitmapData", stack_scanned=False)
    elif label == "media":
        match = re.match(r"media (load|play) (\d+(?:\.\d+)?) \S+", line)
        if not match:
            return None
        row.update(label="media " + match[1], elapsed_us=us(match[2]))
    else:
        return None
    return row


def describe(report):
    for issue in report["issues"]:
        print("INCOMPLETE", issue)
    if "peak_game" in report:
        peak = report["peak_game"]
        print(f'peak game frame {peak["frame"]} took {peak["inclusive_us"]} us, main thread only')
    for item in report.get("waits", []):
        print(f'frame {item["frame"]} request {item["request"]}/{item["generation"]} '
              f'waited {item["wait_us"]} us, {item["worker_overlap_us"]} us overlapping worker')
    if "frames" in report:
        for row in sorted(report["frames"], key=lambda f: -abs(f["delta_us"]))[:20]:
            print(f'Flash_frame {row["frame"]} {row["before_us"]} -> {row["after_us"]} us '
                  f'({row["delta_us"]:+d} us)')
        return
    for row in sorted(report.get("recovery_paths", []), key=lambda r: -r["inclusive_us"])[:10]:
        print(f'frame {row["frame"]} recovery #{row["id"]} {row["bytes"]} bytes {row["inclusive_us"]} us, '
              f'{row["result"]}, failed retries {row["failed_retries"]}, fit during packing {row["batch_fit"]}, '
              f'costs in us {row["cost_us"]}')
    for row in sorted(report.get("image_reads", []), key=lambda r: -r["lookup_us"])[:20]:
        print(f'frame {row["frame"]} {row["asset"]} {row["lookup_us"]} us, '
              f'last hint {row["last_hint"]} at {row["last_hint_frame"]}, '
              f'delivery {row["delivery"]}, unpack {row["unpack"]}, opens {row["opens"]}')
    for row in sorted(report.get("passes", []), key=lambda p: -p["elapsed_us"])[:10]:
        print(f'frame {row["frame"]} pass {row["screen"]} observed {row["elapsed_us"]} us, '
              f'unattributed {row["unattributed_us"]} us, opens {row["opens"]}')
    for s in sorted(report["spans"], key=lambda s: -s["exclusive_us"])[:20]:
        print(f'frame {s["frame"]} pass {s["screen"]} {s["name"]} #{s["id"]} '
              f'{s["inclusive_us"]} us inclusive, {s["exclusive_us"]} us outside children, '
              f'{s["result"]}, request {s["request"]}/{s["generation"]}')
