"""Recompute the research decisions without requiring the HDR cache."""
import json

import pytest

from tools.h0 import h29_trace, h30_temporal, h31_anchor


def read(path):
    return json.loads(path.read_bytes())


@pytest.mark.local_evidence("reports/h0/h29_trace/result.json")
def test_h29_trace_sources_and_counts():
    t=h29_trace
    result=read(t.BASE.parent/"h29_trace"/"result.json")
    assert result["registration"]==t.a.screen.digest(t.REG)
    assert result["baseline"]==t.a.screen.digest(t.BASE/"rows.jsonl")
    views=result["results"]
    assert set(views)=={f"{s}_aces{v}" for s in ("00","06","19","23") for v in (1,2)}
    for r in views.values():
        assert 0<=r["overlap"]<=r["recovered"]
        assert max(r["adjacent"],r["weight_change"],r["gain_change"])<=r["new"]


@pytest.mark.local_evidence("reports/h0/h30_temporal/result.json", "reports/h0/h31_anchor/result.json")
@pytest.mark.parametrize("run",[h30_temporal,h31_anchor])
def test_reproduce_decision(run):
    folder=run.panel.BASE.parent/run.__name__.split(".")[-1]
    result=read(folder/"result.json")
    meta=read(run.panel.BASE/"result.json")
    assert result["baseline"]==meta["rows"]==run.a.screen.digest(run.panel.BASE/"rows.jsonl")
    assert result["registration"]==run.a.screen.digest(run.REG)
    assert result["manifest"]==meta["manifest"]
    assert result["rows"]==run.a.screen.digest(folder/"rows.jsonl")
    rows=list(map(json.loads,(folder/"rows.jsonl").read_text().splitlines()))
    old=map(json.loads,(run.panel.BASE/"rows.jsonl").read_text().splitlines())
    for r,b in zip(rows,old,strict=True):
        assert r["clip"]==b["clip"] and r["n"]==b["n"]
        if r["n"]>=50:
            for k in ("shipped","luma","coordinated"):
                assert r[k]==b[k]
    computed=run.panel.report(rows,meta,arms=run.ARMS)
    assert all(result[k]==v for k,v in computed.items())
