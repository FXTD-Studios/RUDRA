"""H27 matched temporal and spatial errors. Development cache only."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path

import numpy as np

from tools.h0 import h26_range as prev
from tools.h0.h26_range import a, h21, load, count

BASE = prev.BASE.parent/"h26_range"
REG = a.REG.with_name("h27_tradeoff_1_5.json")
ARMS = ("coordinated","fade")
EVENTS = ("neither","new","recovered","persistent")


def transitions(before,after):
    return 2*(abs(before)>.10)+(abs(after)>.10)


def incident(residuals,support,changed,mask):
    """Mean paired change in edge error, pooling incident edges of changed endpoints."""
    sums = np.zeros(support.shape,float)
    counts = np.zeros(support.shape,np.int16)
    middle = [[],[]]
    for axis in (1,2):
        ok = np.swapaxes(support,axis,-1)
        valid = ok[...,:-1] & ok[...,1:]
        edges = [abs(np.diff(np.swapaxes(r,axis,-1),axis=-1)) for r in residuals]
        if len(ok)>4:
            for v,e in zip(middle,edges,strict=True):
                v.append(e[4][valid[4]])
        delta = np.where(valid,edges[1]-edges[0],0.)
        for view,data in ((sums,delta),(counts,valid)):
            v = np.swapaxes(view,axis,-1)
            v[...,:-1] += data
            v[...,1:] += data
    def pool(x):
        return (x[1:]*changed[1:]+x[:-1]*changed[:-1])[mask]
    n = pool(counts)
    mean = pool(sums)/np.maximum(1,n)
    labels = np.where(n==0,0,np.where(mean<-.001,1,np.where(mean>.001,2,3)))
    scores = [float(np.quantile(np.concatenate(v),.95)) if any(len(x) for x in v) else None
              for v in middle]
    return labels,scores


def evaluate(root,row,old,out):
    if any(row[k]!=old[k] for k in row):
        raise ValueError("Manifest drift")
    if row["n"]<50:
        return dict(clip=row["clip"],look=row["look"],n=row["n"])
    path = root/row["clip"]/"inputs"
    arrays = load(path,row["hashes"])
    _,codes,frames,truth = arrays
    d = np.full(frames.shape[:-1],len(frames),np.int16)
    images,active,_ = prev.render(arrays,distances=d)
    images = [images[k] for k in ARMS]
    links = h21.prev.link_sets(frames,codes)["luma"]
    _,bright = h21.probe(codes,links)
    y = [np.stack([h21.QA._luminance_2020(frame,"rec2020") for frame in movie])
         for movie in (truth,*images)]
    mask = bright & (y[0][:-1]>0) & (y[0][1:]>0)
    def step(v):
        if np.any(v[:-1][mask]<=0) or np.any(v[1:][mask]<=0):
            raise ValueError("Invalid luminance")
        return np.log2(v[1:][mask]).astype(float)-np.log2(v[:-1][mask]).astype(float)
    ref,before,after = map(step,y)
    errors = [before-ref,after-ref]
    primary = a.primary(frames,truth)
    target = truth @ a.h.W
    light = [v @ a.h.W for v in images]
    log = np.log2(np.maximum(target,.005))
    motion = primary[1:] & primary[:-1] & (abs(np.diff(log,axis=0))>.10)
    changed = np.any(images[0]!=images[1],axis=-1)
    residuals = [np.log2(np.maximum(v,1e-6))-np.log2(np.maximum(target,1e-6)) for v in light]
    spatial,scores = incident(residuals,primary,changed,mask)
    all_edges,_ = incident(residuals,(target>0)&(light[0]>0)&(light[1]>0),changed,mask)
    for k,err,v,score in zip(ARMS,errors,light,scores,strict=True):
        recorded = old["diagnosis"]["bright"]["all"][k]
        if len(err)!=recorded["pairs"] or count(abs(err)>.10)!=recorded["error"]:
            raise ValueError((row["clip"],k,"Bright error drift"))
        x = abs(np.diff(np.log2(np.maximum(v,.005))-log,axis=0)[motion])
        expected = old[k]
        if len(x)!=expected["motion_pairs"] or (len(x) and abs(np.quantile(x,.95)-expected["motion"])>1e-8):
            raise ValueError((row["clip"],k,"Motion drift"))
        prev_score = expected["picture"]["contrast_error_p95_stops"]
        if score!=prev_score and (None in (score,prev_score) or abs(score-prev_score)>1e-8):
            raise ValueError((row["clip"],k,"Contrast drift"))
    def ends(x):
        return 2*x[:-1][mask]+x[1:][mask]
    event = transitions(*errors)
    if np.any(((event==1)|(event==2)) & (ends(changed)==0)):
        raise ValueError("Unexplained crossing")
    np.savez_compressed(out/(row["clip"]+".npz"),event=event,active=ends(active),
                       changed=ends(changed),left=d[:-1][mask],right=d[1:][mask],
                       step=after-before,spatial=spatial,all_edges=all_edges,
                       motion=motion[mask],moving=abs(ref)>.10)
    return dict(clip=row["clip"],look=row["look"],n=row["n"],
                **{k:count(event==i) for i,k in enumerate(EVENTS)})


def main(root,out):
    a.cv2.setNumThreads(1)
    meta = json.loads((BASE/"result.json").read_bytes())
    for key,path in (("manifest",root/"manifest.json"),("rows",BASE/"rows.jsonl")):
        if a.screen.digest(path)!=meta[key]:
            raise ValueError(key)
    manifest = json.loads((root/"manifest.json").read_bytes())["rows"]
    old = list(map(json.loads,(BASE/"rows.jsonl").read_text().splitlines()))
    if len(manifest)!=50 or len(old)!=50:
        raise ValueError("Panel size")
    out.mkdir()
    with ThreadPoolExecutor(2) as pool:
        rows = []
        for r in pool.map(lambda job:evaluate(root,*job,out),zip(manifest,old,strict=True)):
            rows.append(r)
            print(r["clip"],flush=True)
    totals = {k:sum(r.get(k,0) for r in rows) for k in EVENTS}
    if sum(totals.values())!=269911 or totals["new"]-totals["recovered"]!=9628:
        raise ValueError("Panel totals")
    a.screen.dump(out/"verified.json",dict(registration=a.screen.digest(REG),baseline=meta["rows"],
                  manifest=meta["manifest"],totals=totals,rows=rows,
                  hashes={p.stem:a.screen.digest(p) for p in out.glob("*.npz")}))


if __name__=="__main__":
    parser=argparse.ArgumentParser()
    parser.add_argument("root",type=Path)
    parser.add_argument("out",type=Path)
    args=parser.parse_args()
    main(args.root,args.out)
