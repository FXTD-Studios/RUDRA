"""Try candidate graphs on clips; print metric deltas against the uncleaned input."""
import json, os, subprocess, sys, time
sys.path.insert(0, os.path.dirname(__file__))
from metrics import compare
from clean import run

def graph(body, out="yuv420p10le"):
    return f"[0:v]format=yuv420p16le,{body},format={out}[out]" if body else f"[0:v]format={out}[out]"

def evaluate(clip, enc, name, body, cache="results.json"):
    res = json.load(open(cache)) if os.path.exists(cache) else {}
    key = f"{clip}|{enc}|{name}"
    if key in res: return res[key]
    inp = f"clips/{clip}_{enc}.mp4"; ref = f"clips/{clip}_ref.mkv"
    out = f"out/{clip}_{enc}.{name}.mkv"
    if name == "input": out = inp; secs = 0
    else:
        secs = run(inp, out, body if body.startswith("[0:v]") else graph(body))
    m = compare(ref, out); m["seconds"] = secs
    res = json.load(open(cache)) if os.path.exists(cache) else {}
    res[key] = m; json.dump(res, open(cache, "w"), indent=0)
    if name != "input": os.remove(out)
    return m

def show(clip, enc, name, m, base):
    d = lambda k: m[k] - base[k]
    print(f"{clip:5s} {enc:10s} {name:28s} psnr0 {d('psnr0'):+.2f} psnr3 {d('psnr3'):+.2f} ssim {d('ssim'):+.4f} "
          f"chroma {d('psnr_c'):+.2f} ring {d('ring'):+.2f} flat {d('flat'):+.2f} flick {d('flicker'):+.2f} "
          f"detail {m['detail']:.2f}({base['detail']:.2f}) {m['seconds']:.0f}s", flush=True)

if __name__ == "__main__":
    cands = json.load(open(sys.argv[1]))
    clips = sys.argv[2].split(","); encs = sys.argv[3].split(",")
    for clip in clips:
        for enc in encs:
            base = evaluate(clip, enc, "input", "")
            for name, body in cands.items():
                m = evaluate(clip, enc, name, body)
                show(clip, enc, name, m, base)
