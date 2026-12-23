"""The lifted shadows' block grid (the app's shadow_block_grid) of input, current clean, motion clean, motion + shadow
clean at the Auto level and one level down, with PSNR at +3 stops; for the choice of what follows the motion clean."""
import json, os, subprocess, sys
import numpy as np
sys.path.insert(0, '.')
from clean import measure, clean_graph, run, shadow_block_grid
from metrics import compare
W, H = 1920, 1080
def grids(path):
    raw = subprocess.run(["ffmpeg", "-v", "error", "-i", path, "-vf", "select='not(mod(n\\,8))'", "-fps_mode", "passthrough",
                          "-f", "rawvideo", "-pix_fmt", "gray", "-"], capture_output=True, check=True).stdout
    a = np.frombuffer(raw, np.uint8).reshape(-1, H, W)
    return float(np.mean([shadow_block_grid(f) for f in a]))
out = {}
for spec in sys.argv[1:]:
    clip, enc = spec.split(":")
    inp, ref = f"clips/{clip}_{enc}.mp4", f"clips/{clip}_ref.mkv"
    m = measure(inp); lvl = m["level"]
    mc = f"out/{clip}_{enc}.sc_mc.mkv"
    subprocess.run(["./run_mctf.sh", inp, mc], check=True)
    rows = {"input": inp, "master": ref}
    cur = f"out/{clip}_{enc}.sc_cur.mkv"; run(inp, cur, clean_graph(m["qp"], lvl, "420", "yuv420p10le")); rows["current"] = cur
    rows["motion"] = mc
    for name, l in (("motion+shadow", lvl), ("motion+shadow-1", max(0, lvl - 1))):
        o = f"out/{clip}_{enc}.sc_{name}.mkv"; run(mc, o, clean_graph(m["qp"], l, "420", "yuv420p10le")); rows[name] = o
    res = {}
    for name, p in rows.items():
        g = grids(p)
        c = compare(ref, p) if name != "master" else {"psnr0": 99, "psnr3": 99}
        res[name] = {"shadow_grid": round(g, 3), "psnr0": round(c["psnr0"], 3), "psnr3": round(c["psnr3"], 3)}
        print(clip, enc, f"level {lvl}", f"{name:16s}", res[name], flush=True)
    out[spec] = res
    for p in rows.values():
        if p.startswith("out/"): os.remove(p)
json.dump(out, open("shadow_check.json", "w"), indent=1)
