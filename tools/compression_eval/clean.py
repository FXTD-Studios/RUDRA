"""Run a compression clean on a clip the way RUDRA's app does (clean_compression.cpp), or a candidate graph.

usage: clean.py IN OUT --mode current|<candidate> [--param k=v ...]
'current' reproduces MainWindow::clean_compression: 5 probe frames, spp qp by block grid (target 1.10), the shadow
clean level by choose_shadow_clean (bits per pixel, codec, shadow grid), clean_graph, FFV1 10-bit.
"""
import argparse, json, os, subprocess, sys, time
import numpy as np

QPS = [0, 2, 4, 6, 8]


def probe(path):
    out = subprocess.run(["ffprobe", "-v", "error", "-select_streams", "v:0", "-count_frames", "-show_entries",
                          "stream=codec_name,width,height,pix_fmt,nb_read_frames,r_frame_rate", "-of", "json", path],
                         capture_output=True, text=True, check=True).stdout
    s = json.loads(out)["streams"][0]
    num, den = map(int, s["r_frame_rate"].split("/"))
    return s["codec_name"], int(s["width"]), int(s["height"]), s["pix_fmt"], int(s["nb_read_frames"]), num / den


def clean_filter(qp):
    return f"spp=quality=3:qp={qp}" if qp > 0 else ""


def block_grid(y):
    y = y.astype(np.int32)
    dh = np.abs(np.diff(y, axis=1)); dv = np.abs(np.diff(y, axis=0))
    e = dh[:, 7::8].sum() + dv[7::8, :].sum(); ne = dh[:, 7::8].size + dv[7::8, :].size
    o = dh.sum() + dv.sum() - e; no = dh.size + dv.size - ne
    return (e / ne) / max(o / no, 1e-9) if no and ne else 1.0


def shadow_block_grid(y):
    n = np.clip((np.arange(256) - 16.0) / 219.0, 0, 1)
    lifted = np.minimum(1.0, n ** 2.4 * 8.0) ** (1 / 2.4)
    shadow = (n < 0.25) & (n > 0.01)
    L = lifted[y]; S = shadow[y]
    on = off = 0.0; non = noff = 0
    mh = S[:, :-1] & S[:, 1:]; dh = np.abs(L[:, 1:] - L[:, :-1])
    edge_h = np.zeros_like(mh); edge_h[:, 7::8] = True
    on += dh[mh & edge_h].sum(); non += (mh & edge_h).sum(); off += dh[mh & ~edge_h].sum(); noff += (mh & ~edge_h).sum()
    mv = S[:-1, :] & S[1:, :]; dv = np.abs(L[1:, :] - L[:-1, :])
    edge_v = np.zeros_like(mv); edge_v[7::8, :] = True
    on += dv[mv & edge_v].sum(); non += (mv & edge_v).sum(); off += dv[mv & ~edge_v].sum(); noff += (mv & ~edge_v).sum()
    if non < 200 or noff < 1000:
        return 1.0
    inside = max(off / noff, 0.1 / 255.0)
    return min(10.0, (on / non) / inside)


def choose_shadow_clean(codec, bpp, bits, whole, shadow):
    c = codec.lower()
    mezz = any(k in c for k in ("prores", "dnxh")) or c in ("ffv1", "png", "rawvideo", "cfhd", "v210", "qtrle", "utvideo", "huffyuv")
    level = 0
    if not mezz and bpp > 0:
        modern = any(k in c for k in ("hevc", "h265", "av1", "vp9"))
        eff = bpp * (1.5 if modern else 1.0) * (1.25 if bits >= 10 else 1.0)
        level = 0 if eff >= 0.20 else 1 if eff >= 0.06 else 2 if eff >= 0.011 else 3
    if shadow >= 1.15: level = min(3, level + 1)
    elif level == 0 and shadow >= 1.08: level = 1
    return level


def measure(path):
    codec, w, h, pix, nfr, fps = probe(path)
    sums = np.zeros(len(QPS)); ssum = 0.0; m = 0
    for k in range(5):
        seek = (nfr * (0.1 + 0.2 * k)) / fps
        g = f"[0:v]split={len(QPS)}" + "".join(f"[s{i}]" for i in range(len(QPS)))
        for i, q in enumerate(QPS):
            g += f";[s{i}]{clean_filter(q) or 'null'}[c{i}]"
        g += ";" + "".join(f"[c{i}]" for i in range(len(QPS))) + f"vstack=inputs={len(QPS)},format=gray"
        raw = subprocess.run(["ffmpeg", "-v", "error", "-nostdin", "-ss", f"{seek:.3f}", "-i", path, "-frames:v", "1",
                              "-filter_complex", g, "-f", "rawvideo", "-pix_fmt", "gray", "-"], capture_output=True).stdout
        if len(raw) < w * h * len(QPS):
            continue
        a = np.frombuffer(raw, np.uint8).reshape(len(QPS), h, w)
        sums += [block_grid(a[i]) for i in range(len(QPS))]
        ssum += shadow_block_grid(a[0]); m += 1
    mean = sums / max(m, 1)
    qp = next((q for q, g in zip(QPS, mean) if g <= 1.10), QPS[-1])
    bpp = os.path.getsize(path) * 8 / (w * h * nfr)
    bits = 16 if "16" in pix else 12 if "12" in pix else 10 if "10" in pix else 8
    level = choose_shadow_clean(codec, bpp, bits, mean[0], ssum / max(m, 1))
    return {"codec": codec, "pix": pix, "w": w, "h": h, "frames": nfr, "bpp": bpp, "bits": bits, "grid": list(mean),
            "qp": qp, "shadow_grid": ssum / max(m, 1), "level": level}


def chroma_of(pix):
    p = pix.lower()
    if "444" in p or p.startswith(("gbr", "rgb", "bgr")): return "444"
    if "422" in p: return "422"
    return "420"


SHADOW = [None,
          (4, 0.015, 1.0, 0.10, 0.30, None, 0),
          (6, 0.020, 1.5, 0.15, 0.40, "atadenoise=0a=0.006:0b=0.012:1a=0.006:1b=0.012:2a=0.006:2b=0.012:s=5", 4),
          (8, 0.030, 2.5, 0.20, 0.50, "atadenoise=0a=0.008:0b=0.016:1a=0.008:1b=0.016:2a=0.008:2b=0.016:s=7", 4)]


def clean_graph(qp, level, chroma, out_format):
    """clean_compression.cpp clean_graph, 1:1."""
    work = f"yuv{chroma}p16le"
    spp = clean_filter(qp)
    if level == 0:
        return f"[0:v]{spp + ',' if spp else ''}format={out_format}[out]"
    ss, sr, thr, a, b, ata, sqp = SHADOW[level]
    n = "((val/65535*255-16)/219)"
    t = f"clip(({b}-{n})/({b}-{a}),0,1)"
    weight = f"{t}*{t}*(3-2*{t})*65535"
    pre = spp + "," if spp else ""
    shadow = ""
    if sqp > qp: shadow += clean_filter(sqp) + f",format={work},"
    if ata: shadow += ata + ","
    cs = "scale=iw/2:ih/2" if chroma == "420" else "scale=iw/2:ih" if chroma == "422" else "null"
    return (f"[0:v]{pre}format={work},split=3[o][p][m];"
            f"[p]{shadow}split=2[p1][p2];[p1]bilateral=sigmaS={ss}:sigmaR={sr}:planes=7[sm];"
            f"[sm][p2]limitdiff=threshold={thr / 255.0:.6f}:elasticity=2:planes=7[pp];"
            f"[m]extractplanes=y,lut=c0='{weight}',gblur=sigma=4,split=3[my][mu0][mv0];"
            f"[mu0]{cs}[mu];[mv0]{cs}[mv];[my][mu][mv]mergeplanes=0x001020:{work}[mask];"
            f"[o][pp][mask]maskedmerge,format={out_format}[out]")


def run(inp, out, graph):
    t0 = time.time()
    subprocess.run(["ffmpeg", "-v", "error", "-nostdin", "-y", "-i", inp, "-filter_complex", graph, "-map", "[out]",
                    "-c:v", "ffv1", "-level", "3", "-slices", "16", out], check=True)
    return time.time() - t0


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("inp"); ap.add_argument("out"); ap.add_argument("--mode", default="current")
    ap.add_argument("--graph", help="a candidate graph ([0:v] in, [out] out)")
    a = ap.parse_args()
    if a.mode == "current":
        m = measure(a.inp)
        g = clean_graph(m["qp"], m["level"], chroma_of(m["pix"]), f"yuv{chroma_of(m['pix'])}p10le")
    else:
        m = {}
        g = a.graph
    secs = run(a.inp, a.out, g)
    print(json.dumps({"measure": m, "seconds": round(secs, 2)}))
