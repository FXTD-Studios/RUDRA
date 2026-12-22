"""Check low-contrast texture retention before HLG compression."""
import argparse
import json
from pathlib import Path
from functools import partial

from coherent_trial import coherent
from consensus_trial import encode_filtered
from noisy_detail import measure
from paired_proxy import prepare, finish
from plane_rmse import run
from protected_trial import correct
from small_transform import verify_headers


def trial(root,mode,label):
    report = {}
    for noise in (0,1):
        rows = measure(mode,noise)
        report[str(noise)] = rows
        print(noise,min(row["gain"] for row in rows),sum(row["changed_background"] for row in rows))
    with (root/"proxy"/f"{label}-detail.json").open("x") as stream:
        json.dump(report,stream,indent=2)
    if any(row["gain"]!=1 or row["changed_background"] for rows in report.values() for row in rows):
        raise ValueError("Synthetic texture changed")
    master,feed,path,cmd,controls = prepare(root,"hlg",label)
    func = partial(correct,wide=True,protect=coherent,spatial=mode)
    changed = encode_filtered(feed,path,cmd,"hlg",func,fine=True,deblock=True,crf=2)
    verify_headers(path,True,deblock=True)
    finish(master,path,"hlg",controls,changed_y=changed)
    run(root,"hlg",variants=[label])


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root",type=Path)
    parser.add_argument("--any",action="store_true")
    parser.add_argument("--guard",choices=["twoquiet","localquiet","uniform"])
    args = parser.parse_args()
    mode,label = ("anyquiet","quiet52") if args.any else ("quiet","quiet51")
    if args.guard:
        mode,label = args.guard,args.guard+("55" if args.guard=="uniform" else "53")
    trial(args.root.resolve(),mode,label)
