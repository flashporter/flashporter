"""Manifest records for what a Flash player showed (an "oracle" to compare our pictures with).

A record describes one capture: the inputs given to the player, the player's version, the
sha256 of each file, and the files that belong to the capture. A record for a player that was
not available carries no files. validate_record says what is wrong with a record.

The version is three or four numbers with dots: Flash Player versions have four
(32.0.0.465), and older ones are often written with three (9.0.280).

Nothing writes these records yet: these are the rules one is checked against.
"""

_REQUIRED_FIELDS = ("name", "inputs", "hashes", "player_version", "available", "files")
_HEX_DIGITS = frozenset("0123456789abcdefABCDEF")


def make_record(name, inputs, player_version, hashes, available=True, files=None):
    """One oracle manifest record; files defaults to an empty list."""
    return {
        "name": name,
        "inputs": inputs,
        "hashes": hashes,
        "player_version": player_version,
        "available": available,
        "files": [] if files is None else files,
    }


def _is_sha256_hex(value):
    return (
        isinstance(value, str)
        and len(value) == 64
        and all(char in _HEX_DIGITS for char in value)
    )


def _is_player_version(value):
    if not isinstance(value, str):
        return False
    parts = value.split(".")
    return len(parts) in (3, 4) and all(
        part and all(char in "0123456789" for char in part) for part in parts
    )


def validate_record(record):
    """-> the problems with record, always in the same order (empty when it is valid)"""
    if not isinstance(record, dict):
        return ["record: expected a dict"]
    errors = []
    for field in _REQUIRED_FIELDS:
        if field not in record:
            errors.append("%s: missing" % field)
    if "name" in record:
        name = record["name"]
        if not isinstance(name, str) or not name:
            errors.append("name: expected a non-empty string")
    if "inputs" in record and not isinstance(record["inputs"], dict):
        errors.append("inputs: expected a dict")
    if "hashes" in record:
        hashes = record["hashes"]
        if not isinstance(hashes, dict):
            errors.append("hashes: expected a dict")
        else:
            for key in sorted(hashes, key=repr):
                value = hashes[key]
                if not isinstance(key, str):
                    errors.append("hashes: keys must be strings")
                elif not _is_sha256_hex(value):
                    errors.append("hashes[%s]: expected a sha256 hex digest" % key)
    if "player_version" in record:
        if not _is_player_version(record["player_version"]):
            errors.append("player_version: expected 'major.minor.build' or 'major.minor.build.revision'")
    if "available" in record and not isinstance(record["available"], bool):
        errors.append("available: expected a bool")
    if "files" in record:
        files = record["files"]
        if not isinstance(files, list) or not all(isinstance(item, str) for item in files):
            errors.append("files: expected a list of strings")
        elif record.get("available") is False and files:
            errors.append("files: an unavailable player must not bundle files")
    return errors
