import json
import pytest
from tools.h0 import h39_trace, h40_maxima, h41_temporal
from tools.h0.h40_maxima import a, BASE, trial


@pytest.mark.local_evidence("reports/h0/h39_trace/result.json")
def test_h39_evidence():
    data=json.loads((BASE.parent/"h39_trace/result.json").read_bytes())
    assert data["registration"]==a.screen.digest(h39_trace.REG)
    for src in h39_trace.SOURCES:
        assert data["sources"][src.name]==a.screen.digest(src/"rows.jsonl")
    assert len(data["views"])==23
    for v in data["views"].values():
        g=v["groups"]
        for key in ("n","moving","preserve","suppress","ties","large_before","large_after"):
            assert g["all"][key]==g["agree"][key]+g["rest"][key]
        for x in v["quiet"].values():
            assert x["p95"]>v["limit"] and x["new"]==x["better"]+x["worse"]+x["ties"]


@pytest.mark.local_evidence("reports/h0/h40_maxima/result.json", "reports/h0/h41_temporal/result.json")
@pytest.mark.parametrize("module",[h40_maxima,h41_temporal])
def test_peak_reports(module):
    folder=BASE.parent/module.__name__.split(".")[-1]
    result=json.loads((folder/"result.json").read_bytes())
    assert result["registration"]==a.screen.digest(module.REG)
    assert result["baseline"]==a.screen.digest(BASE/"rows.jsonl")
    assert result["rows"]==a.screen.digest(folder/"rows.jsonl")
    rows=list(map(json.loads,(folder/"rows.jsonl").read_text().splitlines()))
    for r,b in zip(rows,map(json.loads,(BASE/"rows.jsonl").read_text().splitlines()),strict=True):
        assert r["clip"]==b["clip"] and r["n"]==b["n"]
        if r["n"]>=50:
            for k in ("rounded","shipped"):
                assert r[k]==b[k] and r["fidelity"][k]==b["fidelity"][k]
            for k in module.ARMS:
                for band in ("stable","moving"):
                    assert r["fidelity"][k][band]["pairs"]==b["fidelity"]["shipped"][band]["pairs"]
    assert result["measured"]==23
    assert all(result[k]==v for k,v in trial.report(rows,module.ARMS).items())
    for k in module.ARMS:
        views=[v for g in result["checks"].values() for v in g[k]["checks"].values()]
        assert sum("motion" not in v["missing"] for v in views)==36
