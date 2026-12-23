"""H46 paired comparison of H43 and H45 on measured clipped views."""
from tools.h0 import h43_assist as old, h45_pixel as new
from tools.h0.h34_stabilize import a, np, panel, h22, Path, json, count

REG=old.REG.with_name("h46_cost_1_5.json")
BASE=old.BASE.parent


def partition(ref,base,x,y,limit):
    moving=abs(ref)>.10
    mag=abs(base)
    def stats(m):
        before,after=abs(x[m]-ref[m]),abs(y[m]-ref[m])
        high,now=abs(x[m])>limit,abs(y[m])>limit
        return dict(n=count(m),before=float(before.sum()),after=float(after.sum()),
                    extra=count(after>.10)-count(before>.10),better=count(after<before),
                    worse=count(after>before),down=count(high&~now),up=count(now&~high))
    return {kind:{key:stats(mask&part) for key,part in
            dict(weak=mag<1/64,medium=(mag>=1/64)&(mag<1/16),strong=mag>=1/16).items()}
            for kind,mask in (("moving",moving),("stable",~moving))}


def replay(root,r,s):
    light,codes,frames,truth=panel.load(root/r["clip"]/"inputs",r["hashes"])
    cfg=a.h.load_config(None)
    mask=(frames[1:].max(-1)>=cfg["band_lower_codes"]["clipped"])&(
        abs(np.diff(frames.astype(np.int16),axis=0)).max(-1)<=cfg["still_codes_clipped"])
    def delta(x):
        y=np.stack([h22.QA._luminance_2020(v,"rec2020") for v in x])
        if np.any(y[1:][mask]<=0) or np.any(y[:-1][mask]<=0):
            raise ValueError("Invalid luminance")
        return np.log2(y[1:][mask]).astype(float)-np.log2(y[:-1][mask]).astype(float)
    ref,base=delta(truth),delta(light)
    def measure(mod,record,arm):
        d=delta(mod.render(light,codes,arm))
        hist=h22.QA._Hist()
        hist.add(abs(d))
        score=a.h.stats(hist,cfg)
        if any(score[k]!=v for k,v in record[arm]["bands"]["clipped"].items()):
            raise ValueError("Clipped p95 drift")
        for name,m in (("moving",abs(ref)>.10),("stable",abs(ref)<=.10)):
            err=abs(d[m]-ref[m])
            saved=record["fidelity"][arm][name]
            if len(err)!=saved["pairs"] or abs(err.sum()-saved["absolute"])>1e-8 or count(err>.10)!=saved["large"]:
                raise ValueError("Signed error drift")
        return d
    x=measure(old,r,"damp")
    y=measure(new,s,"lift")
    limit=r["shipped"]["bands"]["clipped"]["p95"]+.01
    return dict(look=r["look"],limit=limit,groups=partition(ref,base,x,y,limit))


def main(root,dest):
    sources,panels={},[]
    for mod in (old,new):
        folder=BASE/mod.__name__.split(".")[-1]
        saved=json.loads((folder/"result.json").read_bytes())
        src=folder/"rows.jsonl"
        if saved["rows"]!=a.screen.digest(src) or saved["manifest"]!=a.screen.digest(root/"manifest.json"):
            raise ValueError("Source drift")
        sources[folder.name]=saved["rows"]
        panels.append(list(map(json.loads,src.read_text().splitlines())))
    views={}
    for r,s in zip(*panels,strict=True):
        if any(r[k]!=s[k] for k in ("clip","n","look")):
            raise ValueError("Panel drift")
        if r["n"]<50 or r["shipped"]["bands"]["clipped"]["result"]=="NOT_MEASURED":
            continue
        if any(r[k]!=s[k] for k in ("hashes","shipped","adjacent")):
            raise ValueError("Control drift")
        views[r["clip"]]=replay(root,r,s)
    if len(views)!=23 or len(panels[0])!=50:
        raise ValueError("Missing views")
    a.screen.dump(dest,dict(registration=a.screen.digest(REG),sources=sources,views=views))


if __name__=="__main__":
    import sys
    main(*map(Path,sys.argv[1:]))
