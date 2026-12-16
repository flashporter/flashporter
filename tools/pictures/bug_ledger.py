"""The picture bug ledger: one entry per known difference between our pictures and a reference
(FFDec, the Flash Player or Ruffle), with how to reproduce it, what was expected and what came
out, which reference counts for parity, and an optional compatibility flag that keeps the
reference's behaviour when asked for. validate_entry says what is wrong with an entry;
policy_for says which behaviour a run with a given flag gets ("flashporter" unless the flag is
the entry's own).

Nothing writes a ledger yet: these are the rules one is checked against.
"""

REFERENCES = ("ffdec", "flashplayer", "ruffle")
PARITY_CRITERIA = ("ffdec", "flashplayer")
DEFAULT_POLICY = "flashporter"
ENTRY_FIELDS = (
    "id",
    "reference",
    "repro",
    "expected",
    "actual",
    "parity_criterion",
    "workaround",
    "regression_link",
)
WORKAROUND_FIELDS = ("flag", "default_policy")
STRING_FIELDS = ("repro", "expected", "actual", "regression_link")


def _is_string(value):
    return isinstance(value, str)


def validate_entry(entry) -> list[str]:
    """-> the problems with entry, always in the same order (empty when it is valid)"""
    if not isinstance(entry, dict):
        return ["entry must be a dict"]

    errors = []
    for name in ENTRY_FIELDS:
        if name not in entry:
            errors.append("missing field: %s" % name)
    for name in sorted(set(entry) - set(ENTRY_FIELDS)):
        errors.append("unknown field: %s" % name)

    if "id" in entry and (not _is_string(entry["id"]) or not entry["id"].strip()):
        errors.append("id must be a non-empty string")
    if "reference" in entry and entry["reference"] not in REFERENCES:
        errors.append("reference must be one of: %s" % ", ".join(REFERENCES))
    for name in STRING_FIELDS:
        if name in entry and not _is_string(entry[name]):
            errors.append("%s must be a string" % name)
    if ("parity_criterion" in entry
            and entry["parity_criterion"] not in PARITY_CRITERIA):
        errors.append("parity_criterion must be one of: %s"
                      % ", ".join(PARITY_CRITERIA))
    if "workaround" in entry:
        workaround = entry["workaround"]
        if not isinstance(workaround, dict):
            errors.append("workaround must be a dict")
        else:
            for name in WORKAROUND_FIELDS:
                if name not in workaround:
                    errors.append("missing field: workaround.%s" % name)
            for name in sorted(set(workaround) - set(WORKAROUND_FIELDS)):
                errors.append("unknown field: workaround.%s" % name)
            for name in WORKAROUND_FIELDS:
                if name in workaround and not _is_string(workaround[name]):
                    errors.append("workaround.%s must be a string" % name)
    return errors


def policy_for(entry, compat_flag=None) -> str:
    """-> the behaviour a run with compat_flag gets: the entry's own flag when it is that flag,
    otherwise DEFAULT_POLICY"""
    workaround = entry.get("workaround") if isinstance(entry, dict) else None
    if isinstance(workaround, dict):
        flag = workaround.get("flag")
        if _is_string(flag) and compat_flag == flag:
            return flag
    return DEFAULT_POLICY
