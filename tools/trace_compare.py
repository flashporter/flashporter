#!/usr/bin/env python3
"""Two text traces (trace() output, a runtime.log) line by line, exactly or with a tolerance on numbers:

    python tools/trace_compare.py expected.txt actual.txt [--epsilon 0.01]

prints one JSON object: ok, mismatches, missing (lines only the expected trace has), extra (lines
only the actual trace has) and max_delta. The exit code is 0 when they match, 1 when not.

Without --epsilon the lines must be equal. With it each line is split at white space: a token
that is a finite number on both sides may differ by at most the epsilon, any other token must be
equal. A number inside a token ("x=1.5") is not read as a number. CRLF and CR are read as LF.
"""
import argparse
import json
import math
import sys


def _lines(text):
    text = text.replace("\r\n", "\n").replace("\r", "\n")
    if not text:
        return []
    lines = text.split("\n")
    if lines[-1] == "":
        lines.pop()
    return lines


def _number(token):
    try:
        value = float(token)
    except ValueError:
        return None
    return value if math.isfinite(value) else None


def _token_mismatch(line, token, expected, actual, delta):
    return {"line": line, "token": token, "expected": expected, "actual": actual, "delta": delta}


def compare_traces(expected, actual, epsilon=None):
    """-> {"ok", "mismatches", "missing", "extra", "max_delta"}. A mismatch is {"line", "expected",
    "actual"} without epsilon, {"line", "token", "expected", "actual", "delta"} with it (lines and
    tokens counted from 1; a token one side lacks is None, delta is None for words)."""
    want, got = _lines(expected), _lines(actual)
    mismatches = []
    max_delta = 0.0
    for i in range(min(len(want), len(got))):
        left, right = want[i], got[i]
        if epsilon is None:
            if left != right:
                mismatches.append({"line": i + 1, "expected": left, "actual": right})
            continue
        want_tokens, got_tokens = left.split(), right.split()
        for j in range(min(len(want_tokens), len(got_tokens))):
            a, b = want_tokens[j], got_tokens[j]
            na, nb = _number(a), _number(b)
            if na is not None and nb is not None:
                delta = abs(na - nb)
                max_delta = max(max_delta, delta)
                if delta > epsilon:
                    mismatches.append(_token_mismatch(i + 1, j + 1, a, b, delta))
            elif a != b:
                mismatches.append(_token_mismatch(i + 1, j + 1, a, b, None))
        for j in range(len(want_tokens), len(got_tokens)):
            mismatches.append(_token_mismatch(i + 1, j + 1, None, got_tokens[j], None))
        for j in range(len(got_tokens), len(want_tokens)):
            mismatches.append(_token_mismatch(i + 1, j + 1, want_tokens[j], None, None))
    missing, extra = want[len(got):], got[len(want):]
    return {"ok": not (mismatches or missing or extra), "mismatches": mismatches,
            "missing": missing, "extra": extra, "max_delta": max_delta}


def main(argv=None):
    ap = argparse.ArgumentParser(description="Compare two text traces.")
    ap.add_argument("expected")
    ap.add_argument("actual")
    ap.add_argument("--epsilon", type=float, help="how far numbers may differ (default: lines must be equal)")
    args = ap.parse_args(argv)
    if args.epsilon is not None and not (math.isfinite(args.epsilon) and args.epsilon >= 0):
        ap.error("--epsilon is a finite number, 0 or more")
    texts = []
    for name in (args.expected, args.actual):
        try:
            with open(name, encoding="utf-8", errors="replace", newline="") as f:
                texts.append(f.read())
        except OSError as error:
            ap.error(str(error))
    report = compare_traces(texts[0], texts[1], args.epsilon)
    print(json.dumps(report, sort_keys=True))
    return 0 if report["ok"] else 1


if __name__ == "__main__":
    sys.exit(main())
