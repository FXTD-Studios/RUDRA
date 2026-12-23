"""V07 thumbnail-level controls and replay accounting."""
import json
from pathlib import Path
import numpy as np
import pytest
from tools.h0.v07_cuts import local, distances, score


def flat(values):
    return np.broadcast_to(np.asarray(values)[:,None,None,None],(len(values),3,36,64))


def test_pan():
    pattern = np.broadcast_to((np.arange(64)//8 % 2)*.5,(3,36,64))
    x = np.stack([np.roll(pattern,k,axis=-1) for k in range(12)])
    assert np.all(distances(x)>.04)
    assert local(x)==[0]


def test_flash():
    x = flat([.2]*6+[.8]+[.2]*6)
    assert (distances(x)>.04).sum()==2
    assert local(x)==[0]


def test_fade():
    x = flat(np.linspace(.1,.8,12))
    assert np.all(distances(x)>.04)
    assert local(x)==[0]


@pytest.mark.parametrize("at",[1,5,9])
def test_single_cut_including_edges(at):
    assert local(flat([.2]*at+[.28]*(10-at)))==[0,at]


def test_rapid_edit_and_isolated_frame():
    assert local(flat([.2]*5+[.6]*2+[.2]*5))==[0,5,7]
    assert local(flat([.2]))==[0]


def test_accounting():
    r=score([0,7,14],[0,6,14])
    assert r["found"]==1 and r["extra"]==[7] and r["missing"]==[6] and not r["exact"]
    with pytest.raises(ValueError):
        score([0,7,7],[0,7])

def test_adaptive_low_contrast_and_return():
    from tools.h0.v07_review import adaptive
    assert adaptive(flat([.2]*6+[.206]*6)) == [0,6]
    assert adaptive(flat([.2]*6+[.206]+[.2]*5)) == [0]
    assert adaptive(flat([.2]*6+[.202]*6)) == [0]
    assert adaptive(flat(np.linspace(.1,.2,12))) == [0]


def test_no_overwrite(tmp_path):
    from tools.h0.v07_review import propose
    out=tmp_path/"shots.json"
    out.write_text("existing")
    with pytest.raises(FileExistsError):
        propose(tmp_path/"absent.mp4",out)
    assert out.read_text()=="existing"


@pytest.mark.local_evidence("reports/h0/validation_1217/v07.json")
def test_replay_accounting():
    data=json.loads(Path("reports/h0/validation_1217/v07.json").read_bytes())
    for key in ("original","separate"):
        record=data[key]
        assert len(record["scores"])==record["frames"]-1
        for name,threshold in (("default",.15),("sensitive",.04)):
            starts=[0]+[i for i,d in enumerate(record["scores"],1) if d>=threshold]
            assert record["results"][name]["parity"]
            assert record["results"][name]["starts"]==starts
        result=record["results"]["local"]
        assert result==score(result["starts"],record["truth"])

@pytest.mark.local_evidence("reports/h0/validation_1217/v07b.json")
def test_fresh_reel_and_edl():
    root=Path("reports/h0/validation_1217")
    data=json.loads((root/"v07b.json").read_bytes())
    prev=json.loads((root/"v07.json").read_bytes())
    assert not set(data["selection"]).intersection(prev["selection"])
    assert data["results"]["local"]["extra"]==[]
    assert data["results"]["local"]["missing"]==[258]
    assert data["results"]["adaptive"]["extra"]==[257]
    edl=json.loads((root/"v07_edl.json").read_bytes())
    for name,record in (("v07",prev["separate"]),("v07b",data)):
        assert edl[name]["movie_sha256"]==record["sha256"]
        assert edl[name]["exact"] and len(edl[name]["native"])==20
        assert [r[0] for r in edl[name]["native"]]==record["truth"]
