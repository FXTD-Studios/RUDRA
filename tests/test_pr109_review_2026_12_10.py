"""PR #109 review (10 Dec 2026): the fixes made for the review's findings that were still open."""
from __future__ import annotations

import json
import sys
from pathlib import Path

import pytest

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO))


def test_an_append_refuses_pairs_rendered_another_way(tmp_path):
    """pipeline/prepare_pairs.check_sentinel compares the renderer's settings too: the paths that could be drawn,
    the exposure jitter and the codec share."""
    from pipeline.prepare_pairs import check_sentinel
    base = {"hdr_io_version": 2, "storage": {"mode": "pq"}, "target_size": [1920, 1080], "tonemap": "mix:v2",
            "tonemap_ev": 0.0, "sdr_encoding": "srgb", "sdr_paths": ["aces1", "aces2", "lut:arri_logc3"],
            "ev_jitter": 0.5, "codec_probability": 0.5}
    check_sentinel(tmp_path, base)                      # a new directory: written
    check_sentinel(tmp_path, dict(base))                # the same settings: an append goes on
    for key, value in (("sdr_paths", ["aces1", "aces2"]), ("ev_jitter", 0.25), ("codec_probability", 0.0)):
        with pytest.raises(SystemExit):
            check_sentinel(tmp_path, {**base, key: value})
    assert json.loads((tmp_path / "_ingest_config.json").read_text(encoding="utf-8")) == base


def test_the_shoulder_cache_keeps_only_entries_features_counts_as_done(tmp_path):
    """tools/train_shoulder_1_5.load_cache takes the entries the features command counts as done (features and
    the cost table both there), so a failed read is neither trained on nor skipped."""
    sys.path.insert(0, str(REPO / "tools"))
    np = pytest.importorskip("numpy")
    import train_shoulder_1_5 as ts
    cache = tmp_path / "c.jsonl"
    rows = [{"split": "train", "scene": "a", "set": "s", "features": [0.1], "pu": {"-3": [1.0], "+3": [1.0]}},
            {"split": "train", "scene": "b", "set": "s", "features": None, "pu": None},
            {"split": "train", "scene": "c", "set": "s", "features": [0.2], "pu": {}}]
    cache.write_text("".join(json.dumps(r) + "\n" for r in rows), encoding="utf-8")
    assert [e["scene"] for e in ts.load_cache(cache)] == ["a"]
    assert np is not None
