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
        try:
            _registry = json.loads(_PATH.read_text(encoding="utf-8"))["classes"]
        except (OSError, ValueError, KeyError):
            _registry = None
    return _registry
