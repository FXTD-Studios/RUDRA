"""H44 offline local bounds for supported motion assistance."""
from tools.h0 import h43_assist as prev
from tools.h0.h43_assist import prior, a, trial, np, Path, json, BASE

REG=prev.REG.with_name("h44_guard_1_5.json")
ARMS=("rounded","adjacent","spatial","temporal")


def guard(delta,step,local,mean,bright,take,linked,mode):
    target=prev.adjust(delta,step,local,mean,bright,"damp")
    mag=abs(delta)
    increase=abs(target)>abs(step)
    wanted=np.where(increase&(mag<1/64),abs(step)+1/64,abs(target))
    active=np.where(linked,mag,0.)
    if mode=="temporal":
        bound=active.max(axis=0)
    elif mode=="spatial":
        bound=np.zeros_like(active)
        kernel=np.ones((5,5),np.uint8)
        for i,row in enumerate(active):
            field=np.zeros(take.shape,float)
            field[take]=row
            bound[i]=a.cv2.dilate(field,kernel)[take]
    else:
        raise ValueError(mode)
    safe=np.maximum(abs(step),bound+1/128)
    return np.where(increase,np.copysign(np.minimum(wanted,safe),step),target)


def render(light,codes,mode,cuts=(0,)):
    return prev.render(light,codes,mode,cuts,guard=guard)


if __name__=="__main__":
    import sys
    prior.main(*map(Path,sys.argv[1:]),renderer=render,arms=ARMS,reg=REG)
