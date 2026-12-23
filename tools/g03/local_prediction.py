"""G03 test for x265 restricted motion search on a shared 10-bit source."""
import argparse
from pathlib import Path
import subprocess

from paired_proxy import prepare, finish
from undithered import encode_feed


def run(root, fmt):
    master, feed, path, args, controls = prepare(root, fmt, "local19")
    args[args.index("-x265-params")+1] += (
        ":vbv-maxrate=38000:vbv-bufsize=10000:level-idc=4.1:high-tier=1:pools=6"
        ":merange=1:subme=0:max-merge=1:temporal-mvp=0:weightp=0:weightb=0")
    encode_feed(feed, args, path)
    payload = path.read_bytes()
    options = ("merange=1", "subme=0", "max-merge=1", "no-temporal-mvp", "no-weightp", "no-weightb")
    for opt in options:
        if (" "+opt+" ").encode() not in payload:
            raise ValueError("Missing x265 option "+opt)
    subprocess.run(["ffmpeg","-v","error","-xerror","-i",str(path),"-c:v","copy","-frames:v","1",
                    "-bsf:v","trace_headers","-f","null","-"],check=True)
    finish(master, path, fmt, controls)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path)
    args = parser.parse_args()
    for fmt in ("hlg", "hdr10"):
        run(args.root.resolve(), fmt)
