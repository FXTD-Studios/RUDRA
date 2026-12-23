"""Exercise real partially tagged input on native analytic video and batch routes."""
import hashlib
import json
import os
from pathlib import Path
import subprocess
from tools.b0.run import cli_env as gate_environment, REPO

def cli_env():
    return os.environ.copy() if os.environ.get("RUDRA_NATIVE_VIDEO") else gate_environment()

CLI=Path(os.environ.get("RUDRA_NATIVE_VIDEO", REPO/"build/native_gate_b/cli/Release/rudra-native.exe")).resolve()
GRADE=REPO/"configs/b0_grade_1_5.json"
FIELDS=dict(transfer="rec709",primaries="rec709",matrix="bt709",range="limited")
TAGS=dict(transfer="color_transfer",primaries="color_primaries",matrix="color_space",range="color_range")


def invoke(args):
    return subprocess.run(list(map(str,args)),env=cli_env(),capture_output=True,text=True,timeout=90)


def fixture(root,missing):
    if missing=="range":
        src=root/"range.avi"
        invoke(["ffmpeg","-v","error","-f","lavfi","-i","testsrc2=size=128x72:rate=24",
                "-frames:v","4","-c:v","rawvideo","-pix_fmt","yuv420p",src]).check_returncode()
        probe=invoke(["ffprobe","-v","error","-show_streams","-of","json",src])
        probe.check_returncode()
        stream=json.loads(probe.stdout)["streams"][0]
        tags={k:stream.get(v) for k,v in TAGS.items()}
        if any(v not in (None,"unknown") for v in tags.values()):
            raise ValueError(tags)
        return src,tags
    src=root/(missing+".mp4")
    cmd=["ffmpeg","-v","error","-f","lavfi","-i","testsrc2=size=128x72:rate=24",
         "-frames:v","4","-c:v","libx264","-preset","ultrafast","-crf","1","-pix_fmt","yuv420p"]
    for k,flag in dict(transfer="-color_trc",primaries="-color_primaries",matrix="-colorspace",range="-color_range").items():
        if k!=missing:
            cmd.extend([flag,"tv" if k=="range" else "bt709"])
    vui=":".join(flag+"=bt709" for k,flag in dict(transfer="transfer",primaries="colorprim",matrix="colormatrix").items() if k!=missing)
    invoke([*cmd,"-x264-params",vui,src]).check_returncode()
    probe=invoke(["ffprobe","-v","error","-select_streams","v:0","-show_streams","-of","json",src])
    probe.check_returncode()
    stream=json.loads(probe.stdout)["streams"][0]
    tags={k:stream.get(v) for k,v in TAGS.items()}
    if {k for k,v in tags.items() if v in (None,"unknown")}!={missing}:
        raise ValueError((missing,tags))
    return src,tags


def export(root,stem,route,src,dst,grade,opts):
    q=None
    if route=="video":
        cmd=[CLI,"video","-",src,"--output",dst]
        for k,v in opts.items():
            cmd.extend(["--"+k.replace("_","-"),v])
    else:
        q=root/(stem+".queue.json")
        q.write_text(json.dumps(dict(version=1,defaults=dict(checkpoint=str(grade)),
            jobs=[dict(input=str(src),output=str(dst),options=opts)])))
        cmd=[CLI,"batch","run",q]
    proc=invoke(cmd)
    return proc,q


def pixels(dst):
    raw=subprocess.check_output(["ffmpeg","-v","error","-i",str(dst),"-pix_fmt","rgb48le","-f","rawvideo","-"],env=cli_env(),timeout=60)
    if len(raw)!=128*72*4*6:
        raise ValueError("Decoded length")
    return hashlib.sha256(raw).hexdigest()


def run(root):
    root.mkdir()
    results=[]
    grade=root/"explicit.json"
    grade.write_text(json.dumps(dict(json.loads(GRADE.read_bytes()),lossy_source=True)))
    for missing in ("transfer","primaries","matrix","range"):
        src,tags=fixture(root,missing)
        for route in ("video","batch"):
            for supplied in (False,True):
                stem=route+"_"+missing+"_"+str(int(supplied))
                dst=root/(stem+".mkv")
                report=Path(str(dst)+".json")
                opts=dict(grade=str(grade),format="ffv1rgb16",audio="none",dynamic_metadata="off")
                if missing=="range":
                    opts.update({"input_"+k:v for k,v in FIELDS.items() if k!="range"})
                if supplied:
                    opts["input_"+missing]=FIELDS[missing]
                proc,q=export(root,stem,route,src,dst,grade,opts)
                meta=json.loads(report.read_bytes()) if report.is_file() else {}
                contract=meta.get("input_contract")
                if supplied:
                    ok=proc.returncode==0 and dst.is_file() and contract==FIELDS and meta.get("timing",{}).get("frames")==4 and len(meta.get("frames",[]))==4 and meta["qc"]["passed"]
                else:
                    diagnostic=proc.stderr+proc.stdout
                    if route=="batch":
                        diagnostic+="".join(p.read_text() for p in root.glob(stem+"*.json") if p!=q)
                    ok=proc.returncode!=0 and not dst.exists() and not report.exists() and "input-"+missing in diagnostic
                row=dict(route=route,missing=missing,supplied=supplied,tags=tags,exit=proc.returncode,
                         contract=contract,passed=ok)
                results.append(row)
                print(stem,proc.returncode,ok,proc.stderr[-200:] if not ok else "",flush=True)
        hashes=[]
        for route in ("video","batch"):
            dst=root/(route+"_"+missing+"_1.mkv")
            hashes.append(pixels(dst))
        if hashes[0]!=hashes[1]:
            raise ValueError("Queue and direct output disagree")
        for row in results[-4:]:
            if row["supplied"]:
                row["pixel_sha256"]=hashes[0]
    return dict(cli=hashlib.sha256(CLI.read_bytes()).hexdigest(),checks=results)


if __name__=="__main__":
    import sys
    result=run(Path(sys.argv[1]).resolve())
    with Path(sys.argv[2]).open("x") as out:
        json.dump(result,out,indent=2)
    raise SystemExit(0 if all(x["passed"] for x in result["checks"]) else 1)

