import json
import numpy as np
import pytest
from tools.h0 import h44_guard as run


@pytest.mark.parametrize("mode",["spatial","temporal"])
def test_bound_and_isolation(mode):
    d=np.array([[.01,.02,.4],[.05,.01,.1]])
    step=np.array([[.01,.0625,.4],[.0625,.01,.1]])
    z=np.ones_like(d)
    valid=z.astype(bool)
    valid[:,2]=False
    out=run.guard(d,step,z,z,z>0,np.ones((1,3),bool),valid,mode)
    assert out[0,1]==.0625
    assert out[0,0]==min(.01+1/64,(.02 if mode=="spatial" else .05)+1/128)
    assert out[1,1]==min(.01+1/64,(.05 if mode=="spatial" else .02)+1/128)
    np.testing.assert_array_equal(out[:,2],step[:,2])
    rng=np.random.default_rng(44)
    light=rng.uniform(100,999,(7,4,5,3))
    codes=rng.integers(252,256,light.shape,dtype=np.uint16)*257
    codes[:,0]=100*257
    image=run.render(light,codes,mode,(0,3,6))
    np.testing.assert_array_equal(image,np.concatenate([run.render(light[i:i+3],codes[i:i+3],mode)
                                                        for i in (0,3,6)]))
    np.testing.assert_array_equal(image[:,0],light[:,0])
    assert image.max()<=run.a.h.LIMIT


def verify(module):
    root=module.BASE.parent
    folder=root/module.__name__.split(".")[-1]
    digest=module.a.screen.digest
    summary=json.loads((folder/"result.json").read_bytes())
    src=folder/"rows.jsonl"
    assert summary["rows"]==digest(src) and summary["registration"]==digest(module.REG)
    assert summary["baseline"]==digest(module.BASE/"rows.jsonl")
    rows=list(map(json.loads,src.read_text().splitlines()))
    for r,b in zip(rows,map(json.loads,(root/"h41_temporal/rows.jsonl").read_text().splitlines()),strict=True):
        assert r["clip"]==b["clip"] and r["n"]==b["n"]
        if r["n"]>=50:
            for k in ("shipped","adjacent"):
                assert r[k]==b[k] and r["fidelity"][k]==b["fidelity"][k]
    assert all(summary[k]==v for k,v in module.trial.report(rows,module.ARMS).items())
    assert summary["measured"]==23
    for k in module.ARMS:
        checks=[v for g in summary["checks"].values() for v in g[k]["checks"].values()]
        assert sum("motion" not in c["missing"] for c in checks)==36
    long=json.loads((folder/"long.json").read_bytes())
    old=json.loads((root/"h42_error/long.json").read_bytes())
    assert long["registration"]==digest(module.REG)
    assert all(long[k]==old[k] for k in ("cli","frames","source","manifest"))
    for r,b in zip(long["rows"],old["rows"],strict=True):
        assert r["clip"]==b["clip"]
        for k in ("shipped","adjacent"):
            assert r[k]==b[k] and r["fidelity"][k]==b["fidelity"][k]
        for k in module.ARMS[1:]:
            assert r["checks"][k]==module.a.h9_report.temporal(r["shipped"],r[k])


@pytest.mark.local_evidence("reports/h0/h44_guard/result.json")
def test_h44_replay():
    verify(run)


@pytest.mark.local_evidence("reports/h0/h45_pixel/result.json")
def test_h45_replay():
    from tools.h0 import h45_pixel
    verify(h45_pixel)


@pytest.mark.local_evidence("reports/h0/h47_coherence/result.json")
def test_h47_replay():
    from tools.h0 import h47_coherence
    verify(h47_coherence)
