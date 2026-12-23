"""Measure how long the transient cap changes the limiter after its trigger clears."""
import argparse
import json
from pathlib import Path
import subprocess
import cv2
import numpy as np
from shadow_luma import dev, decoded, LUT, correct, neighbors, intermittent


def inspect(base, name):
    prefix = base/(name+".24")
    cuts = json.loads(Path(str(prefix)+".shipped.part.mkv.json").read_text())["scene_cuts"]
    src = Path(str(prefix)+".sdr.mkv")
    master = dev.decode_codes(Path(str(prefix)+".shipped.master.mkv"),1280,720)
    rgb = decoded(src,(48,720,1280,3))
    y = np.frombuffer(subprocess.check_output(["ffmpeg","-v","error","-xerror","-i",src,"-vf",
                      "extractplanes=y","-f","rawvideo","-"]),np.uint8).reshape(48,720,1280)
    black = master.max(-1)==0
    states = [None,None]
    age = np.zeros_like(y[0],dtype=np.int16)
    counts = dict(higher=0,lower=0)
    histogram = np.zeros((49,3),np.int64)
    affected = 0
    for i,original in enumerate(master):
        frames = [original.copy(), original.copy()]
        n = intermittent(frames[1],rgb[i],y[i],neighbors(i,cuts,rgb,y,black),relative=counts)
        affected += n
        trigger = (frames[1]!=original).any(-1)
        if i in cuts:
            age.fill(0)
        age[age>0] += 1
        age[trigger] = 1
        for j in (0,1):
            states[j] = correct(frames[j],rgb[i],y[i],None if i in cuts else states[j],
                                mixed=True,preserve_positive=True)
            np.testing.assert_array_equal(frames[j].max(-1)==0,black[i])
        a,b = (state[-1] for state in states)
        if np.any((a!=b)&(age==0)):
            raise ValueError("Unattributed difference")
        for col,threshold in enumerate((.1,1,4)):
            histogram[:,col] += np.bincount(age[b < a*2**(-threshold)], minlength=49)
    return dict(clip=name, affected=affected, counts=counts, columns=[.1,1,4],
                after_two=histogram[4:].sum(0).tolist(),after_ten=histogram[12:].sum(0).tolist(),
                histogram=histogram.tolist())


if __name__ == "__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder",type=Path)
    args=parser.parse_args()
    base=Path("G:/datasets/g02_dev48_1_5")
    panel=json.loads((args.folder/"summary.json").read_text())
    if panel["amendment"]!=15:
        raise ValueError("Expected mixed trial")
    rows=[]
    for row in panel["rows"]:
        if not row["intermittent_samples"]:
            continue
        report=inspect(base,row["clip"])
        if report["affected"]!=row["intermittent_samples"] or report["counts"]!=row["relative_to_fixed"]:
            raise ValueError("Replay changed")
        print(report["clip"], report["after_two"], report["after_ten"],flush=True)
        rows.append(report)
    (args.folder/"persistence.json").write_text(json.dumps(rows,indent=2))
