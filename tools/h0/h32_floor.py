"""Optimistic clipped stillness floor under H30 protection."""
from tools.h0.h30_temporal import Path, json, np, a, panel, prior, support, h22, count

BASE=panel.BASE.parent/"h30_temporal"
REG=a.REG.with_name("h32_floor_1_5.json")


def trace(root,row,*,inspect_pairs=None):
    light,codes,frames,truth=panel.load(root/row["clip"]/"inputs",row["hashes"])
    original,decoded=frames.max(-1),codes.max(-1)/257.
    valid=(original>165)&(decoded>165)&((decoded<250)|(original<250))&((light@a.h.W)>0)&(light.max(-1)<=1000)
    _,links=support(codes)
    active,_=prior.runs(links,valid,np.zeros(valid.shape),np.ones(valid.shape))
    cfg=a.h.load_config(None)
    y=np.stack([h22.QA._luminance_2020(x,"rec2020") for x in light])
    mask=(original[1:]>=cfg["band_lower_codes"]["clipped"])&(y[1:]>0)&(y[:-1]>0)
    mask&=abs(np.diff(frames.astype(np.int16),axis=0)).max(-1)<=cfg["still_codes_clipped"]
    diff=abs(np.log2(y[1:][mask])-np.log2(y[:-1][mask]))
    def stats(x):
        hist=h22.QA._Hist()
        hist.add(x)
        return a.h.stats(hist,cfg)
    shipped=stats(diff)
    if any(shipped[k]!=v for k,v in row["shipped"]["bands"]["clipped"].items()):
        raise ValueError((row["clip"],shipped))
    fixed=(~active[1:]&~active[:-1])[mask]
    protected=(~valid[1:]&~valid[:-1])[mask]
    linked=links[mask]&~fixed
    if np.any(protected&~fixed):
        raise ValueError("Invalid protection")
    if inspect_pairs is not None:
        return inspect_pairs(truth,mask,diff,fixed,protected,stats)
    return dict(shipped=shipped,actual=row["bounded"]["bands"]["clipped"],
                fixed=count(fixed),linked=count(linked),other=count(~fixed&~linked),
                floor=stats(np.where(fixed,diff,0.)),individual=stats(np.where(protected,diff,0.)))


if __name__=="__main__":
    import sys
    root,dest=map(Path,sys.argv[1:])
    meta=json.loads((BASE/"result.json").read_bytes())
    if a.screen.digest(BASE/"rows.jsonl")!=meta["rows"] or a.screen.digest(root/"manifest.json")!=meta["manifest"]:
        raise ValueError("Panel drift")
    rows=map(json.loads,(BASE/"rows.jsonl").read_text().splitlines())
    views={r["clip"]:trace(root,r) for r in rows if r["n"]>=50 and r["bounded"]["bands"]["clipped"]["result"]!="NOT_MEASURED"}
    if len(views)!=23:
        raise ValueError("Support drift")
    a.screen.dump(dest,dict(views=views,registration=a.screen.digest(REG),baseline=meta["rows"]))
    for k in ("shipped","actual","floor","individual"):
        print(k,[c for c,v in views.items() if v[k]["result"]=="FAIL"])
