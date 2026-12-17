"""H30 reference-assisted gain projection for the H28 panel."""
import argparse
from concurrent.futures import ThreadPoolExecutor
from tools.h0.h28_spatial import (Path,json,np,a,panel,h22,h23,prev,prior,count,support,blend)

REG=a.REG.with_name("h30_temporal_1_5.json")
ARMS=("luma","coordinated","bounded","direct")


def envelope(x,step,together,lower):
    result=x.copy()
    for indices,jump in ((range(1,len(x)),-1),(range(len(x)-2,-1,-1),1)):
        for i in indices:
            j=i+jump
            m=min(i,j)
            value=(np.maximum(result[i],result[j]-step[m]) if lower else
                   np.minimum(result[i],result[j]+step[m]))
            result[i]=np.where(together[m],value,result[i])
    return result


def solve(lo,hi,valid,links,need,preferences):
    together=valid[1:]&valid[:-1]
    transitions=together&~links
    base=np.zeros_like(lo)
    for i,on in enumerate(together):
        base[i+1]=np.where(on,base[i]+np.where(links[i],0.,need[i]),0.)
    low,high=lo-base,hi-base
    _,minimum=prev.offsets(low,high,valid,links)
    step=np.maximum(minimum[:-1],1/16)*transitions
    bottom=envelope(low,step,together,True)
    top=envelope(high,step,together,False)
    if np.any(bottom>top+1e-9):
        raise ValueError("Infeasible interval")
    results=[]
    for preference in preferences:
        target=np.clip(preference-base,bottom,top)
        center=(envelope(target,step,together,True)+envelope(target,step,together,False))*.5
        value=np.clip(center+base,lo,hi)
        residual=np.diff(value,axis=0)-np.where(transitions,need,0.)
        if np.any(together&(abs(residual)>step+1e-9)):
            raise ValueError("Residual outside envelope")
        results.append(value)
    return results


def project(light,truth,links,enabled,gain,edge,cuts):
    outputs=[gain.copy(),gain.copy()]
    edges=sorted(set(cuts)|{0,len(light)})
    for start,end in zip(edges,edges[1:]):
        shot=slice(start,end)
        active=enabled[shot]
        conn=links[start:end-1]
        take=(active[1:]&active[:-1]&~conn).any(axis=0)|(active[1:]^active[:-1]).any(axis=0)
        if not take.any():
            continue
        p=light[shot][:,take]
        valid,linked=active[:,take],conn[:,take]
        lo,hi=panel.bounds(p,valid,linked,True,True)
        need=np.diff(h23.log_y(truth[shot][:,take])-h23.log_y(p),axis=0)
        prefs=[np.log2(x[shot][:,take]) for x in (edge,gain)]
        for out,value in zip(outputs,solve(lo,hi,valid,linked,need,prefs),strict=True):
            initial=gain[shot][:,take]
            out[shot][:,take]=np.where(valid&(abs(value-prefs[1])>1e-12),np.exp2(value),initial)
    return outputs


def render(arrays,cuts=(0,)):
    light,codes,_,truth=arrays
    fraction,links=support(codes,cuts)
    activity,stats,gains={},{},{}
    def rule(name,connected,enabled,gain,edges):
        if name=="luma":
            return gain
        if not gains:
            full,_=prev.coordinate(light,connected,enabled,gain,edges)
            independent,_=h23.project(h23.log_y(light),connected,enabled,gain,edges)
            edge=blend(full,independent,.5*(1-fraction))
            gains["coordinated"]=full
            gains["bounded"],gains["direct"]=project(light,truth,links,enabled,gain,edge,edges)
        return gains[name]
    outputs=prior.render(*arrays,cuts=cuts,link_sets={k:links for k in ARMS},
                         activity=activity,gain_rule=rule)
    enabled=activity["luma"]
    for k in ARMS[1:]:
        if not np.array_equal(enabled,activity[k]):
            raise ValueError("Eligibility drift")
        revert=h23.enforce(light,outputs[k],links,enabled,cuts)
        stats[k]=count(revert[0])+count(revert[1:]&~links)
    return outputs,enabled,stats


def main(root,out):
    a.cv2.setNumThreads(1)
    meta,manifest,old = panel.inputs(root)
    source = h22.BASE/"rows.jsonl"
    if a.screen.digest(source)!=json.loads((h22.BASE/"result.json").read_bytes())["rows"]:
        raise ValueError("Changed H21 rows")
    historical = list(map(json.loads,source.read_text().splitlines()))
    out.mkdir()
    rows = []
    def run(job):
        return panel.evaluate(root,*job,renderer=render,arms=ARMS)
    with (out/"rows.jsonl").open("x") as f, ThreadPoolExecutor(2) as pool:
        for row in pool.map(run,zip(manifest,old,historical,strict=True)):
            rows.append(row)
            print(json.dumps(row,allow_nan=False),file=f,flush=True)
            print(row["clip"],flush=True)
    a.screen.dump(out/"result.json",dict(manifest=meta["manifest"],baseline=meta["rows"],
        registration=a.screen.digest(REG),rows=a.screen.digest(out/"rows.jsonl"),
        **panel.report(rows,meta,arms=ARMS)))


if __name__=="__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("root",type=Path)
    parser.add_argument("out",type=Path)
    args = parser.parse_args()
    main(args.root,args.out)

