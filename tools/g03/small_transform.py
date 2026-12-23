"""Bound spatial mixing in x265 residuals for the matched HD diagnostic."""
import argparse
from pathlib import Path
import subprocess

from paired_proxy import prepare, finish
from undithered import encode_feed


def run(root, fmt, fine=False):
    master, feed, path, args, controls = prepare(root, fmt, "fine32" if fine else "small22_off")
    configure(args,path,fine)
    encode_feed(feed, args, path)
    verify_headers(path,fine)
    finish(master, path, fmt, controls)


def configure(args,path,fine,*,uhd=False,deblock=False,weights=(4,5)):
    budget = "120000:vbv-bufsize=32000:level-idc=5.1" if uhd else "38000:vbv-bufsize=10000:level-idc=4.1"
    args[args.index("-crf")+1] = "4"
    args[args.index("-x265-params")+1] += (
        f":vbv-maxrate={budget}:high-tier=1:pools=6"
        ":max-tu-size=4:tskip=1:psy-rd=0:psy-rdoq=0:rdoq-level=0:sao=0:no-deblock=1")
    if deblock:
        i = args.index("-x265-params")+1
        args[i] = args[i].replace("no-deblock=1","deblock=6,6")
    if fine:
        from scaling_trial import matrices
        matrix = path.with_suffix(".txt")
        matrix.write_text(chr(10).join(matrices(fine=True,weights=weights))+chr(10))
        args[args.index("-x265-params")+1] += (
            ":aq-mode=0:cutree=0:scaling-list="+matrix.relative_to(Path.cwd()).as_posix())


def verify_headers(path,fine,*,deblock=False):
    trace = subprocess.run(["ffmpeg","-v","info","-i",str(path),"-c:v","copy","-frames:v","1",
                            "-bsf:v","trace_headers","-f","null","-"],capture_output=True,check=True)
    flags = {"log2_min_luma_transform_block_size_minus2":0,
             "log2_diff_max_min_luma_transform_block_size":0,
             "transform_skip_enabled_flag":1,"sample_adaptive_offset_enabled_flag":0,
             "pps_deblocking_filter_disabled_flag":1}
    if fine:
        flags['sps_scaling_list_data_present_flag'] = 1
        flags['pps_scaling_list_data_present_flag'] = 0
    if deblock:
        flags.update(pps_deblocking_filter_disabled_flag=0,pps_beta_offset_div2=6,pps_tc_offset_div2=6)
    fields = [line for line in trace.stderr.decode(errors="replace").splitlines() if any(k in line for k in flags)]
    path.with_suffix(".headers.txt").write_text(chr(10).join(fields))
    for flag, value in flags.items():
        found = [line for line in fields if flag in line.split()]
        if not found or any(not line.endswith(f"= {value}") for line in found):
            raise ValueError("Unexpected flag "+flag)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root",type=Path)
    parser.add_argument("--fine",action="store_true")
    args = parser.parse_args()
    for fmt in (("hlg",) if args.fine else ("hlg","hdr10")):
        run(args.root.resolve(),fmt,args.fine)
