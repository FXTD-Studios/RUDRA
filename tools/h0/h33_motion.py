"""Distinguish HDR changes from flicker at fixed clipped endpoints."""
from tools.h0 import h32_floor as floor
from tools.h0.h32_floor import Path, json, np, a, h22, count

BASE=floor.BASE.parent/"h32_floor"
REG=a.REG.with_name("h33_motion_1_5.json")


def split(truth,mask,diff,fixed,protected,stats):
    y=np.stack([h22.QA._luminance_2020(x,"rec2020") for x in truth])
    now,then=y[1:][mask],y[:-1][mask]
    valid=(now>0)&(then>0)
    moving=np.zeros_like(valid)
    moving[valid]=abs(np.log2(now[valid])-np.log2(then[valid]))>.1
    high=fixed&(diff>.1)
    def group(m):
        return dict(stable=count(m&valid&~moving),moving=count(m&moving),unknown=count(m&~valid))
    return dict(fixed=group(high),individual=group(high&protected),propagated=group(high&~protected),
                replay=stats(np.where(fixed,diff,0.)),
                retained=stats(np.where(fixed&(moving|~valid),diff,0.)))


def main(root,dest):
    src=BASE/"result.json"
    meta=json.loads(src.read_bytes())
    rows=floor.BASE/"rows.jsonl"
    if a.screen.digest(rows)!=meta["baseline"]:
        raise ValueError("Panel drift")
    views={}
    for r in map(json.loads,rows.read_text().splitlines()):
        key=r["clip"]
        if key in meta["views"]:
            v=floor.trace(root,r,inspect_pairs=split)
            if v["replay"]!=meta["views"][key]["floor"]:
                raise ValueError("Floor drift")
            views[key]=v
    if views.keys()!=meta["views"].keys():
        raise ValueError("Incomplete panel")
    a.screen.dump(dest,dict(views=views,registration=a.screen.digest(REG),baseline=a.screen.digest(src)))
    for k,v in views.items():
        if v["replay"]["result"]=="FAIL":
            print(k,v["fixed"],v["retained"]["p95"])


if __name__=="__main__":
    import sys
    main(*map(Path,sys.argv[1:]))
