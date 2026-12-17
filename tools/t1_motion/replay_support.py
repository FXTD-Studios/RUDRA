"""Reconcile stored T1e scores with current native flag logic. No tracker or image access."""
import hashlib
import json
from pathlib import Path
import subprocess
import sys
from collections import Counter

ROOT=Path(__file__).resolve().parents[2]
SOURCE=ROOT/"reports/t1_motion"
ID="9f4af72f6124"


def digest(p):
    return hashlib.sha256(p.read_bytes()).hexdigest()


def check(exe):
    files=sorted((SOURCE/f"items_t1e_movers_score_{ID}").glob("*.json"))
    assert len(files)==48
    assert "T1e frozen settings "+ID in (SOURCE/"RESULTS.md").read_text(encoding="utf8")
    pairs={(i,j) for i in range(9) for j in range(9) if 0<abs(i-j)<=2}
    scenes=Counter()
    clips=set()
    cells=[]
    errors=[]
    for path in files:
        r=json.loads(path.read_bytes())
        assert r["set"]=="score" and r["hash"]==ID and r["id"] not in clips
        assert hashlib.sha256(json.dumps(r["settings"],sort_keys=True).encode()).hexdigest()[:12]==ID
        assert r["settings"]["grid"]==[8,5] and r["settings"]["support_low"]==.35
        assert len(r["pairs"])==len(pairs) and {(p["t"],p["k"]) for p in r["pairs"]}==pairs
        scenes[r["scene"]]+=1
        clips.add(r["id"])
        for p in r["pairs"]:
            assert not p["split"] and p["miss_d"]==p["miss_e"] and p["support_d"]==p["support_e"]
            c=round(p["support_e"]*40)
            assert 0<=c<=40 and c/40==p["support_e"]
            cells.append(c)
            errors.append(float("inf") if p["miss_e"] is None else p["miss_e"])
    assert len(scenes)==24 and set(scenes.values())=={2}
    data="\n".join(map(str,cells+list(range(41))))+"\n"
    flags=list(map(int,subprocess.check_output([str(exe)],input=data,text=True).splitlines()))
    assert flags==[int(c/40<.35) for c in cells+list(range(41))]
    bad=sum(e>1 and not f for e,f in zip(errors,flags[:-41],strict=True))
    good=sum(e<.5 and f for e,f in zip(errors,flags[:-41],strict=True))
    n=len(cells)
    summary=SOURCE/f"summary_t1e_movers_{ID}.json"
    saved=json.loads(summary.read_bytes())
    assert saved["pairs"]==n==1440
    assert saved["e"]["G_M1_unflagged_miss_over_1px"]==bad/n
    assert saved["e"]["G_M2_flagged_miss_under_0_5px"]==good/n
    assert bad/n<=.02 and good/n<=.10
    return dict(settings=ID,clips=len(clips),scenes=len(scenes),pairs=n,unflagged_far=bad,
                flagged_close=good,native_flag_disagreements=0,cell_counts_checked=41,
                summary_sha256=digest(summary),header_sha256=digest(ROOT/"native/core/include/rudra/core/corner_track.hpp"),
                source_hashes={p.name:digest(p) for p in files})


if __name__=="__main__":
    if not __debug__:
        raise RuntimeError("Assertions must be enabled")
    result=check(Path(sys.argv[1]))
    Path(sys.argv[2]).write_text(json.dumps(result,indent=2)+"\n")
    print({k:v for k,v in result.items() if k!="source_hashes"})
