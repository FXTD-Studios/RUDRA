import numpy as np
import pytest

from tools.h0.h20_links import categories, link_sets, partition, prior, a, ARMS


def test_link_categories_and_integer_threshold():
    src = np.full((2,1,5,3),220,np.uint8)
    src[1,0,:2] += 3
    codes = np.full(src.shape,60000,np.uint16)
    codes[1,0,0] -= 515
    codes[1,0,2,2] += 515
    codes[1,0,3] += 514
    codes[1,0,4] += 515
    links = link_sets(src,codes)
    np.testing.assert_array_equal(categories(links).ravel(),np.arange(5))
    np.testing.assert_array_equal(links["luma"].ravel(),[0,1,1,1,0])
    np.testing.assert_array_equal(links["union"].ravel(),[0,1,1,1,1])
    np.testing.assert_array_equal(links["intersection"].ravel(),[0,0,0,1,0])


def test_cut_resets_all_and_rejects_crossing():
    src = np.full((3,2,2,3),220,np.uint8)
    c = src.astype(np.uint16)*257
    p = np.full(src.shape,300.)
    links = link_sets(src,c,(0,1))
    assert all(not x[0].any() and x[1].all() for x in links.values())
    with pytest.raises(ValueError,match="spans cut"):
        prior.render(p,c,src,p,cuts=(0,1),link_sets=link_sets(src,c))


def test_partition_preserves_clipped_and_motion_denominators():
    src = np.full((9,8,8,3),250,np.uint8)
    src[:,:,:4] = 220
    c = src.astype(np.uint16)*257
    c[1::2,:,:,2] += 600
    p = np.full(src.shape,300.)
    p[1::2] = 600
    arrays = p,c,src,p
    links = link_sets(src,c)
    out = prior.render(*arrays,link_sets=links)
    controls = prior.render(*arrays)
    for k in ("shared","decoded"):
        np.testing.assert_array_equal(out[k],controls[k])
    result = a.measure(*arrays,arms=ARMS,candidates=out)["decoded"]
    info = partition(arrays,links,out["decoded"],result)
    for k in ("clipped","high","motion"):
        assert info[k]["missing_low_y"]==256
    assert info["all"]["missing_low_y"]==512
    result["motion_pairs"] -= 1
    with pytest.raises(ValueError,match="support"):
        partition(arrays,links,out["decoded"],result)
