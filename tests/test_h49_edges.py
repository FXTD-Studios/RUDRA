import json
from pathlib import Path

import numpy as np
import pytest

from tools.h0 import h49_cache as cache, h49_edges as edges


def test_disjoint_selection_is_order_independent():
    rows = [dict(split="train", scene_id=str(i)) for i in range(416)]
    chosen = cache.selection(rows)
    assert len(set(chosen)) == 32
    assert cache.selection(reversed(rows + rows)) == chosen
    with pytest.raises(ValueError):
        cache.selection(rows + [dict(split="val", scene_id=chosen[0])])
    with pytest.raises(ValueError):
        cache.selection(rows[:-1])


def test_edge_threshold_border_and_either_endpoint():
    codes = np.full((4, 2, 4, 3), 250 * 257, np.uint16)
    codes[1, 0, 0] += 4 * 257
    codes[2, 0, 3] += 4 * 257 - 1
    expected = np.zeros((3, 2, 4), bool)
    expected[:2, :, :2] = True
    np.testing.assert_array_equal(edges.edge_mask(codes), expected)


def test_reference_and_relative_boundaries():
    ref = np.array([-.10, .10001, -.2, 0])
    x = np.array([.06, .08, -.06, 0])
    y = np.array([.08, .06, -.06, 0])
    groups = edges.partition(ref, np.array([True, True, False, False]),
                             dict(shipped=x, ratio=x, near=y), .06)
    assert groups["stable_edge"]["up"] == 1
    assert groups["moving_edge"]["down"] == 1
    assert groups["stable_edge_changed"]["near_agree"] == 0
    assert groups["moving_flat"]["near_agree"] == 1
    assert groups["moving_flat_changed"]["pairs"] == 0
    assert groups["stable_flat"]["pairs"] == 1
    assert groups["stable_flat"]["near_agree"] == 0


def test_missing_support_kept_and_view_drift_rejected():
    rows = [dict(clip="00_" + look, scene="A", look=look, n=49) for look in cache.a.LOOKS]
    edges.validate(rows, ["A"])
    result = edges.summarize(rows)
    assert result["listed"] == 2 and result["measured"] == 0 and not result["checks"]
    for bad in (rows[::-1], rows[:1], [dict(rows[0], n=50), rows[1]]):
        with pytest.raises(ValueError):
            edges.validate(bad, ["A"])


@pytest.mark.local_evidence("reports/h0/h49_edges/result.json")
def test_saved_panel_reconstructs_both_looks():
    root = Path(__file__).resolve().parents[1] / "reports/h0/h49_edges"
    result = json.loads((root / "result.json").read_bytes())
    assert result["registration"] == cache.a.screen.digest(cache.REG)
    assert result["rows"] == cache.a.screen.digest(root / "rows.jsonl")
    rows = list(map(json.loads, (root / "rows.jsonl").read_bytes().splitlines()))
    assert len(set(result["sources"].values())) == len(result["sources"]) == 32
    edges.validate(rows, result["sources"])
    for look in cache.a.LOOKS:
        group = [r for r in rows if r["look"] == look]
        assert result["looks"][look] == edges.summarize(group)
        for row in group:
            if row["n"] < 50:
                continue
            clipped = row["shipped"]["bands"]["clipped"]
            assert ("groups" in row) == (clipped["result"] != "NOT_MEASURED")
            if "groups" in row:
                total = sum(v["pairs"] for k, v in row["groups"].items() if not k.endswith("_changed"))
                assert total == clipped["pairs"]


@pytest.mark.local_evidence("reports/h0/h49_edges/replay.json")
def test_replay_matches_h48_and_is_disjoint():
    root = Path(__file__).resolve().parents[1] / "reports/h0"
    replay = json.loads((root / "h49_edges/replay.json").read_bytes())
    old = root / "h48_persistence/rows.jsonl"
    assert replay["baseline"] == cache.a.screen.digest(old)
    assert replay["registration"] == cache.a.screen.digest(cache.REG)
    rows = {r["clip"]: r for r in map(json.loads, old.read_bytes().splitlines())}
    new = json.loads((root / "h49_edges/result.json").read_bytes())
    assert not set(new["sources"]).intersection(r["scene"] for r in rows.values())
    assert len({v["clip"] for v in replay["views"]}) == len(replay["views"]) == 23
    for view in replay["views"]:
        base = rows[view["clip"]]
        for kind in ("moving", "stable"):
            for arm in ("shipped", "ratio", "near"):
                expected = base["fidelity"][arm][kind]
                for field in ("pairs", "absolute", "large"):
                    key = field if field == "pairs" else arm + "_" + field
                    total = sum(view["groups"][kind + suffix][key] for suffix in ("_edge", "_flat"))
                    assert abs(total - expected[field]) < 1e-8


@pytest.mark.local_evidence("reports/h0/h49_edges/stages.json")
def test_stage_totals_and_failure_membership():
    root = Path(__file__).resolve().parents[1] / "reports/h0"
    stages = json.loads((root / "h49_edges/stages.json").read_bytes())
    for name in ("h48_persistence", "h49_edges"):
        source = root / name / "rows.jsonl"
        assert stages[name]["baseline"] == cache.a.screen.digest(source)
        expected = set()
        for row in map(json.loads, source.read_bytes().splitlines()):
            if row["n"] < 50:
                continue
            base = row["shipped"]["bands"]["clipped"]
            if base["result"] != "NOT_MEASURED" and any(
                    row[k]["bands"]["clipped"]["p95"] > base["p95"] + .01 + 1e-12
                    for k in edges.ARMS):
                expected.add(row["clip"])
        assert expected == {v["clip"] for v in stages[name]["views"]}
        for view in stages[name]["views"]:
            prev = view["stages"]["shipped"]["above"]
            for stage in view["stages"].values():
                assert stage["above"] == prev + stage["up"] - stage["down"]
                assert stage["stable_edge_up"] + stage["stable_flat_up"] == stage["stable_up"]
                assert 0 <= stage["stable_up"] <= stage["up"] <= view["pairs"]
                prev = stage["above"]
