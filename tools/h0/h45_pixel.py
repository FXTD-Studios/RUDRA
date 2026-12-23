"""H45 offline assistance bounded by the pixel's own shipped step."""
from tools.h0 import h43_assist as prev
from tools.h0.h43_assist import prior, a, trial, np, Path, json, BASE

REG=prev.REG.with_name("h45_pixel_1_5.json")
ARMS=("rounded","adjacent","gentle","lift")


def guard(delta,step,local,mean,bright,take,linked,mode):
    if mode not in ("gentle","lift"):
        raise ValueError(mode)
    target=prev.adjust(delta,step,local,mean,bright,"damp")
    increase=abs(target)>abs(step)
    mag=abs(delta)
    ceiling=np.where(mag<1/16,1/16,mag+1/128)
    weak_shift=1/128 if mode=="gentle" else 1/64
    wanted=np.where(mag<1/64,abs(step)+weak_shift,abs(target))
    bounded=np.maximum(abs(step),np.minimum(ceiling,wanted))
    return np.where(increase,np.copysign(bounded,step),target)


def render(light,codes,mode,cuts=(0,)):
    return prev.render(light,codes,mode,cuts,guard=guard)


if __name__=="__main__":
    import sys
    prior.main(*map(Path,sys.argv[1:]),renderer=render,arms=ARMS,reg=REG)
