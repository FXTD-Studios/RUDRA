"""FXTD Studios datasets: the real names behind the public labels (6 Dec 2026).

The repository names FXTD's own footage only by labels (seta, setb, ...; tools/scrub_fxtd_names.py). On FXTD's
machines configs/local/fxtd_names.json (git-ignored) holds the real names; code that matches real scene ids, reads
the footage or opens a folder on G: asks here. Without that file everything stays as labelled.
"""
from __future__ import annotations

import json
from functools import lru_cache
from pathlib import Path

_FILE = Path(__file__).resolve().parents[1] / "configs" / "local" / "fxtd_names.json"


@lru_cache(maxsize=1)
def _names() -> dict:
    try:
        return json.loads(_FILE.read_text(encoding="utf-8"))
    except (OSError, ValueError):
        return {}


def aliases(label: str) -> tuple[str, ...]:
    """The label and the real names it stands for (lower case), e.g. for matching scene ids."""
    return (label, *(_names().get("aliases", {}).get(label, [])))


def local_path(key: str, default: str) -> str:
    """A source's real folder on this machine, else `default` (the labelled one)."""
    return _names().get("paths", {}).get(key, default)


def real_path(path: str) -> str:
    """A path whose labelled folder names (on G:) are replaced by the real ones on this machine."""
    for label, real in _names().get("dirs", {}).items():
        path = path.replace(label, real)
    return path


def with_aliases(table: dict) -> dict:
    """A table keyed by labels, also keyed by each label's real names (same values)."""
    out = dict(table)
    for k, v in table.items():
        for a in aliases(k)[1:]:
            out.setdefault(a, v)
    return out
