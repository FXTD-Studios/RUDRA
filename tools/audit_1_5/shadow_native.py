"""Stream the G02 phase A PQ16 oracle to the native parity test, one clip at a time."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
import tempfile
import cv2
import numpy as np

from shadow_luma import BoundedHistory, decoded, dev, LUT, ShadowDetail


def compare(row, base, root, exe):
    name = dev.b0.clip_name(row)
    saved = json.loads((root/(name+".json")).read_text())
    prefix = base/(name+".24")
    cuts = json.loads(Path(str(prefix)+".shipped.part.mkv.json").read_text())["scene_cuts"]
    source = Path(str(prefix)+".sdr.mkv")
    raw = dev.decode_codes(Path(str(prefix)+".shipped.master.mkv"),1280,720)
    rgb = decoded(source,(48,720,1280,3))
    y = np.frombuffer(subprocess.check_output(["ffmpeg","-v","error","-xerror","-i",source,"-vf",
                      "extractplanes=y","-f","rawvideo","-"]),np.uint8).reshape(48,720,1280)
    black = raw.max(-1)==0
    state = BoundedHistory(patch=True)
    meter = ShadowDetail()
    total = 0
    with tempfile.TemporaryDirectory() as tmp:
        path = Path(tmp)/"frames.bin"
        with path.open("wb") as f:
            for i,(pq,sp) in enumerate(zip(raw,row["sdr_frames"],strict=True)):
                expected = pq.copy()
                total += state.apply(expected,rgb,y,black,cuts,i)
                np.testing.assert_array_equal(expected.max(-1)==0,black[i])
                src = cv2.cvtColor(cv2.imread(sp),cv2.COLOR_BGR2RGB)
                meter.add(LUT[expected].astype(np.float32),source_codes=src,frame_number=i)
                f.write(bytes([int(i in cuts)]))
                for a in (rgb[i],y[i],pq,expected):
                    f.write(memoryview(a).cast("B"))
        if total != saved["result"]["intermittent_samples"] or dev.b0m.band_p95(meter.report()) != saved["score"]["p95"]:
            raise ValueError("Oracle diverged from the scene screen")
        env = dict(os.environ,RUDRA_SHADOW_REFERENCE=str(path))
        xml = root/(name+".native.xml")
        subprocess.run([exe,"--gtest_filter=ShadowPatch.FullDevelopmentParity","--gtest_output=xml:"+str(xml)],
                       env=env,check=True)
        import xml.etree.ElementTree as ET
        test, = ET.parse(xml).getroot().findall(".//testcase")
        if test.get("result") != "completed" or test.find("failure") is not None:
            raise ValueError("Parity test was not completed")
    print(name,total,flush=True)
    return dict(clip=name,frames=len(raw),affected=total,p95=saved["result"]["candidate"])


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe",type=Path)
    parser.add_argument("root",type=Path)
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
    results = [compare(r,base,args.root,args.exe) for r in sorted(rows,key=lambda r:names.index(dev.b0.clip_name(r)))]
    if digest != hashlib.sha256(args.exe.read_bytes()).hexdigest():
        raise ValueError("Test binary changed")
    (args.root/"native-parity.json").write_text(json.dumps(dict(test_sha256=digest,results=results),indent=2))
