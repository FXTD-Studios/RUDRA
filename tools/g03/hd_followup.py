"""Verify the amendment 28 HDR10 candidate on the remaining HD and UHD excerpts."""
import argparse
from functools import partial
import json
from pathlib import Path
import tempfile

from coherent_trial import preserve
from consensus_trial import encode_filtered
from delivery_bands import measure
from dither_trial import arguments, g
from paired_proxy import failures
from plane_rmse import decode, squared
from undithered import make_feed, encode_feed
import numpy as np


def verify(root, key, work, *, fine=False, pq=False, hlg=False, scratch=None, slow=False, guard=False, large=False, dark=False):
    hlg = hlg or guard
    pq = pq or slow
    fmt = "hlg" if hlg else "hdr10"
    fine = fine or hlg
    from protected_trial import correct
    from coherent_trial import coherent
    from spatial_trial import spatial
    from small_transform import verify_headers
    uhd = key.endswith("_uhd")
    size = (3840,2160) if uhd else (1920,1080)
    pixels = size[0]*size[1]
    master = root/f"{key}.master.mkv"
    native = root/f"{key}.{fmt}.mp4"
    g.validate_native(master,key,"master")
    g.validate_native(native,key,fmt)
    meta = json.loads(Path(str(master)+".json").read_text())
    baseline = json.loads(native.with_suffix(".score.json").read_text())
    plain, candidate = [work/f"{key}.{fmt}_{arm}.mp4" for arm in ("plain","spatial" if fine else "coherent")]
    if pq:
        candidate = work/f"{key}.hdr10_pq45.mp4"
    if slow:
        candidate = work/f"{key}.hdr10_slow54.mp4"
    def command(path):
        cmd = arguments(fmt,"fixed",path,g.probe(master)["rate"],meta["max_cll"],meta["max_fall"])
        cmd[cmd.index("-s")+1] = f"{size[0]}x{size[1]}"
        if slow and path == candidate:
            cmd[cmd.index("-preset")+1] = "slow"
            cmd[cmd.index("-x265-params")+1] += ":deblock=4,4"
        return cmd
    results = {}
    with tempfile.TemporaryDirectory(dir=scratch or work) as tmp:
        feed = Path(tmp)/"reference.nut"
        make_feed(master,feed,command(plain),fmt,size=size)
        encode_feed(feed,command(plain),plain)
        func = partial(spatial if fine else preserve,size=size)
        if pq:
            func = partial(correct,wide=True,protect=coherent,spatial="pqguard" if slow else "pq",size=size)
        if hlg:
            func = partial(correct,wide=True,protect=coherent,spatial="uniform" if guard else "broad",size=size)
        if large or dark:
            func = partial(correct,wide=True,protect=coherent,spatial="dark" if dark else "large",size=size)
        touched = encode_filtered(feed,candidate,command(candidate),fmt,func,
                                  uhd=uhd,fine=fine,deblock=hlg,crf=2 if hlg else 9 if pq or large else 4)
        if fine:
            verify_headers(candidate,True,deblock=hlg)
        paths = dict(native=native,plain=plain,candidate=candidate)
        sums = np.zeros((3,3),np.int64)
        for ref,*actual in zip(decode(feed,pixels),*(decode(p,pixels) for p in paths.values()),strict=True):
            for i,frame in enumerate(actual):
                sums[i] += squared(ref,frame,pixels)
        errors = np.sqrt(sums/(300*np.array([pixels,pixels//4,pixels//4])))
        for i,(arm,path) in enumerate(paths.items()):
            info = g.probe(path)
            g.validate_delivery(info,key,fmt)
            stats = measure(master,path,fmt,key=key)
            results[arm] = dict(level=info["level"]/30,tier=info["tier"],rmse=errors[i].tolist(),
                                **g.bitrate(info["packets"]), **stats)
            print(key,arm,stats["p95"],stats["motion_error_p95"],stats["totals"],flush=True)
            if arm=="native" and (stats["p95"] != baseline["p95"] or stats["totals"][0] != baseline["pairs"]):
                raise ValueError("Native control changed")
    failed = failures(results["candidate"],[results["native"],results["plain"]],uhd=uhd)
    for j,plane in enumerate(("Y","Cb","Cr")):
        if errors[2,j] > min(errors[0,j],errors[1,j]):
            failed.append("rmse_"+plane)
    result = dict(key=key,proxy=True,changed_y=touched,failures=failed,results=results)
    with (work/f"{key}.json").open("x") as f:
        json.dump(result,f,indent=2)
    print(key,"failures",failed,flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root",type=Path)
    parser.add_argument("--uhd",action="store_true")
    parser.add_argument("--fine-uhd",action="store_true")
    parser.add_argument("--pq-uhd",action="store_true")
    parser.add_argument("--hlg",action="store_true")
    parser.add_argument("--scratch",type=Path)
    parser.add_argument("--slow-uhd",action="store_true")
    parser.add_argument("--guard",action="store_true")
    parser.add_argument("--large",choices=["hdr10","hlg"])
    parser.add_argument("--dark",action="store_true")
    args = parser.parse_args()
    if sum((args.dark,bool(args.large),args.guard,args.hlg,args.pq_uhd,args.fine_uhd,args.slow_uhd)) > 1:
        parser.error("Choose one UHD trial")
    root = args.root.resolve()
    work = root/("uhd30" if args.uhd else "hd29")
    keys = ("m480_uhd","m060_uhd","m330_uhd") if args.uhd else ("m060_hd","m330_hd")
    if args.fine_uhd:
        work,keys = root/"uhd37",("m480_uhd",)
    if args.pq_uhd:
        work,keys = root/"uhd45",("m480_uhd",)
    if args.hlg:
        work = root/"hlg48"
    if args.slow_uhd:
        work,keys = root/"uhd54",("m480_uhd",)
    if args.guard:
        work = root/"guard55"
    if args.large:
        work,keys = root/("large60"+args.large),("m480_uhd",)
        args.hlg = args.large == "hlg"
    if args.dark:
        work,keys = root/"dark62",("m480_uhd",)
        args.hlg = True
    work.mkdir(exist_ok=True)
    for key in keys:
        verify(root,key,work,fine=args.fine_uhd,pq=args.pq_uhd,hlg=args.hlg,scratch=args.scratch,slow=args.slow_uhd,guard=args.guard,large=bool(args.large),dark=args.dark)
