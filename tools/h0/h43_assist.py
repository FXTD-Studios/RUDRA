"""H43 bounded assistance for decoded highlight movement."""
from tools.h0 import h41_temporal as prev
from tools.h0.h41_temporal import prior, a, trial, np, Path, json, BASE

REG=prev.REG.with_name("h43_assist_1_5.json")
ARMS=("rounded","adjacent","reinforce","damp")


def adjust(delta,target,local,mean,bright,mode):
    if mode not in ("reinforce","damp"):
        raise ValueError(mode)
    eligible=bright&(local*mean>0)&(abs(local)>=.5)&(abs(mean)>=.5)&(abs(target)<=.09375)
    shift=np.where(abs(delta)<1/64,1/128,1/32)
    change=np.where(local*target>0,shift,-shift if mode=="damp" else 0.)
    magnitude=np.clip(abs(target)+change,0.,.09375)
    return np.where(eligible,np.copysign(magnitude,target),target)


def render(light,codes,mode,cuts=(0,),*,guard=None):
    if mode in ("rounded","adjacent"):
        return prev.render(light,codes,mode,cuts)
    if any(i<0 or i>=len(light) for i in cuts):
        raise ValueError("Invalid cut")
    edges=sorted(set(cuts)|{0,len(light)})
    def shot(i,j):
        pixels=light[i:j]
        def rule(c,y,take):
            peak=pixels.max(-1)
            valid=(c.max(-1)>=240*257)&(peak>0)&(peak<=a.h.LIMIT)
            linked=valid[1:]&valid[:-1]&(abs(np.diff(y,axis=0))<=10280000)
            d=np.diff(y,axis=0).astype(float)/2570000
            mean=np.stack([a.cv2.blur(x,(3,3),borderType=a.cv2.BORDER_REPLICATE)
                           for x in d])[:,take]
            local=d[:,take]
            peaks=c[:,take].max(-1)>=252*257
            bright=peaks[1:]|peaks[:-1]
            def target(delta):
                step=prev.spatial.select(delta,local,mean,bright,take,5,linked[:,take],
                                         lambda values:prev.reduce_peaks(values,"adjacent"))
                if guard is not None:
                    return guard(delta,step,local,mean,bright,take,linked[:,take],mode)
                return adjust(delta,step,local,mean,bright,mode)
            return target
        return trial.stabilize(pixels,codes[i:j],240,rounded=True,step_rule=rule)
    return np.concatenate([shot(i,j) for i,j in zip(edges,edges[1:])])


if __name__=="__main__":
    import sys
    prior.main(*map(Path,sys.argv[1:]),renderer=render,arms=ARMS,reg=REG)
