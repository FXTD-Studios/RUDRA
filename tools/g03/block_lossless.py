"""G03 test for x265 block lossless coding on a shared 10-bit source."""
import argparse
from pathlib import Path
import subprocess

from paired_proxy import prepare, finish
from undithered import encode_feed


def run(root, fmt):
    master, feed, path, args, controls = prepare(root, fmt, "rd6cu")
    args[args.index("-crf")+1] = "0"
    args[args.index("-x265-params")+1] += (
        ":vbv-maxrate=38000:vbv-bufsize=10000:level-idc=4.1:high-tier=1:aq-mode=3:qg-size=8"
        ":psy-rd=0:psy-rdoq=0:pools=6:rd=6:rdoq-level=2:tskip=1:cu-lossless=1")
    encode_feed(feed, args, path)
    log = path.with_suffix(".log").read_text(errors="replace")
    if "Unknown option" in log or "Unknown parameter" in log:
        raise ValueError(log)
    trace = subprocess.run(["ffmpeg","-v","info","-i",str(path),"-c:v","copy","-frames:v","1",
                            "-bsf:v","trace_headers","-f","null","-"],capture_output=True,check=True)
    flags = ("transform_skip_enabled_flag", "transquant_bypass_enabled_flag")
    fields = [line for line in trace.stderr.decode(errors="replace").splitlines() if any(k in line for k in flags)]
    path.with_suffix(".headers.txt").write_text(chr(10).join(fields))
    for flag in flags:
        if not any(flag in line and line.endswith("= 1") for line in fields):
            raise ValueError("Missing "+flag)
    finish(master, path, fmt, controls)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path)
    args = parser.parse_args()
    for fmt in ("hlg", "hdr10"):
        run(args.root.resolve(), fmt)
