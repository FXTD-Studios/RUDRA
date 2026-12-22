"""Unmodified 10-bit input for comparison to the CRF4 filter trials."""
import argparse
from pathlib import Path

from paired_proxy import prepare, finish
from undithered import encode_feed


def run(root,fmt):
    master,feed,path,args,controls = prepare(root,fmt,"crf4control25")
    args[args.index("-crf")+1] = "4"
    args[args.index("-x265-params")+1] += (
        ":vbv-maxrate=38000:vbv-bufsize=10000:level-idc=4.1:high-tier=1:pools=6")
    encode_feed(feed,args,path)
    finish(master,path,fmt,controls)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root",type=Path)
    args = parser.parse_args()
    for fmt in ("hlg","hdr10"):
        run(args.root.resolve(),fmt)
