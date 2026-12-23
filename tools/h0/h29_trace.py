"""H29 spatial and temporal overlap on the H28 development panel."""
from tools.h0 import h28_spatial as h
from tools.h0.h24_intervals import loglight
from tools.h0.h28_spatial import Path, json, np, a, count

BASE=h.panel.BASE.parent/"h28_spatial"
REG=h.REG.with_name("h29_trace_1_5.json")


def trace(arrays,row):
    light,codes,frames,truth=arrays
    out,active,_=h.render(arrays)
    fraction,links=h.support(codes)
    weight=.5*(1-fraction)
    ref=loglight(truth)
    use=a.primary(frames,truth)
    motion=use[1:]&use[:-1]&(abs(np.diff(ref,axis=0))>.10)
    limit=row["shipped"]["motion"]+.02 if motion.any() else None
    scores,contrast={},{}
    def edges(data,op):
        return np.concatenate([op(x[1:],x[:-1])[m[1:]&m[:-1]]
            for x,m in ((data,use[4]),(data.T,use[4].T))])
    for k in ("coordinated","edge"):
        scores[k]=abs(np.diff(loglight(out[k])-ref,axis=0))
        if motion.any() and abs(np.quantile(scores[k][motion],.95)-row[k]["motion"])>1e-9:
            raise ValueError("Motion drift")
        def y(x):
            return np.log2(np.maximum(x[4]@a.h.W,1e-6))
        contrast[k]=edges(y(out[k])-y(truth),lambda x,y:abs(x-y))
        if abs(np.quantile(contrast[k],.95)-row[k]["picture"]["contrast_error_p95_stops"])>1e-8:
            raise ValueError("Contrast drift")
    new=motion.copy()
    if motion.any():
        new &= (scores["coordinated"]<=limit)&(scores["edge"]>limit)
    adjacent=active[1:]&active[:-1]&~links
    delta=loglight(out["edge"])-loglight(out["coordinated"])
    threshold=np.quantile(contrast["coordinated"],.95)
    improved=(contrast["coordinated"]>threshold)&(contrast["edge"]<=threshold)
    touch=edges(new.any(axis=0),np.logical_or)
    return dict(new=count(new),adjacent=count(new&adjacent),
        weight_change=count(new&(abs(np.diff(weight,axis=0))>1e-9)),
        gain_change=count(new&(abs(np.diff(delta,axis=0))>1e-9)),
        recovered=count(improved),overlap=count(improved&touch))


if __name__=="__main__":
    import sys
    root,dest=map(Path,sys.argv[1:])
    meta=json.loads((BASE/"result.json").read_bytes())
    if a.screen.digest(BASE/"rows.jsonl")!=meta["rows"] or a.screen.digest(root/"manifest.json")!=meta["manifest"]:
        raise ValueError("Panel drift")
    rows=map(json.loads,(BASE/"rows.jsonl").read_text().splitlines())
    data={r["clip"]:trace(h.panel.load(root/r["clip"]/"inputs",r["hashes"]),r)
          for r in rows if r["clip"][:2] in ("00","19","06","23")}
    if len(data)!=8:
        raise ValueError("Missing views")
    a.screen.dump(dest,dict(registration=a.screen.digest(REG),baseline=meta["rows"],results=data))
    print(data)
