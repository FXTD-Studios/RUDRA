"""Score different UHD rates on the same verified filtered luma feed."""
import argparse
from functools import partial
from dataclasses import dataclass
from collections import deque
import json
from pathlib import Path
import subprocess
import tempfile

import numpy as np

from coherent_trial import coherent
from consensus_trial import filtered
from delivery_bands import measure
from dither_trial import arguments, g
from paired_proxy import failures
from plane_rmse import decode, squared
from protected_trial import correct
from undithered import make_feed


def hold(frames,func,n):
    previous = None
    def stabilize(window,fmt):
        nonlocal previous
        out,changed = func(window,fmt)
        y = out[:n]
        current = window[2][:n]
        moved = y != current
        if previous is not None:
            old,prior = previous
            use = moved & prior & (y>64) & (y<100) & (old>64) & (old<100)
            use &= np.abs(y.astype(np.int16)-old.astype(np.int16))==1
            y[use] = old[use]
            changed = int(np.count_nonzero(y!=current))
        previous = y,moved
        return out,changed
    yield from filtered(frames,"hlg",stabilize)


def blend(frames,func,n):
    # Keep only two prior filtered planes, both within the current shot.
    history = deque(maxlen=2)
    def stabilize(window,fmt):
        out,changed = func(window,fmt)
        y = out[:n]
        src = window[2][:n]
        moved = y!=src
        current = y.copy()
        if len(history)==2:
            (a,ma),(b,mb) = history
            low = np.minimum(np.minimum(a,b),y)
            high = np.maximum(np.maximum(a,b),y)
            use = (high-low<=2) & (low>64) & (high<110) & (ma|mb|moved)
            y[use] = ((a+b+y+1)//3)[use]
            changed = int(np.count_nonzero(y!=src))
        history.append((current,moved))
        return out,changed
    yield from filtered(frames,"hlg",stabilize)


@dataclass(frozen=True)
class Trial:
    directory: str
    controls: str
    fmt: str
    mode: str
    rates: tuple[int,...]
    keys: tuple[str,...] = ("m480_uhd",)
    fine_rates: tuple[int,...] = ()
    sticky: bool = False
    blend: bool = False
    weights: tuple[int,...] = ()


TRIALS = {
    "default": Trial("pq61","large60hdr10","hdr10","large",(6,4)),
    "high": Trial("pq63","large60hdr10","hdr10","large",(0,2)),
    "hlg": Trial("hlg64","large60hlg","hlg","denoise",(2,8),fine_rates=(2,8)),
    "bright": Trial("hlg65","hlg48","hlg","uniform",(4,8),("m060_uhd",)),
    "follow": Trial("pq66","uhd30","hdr10","large",(0,),("m060_uhd","m330_uhd")),
    "sticky": Trial("hlg67","large60hlg","hlg","denoise",(2,0),fine_rates=(2,),sticky=True),
    "taper": Trial("hlg72","large60hlg","hlg","taper",(2,),fine_rates=(2,)),
    "common": Trial("hlg78","hlg48","hlg","soft",(0,),("m060_uhd","m330_uhd"),fine_rates=(0,),blend=True,weights=(9,)),
    "matrix": Trial("hlg77","large60hlg","hlg","soft",(0,),fine_rates=(0,),blend=True,weights=(9,10,12)),
    "larger": Trial("hlg76","large60hlg","hlg","soft",(0,),fine_rates=(0,),blend=True,weights=(6,8)),
    "weights": Trial("hlg75","large60hlg","hlg","soft",(2,),fine_rates=(2,),blend=True,weights=(3,2)),
    "blend": Trial("hlg73","large60hlg","hlg","soft",(2,),fine_rates=(2,),blend=True),
    "soft": Trial("hlg71","large60hlg","hlg","soft",(2,),fine_rates=(2,)),
    "volume": Trial("hlg69","large60hlg","hlg","volume",(2,0),fine_rates=(2,0)),
    "standard": Trial("hlg68","hlg48","hlg","uniform",(4,),("m480_uhd","m330_uhd")),
}


def trial(root,scratch,spec,key):
    from small_transform import configure,verify_headers
    fmt = spec.fmt
    hlg = fmt == "hlg"
    size = (3840,2160)
    n = size[0]*size[1]
    controls = root/spec.controls
    report = json.loads((controls/f"{key}.json").read_text())["results"]
    master = root/f"{key}.master.mkv"
    native = root/f"{key}.{fmt}.mp4"
    plain = controls/f"{key}.{fmt}_plain.mp4"
    g.validate_native(master,key,"master")
    g.validate_native(native,key,fmt)
    meta = json.loads(Path(str(master)+".json").read_text())
    base = json.loads(native.with_suffix(".score.json").read_text())
    if base["p95"]!=report["native"]["p95"] or base["pairs"]!=report["native"]["totals"][0]:
        raise ValueError("Native reference changed")
    def command(path):
        cmd = arguments(fmt,"fixed",path,g.probe(master)["rate"],meta["max_cll"],meta["max_fall"])
        cmd[cmd.index("-s")+1] = "3840x2160"
        return cmd
    work = root/spec.directory
    work.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=scratch) as tmp:
        feed = Path(tmp)/"reference.nut"
        raw = Path(tmp)/"filtered.yuv"
        make_feed(master,feed,command(plain),fmt,size=size)
        func = partial(correct,wide=True,protect=coherent,spatial=spec.mode,size=size)
        with raw.open("xb") as stream:
            touched = 0
            source = decode(feed,n)
            if spec.blend:
                frames = blend(source,func,n)
            elif spec.sticky:
                frames = hold(source,func,n)
            else:
                frames = filtered(source,fmt,func)
            for frame,count in frames:
                stream.write(frame.tobytes())
                touched += count
        if raw.stat().st_size!=300*3*n or (spec.controls=="large60hdr10" and touched!=json.loads((controls/f"{key}.json").read_text())["changed_y"]):
            raise ValueError("Changed filtered feed")
        def errors(path):
            info = g.probe(path)
            g.validate_delivery(info,key,fmt)
            sse = np.zeros(3,np.int64)
            for ref,decoded in zip(decode(feed,n),decode(path,n),strict=True):
                sse += squared(ref,decoded,n)
            return np.sqrt(sse/(300*np.array([n,n//4,n//4]))).tolist()
        for name,path in (("native",native),("plain",plain)):
            if errors(path)!=report[name]["rmse"]:
                raise ValueError(f"Changed {name} control")
        print("Controls reproduced",flush=True)
        variants = [(crf,w) for crf in spec.rates for w in (spec.weights or (None,))]
        for crf,weight in variants:
            suffix = f"w{weight}" if weight else f"c{crf}"
            path = work/f"{key}.{suffix}.mp4"
            cmd = command(path)
            if crf in spec.fine_rates:
                weights = (weight,weight) if weight else (4,5)
                configure(cmd,path,True,uhd=True,deblock=True,weights=weights)
                if weight:
                    i = cmd.index("-x265-params")+1
                    cmd[i] = cmd[i].replace("120000:vbv-bufsize=32000","140000:vbv-bufsize=16000")
            else:
                cmd[cmd.index("-x265-params")+1] += ":vbv-maxrate=120000:vbv-bufsize=32000:level-idc=5.1:high-tier=1:pools=6"
            cmd[cmd.index("-crf")+1] = str(crf)
            tag = "arib-std-b67" if hlg else "smpte2084"
            cmd[cmd.index("rgb48le")] = "yuv420p10le"
            cmd[cmd.index("-i")+1] = str(raw)
            cmd[cmd.index("-vf")+1] = f"setparams=range=limited:color_primaries=bt2020:color_trc={tag}:colorspace=bt2020nc"
            cmd.insert(1,"-noauto_conversion_filters")
            subprocess.run(cmd,check=True,env=g.b0.cli_env())
            if crf in spec.fine_rates:
                verify_headers(path,True,deblock=True)
            info = g.probe(path)
            result = dict(proxy=True,crf=crf,weight=weight,changed_y=touched,key=key,format=fmt,level=info["level"]/30,tier=info["tier"],rmse=errors(path),
                          **g.bitrate(info["packets"]),**measure(master,path,fmt,key=key))
            refs = [report["native"],report["plain"]]
            failed = failures(result,refs,uhd=True)
            for j,plane in enumerate(("Y","Cb","Cr")):
                if result["rmse"][j]>min(c["rmse"][j] for c in refs):
                    failed.append("rmse_"+plane)
            result["failures"] = failed
            with path.with_suffix(".json").open("x") as f:
                json.dump(result,f,indent=2)
            print({k:v for k,v in result.items() if k not in ("frames","bins")},flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root",type=Path)
    parser.add_argument("scratch",type=Path)
    group = parser.add_mutually_exclusive_group()
    for name in TRIALS:
        if name!="default":
            group.add_argument("--"+name,dest="variant",action="store_const",const=name)
    args = parser.parse_args()
    spec = TRIALS[args.variant or "default"]
    for key in spec.keys:
        trial(args.root.resolve(),args.scratch,spec,key)
