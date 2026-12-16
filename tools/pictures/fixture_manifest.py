"""Picture fixture manifests: one entry per reference fixture, with a stable id
(criterion.category.name), what it is compared against, the files it should produce, the
tolerances and the command that makes it. make_id builds the id from free text (lower case,
"-" for anything else, a leading "T_" of a test name dropped) and refuses dates, retry counts
and hashes in it, which would change from run to run. validate_entry says what is wrong with
an entry.

Nothing writes a manifest yet: these are the rules one is checked against.
"""
import math
import re
from collections.abc import Mapping

_ALLOWED_RUN = re.compile(r"[^a-z0-9]+")
_DASH_RUN = re.compile(r"-{2,}")
_ID_SEGMENT = re.compile(r"[a-z0-9-]+\Z")
_VOLATILE = (
    ("date", re.compile(r"\d{4}-\d{2}-\d{2}")),
    ("retry", re.compile(r"retry\d+")),
    ("hash", re.compile(r"(?<![0-9a-f])[0-9a-f]{8,}(?![0-9a-f])")),
)
_REQUIRED = ("id", "criterion", "expected_outputs", "tolerances", "command")


def _normalize(value, *, strip_test_prefix=False):
    text = value.strip()
    if strip_test_prefix and text[:2].upper() == "T_":
        text = text[2:]
    text = text.lower().replace("_", "-")
    text = _ALLOWED_RUN.sub("-", text)
    return _DASH_RUN.sub("-", text).strip("-")


def _volatile(segment):
    for kind, pattern in _VOLATILE:
        if pattern.search(segment):
            return kind
    return None


def _check(segment, label):
    if not segment:
        raise ValueError(f"{label} is empty after normalization")
    kind = _volatile(segment)
    if kind:
        raise ValueError(f"{label} contains a volatile {kind} token: {segment!r}")


def make_id(criterion: str, category: str, name: str) -> str:
    """Return criterion.category.name, normalized and free of volatile tokens."""
    parts = []
    for index, (label, value) in enumerate((("criterion", criterion), ("category", category), ("name", name))):
        if not isinstance(value, str):
            raise TypeError(f"{label} must be a string")
        segment = _normalize(value, strip_test_prefix=index == 2)
        _check(segment, label)
        parts.append(segment)
    return ".".join(parts)


def _is_finite(number):
    try:
        return math.isfinite(number)
    except OverflowError:  # (an int too large for a float, as json.loads gives for "1" and 400 zeros)
        return False


def _validate_id(value):
    if not isinstance(value, str):
        return ["id must be a string"]
    if not value:
        return ["id is empty"]
    errors = []
    segments = value.split(".")
    if len(segments) != 3:
        errors.append("id must have three segments: criterion.category.name")
    for segment in segments:
        if not segment:
            errors.append("id has an empty segment")
        elif _ID_SEGMENT.fullmatch(segment) is None:
            errors.append(f"id segment {segment!r} must match [a-z0-9-]+")
        else:
            kind = _volatile(segment)
            if kind:
                errors.append(f"id segment {segment!r} contains a volatile {kind} token")
    return errors


def validate_entry(entry: object) -> list[str]:
    """Return the problems with one fixture entry; empty when it is valid."""
    if not isinstance(entry, Mapping):
        return ["entry must be a mapping"]
    errors = [f"missing required field: {field}" for field in _REQUIRED if field not in entry]
    if "id" in entry:
        errors += _validate_id(entry["id"])
    if "criterion" in entry:
        value = entry["criterion"]
        if not isinstance(value, str):
            errors.append("criterion must be a string")
        elif not value:
            errors.append("criterion is empty")
    if "expected_outputs" in entry:
        value = entry["expected_outputs"]
        if not isinstance(value, list):
            errors.append("expected_outputs must be a list")
        else:
            errors += [f"expected_outputs[{i}] must be a string" for i, item in enumerate(value) if not isinstance(item, str)]
    if "tolerances" in entry:
        value = entry["tolerances"]
        if not isinstance(value, dict):
            errors.append("tolerances must be a dict")
        else:
            for key, tolerance in value.items():
                if not isinstance(key, str):
                    errors.append(f"tolerances key {key!r} must be a string")
                # (an int is a number too: JSON writes 1.0 as 1 in some tools; a bool is not)
                if isinstance(tolerance, bool) or not isinstance(tolerance, (int, float)):
                    errors.append(f"tolerances[{key!r}] must be a number")
                elif not _is_finite(tolerance):
                    errors.append(f"tolerances[{key!r}] must be finite")
    if "command" in entry:
        value = entry["command"]
        if not isinstance(value, str):
            errors.append("command must be a string")
        elif not value:
            errors.append("command is empty")
    return errors
