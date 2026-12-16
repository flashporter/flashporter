#!/usr/bin/env python3
"""Group pictures that look alike, to look at one of each instead of hundreds of near copies
(for example the frames a run of compare_pictures.py or --png-every leaves):

    python tools/pictures/fingerprint.py out/compare/tmp/gpu/*.png [--max-distance 8]

prints one JSON line per group, the largest first: {"id", "count", "size", "representative",
"records"}. Two pictures are alike when their sizes match and either their bytes are the same
(sha256) or their difference hashes differ in at most --max-distance of 64 bits. Alike is
chained: when a is like b and b like c, all three are one group even if a and c are not alike.

The difference hash (dHash): the picture in grey, made 9x8; each bit says whether a pixel is
brighter than the one to its right. Needs Pillow.
"""
import argparse
import hashlib
import json
import pathlib

HAMMING_MAX = 8


def fingerprint(path):
    """-> {"sha256": hex, "size": [w, h], "dhash": 16 hex digits, the difference hash}"""
    from PIL import Image
    path = pathlib.Path(path)
    raw = path.read_bytes()
    with Image.open(path) as image:
        size = list(image.size)
        resample = getattr(Image, "Resampling", Image).LANCZOS
        grey = image.convert("L").resize((9, 8), resample)
    pixels = list(grey.getdata())
    bits = 0
    for y in range(8):
        for x in range(8):
            bits = (bits << 1) | (pixels[y * 9 + x] > pixels[y * 9 + x + 1])
    return {"sha256": hashlib.sha256(raw).hexdigest(), "size": size, "dhash": "%016x" % bits}


def hamming(left, right):
    """How many bits two hexadecimal hashes differ in."""
    return bin(int(left, 16) ^ int(right, 16)).count("1")


def cluster(records, max_distance=HAMMING_MAX):
    """[{"id", "fingerprint"}] -> the groups, [{"id": "g0", "records": [ids], "count", "size",
    "representative": the first id}], the largest first, then by their first record."""
    parent = list(range(len(records)))

    def find(index):
        while parent[index] != index:
            parent[index] = parent[parent[index]]
            index = parent[index]
        return index

    for i, record in enumerate(records):
        for j in range(i + 1, len(records)):
            left, right = record["fingerprint"], records[j]["fingerprint"]
            if left["size"] != right["size"]:
                continue
            if left["sha256"] != right["sha256"] and hamming(left["dhash"], right["dhash"]) > max_distance:
                continue
            a, b = find(i), find(j)
            if a != b:
                parent[max(a, b)] = min(a, b)

    members = {}
    for index in range(len(records)):
        members.setdefault(find(index), []).append(index)
    ordered = sorted(members.values(), key=lambda indexes: (-len(indexes), indexes[0]))
    return [{"id": "g%d" % number,
             "records": [records[index]["id"] for index in indexes],
             "count": len(indexes),
             "size": records[indexes[0]]["fingerprint"]["size"],
             "representative": records[indexes[0]]["id"]}
            for number, indexes in enumerate(ordered)]


def main(argv=None):
    ap = argparse.ArgumentParser(description="Group pictures that look alike.")
    ap.add_argument("pictures", nargs="+")
    ap.add_argument("--max-distance", type=int, default=HAMMING_MAX,
                    help="the most bits of 64 two alike pictures' hashes may differ in (%d)" % HAMMING_MAX)
    args = ap.parse_args(argv)
    if not 0 <= args.max_distance <= 64:
        ap.error("--max-distance is 0 to 64")
    records = []
    for p in args.pictures:
        try:
            records.append({"id": p, "fingerprint": fingerprint(p)})
        except OSError as error:  # (Pillow's "cannot identify image file" is one)
            ap.error("%s: %s" % (p, error))
    for group in cluster(records, args.max_distance):
        print(json.dumps(group, sort_keys=True))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
