"""Test alternative GOPs from one spatially filtered shadow feed."""
import argparse
import hashlib
from pathlib import Path
import json
import subprocess

from consensus_trial import filtered
from paired_proxy import prepare, finish
from plane_rmse import decode, run
from preencode import g
from small_transform import configure, verify_headers
from spatial_trial import broad


def cached(root,feed):
    raw = root/"proxy"/"m480_hd.hlg_spatial42.yuv"
    info = raw.with_suffix(".sha256")
    if not raw.exists():
        with raw.open("xb") as stream:
            for frame,_ in filtered(decode(feed),"hlg",broad):
                stream.write(frame.tobytes())
        with raw.open("rb") as stream:
            info.write_text(hashlib.file_digest(stream,"sha256").hexdigest())
    if raw.stat().st_size != 300*1920*1080*3:
        raise ValueError("Unexpected raw size")
    with raw.open("rb") as stream:
        if hashlib.file_digest(stream,"sha256").hexdigest() != info.read_text():
            raise ValueError("Filtered feed changed")
    return raw


def trial(root,label,params,crf=4):
    master,feed,path,cmd,controls = prepare(root,"hlg",label)
    raw = cached(root,feed)
    configure(cmd,path,True,deblock=True)
    cmd[cmd.index("-x265-params")+1] += params
    cmd[cmd.index("-crf")+1] = str(crf)
    cmd[cmd.index("-v")+1] = "warning"
    cmd[cmd.index("rgb48le")] = "yuv420p10le"
    cmd[cmd.index("-i")+1] = str(raw)
    cmd[cmd.index("-vf")+1] = "setparams=range=limited:color_primaries=bt2020:color_trc=arib-std-b67:colorspace=bt2020nc"
    cmd.insert(1,"-noauto_conversion_filters")
    log = path.with_suffix(".log")
    with log.open("x") as stream:
        subprocess.run(cmd,stderr=stream,check=True,env=g.b0.cli_env())
    warnings = log.read_text(errors="replace").lower()
    if any(x in warnings for x in ("unknown option","unknown parameter","invalid value")):
        raise ValueError(warnings)
    verify_headers(path,True,deblock=True)
    data = subprocess.check_output(["ffprobe","-v","error","-select_streams","v:0",
                                    "-show_entries","frame=pict_type","-of","json",path])
    types = "".join(f["pict_type"] for f in json.loads(data)["frames"])
    if len(types)!=300 or (label=="b46" and "BBBBBBBB" not in types):
        raise ValueError("Expected eight consecutive B frames")
    finish(master,path,"hlg",controls,frame_types=types)
    run(root,"hlg",variants=[label])


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root",type=Path)
    parser.add_argument("--crf",action="store_true")
    parser.add_argument("--headroom",action="store_true")
    args = parser.parse_args()
    if args.headroom:
        for crf in (0,1):
            trial(args.root.resolve(),f"rate49c{crf}","",crf)
    elif args.crf:
        for crf in (2,6):
            trial(args.root.resolve(),f"rate47c{crf}","",crf)
    else:
        trial(args.root.resolve(),"b46",":bframes=8:b-adapt=0:b-pyramid=1:weightb=0")
