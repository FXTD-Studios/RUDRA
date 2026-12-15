import json, os, subprocess, sys, time
sys.path.insert(0, '.')
from metrics import compare
from clean import measure, clean_graph, chroma_of, run
CACHE = "results.json"
def load(): return json.load(open(CACHE)) if os.path.exists(CACHE) else {}
def save(key, m):
    r = load(); r[key] = m; json.dump(r, open(CACHE, "w"), indent=0)
def mctf(inp, out, args):
    t0 = time.time(); subprocess.run(["./run_mctf.sh", inp, out] + args, check=True); return time.time() - t0
def ev(clip, enc, name):
    key = f"{clip}|{enc}|{name}"
    if key in load(): return
    inp = f"clips/{clip}_{enc}.mp4"; ref = f"clips/{clip}_ref.mkv"; out = f"out/{clip}_{enc}.{name}.mkv"
    secs = 0; info = {}
    if name == "input": out = inp
    elif name == "current":
        info = measure(inp); g = clean_graph(info["qp"], info["level"], "420", "yuv420p10le"); secs = run(inp, out, g)
    elif name.startswith("mctf"):
        args = {"mctf": [], "mctf_s2": ["2", "2", "1.5"], "mctf_s4": ["2", "4", "2.5"], "mctf_r1": ["1"], "mctf_r3": ["3"]}[name.split("+")[0]]
        tmp = out if "+" not in name else out + ".tmp.mkv"
        secs = mctf(inp, tmp, args)
        if "+shadow" in name:
            info = measure(inp)
            g = clean_graph(0, info["level"], "420", "yuv420p10le")
            secs += run(tmp, out, g); os.remove(tmp)
    m = compare(ref, out); m["seconds"] = secs; m["info"] = {k: info[k] for k in ("qp", "level", "bpp")} if info else {}
    save(key, m)
    if name != "input": os.remove(out)
    print(key, {k: round(v, 3) for k, v in m.items() if isinstance(v, float)}, flush=True)
if __name__ == "__main__":
    clips = sys.argv[1].split(","); encs = sys.argv[2].split(","); names = sys.argv[3].split(",")
    for c in clips:
        for e in encs:
            for n in names: ev(c, e, n)
