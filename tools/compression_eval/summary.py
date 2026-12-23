import json, sys
r = json.load(open("results.json"))
names = sys.argv[1].split(",") if len(sys.argv) > 1 else ["current", "mctf"]
rows = {}
for k, v in r.items():
    clip, enc, name = k.split("|")
    rows.setdefault((clip, enc), {})[name] = v
print(f"{'clip':6s} {'enc':11s} " + " ".join(f"{n:>30s}" for n in names))
tot = {n: [] for n in names}
for (clip, enc), d in sorted(rows.items()):
    if "input" not in d: continue
    b = d["input"]; cells = []
    for n in names:
        if n not in d: cells.append(f"{'-':>30s}"); continue
        m = d[n]; tot[n].append((m["psnr0"] - b["psnr0"], m["psnr3"] - b["psnr3"], m["ssim"] - b["ssim"], m["psnr_c"] - b["psnr_c"], m["flicker"] - b["flicker"], m["ring"] - b["ring"]))
        cells.append(f"{m['psnr0']-b['psnr0']:+.2f}/{m['psnr3']-b['psnr3']:+.2f}/{m['psnr_c']-b['psnr_c']:+.2f}/{m['flicker']-b['flicker']:+.2f}".rjust(30))
    print(f"{clip:6s} {enc:11s} " + " ".join(cells))
for n in names:
    if tot[n]:
        import statistics as st
        cols = list(zip(*tot[n]))
        print(n, "mean d psnr0 %+.3f psnr3 %+.3f ssim %+.4f chroma %+.3f flicker %+.3f ring %+.3f  (n=%d, psnr0 better on %d)" % (*[st.mean(c) for c in cols], len(tot[n]), sum(1 for t in tot[n] if t[0] > 0)))
