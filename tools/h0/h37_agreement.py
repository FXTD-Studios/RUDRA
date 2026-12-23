"""H37 offline agreement between local and spatial decoded changes."""
from tools.h0 import h36_motion as prior
from tools.h0.h36_motion import a, trial, np, Path, json, BASE

REG=prior.REG.with_name("h37_agreement_1_5.json")
ARMS=("rounded","agree","retain")


def witness(codes,y,take,mode):
    if mode not in ("agree","retain"):
        raise ValueError(mode)
    local=np.diff(y,axis=0).astype(float)/2570000
    mean=np.stack([a.cv2.blur(frame,(3,3),borderType=a.cv2.BORDER_REPLICATE)
                   for frame in local])[:,take]
    local=local[:,take]
    saturated=codes[:,take].max(-1)==65535
    confident=(saturated[1:]|saturated[:-1])&(abs(mean)>=.5)&(local*mean>0)
    def target(delta):
        boost=confident&(mean*delta>0)
        step=np.clip(np.where(boost,4*delta,delta),-.09375,.09375)
        if mode=="retain":
            step=np.where(boost&(abs(delta)>.5),delta,step)
        return step
    return target


def render(light,codes,mode,cuts=(0,)):
    rule=None if mode=="rounded" else lambda c,y,t:witness(c,y,t,mode)
    return trial.stabilize(light,codes,240,cuts,rounded=True,step_rule=rule)


if __name__=="__main__":
    import sys
    prior.main(*map(Path,sys.argv[1:]),renderer=render,arms=ARMS,reg=REG)
