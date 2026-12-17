"""H42 error attribution for moving clipped pairs. Offline only."""
from tools.h0 import h41_temporal as prev
from tools.h0.h41_temporal import a,trial,np,Path,json

REG=prev.REG.with_name("h42_error_1_5.json")
BASE=prev.BASE.parent/"h41_temporal"


def groups(ref,before,after):
    reverse=ref*after<0
    return dict(reverse=reverse,under=~reverse&(abs(after)<abs(ref)),
                over=~reverse&(abs(after)>abs(ref)),exact=after==ref)


def describe(ref,before,after,m):
    x,y=abs(before[m]-ref[m]),abs(after[m]-ref[m])
    return dict(n=len(x),before=float(x.sum()),after=float(y.sum()),
                large=int((y>.1).sum()),strong=int((abs(after[m])>.1).sum()))


def trace(arrays,output):
    light,codes,frames,truth=arrays
    cfg=a.h.load_config(None)
    mask=(frames[1:].max(-1)>=cfg["band_lower_codes"]["clipped"])&(
        abs(np.diff(frames.astype(np.int16),axis=0)).max(-1)<=cfg["still_codes_clipped"])
    def steps(img):
        y=np.stack([trial.h22.QA._luminance_2020(x,"rec2020") for x in img])
        now,then=y[1:][mask],y[:-1][mask]
        if np.any(now<=0) or np.any(then<=0):
            raise ValueError("Invalid luminance")
        return np.log2(now).astype(float)-np.log2(then).astype(float)
    ref,before,after=map(steps,(truth,light,output))
    hist=trial.h22.QA._Hist()
    hist.add(abs(after))
    clipped=a.h.stats(hist,cfg)
    p95=float(np.quantile(abs(after),.95))
    moving=abs(ref)>.10
    y=codes.astype(np.int32)@np.array([2126,7152,722],np.int32)
    d=np.diff(y,axis=0).astype(float)/2570000
    mean=np.stack([a.cv2.blur(x,(3,3),borderType=a.cv2.BORDER_REPLICATE) for x in d])
    sign=np.sign(before)
    confirmed=(d[mask]*sign>=.5)&(mean[mask]*sign>=.5)
    suppressed=(abs(before)>.1)&(abs(after)<=.1)
    split=groups(ref,before,after)
    buckets=dict(confirmed=confirmed&suppressed,other=~confirmed&suppressed,remaining=~suppressed)
    def summary(parts):
        return {k:describe(ref,before,after,m&moving) for k,m in parts.items()}
    return dict(clipped=clipped,raw_p95=p95,above=int((abs(after)>.10).sum()),
        categories=summary(split),suppression=summary(buckets))


def main(root,dest):
    meta=json.loads((BASE/"result.json").read_bytes())
    src=BASE/"rows.jsonl"
    if a.screen.digest(src)!=meta["rows"] or a.screen.digest(root/"manifest.json")!=meta["manifest"]:
        raise ValueError("Panel drift")
    views={}
    for r in map(json.loads,src.read_text().splitlines()):
        if r["n"]<50 or r["adjacent"]["bands"]["clipped"]["result"]=="NOT_MEASURED":
            continue
        arrays=trial.panel.load(root/r["clip"]/"inputs",r["hashes"])
        v=trace(arrays,prev.render(*arrays[:2],"adjacent"))
        if any(v["clipped"][k]!=x for k,x in r["adjacent"]["bands"]["clipped"].items()):
            raise ValueError((r["clip"],v["clipped"]))
        for name in ("categories","suppression"):
            for key,metric,arm in (("n","pairs","adjacent"),("large","large","adjacent"),
                    ("before","absolute","shipped"),("after","absolute","adjacent"),("strong","high","adjacent")):
                if abs(sum(g[key] for g in v[name].values())-r["fidelity"][arm]["moving"][metric])>1e-8:
                    raise ValueError("Attribution drift")
        views[r["clip"]]=dict(v,look=r["look"])
    if len(views)!=23:
        raise ValueError("Support drift")
    a.screen.dump(dest,dict(registration=a.screen.digest(REG),baseline=meta["rows"],views=views))


if __name__=="__main__":
    import sys
    main(*map(Path,sys.argv[1:]))
