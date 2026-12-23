"""Verify the trial 55 native prototype against the development reference."""
import argparse
from functools import partial
import hashlib
import json
from pathlib import Path
import subprocess
import numpy as np

from coherent_trial import coherent
from consensus_trial import filtered
from plane_rmse import decode
from protected_trial import correct
from uhd_precision import blend
from lossless_check import digest


def reference(frames,w,h,pq=False,mode=None):
    func = partial(correct,wide=True,protect=coherent,spatial=mode if mode is not None else ("large" if pq else "uniform"),size=(w,h))
    seq = blend(frames,func,w*h) if mode=="soft" else filtered(frames,"hdr10" if pq else "hlg",func)
    for result,_ in seq:
        yield result.tobytes()


def synthetic(exe,pq=False,mode=None):
    extra = ["pq-hd" if mode=="temporal_guard" else "hlg-uhd" if mode=="soft" else "hdr10" if pq else "hlg"]
    rng = np.random.default_rng(57)
    for w,h in ((16,12),(84,42),(256,180)):
        for length in range(1,10):
            frames = rng.integers(0,1024,(length,w*h*3//2),dtype=np.uint16)
            y = frames[:,:w*h].reshape(length,h,w)
            y[:,:,:w//2] = rng.integers(79,89,(length,h,w//2))
            y[:,:,w//2:] = rng.integers(122,130,(length,h,w//2))
            y[:,0,:3] = 64
            y[:,-1,-3:] = 180
            if pq:
                y[:,3:,:] += rng.integers(50,65,y[:,3:,:].shape,dtype=np.uint16)
            expected = b"".join(reference(frames,w,h,pq,mode))
            actual = subprocess.check_output([exe,str(w),str(h),*extra],input=frames.tobytes())
            if actual != expected:
                pos = next((i for i,(x,y) in enumerate(zip(actual,expected)) if x!=y),None)
                raise ValueError((w,h,length,len(actual),len(expected),pos))
    if subprocess.run([exe,"16","12"],input=b"x",capture_output=True).returncode != 3:
        raise ValueError("Truncated input accepted")
    print(extra[0],"Matched 27 synthetic sequences and rejected truncated input",flush=True)


def compare(exe,root):
    feed = root/"proxy"/"m480_hd.hlg_exact.mp4"
    if digest(feed) != json.loads(feed.with_suffix(".json").read_text())["digest"]:
        raise ValueError("Reference has changed")
    cmd = ["ffmpeg","-v","error","-xerror","-i",feed,"-fps_mode","passthrough",
           "-pix_fmt","yuv420p10le","-f","rawvideo","-"]
    check = hashlib.sha256()
    count = 0
    with subprocess.Popen(cmd,stdout=subprocess.PIPE) as reader, subprocess.Popen(
            [exe,"1920","1080"],stdin=reader.stdout,stdout=subprocess.PIPE) as native:
        reader.stdout.close()
        for frame in reference(decode(feed),1920,1080):
            data = native.stdout.read(len(frame))
            if data != frame:
                raise ValueError(f"Frame {count} differs")
            count += 1
            check.update(data)
            if count%50==0:
                print("Matched",count,flush=True)
        if native.stdout.read(1):
            raise ValueError("Unexpected extra bytes")
    if count!=300 or native.returncode or reader.returncode:
        raise ValueError("Incomplete output")
    result = dict(frames=count,bytes=count*1920*1080*3,sha256=check.hexdigest())
    with (root/"proxy"/"native57.json").open("x") as f:
        json.dump(result,f,indent=2)
    print(result)


def encode(exe,root,scratch,repeat=False):
    import tempfile
    from paired_proxy import prepare
    from small_transform import configure,verify_headers
    from preencode import g
    _,feed,path,cmd,_ = prepare(root,"hlg","native58")
    if repeat:
        path = path.with_name("m480_hd.hlg_serial59a.mp4")
    baseline = root/"proxy"/"m480_hd.hlg_uniform55.mp4"
    oracle = json.loads((root/"proxy"/"native57.json").read_text())
    with tempfile.TemporaryDirectory(dir=scratch) as tmp:
        raw = Path(tmp)/"filtered.yuv"
        dec = ["ffmpeg","-v","error","-xerror","-i",feed,"-fps_mode","passthrough",
               "-pix_fmt","yuv420p10le","-f","rawvideo","-"]
        with raw.open("xb") as output,subprocess.Popen(dec,stdout=subprocess.PIPE) as reader:
            subprocess.run([exe,"1920","1080"],stdin=reader.stdout,stdout=output,check=True)
        with raw.open("rb") as stream:
            if reader.returncode or hashlib.file_digest(stream,"sha256").hexdigest()!=oracle["sha256"]:
                raise ValueError("Native filter output changed")
        cmd[-1] = str(path)
        if path.exists():
            raise FileExistsError(path)
        configure(cmd,path,True,deblock=True)
        cmd[cmd.index("-crf")+1] = "2"
        cmd[cmd.index("rgb48le")] = "yuv420p10le"
        cmd[cmd.index("-i")+1] = str(raw)
        cmd[cmd.index("-vf")+1] = "setparams=range=limited:color_primaries=bt2020:color_trc=arib-std-b67:colorspace=bt2020nc"
        cmd.insert(1,"-noauto_conversion_filters")
        if repeat:
            cmd[cmd.index("-x265-params")+1] += ":frame-threads=1:wpp=0"
        subprocess.run(cmd,check=True,env=g.b0.cli_env())
        if repeat:
            baseline = path
            path = path.with_name("m480_hd.hlg_serial59c.mp4")
            cmd[-1] = str(path)
            subprocess.run(cmd,check=True,env=g.b0.cli_env())
            verify_headers(baseline,True,deblock=True)
    verify_headers(path,True,deblock=True)
    ref,actual = g.probe(baseline),g.probe(path)
    for info in (ref,actual):
        g.validate_delivery(info,"m480_hd","hlg")
    if any(ref[k]!=actual[k] for k in ("tier","level")):
        raise ValueError("Changed tier or level")
    hashes = [digest(movie) for movie in (baseline,path)]
    results = dict(decoded=hashes,matched=hashes[0]==hashes[1],
                   rates=[g.bitrate(info["packets"]) for info in (ref,actual)])
    print(results)
    with path.with_suffix(".json").open("x") as f:
        json.dump(results,f,indent=2)
    if repeat:
        from paired_proxy import finish
        from plane_rmse import run
        label = "serial59a"
        master,_,first,_,controls = prepare(root,"hlg",label)
        finish(master,first,"hlg",controls)
        run(root,"hlg",variants=[label])
    if not results["matched"] or results["rates"][0]!=results["rates"][1]:
        raise ValueError("Re-score the new stream independently")


def compare_uhd(exe,root,scratch,hlg=False):
    import tempfile
    from dither_trial import arguments,g
    from undithered import make_feed
    master = root/"m480_uhd.master.mkv"
    g.validate_native(master,"m480_uhd","master")
    meta = json.loads(Path(str(master)+".json").read_text())
    size = (3840,2160)
    n = size[0]*size[1]
    with tempfile.TemporaryDirectory(dir=scratch) as tmp:
        feed = Path(tmp)/"reference.nut"
        fmt = "hlg" if hlg else "hdr10"
        args = arguments(fmt,"fixed",feed,g.probe(master)["rate"],meta["max_cll"],meta["max_fall"])
        args[args.index("-s")+1] = "3840x2160"
        make_feed(master,feed,args,fmt,size=size)
        cmd = ["ffmpeg","-v","error","-xerror","-i",feed,"-fps_mode","passthrough",
               "-pix_fmt","yuv420p10le","-f","rawvideo","-"]
        func = partial(correct,wide=True,protect=coherent,spatial="soft" if hlg else "large",size=size)
        check = hashlib.sha256()
        count = changed = 0
        with subprocess.Popen(cmd,stdout=subprocess.PIPE) as reader, subprocess.Popen(
                [exe,"3840","2160","hlg-uhd" if hlg else "hdr10"],stdin=reader.stdout,stdout=subprocess.PIPE) as native:
            reader.stdout.close()
            frames = blend(decode(feed,n),func,n) if hlg else filtered(decode(feed,n),fmt,func)
            for frame,edits in frames:
                data = native.stdout.read(3*n)
                if data != frame.tobytes():
                    raise ValueError(f"Frame {count} differs")
                count += 1
                changed += edits
                check.update(data)
                if count%50==0:
                    print("Matched",count,flush=True)
            if native.stdout.read(1):
                raise ValueError("Unexpected extra bytes")
        saved = "hlg77/m480_uhd.w9.json" if hlg else "large60hdr10/m480_uhd.json"
        expected = json.loads((root/saved).read_text())["changed_y"]
        if count!=300 or native.returncode or reader.returncode or changed!=expected:
            raise ValueError("Incomplete or altered output")
        result = dict(frames=count,bytes=count*n*3,changed_y=changed,sha256=check.hexdigest())
        with (root/"proxy"/("native79.json" if hlg else "native70.json")).open("x") as f:
            json.dump(result,f,indent=2)
        print(result)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe",type=Path)
    parser.add_argument("root",type=Path,nargs="?")
    parser.add_argument("--encode-scratch",type=Path)
    parser.add_argument("--repeat",action="store_true")
    parser.add_argument("--pq-scratch",type=Path)
    parser.add_argument("--hlg-uhd-scratch",type=Path)
    args = parser.parse_args()
    synthetic(args.exe.resolve())
    synthetic(args.exe.resolve(),True)
    synthetic(args.exe.resolve(),True,"temporal_guard")
    synthetic(args.exe.resolve(),False,"soft")
    if args.hlg_uhd_scratch:
        compare_uhd(args.exe.resolve(),args.root.resolve(),args.hlg_uhd_scratch,True)
    elif args.pq_scratch:
        compare_uhd(args.exe.resolve(),args.root.resolve(),args.pq_scratch)
    elif args.encode_scratch:
        encode(args.exe.resolve(),args.root.resolve(),args.encode_scratch,args.repeat)
    elif args.root:
        compare(args.exe.resolve(),args.root.resolve())
