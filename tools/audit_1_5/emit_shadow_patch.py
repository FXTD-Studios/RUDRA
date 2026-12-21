"""Generate the deterministic G02 amendment 21 native parity fixture."""
import json
from pathlib import Path
import numpy as np
from shadow_luma import BoundedHistory


def generate():
    rng = np.random.default_rng(2101)
    n,h,w = 12,6,8
    rgb = rng.integers(0,772,(n,h,w,3),dtype=np.uint16)
    y = np.full((n,h,w),16,np.uint8)
    raw = rng.integers(1,800,(n,h,w,3),dtype=np.uint16)
    raw[rng.random(y.shape)<.25] = 0
    y[:,:,5:] = 23
    rgb[:,:,5:] = 257*8
    rgb[3,:,5] += 772
    rgb[:,:,6] = 64*257
    y[6:,:,7] = 24
    raw[:,0,0] = 1
    raw[:,2:5,1:4] = 0
    rgb[:,2:5,1:4] = 0
    raw[:,3,1,2] = 200
    rgb[:,3,1,2] = 257
    for a,b in ((3,2),(2,3)):
        raw[2:,a,b,2] = 200
        rgb[2:,a,b,2] = 257
    cuts = [0,7,10]
    black = raw.max(-1)==0
    history = BoundedHistory(patch=True)
    out = raw.copy()
    affected = sum(history.apply(frame,rgb,y,black,cuts,i) for i,frame in enumerate(out))
    np.testing.assert_array_equal(black,out.max(-1)==0)
    assert affected > 0 and out[2,3,2,2] < 200 and out[4,3,2,2] == 200
    return dict(width=w,height=h,cuts=cuts,frames=n,affected=affected,
                rgb=rgb.reshape(-1,3).tolist(),y=y.ravel().tolist(),
                pq=raw.reshape(-1,3).tolist(),expected=out.reshape(-1,3).tolist())


if __name__=="__main__":
    path = Path(__file__).resolve().parents[2]/"native/tests/golden/shadow_patch.json"
    path.write_text(json.dumps(generate(),separators=(",",":"))+"\n", newline="\n")
