"""H39 paired diagnostics. Substitution is arithmetic, not a rendered sequence."""
from tools.h0 import h36_motion as local, h38_strength as strength
from tools.h0.h34_stabilize import a, h22, panel, count, json, np, Path

REG=local.REG.with_name("h39_trace_1_5.json")
SOURCES=(local.BASE,local.BASE.parent/"h36_motion",local.BASE.parent/"h38_strength")


def compare(ref,base,filtered,agreement):
    suppressed=(abs(base)>.10)&(abs(filtered)<=.10)
    moving=abs(ref)>.10
    gain=abs(filtered-ref)-abs(base-ref)
    def describe(m):
        return dict(n=count(m),moving=count(m&moving),preserve=count(m&(gain>0)),
            suppress=count(m&(gain<0)),ties=count(m&(gain==0)),
            moving_preserve=count(m&moving&(gain>0)),stable_preserve=count(m&~moving&(gain>0)),
            saved=float(gain[m].sum()),large_before=count(m&(abs(filtered-ref)>.10)),
            large_after=count(m&(abs(base-ref)>.10)))
    groups={k:describe(m) for k,m in dict(all=suppressed,agree=suppressed&agreement,
        rest=suppressed&~agreement,retained=(abs(base)>.10)&(abs(filtered)>.10),
        introduced=(abs(base)<=.10)&(abs(filtered)>.10)).items()}
    return groups,dict(agree=suppressed&agreement,oracle=suppressed&(gain>0))


def crossing(ref,base,candidate,limit):
    before=abs(base)>limit
    after=abs(candidate)>limit
    new=after&~before
    diff=abs(candidate-ref)-abs(base-ref)
    return dict(new=count(new),removed=count(before&~after),moving=count(new&(abs(ref)>.10)),
                better=count(new&(diff<0)),worse=count(new&(diff>0)),ties=count(new&(diff==0)))


def trace(root,rows):
    row=rows[0]
    light,codes,frames,truth=panel.load(root/row["clip"]/"inputs",row["hashes"])
    cfg=a.h.load_config(None)
    mask=(frames[1:].max(-1)>=cfg["band_lower_codes"]["clipped"])&(
        abs(np.diff(frames.astype(np.int16),axis=0)).max(-1)<=cfg["still_codes_clipped"])
    def changes(images):
        y=np.stack([h22.QA._luminance_2020(x,"rec2020") for x in images])
        if np.any(y[1:][mask]<=0) or np.any(y[:-1][mask]<=0):
            raise ValueError("Unsupported reference")
        now,then=np.log2(y[1:][mask]),np.log2(y[:-1][mask])
        return now.astype(float)-then.astype(float),now-then
    def score(v):
        hist=h22.QA._Hist()
        hist.add(abs(v))
        return a.h.stats(hist,cfg)
    ref,_=changes(truth)
    def replay(record,k,out):
        d,raw=changes(out)
        saved=record[k]["bands"]["clipped"]
        actual=score(raw)
        if any(actual[key]!=v for key,v in saved.items()):
            raise ValueError((row["clip"],k,actual,saved))
        for name,m in (("moving",abs(ref)>.10),("stable",abs(ref)<=.10)):
            s=record["fidelity"][k][name]
            err=abs(ref-d)[m]
            if len(err)!=s["pairs"] or count(err>.10)!=s["large"] or abs(err.sum()-s["absolute"])>1e-8:
                raise ValueError("Fidelity drift")
        return d,raw
    base,br=replay(row,"shipped",light)
    filtered,fr=replay(row,"rounded",local.render(light,codes,"rounded"))
    y=codes.astype(np.int32)@np.array([2126,7152,722],np.int32)
    delta=np.diff(y,axis=0).astype(float)/2570000
    mean=np.stack([a.cv2.blur(x,(3,3),borderType=a.cv2.BORDER_REPLICATE) for x in delta])
    sign=np.sign(base)
    agree=(delta[mask]*sign>=.5)&(mean[mask]*sign>=.5)
    groups,restore=compare(ref,base,filtered,agree)
    limit=row["shipped"]["bands"]["clipped"]["p95"]+.01
    bounds={k:score(np.where(m,br,fr))["p95"] for k,m in restore.items()}
    quiet={}
    for record,module,arms in ((rows[1],local,("local","spatial")),(rows[2],strength,("soft","adaptive"))):
        for k in arms:
            p95=record[k]["bands"]["clipped"]["p95"]
            if p95>limit+1e-12:
                d,_=replay(record,k,module.render(light,codes,k))
                quiet[k]=dict(p95=p95,**crossing(ref,base,d,limit))
    return dict(look=row["look"],groups=groups,bounds=bounds,limit=limit,quiet=quiet)


def main(root,dest):
    a.cv2.setNumThreads(1)
    sources={}
    panels=[]
    manifest=a.screen.digest(root/"manifest.json")
    for folder in SOURCES:
        meta=json.loads((folder/"result.json").read_bytes())
        src=folder/"rows.jsonl"
        if meta["manifest"]!=manifest or meta["rows"]!=a.screen.digest(src):
            raise ValueError("Changed panel")
        sources[folder.name]=meta["rows"]
        panels.append(list(map(json.loads,src.read_text().splitlines())))
    views={}
    for rows in zip(*panels,strict=True):
        r=rows[0]
        if any(any(x[k]!=r[k] for k in ("clip","look","n")) for x in rows):
            raise ValueError("Panel mismatch")
        if r["n"]<50 or r["shipped"]["bands"]["clipped"]["result"]=="NOT_MEASURED":
            continue
        if any(x["hashes"]!=r["hashes"] or x["rounded"]!=r["rounded"] for x in rows):
            raise ValueError("Control mismatch")
        views[r["clip"]]=trace(root,rows)
        print(r["clip"],flush=True)
    if len(views)!=23 or len(panels[0])!=50:
        raise ValueError("Missing views")
    a.screen.dump(dest,dict(views=views,manifest=manifest,sources=sources,registration=a.screen.digest(REG)))


if __name__=="__main__":
    import sys
    main(*map(Path,sys.argv[1:]))
