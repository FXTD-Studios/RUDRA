import json

import numpy as np
import pytest

from tools.h0 import h49_cache, h50_shot as model, h50_report as report


def test_support_and_robust_percentile():
    d = np.full(1002, -.04)
    d[:99] = .12
    local = np.full(d.shape, -2.)
    bright = np.ones_like(local, bool)
    linked = bright.copy()
    bright[-1] = linked[-2] = False
    assert model.ceiling(d, local, bright, linked) == pytest.approx(.045)
    local[0] = 2.0001
    assert model.ceiling(d, local, bright, linked) == 0.
    local[0] = 2.
    d[:200] = -.12
    assert model.ceiling(d, local, bright, linked) == .09375


def test_shot_cap_only_limits_boosts():
    d = np.array([-.02, .04, .16, .08, .02])
    proposed = np.array([-.09, .04, .09375, .09, .01])
    np.testing.assert_allclose(model.restrict(d, proposed, .06, "shot"),
                               [-.06, .04, .09375, .08, .01])
    np.testing.assert_allclose(model.restrict(d, proposed, .06, "bounded"),
                               [-.02-1/128, .04, .09375, .08, .01])
    np.testing.assert_allclose(model.restrict(d, proposed, 0, "shot"),
                               [-.02, .04, .09375, .08, .01])
    with pytest.raises(ValueError):
        model.restrict(d, proposed, .06, "unknown")


@pytest.mark.parametrize("mode", model.CANDIDATES)
def test_cut_resets_percentile_and_temporal_support(mode):
    rng = np.random.default_rng(50)
    light = rng.uniform(400, 460, (9, 20, 20, 3))
    light[:4] = rng.uniform(400, 402, light[:4].shape)
    codes = rng.integers(252, 256, light.shape, dtype=np.uint16) * 257
    out = model.render(light, codes, mode, (0, 4, 5))
    expected = np.concatenate([model.render(light[i:j], codes[i:j], mode)
                               for i, j in ((0, 4), (4, 5), (5, 9))])
    np.testing.assert_array_equal(out, expected)
    np.testing.assert_array_equal(out[4], light[4])
    assert np.isfinite(out).all() and out.max() <= report.a.h.LIMIT
    with pytest.raises(ValueError):
        model.render(light, codes, mode, (9,))
    with pytest.raises(ValueError):
        model.render(light, codes, "unknown")


def test_fresh_block_is_complete_and_disjoint():
    rows = [dict(scene_id=str(i), split="train") for i in range(416)]
    old = h49_cache.selection(rows)
    new = h49_cache.selection(reversed(rows), start=32)
    assert len(set(old + new)) == 64
    for start in (-1, 385):
        with pytest.raises(ValueError):
            h49_cache.selection(rows, start=start)


def test_missing_support_cannot_be_zero_error():
    summary = report.summarize([dict(n=0)])
    assert summary["listed"] == 1 and summary["eligible"] == summary["measured"] == 0
    assert not summary["checks"]
    for arm in report.ARMS:
        assert summary["errors"][arm]["moving"]["mae"] is None


@pytest.mark.local_evidence("reports/h0/h50_shot/h18/result.json")
def test_panel_evidence_and_scoring():
    base = report.BASE / "h50_shot"
    cfg = json.loads(model.REG.read_bytes())
    seen = set()
    for folder, n, panel in (("h18", 50, "h48_persistence"), ("h49", 64, "h49_edges"),
                             ("fresh", 64, "fresh")):
        path = base / folder
        result = json.loads((path / "result.json").read_bytes())
        assert result["panel"] == panel
        assert result["registration"] == report.a.screen.digest(model.REG)
        data = path / "rows.jsonl"
        assert result["rows"] == report.a.screen.digest(data)
        rows = list(map(json.loads, data.read_bytes().splitlines()))
        assert len(rows) == len({r["clip"] for r in rows}) == n
        scenes = {r["scene"] for r in rows}
        assert len(scenes) == n // 2 and not seen.intersection(scenes)
        seen.update(scenes)
        if panel in cfg["prior"]:
            prior = report.BASE / panel
            assert cfg["prior"][panel] == report.a.screen.digest(prior / "result.json")
            for r, old in zip(rows, map(json.loads, (prior / "rows.jsonl").read_bytes().splitlines()), strict=True):
                for key in ("clip", "scene", "look", "n", "shipped", "near"):
                    assert r.get(key) == old.get(key)
        else:
            assert set(result["sources"]) == scenes
            assert len(set(result["sources"].values())) == 32
        for look in report.a.LOOKS:
            group = [r for r in rows if r["look"] == look]
            assert {r["scene"] for r in group} == scenes
            assert result["looks"][look] == report.summarize(group)
            for r in group:
                if r["n"] >= 50:
                    measured = r["shipped"]["bands"]["clipped"]["result"] != "NOT_MEASURED"
                    assert ("fidelity" in r) == measured
    assert len(seen) == 89


@pytest.mark.local_evidence("reports/h0/h50_shot/long.json")
def test_long_evidence():
    data = json.loads((report.BASE / "h50_shot/long.json").read_bytes())
    assert data["registration"] == report.a.screen.digest(model.REG)
    assert data["frames"] == 33 and len(data["rows"]) == 2
    for row in data["rows"]:
        for arm in model.ARMS:
            assert row["checks"][arm] == report.a.h9_report.temporal(row["shipped"], row[arm])


def test_suppression_boundary_and_direction():
    from tools.h0.h50_attribution import buckets
    groups = buckets(np.array([.2, -.1, .2, .01]), np.array([-.11, .13, .1, -.1]),
                     np.array([-.1, .10, .09, -.09]))
    assert all(v["pairs"] == 1 for v in groups.values())
    assert groups["moving_suppressed"]["better"] == 1
    assert groups["moving_other"]["worse"] == 1


@pytest.mark.local_evidence("reports/h0/h50_shot/attribution.json")
def test_attribution_totals():
    root = report.BASE / "h50_shot"
    data = json.loads((root / "attribution.json").read_bytes())
    for panel in ("h18", "h49", "fresh"):
        source = root / panel / "rows.jsonl"
        assert data[panel]["rows"] == report.a.screen.digest(source)
        rows = {r["clip"]: r for r in map(json.loads, source.read_bytes().splitlines()) if "fidelity" in r}
        views = data[panel]["views"]
        assert len(rows) == len(views) and set(rows) == {v["clip"] for v in views}
        for v in views:
            row = rows[v["clip"]]
            assert v["look"] == row["look"]
            for kind in ("moving", "stable"):
                pair = [v["groups"][kind + suffix] for suffix in ("_suppressed", "_other")]
                for arm, field in (("shipped", "before"), ("shot", "after")):
                    ref = row["fidelity"][arm][kind]
                    assert sum(p["pairs"] for p in pair) == ref["pairs"]
                    assert abs(sum(p[field] for p in pair) - ref["absolute"]) < 1e-8
