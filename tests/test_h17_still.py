import numpy as np
import pytest

from tools.h0.h17_still import ARMS, a, masks, measure, verify


def rgb(x,dtype=float):
    return np.repeat(np.array(x,dtype=dtype)[:,None,:,None],3,axis=-1)


def test_current_code_edges_and_pair_support():
    prev,src = rgb([[248,247,251,192,191,63],[250,250,249,192,191,63]],np.uint8)
    y = {k:np.ones(src.shape[:2]) for k in ARMS}
    m = dict(masks(src,prev,y,y,a.h.load_config(None)))
    assert [np.flatnonzero(x).tolist() for x in m.values()]==[[5],[4],[3],[0]]
    y["hard"][0,0]=0
    with pytest.raises(ValueError,match="support"):
        dict(masks(src,prev,y,y,a.h.load_config(None)))


def test_reference_change_and_switch_separated():
    src = rgb([[249,250,248],[250,250,250]],np.uint8)
    decoded = rgb([[249,250,248],[250,250,250]],np.uint16)*257
    p = rgb([[200,200,200],[200,400,200]])
    ref = rgb([[400,200,0],[400,400,200]])
    info = measure(p,decoded,src,ref)["bands"]["clipped"]
    assert info["invalid"]==1 and info["moving"]==1
    assert info["shipped"]["excess"]==0
    assert info["extended"]["excess"]==1
    assert info["extended"]["output_high"]==2
    assert info["extended"]["output_moving"]==1
    assert info["extended"]["excess_overlap"]["switch"]==1
    assert info["extended"]["gate"]["pairs"]==3
    assert info["extended"]["gate"]["result"]=="NOT_MEASURED"


def test_identical_original_decoded_crossing():
    src = rgb([[249],[249]],np.uint8)
    c = rgb([[249],[250]],np.uint16)*257
    p = rgb([[200],[200]])
    ref = rgb([[400],[400]])
    band = measure(p,c,src,ref)["bands"]["highlights"]
    assert band["hard"]["excess_overlap"]["decoded_high"]==1
    assert band["extended"]["excess"]==0
    assert band["extended"]["overlap"]["original_high"]==0


def test_integrity_against_h14_meter():
    rng = np.random.default_rng(42)
    src = np.tile(rng.integers(1,256,(1,32,64,3),dtype=np.uint8),(9,1,1,1))
    c = src.astype(np.uint16)*257
    p = rng.uniform(10,900,src.shape)
    ref = rng.uniform(50,1200,src.shape)
    meta = dict(n=100,clip="a",look="aces1",scene="s")
    row = dict(meta,**measure(p,c,src,ref))
    old = dict(meta,**a.measure(p,c,src,ref,arms=("hard","extended")))
    verify(row,old)
    assert all((band[k]["drift"] or 0)==0 for band in row["bands"].values() for k in ARMS)
    old["hard"]["bands"]["clipped"]["pairs"]+=1
    with pytest.raises(ValueError):
        verify(row,old)


def test_audit_excludes_mismatched_band():
    from tools.h0.h17_report import summarize
    from tools.h0.h17_still import qa
    result = summarize([],{"midtones"})
    assert set(result)==set(qa.BANDS)-{"midtones"}
    assert result["clipped"]["focus"]["views"]==0
