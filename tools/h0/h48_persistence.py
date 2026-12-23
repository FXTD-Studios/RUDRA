"""H48 development test of movement continued on adjacent transitions."""
from tools.h0 import h47_coherence as prev
from tools.h0.h47_coherence import prior, a, trial, np, Path, json, BASE

REG = prev.REG.with_name("h48_persistence_1_5.json")
ARMS = ("rounded","ratio","same","near")


def persistent(direction, take, nearby):
    result = np.zeros_like(direction, dtype=bool)
    for sign in (-1,1):
        supported = direction == sign
        if nearby:
            kernel = np.ones((3,3), np.uint8)
            field = np.zeros(take.shape, np.uint8)
            neighbours = np.empty_like(supported)
            for i, row in enumerate(supported):
                field[take] = row
                neighbours[i] = a.cv2.dilate(field, kernel)[take]
        else:
            neighbours = supported
        result[1:] |= supported[1:] & neighbours[:-1]
        result[:-1] |= supported[:-1] & neighbours[1:]
    return result


def guard(delta, step, local, mean, bright, take, linked, mode):
    if mode not in ("same","near"):
        raise ValueError(mode)
    ratio = prev.guard(delta,step,local,mean,bright,take,linked,"ratio")
    sign = np.sign(delta)
    confirmed = bright & linked & (local*sign >= .5) & (mean*sign >= .5)
    support = persistent(np.where(confirmed, sign, 0), take, mode=="near")
    medium = (abs(delta) >= 1/64) & (abs(delta) < 1/16)
    assisted = prev.pixel.prev.adjust(delta,step,local,mean,bright,"damp")
    return np.where(medium & support, assisted, ratio)


def render(light,codes,mode,cuts=(0,)):
    if mode in ("rounded","ratio"):
        return prev.render(light,codes,mode,cuts)
    return prev.pixel.prev.render(light,codes,mode,cuts,guard=guard)


if __name__=="__main__":
    import sys
    prior.main(*map(Path,sys.argv[1:]),renderer=render,arms=ARMS,reg=REG)
