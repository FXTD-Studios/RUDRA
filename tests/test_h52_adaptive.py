import json

import numpy as np
import pytest

from tools.h0 import h52_adaptive as model, h52_audit as audit


def test_budget_uses_existing_changes_and_resets_at_low_support():
    mask = np.ones(1000, bool)
    delta = np.zeros(1000)
    base = np.full(1000, .097)
    assert model.budget(delta, base, mask) == 20
    base[:5] = -.098
    assert model.budget(delta, base, mask) == 15
    delta[:50] = -.11
    assert model.budget(delta, base, mask) == 10
    delta[:150] = .11
    assert model.budget(delta, base, mask) == 0
    delta[:] = .10
    mask[-1] = False
    assert model.budget(delta, base, mask) == 0
    mask[-1] = True
    base[:21] = .1
    assert model.budget(delta, base, mask) == 0


def test_selection_rejects_weak_matches_and_is_deterministic():
    delta = np.array([-.2, .5, .2, .7, .8])
    baseline = np.sign(delta)*.09
    valid = np.array([1, 1, 1, 0, 1], bool)
    quality = np.array([.75, .9, .75, .95, .7499])
    out = model.select(delta, baseline, valid, quality, 2)
    np.testing.assert_array_equal(out, [-.2, .5, .09, .09, .09])
    np.testing.assert_array_equal(model.select(delta, baseline, valid, quality, 0), baseline)


def test_cut_and_unmeasured_fallback():
    rng = np.random.default_rng(52)
    codes = rng.integers(251, 256, (8, 24, 24, 3), dtype=np.uint16) * 257
    light = rng.uniform(390, 430, codes.shape)
    out = model.render(light, codes, "adaptive", (0, 4, 5))
    expected = np.concatenate([model.render(light[i:j], codes[i:j], "adaptive")
                               for i, j in ((0, 4), (4, 5), (5, 8))])
    np.testing.assert_array_equal(out, expected)
    np.testing.assert_array_equal(out[4], light[4])
    np.testing.assert_array_equal(model.render(light[:2], codes[:2], "adaptive"),
                                  model.render(light[:2], codes[:2], "shot"))
    with pytest.raises(ValueError):
        model.render(light, codes, "adaptive", (8,))
    with pytest.raises(ValueError):
        model.render(light, codes, "bad")


@pytest.mark.local_evidence("reports/h0/h52_adaptive/audit.json")
def test_saved_panel_and_long_checks():
    root = model.h50_report.BASE / "h52_adaptive"
    data = json.loads((root / "audit.json").read_bytes())
    assert audit.audit(root) == data
    assert data["scenes"] == 153 and len(data["support"]) == 10
    assert len(data["known"]) == 5 and len(data["long"]) == 2
    assert sum(s["clipped"] for s in data["support"].values()) == len(data["views"])
    for views in (data["views"], data["long"]):
        for v in views.values():
            arm = v["arms"]["adaptive"]
            assert arm["absolute"] == (arm["p95"] <= .10)
            assert arm["relative"] == (arm["p95"] - v["arms"]["shipped"]["p95"] <= .010000000001)
