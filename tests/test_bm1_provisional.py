"""BM1 provisional test set: unit choice, tags and path mapping (tools/bm1/provisional.py)."""
from __future__ import annotations

import sys
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "tools" / "bm1"))
import provisional as P  # noqa: E402


def unit(trained: bool) -> dict:
    return {"ever_trained": trained, "splits": {}}


def test_median():
    assert P.median([]) is None
    assert P.median([3.0, 1.0, 2.0]) == 2.0
    assert P.median([4.0, 1.0, 2.0, 3.0]) == 2.5


def test_pick_units_keeps_only_untrained_open_and_owner_units():
    usage = {"units": {
        "polyhaven:a": unit(False), "polyhaven:b": unit(True), "ambientcg:c": unit(False),
        "fxtd:0123456789ab": unit(False), "hdm:d": unit(False), "netflix:meridian": unit(False),
        **{k: unit(False) for k in P.KEEP_FOR_FROZEN},
    }}
    assert P.pick_units(usage) == ["ambientcg:c", "fxtd:0123456789ab", "polyhaven:a"]


def test_heavy_clipping_rule_matches_registry():
    tags, sc, pk = P.tags_for("fxtd:x", {"sc": [0.04, 0.06, 0.07], "pk": [100.0, 300.0]}, {})
    assert tags == ["heavy_clipping"] and sc == 0.06 and pk == 200.0
    tags, _, _ = P.tags_for("fxtd:x", {"sc": [0.01], "pk": []}, {})
    assert tags == []


def test_registry_tags_win_where_the_registry_has_the_unit():
    reg = {"polyhaven:a": {"tags_from_names": ["daylight_exterior"], "tags_measured": [],
                           "sdr_clipped_fraction_median": 0.0, "peak_nits_median": 600.0}}
    tags, sc, pk = P.tags_for("polyhaven:a", {"sc": [0.5], "pk": [9.0]}, reg)
    assert tags == ["daylight_exterior"] and sc == 0.0 and pk == 600.0


def test_local_maps_corpora_paths_and_refuses_others(tmp_path):
    assert P.local("G:\\datasets\\corpora\\x\\hdr\\a.png", tmp_path) == P.CORPORA / "x" / "hdr" / "a.png"
    assert P.local("hdr/a.png", tmp_path) == tmp_path / "hdr" / "a.png"
    assert P.local("G:\\rudra_v02\\pairs_moves\\a.png", tmp_path) is None
    assert P.local("", tmp_path) is None
