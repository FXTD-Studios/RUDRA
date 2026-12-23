"""G03/G12 24-frame EXR delivery checks on existing G13 development masters."""
import hashlib
import json
import subprocess
import time
from pathlib import Path

import numpy as np
import psutil

from rudra.delivery.exr import write_exr
from tools.h0 import delivery as d
from tools.h0.check_partial_colour import CLI
from tools.b0.run import cli_env

REG=d.ROOT/"configs/experiments/g03_g12_24_1_5.json"
XY=(.708,.292,.170,.797,.131,.046,.3127,.3290)


def sha(p):
    with p.open("rb") as stream:
        return hashlib.file_digest(stream,"sha256").hexdigest()


def prepare(src,dst,w,h):
    stream=json.loads(subprocess.check_output(["ffprobe","-v","error","-select_streams","v:0",
        "-show_streams","-of","json",src]))["streams"][0]
    required=dict(width=w,height=h,pix_fmt="gbrp16le",color_range="pc",color_primaries="bt2020",
                  color_transfer="smpte2084",avg_frame_rate="24/1")
    if any(stream.get(k)!=v for k,v in required.items()):
        raise ValueError(stream)
    dst.mkdir()
    lut=d.pq_to_nits(np.arange(65536)/65535.).astype(np.float32)
    with subprocess.Popen([str(d.FF),"-v","error","-i",str(src),"-pix_fmt","rgb48le","-f","rawvideo","-"],
                          stdout=subprocess.PIPE) as proc:
        for i in range(24):
            data=proc.stdout.read(6*h*w)
            if len(data)!=6*h*w:
                raise ValueError("Input frame missing")
            rgb=lut[np.frombuffer(data,"<u2").reshape(h,w,3)]
            write_exr(dst/f"{i:04}.exr",rgb,half=False,chromaticities=XY)
        if proc.stdout.read() or proc.wait():
            raise ValueError("Input length or decode error")


def execute(frames,dst,target,quality,enabled):
    cmd=[str(CLI),"deliver",str(frames),"--target",target,"--output",str(dst),"--fps","24",
         "--strict-colour","--source-space","rec2020","--nits-scale","1","--peak-nits","1000",
         "--qa-report","on" if enabled else "off"]
    if quality=="qp4":
        cmd+=["--hevc-quality","qp4"]
    peak=0
    start=time.perf_counter()
    with dst.with_suffix(".stdout").open("xb") as log,subprocess.Popen(cmd,env=cli_env(),stdout=log) as proc:
        task=psutil.Process(proc.pid)
        while proc.poll() is None:
            try:
                peak=max(peak,sum(p.memory_info().rss for p in [task,*task.children(recursive=True)]))
            except psutil.NoSuchProcess:
                pass
            time.sleep(.04)
        elapsed=time.perf_counter()-start
        if proc.returncode not in (0,1):
            raise RuntimeError((dst,proc.returncode))
    result=json.loads(dst.with_suffix(".stdout").read_bytes())
    movie=Path(result["file"])
    if result["frames"]!=24 or not result["tags_verified"] or result.get("hevc_quality","shipped")!=quality:
        raise ValueError(result)
    for ext in ("json","md"):
        if Path(str(dst)+"_qa."+ext).exists()!=enabled:
            raise ValueError("Unexpected QA publication")
    digest=sha(movie)
    verdict=None
    if enabled:
        report=json.loads(Path(str(dst)+"_qa.json").read_bytes())
        render=report["render"]
        verdict=report["verdict"]
        if render["sha256"]!=digest or render["measurement_stage"]!="linear_pre_encode" or render["frames"]!=24:
            raise ValueError("Provenance")
    return dict(target=target,quality=quality,qa=enabled,file=movie.name,seconds=elapsed,peak=peak,
                maxcll=result["maxcll"],maxfall=result["maxfall"],sha256=digest,bytes=movie.stat().st_size,
                exit=proc.returncode,verdict=verdict)


def main(src,root):
    root.mkdir()
    info=json.loads((src/"speed_summary.json").read_bytes())
    if info["clip"]!="tif:artist_workshop_4k:0-8:1" or info["frames"]!=24:
        raise ValueError("Not the registered development source")
    for size,w,h in (("HD",1920,1080),("UHD",3840,2160)):
        source=src/f"out_{size}_ffv1rgb16_1.mkv"
        frames=root/size
        if not frames.is_dir():
            prepare(source,frames,w,h)
        if len(list(frames.glob("*.exr")))!=24:
            raise ValueError("Incomplete sequence")
        jobs=[("hdr10","qp4",k=="B") for k in "ABBAAB"]+[
              ("hdr10","shipped",True),("hlg","shipped",True),("hlg","qp4",True)]
        for i,job in enumerate(jobs):
            dst=root/f"{size}_{i}"
            record=dst.with_suffix(".json")
            if record.exists():
                continue
            r=execute(frames,dst,*job)
            record.write_text(json.dumps(r))
            print(size,i,round(r["seconds"],2),r["verdict"],flush=True)


if __name__=="__main__":
    import sys
    main(Path("G:/datasets/g13_speed"),Path(sys.argv[1]).resolve())
