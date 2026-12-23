"""H38 split the lift ceiling from the attenuation ceiling."""
from tools.h0 import h36_motion as prior
from tools.h0.h36_motion import a, trial, np, Path, json, BASE

REG=prior.REG.with_name("h38_strength_1_5.json")
ARMS=("rounded","soft","adaptive")


def shape(delta,mean,bright,mode):
    if mode not in ("soft","adaptive"):
        raise ValueError(mode)
    mag=abs(delta)
    boost=bright&(abs(mean)>=.5)&(mean*delta>0)
    ceiling=np.where((mode=="adaptive")&(abs(mean)>=1.5),.09375,.0625)
    lifted=np.maximum(mag,np.minimum(6*mag,ceiling))
    limited=np.minimum(np.where(boost,lifted,mag),.09375)
    return np.where(mag>.5,delta,np.copysign(limited,delta))


def witness(codes,y,take,mode):
    local=np.diff(y,axis=0).astype(float)/2570000
    mean=np.stack([a.cv2.blur(frame,(3,3),borderType=a.cv2.BORDER_REPLICATE)
                   for frame in local])[:,take]
    bright=codes[:,take].max(-1)>=252*257
    return lambda delta:shape(delta,mean,bright[1:]|bright[:-1],mode)


def render(light,codes,mode,cuts=(0,)):
    rule=None if mode=="rounded" else lambda c,y,t:witness(c,y,t,mode)
    return trial.stabilize(light,codes,240,cuts,rounded=True,step_rule=rule)


if __name__=="__main__":
    import sys
    prior.main(*map(Path,sys.argv[1:]),renderer=render,arms=ARMS,reg=REG)
