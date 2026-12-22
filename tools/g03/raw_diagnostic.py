"""Compare raw UHD HLG scores with compressed development outputs."""
import argparse
from pathlib import Path
import json
import subprocess
import tempfile
import time

from delivery_bands import score_frames


def diagnostic(root,raw,scratch):
    expected = 3840*2160*3*300
    end = time.monotonic()+1800
    while not raw.exists() or raw.stat().st_size<expected:
        if not raw.parent.exists() or time.monotonic()>end:
            raise RuntimeError("Incomplete spool")
        time.sleep(5)
    if raw.stat().st_size!=expected:
        raise ValueError("Raw byte count differs")
    with tempfile.TemporaryDirectory(dir=scratch) as tmp:
        copy = Path(tmp)/"raw.nut"
        subprocess.run(["ffmpeg","-v","error","-xerror","-n","-f","rawvideo",
                        "-pix_fmt","yuv420p10le","-video_size","3840x2160","-framerate","60000/1001",
                        "-i",raw,"-c:v","copy",copy],check=True)
        stats = score_frames(root/"m480_uhd.master.mkv",copy,"hlg",3840,2160)
        baseline = json.loads((root/"hlg48/m480_uhd.json").read_text())["results"]["native"]
        if stats["totals"][::2]!=baseline["totals"][::2]:
            raise ValueError("Master support changed")
        with (root/"hlg73/preencode.json").open("x") as f:
            json.dump(stats,f,indent=2)
        print({k:v for k,v in stats.items() if k!="frames"})


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root",type=Path)
    parser.add_argument("raw",type=Path)
    parser.add_argument("scratch",type=Path)
    args = parser.parse_args()
    diagnostic(args.root,args.raw,args.scratch)
