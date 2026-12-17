"""H47 medium-step assistance with spatial evidence, development only."""
from tools.h0 import h45_pixel as pixel
from tools.h0.h43_assist import prior, a, trial, np, Path, json, BASE

REG=pixel.REG.with_name("h47_coherence_1_5.json")
ARMS=("rounded","adjacent","fullcode","ratio")


def guard(delta,step,local,mean,bright,take,linked,mode):
    if mode not in ("fullcode","ratio"):
        raise ValueError(mode)
    base=pixel.guard(delta,step,local,mean,bright,take,linked,"lift")
    confirmed=(abs(delta)>=1/64)&(abs(delta)<1/16)&(local*delta>0)
    evidence=abs(mean)>=(1. if mode=="fullcode" else abs(local))
    assisted=pixel.prev.adjust(delta,step,local,mean,bright,"damp")
    return np.where(confirmed&evidence,assisted,base)


def render(light,codes,mode,cuts=(0,)):
    return pixel.prev.render(light,codes,mode,cuts,guard=guard)


if __name__=="__main__":
    import sys
    prior.main(*map(Path,sys.argv[1:]),renderer=render,arms=ARMS,reg=REG)
