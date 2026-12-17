"""H34 offline decoded SDR stabilization. HDR enters scoring only."""
from concurrent.futures import ThreadPoolExecutor
from tools.h0.h32_floor import Path,json,np,a,panel,h22,count

REG=a.REG.with_name("h34_stabilize_1_5.json")
ARMS=("wide","strict")


def center(log,headroom,links,*,target=None):
    delta=np.diff(log,axis=0)
    step=(np.clip(delta,-.09,.09) if target is None else target(delta))-delta
    offset=np.zeros_like(log)
    for i,m in enumerate(links):
        offset[i+1]=np.where(m,offset[i]+step[i],0.)
    total=-offset
    size=np.ones(log.shape,np.int32)
    cap=headroom-offset
    for i,m in enumerate(links):
        total[i+1]+=np.where(m,total[i],0.)
        size[i+1]+=np.where(m,size[i],0)
        cap[i+1]=np.where(m,np.minimum(cap[i],cap[i+1]),cap[i+1])
    shift=np.minimum(total/size,cap)
    for i in reversed(range(len(links))):
        shift[i]=np.where(links[i],shift[i+1],shift[i])
    return offset+shift


def stabilize(light,codes,threshold,cuts=(0,),*,rounded=False,step_rule=None):
    peak=light.max(-1)
    valid=(codes.max(-1)>=threshold*257)&(peak>0)&(peak<=(a.h.LIMIT if rounded else 1000))
    y=codes.astype(np.int32)@np.array([2126,7152,722],np.int32)
    links=valid[1:]&valid[:-1]&(abs(np.diff(y,axis=0))<=10280000)
    for i in cuts:
        if not 0<=i<len(light):
            raise ValueError("Invalid cut")
        if i:
            links[i-1]=False
    take=links.any(axis=0)
    out=light.copy()
    if take.any():
        pixels=light[:,take]
        log=np.log2(np.maximum(pixels@a.h.W,1e-12))
        headroom=np.log2(1000/np.maximum(peak[:,take].astype(float),1e-12))
        target=None if step_rule is None else step_rule(codes,y,take)
        offset=center(log,np.maximum(headroom,0.),links[:,take],target=target)
        if rounded:
            offset=np.where(abs(offset)>1e-12,np.minimum(offset,headroom),offset)
        use=abs(offset)>1e-12
        if np.any(use):
            p=pixels[use]
            scaled=p*np.exp2(offset[use,None])
            if np.any(scaled>1000+1e-8):
                raise ValueError("Peak")
            pixels[use]=a.h.requantize(p,scaled)
            if not np.isfinite(pixels).all() or pixels[use].max()>a.h.LIMIT:
                raise ValueError("Rounded peak")
            out[:,take]=pixels
    return out


def fidelity(arrays,outputs):
    light,_,frames,truth=arrays
    cfg=a.h.load_config(None)
    mask=(frames[1:].max(-1)>=cfg["band_lower_codes"]["clipped"])&(
        abs(np.diff(frames.astype(np.int16),axis=0)).max(-1)<=cfg["still_codes_clipped"])
    def changes(images):
        y=np.stack([h22.QA._luminance_2020(x,"rec2020") for x in images])
        if np.any(y[1:][mask]<=0) or np.any(y[:-1][mask]<=0):
            raise ValueError("Unsupported luminance")
        return np.log2(y[1:][mask]).astype(float)-np.log2(y[:-1][mask]).astype(float)
    ref=changes(truth)
    moving=abs(ref)>.10
    result={}
    for k,img in dict(shipped=light,**outputs).items():
        d=changes(img)
        error=abs(d-ref)
        result[k]={name:dict(pairs=count(m),large=count(m&(error>.10)),
            high=count(m&(abs(d)>.10)),absolute=float(error[m].sum()),reverse=count(m&(d*ref<0)))
            for name,m in (("moving",moving),("stable",~moving))}
    return result


def evaluate(root,r,old,*,variants=None):
    if r["n"]<50:
        return r
    arrays=panel.load(root/r["clip"]/"inputs",r["hashes"])
    if variants is None:
        variants={"wide":(224,False),"strict":(240,False)}
    outputs={k:stabilize(*arrays[:2],t,rounded=b) for k,(t,b) in variants.items()}
    scores=a.measure(*arrays,arms=tuple(outputs),candidates=outputs)
    if scores["shipped"]!=old["shipped"]:
        raise ValueError("Shipped control drift")
    diagnostic=fidelity(arrays,outputs)
    for k,v in diagnostic.items():
        if sum(g["pairs"] for g in v.values())!=scores[k]["bands"]["clipped"]["pairs"]:
            raise ValueError("Pair count drift")
    return dict(r,**scores,fidelity=diagnostic)


def report(rows,arms=ARMS):
    if len(rows)!=50 or len({r["clip"] for r in rows})!=50:
        raise ValueError("Panel drift")
    group=[r for r in rows if r["n"]>=50]
    checks={look:{k:a.h9_report.check([r for r in group if r["look"]==look],k)
                  for k in arms} for look in a.LOOKS}
    measured=[r for r in group if r["shipped"]["bands"]["clipped"]["result"]!="NOT_MEASURED"]
    totals={k:{b:{m:sum(r["fidelity"][k][b][m] for r in measured) for m in v}
               for b,v in g.items()} for k,g in measured[0]["fidelity"].items()}
    failed={k:[r["clip"] for r in measured if r[k]["bands"]["clipped"]["result"]!="PASS"] for k in totals}
    return dict(checks=checks,measured=len(measured),totals=totals,failed=failed)


def main(root,dest,*,variants=None,reg=REG):
    a.cv2.setNumThreads(1)
    meta,manifest,old=panel.inputs(root)
    dest.mkdir()
    def run(job):
        return evaluate(root,*job,variants=variants)
    rows=[]
    with (dest/"rows.jsonl").open("x") as f, ThreadPoolExecutor(2) as pool:
        for r in pool.map(run,zip(manifest,old,strict=True)):
            print(json.dumps(r,allow_nan=False),file=f,flush=True)
            rows.append(r)
            print(r["clip"],flush=True)
    a.screen.dump(dest/"result.json",dict(registration=a.screen.digest(reg),manifest=meta["manifest"],
        baseline=meta["rows"],rows=a.screen.digest(dest/"rows.jsonl"),**report(rows,tuple(variants) if variants else ARMS)))


if __name__=="__main__":
    import sys
    main(*map(Path,sys.argv[1:]))
