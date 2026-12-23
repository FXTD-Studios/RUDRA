import json

import numpy as np
import pytest

from tools.h0 import h52_adaptive as prior, h53_audit as audit, h53_quiet as model


def test_quiet_needs_support_and_small_shipped_changes():
    n = 1000
    local = np.zeros(n)
    mask = np.ones(n, bool)
    delta = np.full(n, .03)
    assert model.quiet(delta, local, mask, mask)
    delta[-101:] = .04
    assert not model.quiet(delta, local, mask, mask)
    mask[0] = False
    assert not model.quiet(np.full(n, .01), local, mask, np.ones(n, bool))
    local[:] = 2
    assert not model.quiet(np.full(n, .01), local, np.ones(n, bool), np.ones(n, bool))


def test_quiet_guard_caps_increases_and_keeps_reductions(monkeypatch):
    delta = np.array([.02, -.02, .05, .0])
    monkeypatch.setattr(model, "quiet", lambda *a: True)
    monkeypatch.setattr(prior.h50_shot, "guard", lambda d, s, *a: s)
    step = np.array([.09, -.09, .01, .0])
    out = model.guard(delta, step, None, None, None, None, None, "shot")
    np.testing.assert_allclose(out, [.025, -.025, .01, 0.])
    monkeypatch.setattr(model, "quiet", lambda *a: False)
    np.testing.assert_array_equal(model.guard(delta, step, None, None, None, None, None, "shot"), step)


def test_render_modes_and_cut_reset():
    rng = np.random.default_rng(53)
    codes = rng.integers(251, 256, (8, 24, 24, 3), dtype=np.uint16) * 257
    light = rng.uniform(390, 430, codes.shape)
    out = model.render(light, codes, "quiet", (0, 4, 5))
    expected = np.concatenate([model.render(light[i:j], codes[i:j], "quiet")
                               for i, j in ((0, 4), (4, 5), (5, 8))])
    np.testing.assert_array_equal(out, expected)
    np.testing.assert_array_equal(out[4], light[4])
    np.testing.assert_array_equal(model.render(light, codes, "adaptive"),
                                  prior.render(light, codes, "adaptive"))
    with pytest.raises(ValueError):
        model.render(light, codes, "quiet", (8,))


@pytest.mark.local_evidence("reports/h0/h53_quiet/audit.json")
def test_saved_audit_and_release_checks():
    root = prior.h50_report.BASE / "h53_quiet"
    data = json.loads((root / "audit.json").read_bytes())
    assert audit.audit(root) == data
    assert data["scenes"] == 185 and len(data["views"]) == 118 and len(data["support"]) == 12
    totals = data["totals"]["quiet"]
    assert not totals["absolute_fail"] and not totals["relative_fail"]
    assert data["studio_kontrast"]["quiet"] <= data["studio_kontrast"]["limit"]
    assert all(v["arms"]["quiet"]["p95"] <= .094 for v in data["long"].values())
    for views in (data["views"], data["long"]):
        for v in views.values():
            arm = v["arms"]["quiet"]
            assert arm["absolute"] == (arm["p95"] <= .10)
            assert arm["relative"] == (arm["p95"] - v["arms"]["shipped"]["p95"] <= .010000000001)
