"""G03 native CLI comparison on the corrected 300-frame development panel."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import tempfile
import time
import numpy as np

from dither_trial import arguments, g
from delivery_bands import measure
from paired_proxy import failures
from plane_rmse import squared, decode
from undithered import make_feed
from small_transform import verify_headers


def read(path):
    return json.loads(path.read_text(encoding="utf8"))


def controls(root,key,fmt):
    if key=="m480_hd":
        errors = read(root/f"{key}.{fmt}.rmse28.json")["rmse"]
        return [dict(read(root/f"{key}.{fmt}_{name}.bands.json"),rmse=errors[name])
                for name in ("native","plain_tagged")]
    source = "hlg48" if fmt=="hlg" else "hd29" if key.endswith("_hd") else "uhd30"
    baseline = read(root/source/f"{key}.json")["results"]
    return [baseline["native"],baseline["plain"]]


def validate(root,cli,scratch,key,fmt,quality,series):
    uhd = key.endswith("_uhd")
    size = (3840,2160) if uhd else (1920,1080)
    n = size[0]*size[1]
    master = root/f"{key}.master.mkv"
    src = root/f"{key}.sdr.mkv"
    g.validate_excerpt(src,key.split("_")[1])
    g.validate_native(master,key,"master")
    refs = controls(root,key,fmt)
    work = root/series
    work.mkdir(exist_ok=True)
    movie = work/f"{key}.{fmt}.{quality}.mp4"
    result_path = movie.with_suffix(".score.json")
    sha = hashlib.sha256(cli.read_bytes()).hexdigest()
    print("Rendering",movie.name,flush=True)
    with tempfile.TemporaryDirectory(dir=scratch) as tmp:
        cmd = [cli,"video","-",src,"--output",movie,"--work-dir",tmp,"--grade",g.b0.GRADE,
               *g.INPUT,"--format",fmt,"--hevc-quality",quality]
        start = time.monotonic()
        with movie.with_suffix(".log").open("x") as log:
            subprocess.run(cmd,stdout=log,stderr=subprocess.STDOUT,check=True,env=g.b0.cli_env())
        elapsed = time.monotonic()-start
        print("Checking",movie.name,round(elapsed,1),flush=True)
        g.validate_native(movie,key,fmt)
        meta = read(Path(str(movie)+".json"))
        if meta["hevc_quality"]!=quality:
            raise ValueError("Wrong preset")
        if fmt=="hlg" and (not uhd or quality=="g03-dark"):
            verify_headers(movie,True,deblock=True)
        info = g.probe(movie)
        stats = measure(master,movie,fmt,key=key)
        result = dict(key=key,fmt=fmt,quality=quality,cli_sha256=sha,wall_seconds=elapsed,
                      level=info["level"]/30,tier=info["tier"],**g.bitrate(info["packets"]),**stats)
        failed = failures(result,refs,uhd=uhd)
        print(movie.name,"p95",stats["p95"],failed,flush=True)
        feed = Path(tmp)/"clean.nut"
        metrics = read(Path(str(master)+".json"))
        args = arguments(fmt,"fixed",feed,g.probe(master)["rate"],metrics["max_cll"],metrics["max_fall"])
        args[args.index("-s")+1] = f"{size[0]}x{size[1]}"
        make_feed(master,feed,args,fmt,size=size)
        sse = np.zeros(3,np.int64)
        for ref,actual in zip(decode(feed,n),decode(movie,n),strict=True):
            sse += squared(ref,actual,n)
        result["rmse"] = np.sqrt(sse/(300*np.array([n,n//4,n//4]))).tolist()
        for i,plane in enumerate(("Y","Cb","Cr")):
            if result["rmse"][i]>min(r["rmse"][i] for r in refs):
                failed.append("rmse_"+plane)
        result["failures"] = failed
        with result_path.open("x") as stream:
            json.dump(result,stream,indent=2)
    print(movie.name,"failures",failed,flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root",type=Path)
    parser.add_argument("cli",type=Path)
    parser.add_argument("scratch",type=Path)
    parser.add_argument("size",choices=["hd","uhd"])
    parser.add_argument("--start",nargs="+",type=int,choices=[60,330,480],default=[480,60,330])
    parser.add_argument("--fmt",nargs="+",choices=["hdr10","hlg"],default=["hlg","hdr10"])
    parser.add_argument("--dark",action="store_true")
    parser.add_argument("--series",choices=["native81","native82","native83","native84","native85","native88"],default="native81")
    args = parser.parse_args()
    if args.dark and (args.size!="uhd" or args.fmt!=["hlg"]):
        parser.error("--dark requires uhd --fmt hlg")
    for start in args.start:
        for fmt in args.fmt:
            validate(args.root.resolve(),args.cli.resolve(),args.scratch.resolve(),
                     f"m{start:03d}_{args.size}",fmt,"g03-dark" if args.dark else "g03",args.series)
