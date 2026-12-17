"""G09 development check against known joins and the Python reference detector."""
from collections import defaultdict
import hashlib
import json
from pathlib import Path
import re
import sys

import OpenEXR
import numpy as np

from pipeline.ingest_fxtd_footage import camera_npm, downsample, npm
from rudra.qa import input_analysis
from tools.h0.check_partial_colour import CLI, invoke

MANIFEST = Path("G:/datasets/corpora/rudra_fxtd_camera_20261016/sdr_hdr_manifest.jsonl")


def reel(root):
    groups = defaultdict(list)
    for line in MANIFEST.read_text().splitlines():
        row = json.loads(line)
        if row["split"] == "val":
            if (row["source_encoding"], row["source_gamut"]) != ("linear", "rwg"):
                raise ValueError("Unexpected camera input")
            groups[row["scene_id"]].append(Path(row["source_path"]))
    if len(groups) != 16 or any(len(g) != 10 for g in groups.values()):
        raise ValueError("Manifest changed")
    encode_reel(root, {scene:(samples[4],8) for scene,samples in groups.items()})


def encode_reel(root, selection):
    matrix = np.linalg.solve(npm("rec709"), camera_npm("rwg")).astype(np.float32)
    raw = root / "cuts.rgb"
    starts = {}
    with raw.open("xb") as out:
        for scene, (anchor,length) in sorted(selection.items()):
            files = sorted(anchor.parent.glob("*.exr"))
            start = files.index(anchor) - length//2
            selected = files[start:start+length]
            ids = [int(re.search(r"(\d+)$", f.stem)[1]) for f in selected]
            if start < 0 or len(ids) != length or ids != list(range(ids[0], ids[0]+length)):
                raise ValueError(scene)
            starts[scene] = ids[0]
            for path in selected:
                rgb = OpenEXR.File(str(path)).channels()["RGB"].pixels.astype(np.float32)
                if rgb.shape != (1716,4096,3):
                    raise ValueError(scene)
                x = np.maximum(downsample(rgb, 640) @ matrix.T, 0)
                if x.shape != (268,640,3) or not np.isfinite(x).all():
                    raise ValueError(scene)
                out.write(np.rint(255 * (x/(1+x))**(1/2.4)).astype(np.uint8).tobytes())
            print(scene, flush=True)
    movie = root / "cuts.mp4"
    invoke(["ffmpeg","-v","error","-f","rawvideo","-s","640x268","-pix_fmt","rgb24",
            "-r","24","-i",raw,"-vf","scale=out_color_matrix=bt709:out_range=tv,format=yuv420p,"
            "setparams=range=limited:color_primaries=bt709:color_trc=bt709:colorspace=bt709",
            "-c:v","libx264","-preset","ultrafast","-crf","1","-color_primaries","bt709",
            "-color_trc","bt709","-colorspace","bt709","-color_range","tv",movie]).check_returncode()
    (root/"selection.json").write_text(json.dumps(starts))


def compare(root):
    movie = root / "cuts.mp4"
    if input_analysis.main([str(movie),"--out",str(root)]) != 0:
        raise ValueError("Input analysis failed")
    a = json.loads((root/"cuts_input_analysis.json").read_bytes())
    out = root / "native.json"
    proc = invoke([CLI,"conform",movie,"--detect","--output",out])
    if proc.returncode:
        raise ValueError(proc.stderr)
    shots = json.loads(out.read_bytes())["shots"]
    if a["assumptions"] or a["source"]["frames"] != 128:
        raise ValueError("Input tags or length")
    starts = a["measured"]["cuts"]["frames"]
    expected = list(range(0,128,8))
    native = [[s["first"],s["last"]] for s in shots]
    reference = [[i,j-1] for i,j in zip(starts,starts[1:]+[128])]
    return dict(selection=json.loads((root/"selection.json").read_bytes()),
                movie_sha256=hashlib.sha256(movie.read_bytes()).hexdigest(),
                frames=128, assumptions=a["assumptions"], expected=expected, a1=starts, native=native,
                parity=native==reference, missing=sorted(set(expected)-set(starts)),
                extra=sorted(set(starts)-set(expected)), exact=starts==expected and native==reference)


if __name__ == "__main__":
    root = Path(sys.argv[1]).resolve()
    root.mkdir()
    reel(root)
    result = compare(root)
    with Path(sys.argv[2]).open("x") as f:
        json.dump(result, f, indent=2)
    print(result)
    sys.exit(0 if result["exact"] else 1)
