"""G03 amendment 33. Test modest spatial filtering of quiet shadow regions."""
import argparse
from pathlib import Path
import json

from protected_trial import correct
from coherent_trial import coherent
from mixed_motion import check
from consensus_trial import encode_filtered
from paired_proxy import prepare, finish
from small_transform import verify_headers


def spatial(window,fmt,*,guarded=True,size=None):
    return correct(window,fmt,wide=True,protect=coherent,size=size,spatial="guarded" if guarded else True)


def expanded(window,fmt):
    return correct(window,fmt,wide=True,protect=coherent,spatial="expanded")


def pooled(window,fmt):
    return correct(window,fmt,wide=True,protect=coherent,spatial="pooled")


def deep(window,fmt):
    return correct(window,fmt,wide=True,protect=coherent,spatial="deep")


def area(window,fmt):
    return correct(window,fmt,wide=True,protect=coherent,spatial="area")


def broad(window,fmt):
    return correct(window,fmt,wide=True,protect=coherent,spatial="broad")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root",type=Path)
    group = parser.add_mutually_exclusive_group()
    for flag in ("unguarded","expanded","pooled","deep","area","broad","deblock","forward"):
        group.add_argument("--"+flag,action="store_true")
    args = parser.parse_args()
    root = args.root.resolve()
    from functools import partial
    variants = (
        (args.unguarded,partial(spatial,guarded=False),"spatial33"),
        (args.expanded,expanded,"spatial35"),
        (args.pooled,pooled,"spatial36"),
        (args.deep,deep,"spatial38"),
        (args.area,area,"spatial41"),
        (args.broad,broad,"spatial42"),
        (args.deblock,broad,"spatial43"),
        (args.forward,broad,"spatial44"),
    )
    func,name = next(((f,n) for use,f,n in variants if use),(spatial,"spatial34"))
    rows = check(func)
    with (root/"proxy"/f"{name}-motion.json").open("x") as stream:
        json.dump(rows,stream,indent=2)
    if any(row["changed"] or row["ghosts"] for row in rows):
        raise ValueError("Mixed motion lost")
    for fine in ((True,False) if name in ("spatial33","spatial34") else (True,)):
        label = name+"fine" if fine else name
        master,feed,path,cmd,controls = prepare(root,"hlg",label)
        if args.forward:
            cmd[cmd.index("-x265-params")+1] += ":bframes=0:ipratio=1:pbratio=1:weightp=0"
        changed = encode_filtered(feed,path,cmd,"hlg",func,fine=fine,deblock=args.deblock)
        if fine:
            verify_headers(path,True,deblock=args.deblock)
        if args.forward:
            import subprocess
            probe = subprocess.check_output(["ffprobe","-v","error","-select_streams","v:0",
                                             "-show_entries","stream=has_b_frames","-of","json",path])
            if json.loads(probe)["streams"][0]["has_b_frames"] != 0:
                raise ValueError("Unexpected frame reordering")
        finish(master,path,"hlg",controls,changed_y=changed)
