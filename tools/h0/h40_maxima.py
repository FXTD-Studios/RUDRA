"""H40 preserve spatially isolated strong changes confirmed by decoded SDR."""
from tools.h0 import h36_motion as prior
from tools.h0.h36_motion import a, trial, np, Path, json, BASE

REG=prior.REG.with_name("h40_maxima_1_5.json")
ARMS=("rounded","small","wide")


def select(delta,local,mean,bright,take,width,linked,reduce_peaks=None):
    if width not in (3,5):
        raise ValueError(width)
    mag=abs(delta)
    sign=np.sign(delta)
    supported=linked&(mag>.09375)&(local*sign>=.5)&(mean*sign>=.5)
    kernel=np.ones((width,width),np.uint8)
    maxima=np.zeros_like(mag)
    for i,m in enumerate(supported):
        field=np.zeros(take.shape,float)
        field[take]=np.where(m,mag[i],0.)
        maxima[i]=a.cv2.dilate(field,kernel)[take]
    if reduce_peaks is not None:
        maxima=reduce_peaks(maxima)
    peak=supported&(mag==maxima)
    lift=bright&(mean*sign>=.5)&(mag>=1/64)
    boosted=np.maximum(mag,np.minimum(6*mag,.0625))
    limited=np.minimum(np.where(lift,boosted,mag),.09375)
    return np.where(peak,delta,np.copysign(limited,delta))


def witness(codes,y,take,width,linked,reduce_peaks=None):
    change=np.diff(y,axis=0).astype(float)/2570000
    mean=np.stack([a.cv2.blur(frame,(3,3),borderType=a.cv2.BORDER_REPLICATE)
                   for frame in change])[:,take]
    bright=codes[:,take].max(-1)>=252*257
    return lambda delta:select(delta,change[:,take],mean,bright[1:]|bright[:-1],take,width,linked[:,take],reduce_peaks)


def render(light,codes,mode,cuts=(0,),*,reduce_peaks=None):
    widths={"small":3,"wide":5}
    def rule(c,y,t):
        peak=light.max(-1)
        valid=(c.max(-1)>=240*257)&(peak>0)&(peak<=a.h.LIMIT)
        linked=valid[1:]&valid[:-1]&(abs(np.diff(y,axis=0))<=10280000)
        for i in cuts:
            if i:
                linked[i-1]=False
        return witness(c,y,t,widths[mode],linked,reduce_peaks)
    if mode=="rounded":
        rule=None
    return trial.stabilize(light,codes,240,cuts,rounded=True,step_rule=rule)


if __name__=="__main__":
    import sys
    prior.main(*map(Path,sys.argv[1:]),renderer=render,arms=ARMS,reg=REG)
