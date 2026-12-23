import numpy as np
import pytest

from tools.h0.h18_cache import save, load
from tools.h0.h18_paired import paired, h17, lost_gain


def test_cache_rejects_corruption(tmp_path):
    folder = tmp_path/"inputs"
    hashes = save(folder,[np.arange(4)]*4)
    assert all(not x.flags.writeable for x in load(folder,hashes))
    with (folder/"frames.npy").open("ab") as f:
        f.write(b"x")
    with pytest.raises(ValueError,match="frames"):
        load(folder,hashes)


def test_pair_counterfactuals_and_invalid_reference():
    src = np.full((2,1,5,3),250,np.uint8)
    c = src.astype(np.uint16)*257
    c[0,0,:2] = 249*257
    c[:,:,2:4] = 249*257
    p = np.full(src.shape,400.)
    ref = np.full(src.shape,800.)
    p[0,0,1:3] = [900,300,300]
    p[1,0,1] = p[0,0,1]
    ref[0,0,4] = 0
    info = paired((p,c,src,ref))["clipped"]
    assert info["invalid"]==1
    cases = info.pop("cases")
    assert info==h17.measure(p,c,src,ref)["bands"]["clipped"]
    assert cases["extended"]["partition"]==dict(neither=0,cap_only=1,switch_only=1,joint=1)
    assert cases["switch_off"]["excess"]==1
    assert cases["cap_restored"]["excess"]==2
    assert cases["both"]["excess"]==0
    assert all(x["gate"]["pairs"]==5 for x in cases.values())


def test_gain_bound_before_cap():
    p = np.full((1,2,3),500.)
    ref = np.full_like(p,5000.)
    np.testing.assert_allclose(lost_gain(p,ref,np.array([[True,False]])),[[1.,0.]])
