"""H31 bounded displacement trial. Requires original RGB and HDR."""
from tools.h0 import h30_temporal as base
from tools.h0.h30_temporal import (argparse, ThreadPoolExecutor, Path, json, np,
    a, panel, h22, h23, prev, prior, count, support, blend)

REG=base.REG.with_name("h31_anchor_1_5.json")
ARMS=("luma","coordinated","anchor","limited")


def anchor(gain,edge,fade,bounded,enabled,cuts):
    together=enabled[1:]&enabled[:-1]
    for i in cuts:
        if i:
            together[i-1]=False
    unsafe=together&(abs(np.diff(np.log2(edge/gain),axis=0))>1/8+1e-12)
    block=np.zeros_like(enabled)
    block[1:]=unsafe
    for i,on in enumerate(together):
        block[i+1]|=on&block[i]
    for i in range(len(together)-1,-1,-1):
        block[i]|=together[i]&block[i+1]
    target=np.where(block,fade,edge)
    return target,np.clip(bounded,target*np.exp2(-1/32),target*np.exp2(1/32))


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
            bounded,_=base.project(light,truth,links,enabled,gain,edge,edges)
            _,fade=panel.shorten(light,links,enabled,gain,full,edges)
            gains["anchor"],gains["limited"]=anchor(gain,edge,fade,bounded,enabled,edges)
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



