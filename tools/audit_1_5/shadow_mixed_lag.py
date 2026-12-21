"""Replay the 18 G02 lag stimuli through the offline mixed-region correction."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
from pathlib import Path
import subprocess

import cv2
import numpy as np

from shadow_luma import BoundedHistory, LUT, correct, decoded, dev, intermittent, neighbors
from tools.t3.fir_lag import FOLDER, response, sc


def measure(row,amendment):
    name = row["clip"]
    if not name.startswith("synth96_tif_") or Path(name).name != name or "tears" in name.lower():
        raise ValueError(name)
    master = FOLDER/(name+".shipped.mkv")
    with master.open("rb") as f:
        if hashlib.file_digest(f, "sha256").hexdigest() != row["sha256"]:
            raise ValueError("Changed master")
    meta = json.loads(master.with_suffix(".part.mkv.json").read_bytes())
    src = FOLDER/(name+".sdr.mkv")
    if (float(meta["timing"]["fps"]) != 24 or meta["timing"]["frames"] != 96
            or meta["temporal_smoothing"] != .25 or Path(meta["source"]).name != src.name):
        raise ValueError("Changed metadata")
    rgb = decoded(src, (96,720,1280,3))
    plane = np.frombuffer(subprocess.check_output(["ffmpeg","-v","error","-xerror","-i",src,
                         "-vf","extractplanes=y","-fps_mode","passthrough","-f","rawvideo","-"]),
                         np.uint8).reshape(rgb.shape[:3])
    raw = dev.decode_codes(master,1280,720)
    if raw.shape != rgb.shape:
        raise ValueError("Incorrect master length")
    black = raw.max(-1)==0
    peak = rgb[-1].max(-1)/65535.
    mask = (peak > .02) & (peak < 64/255)
    count = int(mask.sum())
    end = sc.change_end(sc.SYNTH[row["key"]][0])
    cuts = meta["scene_cuts"]
    whole, local = [[],[]], [[],[]]
    history = BoundedHistory(immediate=amendment == 19,settled=amendment == 20,patch=amendment == 21) if amendment in (18,19,20,21) else None
    state = None
    counts = dict(higher=0,lower=0)
    affected = 0
    for i, original in enumerate(raw):
        frame = original.copy()
        if history is None:
            affected += intermittent(frame,rgb[i],plane[i],neighbors(i,cuts,rgb,plane,black),relative=counts)
            state = correct(frame,rgb[i],plane[i],None if i in cuts else state,preserve_positive=True,mixed=True)
        else:
            affected += history.apply(frame,rgb,plane,black,cuts,i)
        np.testing.assert_array_equal(black[i], frame.max(-1)==0)
        for j, codes in enumerate((original,frame)):
            value = np.log2(np.maximum(LUT[codes] @ sc.W2020, 1e-4))
            whole[j].append(float(value.mean()))
            if count >= 1000:
                local[j].append(float(value[mask].mean()))
    if [round(x,4) for x in whole[0]] != row["series"]:
        raise ValueError("Baseline series changed "+name)
    score = response(*whole,end)
    if score["shipped"] != row["lag"]:
        raise ValueError("Baseline lag changed")
    roi = response(*local,end) if count >= 1000 else None
    print(name, score["extra"], roi["extra"] if roi else None, affected, flush=True)
    return dict(clip=name,key=row["key"],pixels=count,whole=score,shadows=roi,affected=affected)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder",type=Path)
    args = parser.parse_args()
    panel = json.loads((args.folder/"combined.json").read_text())
    if panel["amendment"] not in (15,18,19,20,21) or panel["rejected"]:
        raise ValueError("Mixed-region screen did not pass")
    cv2.setNumThreads(1)
    old = json.loads((sc.REPO/"reports/h0/lag96.json").read_bytes())
    jobs = [r for r in old["rows"] if r["variant"] == "shipped"]
    if len(jobs) != 18 or len({r["clip"] for r in jobs}) != 18:
        raise ValueError("Missing synthetic stimuli")
    with ThreadPoolExecutor(max_workers=3) as pool:
        rows = list(pool.map(measure, jobs, [panel["amendment"]]*len(jobs)))
    complete = {r["key"] for r in rows if r["shadows"]} == set(sc.SYNTH)
    passed = complete and all(r["whole"]["passed"] and (not r["shadows"] or r["shadows"]["passed"]) for r in rows)
    with (args.folder/"lag.json").open("x") as f:
        json.dump(dict(amendment=panel["amendment"],rows=rows,complete=complete,passed=passed),f,indent=2,allow_nan=False)
    print("Lag passed" if passed else "Lag failed")
