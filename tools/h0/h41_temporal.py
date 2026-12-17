"""H41 compare supported peaks over adjacent transitions or a whole shot."""
from tools.h0 import h40_maxima as spatial
from tools.h0.h40_maxima import prior, a, trial, np, Path, json, BASE

REG=spatial.REG.with_name("h41_temporal_1_5.json")
ARMS=("rounded","adjacent","shot")


def reduce_peaks(values,mode):
    if mode=="shot":
        return np.broadcast_to(values.max(axis=0),values.shape)
    if mode!="adjacent":
        raise ValueError(mode)
    out=values.copy()
    out[1:]=np.maximum(out[1:],values[:-1])
    out[:-1]=np.maximum(out[:-1],values[1:])
    return out


def render(light,codes,mode,cuts=(0,)):
    if mode=="rounded":
        return spatial.render(light,codes,mode,cuts)
    if any(i<0 or i>=len(light) for i in cuts):
        raise ValueError("Invalid cut")
    edges=sorted(set(cuts)|{0,len(light)})
    def shot(i,j):
        return spatial.render(light[i:j],codes[i:j],"wide",
            reduce_peaks=lambda values:reduce_peaks(values,mode))
    return np.concatenate([shot(i,j) for i,j in zip(edges,edges[1:])])


if __name__=="__main__":
    import sys
    prior.main(*map(Path,sys.argv[1:]),renderer=render,arms=ARMS,reg=REG)
