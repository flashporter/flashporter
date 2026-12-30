"""Validate a recorded interval of one bank. Never infer offsets from log totals."""
import argparse
import json
from pathlib import Path


def warning(request, free, largest):
    if free < request:
        return "shortage"
    return "signal" if largest is not None and largest < request else "unknown"


def integer(row, key, minimum=0):
    n = row.get(key)
    if type(n) is not int or n < minimum:
        raise ValueError(f"missing or invalid {key}")
    return n


def replay(header, events):
    """Replay explicit outcomes, including failed attempts. Each id names one demand."""
    if (header.get("initial") != "empty" or integer(header, "lost") or
            integer(header, "count", 1) != len(events) or
            header.get("domain") not in ("linear", "vram", "heap")):
        raise ValueError("incomplete history")
    bank = integer(header, "bank")
    capacity = integer(header, "capacity", 1)
    base = integer(header, "base")
    live, identities, pending, retired = {}, {}, {}, set()
    failures = []
    now = peak = 0

    def space(align):
        if align & (align - 1):
            raise ValueError("invalid alignment")
        at = free = largest = raw = 0
        for low, high in sorted([(v["low"], v["high"]) for v in live.values()]) + [(capacity, capacity)]:
            if low < at:
                raise ValueError("overlap or out of bounds")
            free += low - at
            raw = max(raw, low - at)
            padding = -(base + at) % align
            largest = max(largest, low - at - padding)
            at = high
        return free, largest, raw

    def release(key):
        del live[key]
        retired.add(key)
        for failure in pending.values():
            if failure["reason"] == "unexplained" or "restored_by" in failure:
                continue
            if space(failure["alignment"])[1] >= failure["charged"]:
                failure.update(restored_by=key, wait_us=now - failure["us"])

    for seq, row in enumerate(events, 1):
        if (integer(row, "seq") != seq or integer(row, "us") < now or
                row.get("bank", bank) != bank or row.get("domain", header["domain"]) != header["domain"]):
            raise ValueError(f"gap, clock reversal or domain mismatch at {seq}")
        now = row["us"]
        op = row.get("op")
        if op == "check":
            free, largest, _ = space(integer(row, "alignment", 1))
            if (free, largest) != (integer(row, "free"), integer(row, "largest")):
                raise ValueError(f"checkpoint mismatch at {seq}")
            continue
        key = integer(row, "id", 1)
        if op == "take":
            owner = row.get("owner")
            request = integer(row, "requested", 1)
            charged = integer(row, "charged", request)
            align = integer(row, "alignment", 1)
            reserved = row.get("reserved", False)
            identity = (owner, request, charged, align, reserved)
            if (not isinstance(owner, str) or not owner.strip() or owner == "unknown" or
                    not isinstance(reserved, bool) or "offset" not in row or key in live or
                    key in retired or identities.setdefault(key, identity) != identity):
                raise ValueError(f"invalid identity or outcome at {seq}")
            free, largest, raw = space(align)
            if row["offset"] is None:
                reason = ("unexplained" if largest >= charged else "shortage" if free < charged
                          else "alignment" if raw >= charged else "split")
                failure = dict(seq=seq, id=key, us=now, owner=owner, free=free, largest=largest,
                               charged=charged, alignment=align, reason=reason)
                failures.append(failure)
                pending[key] = failure
                continue
            low = integer(row, "offset")
            if (base + low) % align or low + charged > capacity:
                raise ValueError(f"invalid placement at {seq}")
            live[key] = dict(low=low, high=low+charged, reserved=reserved, pins=set(), releasing=False)
            peak = max(peak, capacity - space(1)[0])
            if key in pending:
                prev = pending.pop(key)
                prev.update(retry_us=now - prev["us"])
            continue
        if key not in live:
            raise ValueError(f"missing allocation at {seq}")
        block = live[key]
        pins = block["pins"]
        if op == "commit" and block["reserved"]:
            block["reserved"] = False
        elif op == "release" and not block["releasing"]:
            block["releasing"] = True
            if not pins:
                release(key)
        elif op in ("pin", "complete") and not block["reserved"]:
            reader = row.get("reader")
            if not isinstance(reader, str) or not reader:
                raise ValueError("unknown reader")
            if op == "pin" and not block["releasing"] and reader not in pins:
                pins.add(reader)
            elif op == "complete" and reader in pins:
                pins.remove(reader)
                if block["releasing"] and not pins:
                    release(key)
            else:
                raise ValueError(f"unmatched reader at {seq}")
        else:
            raise ValueError(f"invalid transition at {seq}")
    free, largest, _ = space(1)
    return dict(peak=peak, free=free, largest=largest, failures=failures,
                live=len(live), pending=sorted(pending),
                reserved=sum(b["high"]-b["low"] for b in live.values() if b["reserved"]),
                pinned=sum(b["high"]-b["low"] for b in live.values() if b["pins"]))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("path", type=Path)
    data = json.loads(parser.parse_args().path.read_text(encoding="utf-8"))
    print(json.dumps(replay(data["header"], data["events"]), indent=2))
