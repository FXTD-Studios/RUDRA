"""Offline H36 decoded luma witnesses for clipped temporal changes."""
from tools.h0 import h34_stabilize as trial
from tools.h0.h34_stabilize import a, np, panel, json, Path, ThreadPoolExecutor

REG=trial.REG.with_name("h36_motion_1_5.json")
BASE=panel.BASE.parent/"h35_peak"
ARMS=("rounded","cap","local","spatial")


def witness(codes,y,take,mode):
    if mode=="cap":
        return lambda delta:np.clip(delta,-.095,.095)
    if mode not in ("local","spatial"):
        raise ValueError(mode)
    change=np.diff(y,axis=0).astype(float)/2570000
    if mode=="spatial":
        change=np.stack([a.cv2.blur(frame,(3,3),borderType=a.cv2.BORDER_REPLICATE)
                         for frame in change])
    change=change[:,take]
    bright=codes[:,take].max(-1)>=252*257
    confident=(bright[1:]|bright[:-1])&(abs(change)>=.5)
    def target(delta):
        boost=confident&(change*delta>0)
        return np.clip(np.where(boost,3*delta,delta),-.095,.095)
    return target


def render(light,codes,mode,cuts=(0,)):
    rule=None if mode=="rounded" else lambda c,y,t:witness(c,y,t,mode)
    return trial.stabilize(light,codes,240,cuts,rounded=True,step_rule=rule)


def evaluate(root,row,old,*,renderer=render,arms=ARMS):
    if any(old[k]!=v for k,v in row.items()):
        raise ValueError("Panel drift")
    if row["n"]<50:
        return row
    arrays=panel.load(root/row["clip"]/"inputs",row["hashes"])
    outputs={k:renderer(*arrays[:2],k) for k in arms}
    scores=a.measure(*arrays,arms=arms,candidates=outputs)
    diagnostic=trial.fidelity(arrays,outputs)
    for k in ("shipped","rounded"):
        if scores[k]!=old[k] or diagnostic[k]!=old["fidelity"][k]:
            raise ValueError("H35 replay drift")
    for k,v in diagnostic.items():
        if sum(g["pairs"] for g in v.values())!=scores[k]["bands"]["clipped"]["pairs"]:
            raise ValueError("Changed support")
    return dict(row,**scores,fidelity=diagnostic)


def main(root,dest,*,renderer=render,arms=ARMS,reg=REG):
    a.cv2.setNumThreads(1)
    meta=json.loads((BASE/"result.json").read_bytes())
    src=BASE/"rows.jsonl"
    if a.screen.digest(src)!=meta["rows"] or a.screen.digest(root/"manifest.json")!=meta["manifest"]:
        raise ValueError("Changed baseline")
    manifest=json.loads((root/"manifest.json").read_bytes())["rows"]
    old=map(json.loads,src.read_text().splitlines())
    dest.mkdir()
    rows=[]
    with (dest/"rows.jsonl").open("x") as f, ThreadPoolExecutor(2) as pool:
        for r in pool.map(lambda job:evaluate(root,*job,renderer=renderer,arms=arms),zip(manifest,old,strict=True)):
            print(json.dumps(r,allow_nan=False),file=f,flush=True)
            rows.append(r)
            print(r["clip"],flush=True)
    a.screen.dump(dest/"result.json",dict(registration=a.screen.digest(reg),manifest=meta["manifest"],
        baseline=meta["rows"],rows=a.screen.digest(dest/"rows.jsonl"),**trial.report(rows,arms)))


if __name__=="__main__":
    import sys
    main(*map(Path,sys.argv[1:]))
