"""The Flash API registry (tools/api_registry/flash_api.json), for the translator's reports.

A game's engine copy may not carry the file: registry() is then None and the translator says
nothing about APIs (an ordinary AS2C_TODO as before).
"""
import json
from pathlib import Path

_PATH = Path(__file__).resolve().parents[1] / "api_registry" / "flash_api.json"
_registry = None
_loaded = False


def registry():
    """class name -> entry (status, where, members...), or None when the file is not there"""
    global _registry, _loaded
    if not _loaded:
        _loaded = True
        # a file of another shape (a list, "classes" not an object) is no registry: it raised TypeError or
        # gave a list, and emit.missing_api's reg.get() crashed (audit CODE_REVIEW_TOOLS_B 2026-12-08,
        # flash_api.py:20-22)
        try:
            data = json.loads(_PATH.read_text(encoding="utf-8"))
        except (OSError, ValueError):
            data = None
        classes = data.get("classes") if isinstance(data, dict) else None
        _registry = classes if isinstance(classes, dict) else None
    return _registry
