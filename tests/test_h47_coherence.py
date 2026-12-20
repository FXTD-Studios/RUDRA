import pytest

from tools.h0 import h46_cost as cost, h47_coherence as model
from tools.h0.h34_stabilize import a, np, json


@pytest.mark.local_evidence("reports/h0/h46_cost/result.json")
def test_trace_matches_both_saved_populations():
    trace=json.loads((cost.BASE/"h46_cost/result.json").read_bytes())
    assert a.screen.digest(cost.REG)==trace["registration"]
    assert len(trace["views"])==23
    for folder,key in (("h43_assist","before"),("h45_pixel","after")):
        assert trace["sources"][folder]==a.screen.digest(cost.BASE/folder/"rows.jsonl")
        summary=json.loads((cost.BASE/folder/"result.json").read_bytes())
        for band in ("moving","stable"):
            expected=summary["totals"]["damp" if key=="before" else "lift"][band]
            rows=[v for view in trace["views"].values() for v in view["groups"][band].values()]
            assert sum(r["n"] for r in rows)==expected["pairs"]
            assert abs(sum(r[key] for r in rows)-expected["absolute"])<1e-8


def test_coherence_and_cut():
    d=np.array([[.01,.02,.02,.07]])
    step=np.array([[.01,.0625,.0625,.07]])
    local=np.array([[1.,2.,.6,1.]])
    mean=np.array([[1.,1.5,.7,1.]])
    mask=local>0
    args=d,step,local,mean,mask,mask,mask
    small=model.guard(*args,"ratio")
    large=model.guard(*args,"fullcode")
    assert small[0,1]<large[0,1] and small[0,2]>large[0,2]
    assert small[0,0]==large[0,0] and small[0,3]==large[0,3]
    rng=np.random.default_rng(47)
    x=rng.uniform(200,995,(7,4,6,3))
    codes=rng.integers(251,256,x.shape,dtype=np.uint16)*257
    for mode in ("fullcode","ratio"):
        out=model.render(x,codes,mode,(0,3))
        np.testing.assert_array_equal(out,np.concatenate([model.render(x[i:j],codes[i:j],mode)
                                                        for i,j in ((0,3),(3,7))]))
        assert out.max()<=a.h.LIMIT
