"""Compare actual G02 CLI exports to the phase A PQ16 oracle."""
import argparse
import hashlib
import json
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import subprocess
import cv2
import numpy as np

from shadow_luma import BoundedHistory, decoded, dev, LUT, ShadowDetail


def compare(row, base, root, exe, out):
    name = dev.b0.clip_name(row)
    saved = json.loads((root/(name+".json")).read_text())
    prefix = base/(name+".24")
    cuts = json.loads(Path(str(prefix)+".shipped.part.mkv.json").read_text())["scene_cuts"]
    source = Path(str(prefix)+".sdr.mkv")
    movie = out/(name+".mkv")
    dev.b0.run([str(exe), "video", "-", str(source), "--output", str(movie), "--format", "ffv1rgb16",
                "--grade", str(dev.b0.GRADE), "--input-transfer", "rec709", "--input-primaries", "rec709",
                "--shadow-filter", "patch"])
    report = json.loads(Path(str(movie)+".json").read_text())
    if (report["scene_cuts"] != cuts or report["shadow_filter"] != "patch" or
            [f["index"] for f in report["frames"]] != list(range(48))):
        raise ValueError("Unexpected timing, filter or cuts")
    actual = dev.decode_codes(movie,1280,720)
    if len(actual) != 48:
        raise ValueError("Export length mismatch")
    raw = dev.decode_codes(Path(str(prefix)+".shipped.master.mkv"),1280,720)
    rgb = decoded(source,(48,720,1280,3))
    y = np.frombuffer(subprocess.check_output(["ffmpeg","-v","error","-xerror","-i",source,"-vf",
                      "extractplanes=y","-f","rawvideo","-"]),np.uint8).reshape(48,720,1280)
    black = raw.max(-1)==0
    state = BoundedHistory(patch=True)
    meter = ShadowDetail()
    total = 0
    for i,(pq,sp) in enumerate(zip(raw,row["sdr_frames"],strict=True)):
        expected = pq.copy()
        total += state.apply(expected,rgb,y,black,cuts,i)
        np.testing.assert_array_equal(actual[i],expected,err_msg=f"{name} frame {i}")
        np.testing.assert_array_equal(actual[i].max(-1)==0,black[i])
        src = cv2.cvtColor(cv2.imread(sp),cv2.COLOR_BGR2RGB)
        meter.add(LUT[actual[i]].astype(np.float32),source_codes=src,frame_number=i)
    if total != saved["result"]["intermittent_samples"] or dev.b0m.band_p95(meter.report()) != saved["score"]["p95"]:
        raise ValueError("Export diverged from the scene screen")
    print(name,total,flush=True)
    return dict(clip=name,frames=len(raw),affected=total,p95=saved["result"]["candidate"])


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe",type=Path)
    parser.add_argument("root",type=Path)
    parser.add_argument("out",type=Path)
    args = parser.parse_args()
    cv2.setNumThreads(1)
    base = Path("G:/datasets/g02_dev48_1_5")
    panel = json.loads((args.root/"combined.json").read_text())
    lag = json.loads((args.root/"lag.json").read_text())
    if panel["amendment"] != 21 or panel["rejected"] or lag["amendment"] != 21 or not lag["passed"]:
        raise ValueError("Offline checks incomplete")
    rows = dev.all_clips(base/"phase_a_manifest.jsonl")
    group = json.loads((base/"g02_phase_a_clips.json").read_text())
    names = group["fail"]+group["control"]
    if len(rows)!=7 or sorted(names)!=sorted(map(dev.b0.clip_name,rows)):
        raise ValueError("Unexpected panel")
    digest = hashlib.sha256(args.exe.read_bytes()).hexdigest()
    args.out.mkdir(parents=True,exist_ok=True)
    rows.sort(key=lambda r:names.index(dev.b0.clip_name(r)))
    with ThreadPoolExecutor(max_workers=2) as pool:
        results = list(pool.map(lambda r:compare(r,base,args.root,args.exe.resolve(),args.out.resolve()),rows))
    if digest != hashlib.sha256(args.exe.read_bytes()).hexdigest():
        raise ValueError("Test binary changed")
    (args.out/"export-parity.json").write_text(json.dumps(dict(cli_sha256=digest,results=results),indent=2))
