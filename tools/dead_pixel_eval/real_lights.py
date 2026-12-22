"""A1 (10 Dec 2026): the dead pixel finder on a source file itself, with no simulated sensor.

The finder reads the 12 frames the app picks, decoded as the app decodes them (8-bit as 8 bits, deeper at 16 bits).
Every spot it reports is picture content (a small light, a spark, a glint, a star) unless the source has a stuck pixel
of its own. The genuine check (registered): over EVERY frame of the shot, the spot's centre stands from its 5x5 ring
median, in its own direction, by >= 0.05 code in >= 95 % of the frames that could show it -> 'possible real fault';
otherwise 'scene'. Writes a JSON and a loupe sheet (each spot at three frames, x8, with its doubt).

usage: real_lights.py SOURCE FINDER OUTDIR [--frames-read 12]
"""
import argparse, json, os, subprocess, sys
import numpy as np, cv2

DOUBT = {0: "none", 1: "still area", 2: "group", 3: "review"}
KIND = {0: "hot", 1: "stuck", 2: "dead"}
RING = [(dy, dx) for dy in range(-2, 3) for dx in range(-2, 3) if max(abs(dy), abs(dx)) == 2]


def probe(path):
    out = subprocess.run(["ffprobe", "-v", "error", "-select_streams", "v:0", "-count_packets", "-show_entries",
                          "stream=width,height,pix_fmt,nb_read_packets", "-of", "json", path],
                         check=True, capture_output=True, text=True).stdout
    s = json.loads(out)["streams"][0]
    return int(s["width"]), int(s["height"]), s["pix_fmt"], int(s["nb_read_packets"])


def deep(pix_fmt):
    return any(t in pix_fmt for t in ("10", "12", "16", "p010"))


def picks(n, want=12):
    want = min(n, want)
    return sorted({int(round(k * (n - 1) / (want - 1))) for k in range(want)}) if want > 1 else [0]


def passthrough():
    """ffmpeg 5+ spells it -fps_mode passthrough; 4.x only knows -vsync 0 (the same)."""
    v = subprocess.run(["ffmpeg", "-hide_banner", "-h", "full"], capture_output=True, text=True).stdout
    return ["-fps_mode", "passthrough"] if "-fps_mode" in v else ["-vsync", "0"]


PASS = passthrough()


def decode(path, idx, fmt):
    sel = "+".join(f"eq(n\\,{i})" for i in idx)
    return subprocess.run(["ffmpeg", "-v", "error", "-i", path, "-vf", f"select='{sel}'"] + PASS +
                          ["-f", "rawvideo", "-pix_fmt", fmt, "-"], check=True, capture_output=True).stdout


def all_frames(path, w, h):
    p = subprocess.Popen(["ffmpeg", "-v", "error", "-i", path, "-f", "rawvideo", "-pix_fmt", "rgb48le", "-"],
                         stdout=subprocess.PIPE)
    one = w * h * 6
    while True:
        b = p.stdout.read(one)
        if len(b) < one:
            break
        yield np.frombuffer(b, np.uint16).reshape(h, w, 3)
    p.stdout.close(); p.wait()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("source"); ap.add_argument("finder"); ap.add_argument("out")
    ap.add_argument("--frames-read", type=int, default=12)
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    name = os.path.splitext(os.path.basename(a.source))[0]
    w, h, pf, n = probe(a.source)
    idx = picks(n, a.frames_read)
    fmt, bpc = ("rgb48le", 2) if deep(pf) else ("rgb24", 1)
    raw = os.path.join(a.out, f"_{name}.raw")
    with open(raw, "wb") as f:
        f.write(decode(a.source, idx, fmt))
    out = subprocess.run([a.finder, str(w), str(h), raw, str(bpc)], check=True, capture_output=True, text=True).stdout
    try:
        os.replace(raw, raw + ".old")
    except OSError:
        pass
    spots, info = [], ""
    for line in out.splitlines():
        if line.startswith("#"):
            info = line[1:].strip(); continue
        p = line.split()
        spots.append({"x": int(p[0]), "y": int(p[1]), "kind": KIND[int(p[2])], "frames": int(p[3]),
                      "rgb": [float(p[4]), float(p[5]), float(p[6])], "doubt": DOUBT[int(p[8])]})
    # genuine check over every frame
    stood = np.zeros(len(spots)); could = np.zeros(len(spots))
    sheet_frames = {0: None, n // 2: None, n - 1: None}
    crops = {k: [] for k in sheet_frames}
    for t, fr in enumerate(all_frames(a.source, w, h)):
        for i, s in enumerate(spots):
            x, y = s["x"], s["y"]
            if x < 2 or y < 2 or x >= w - 2 or y >= h - 2:
                continue
            c = int(np.argmax(s["rgb"])) if s["kind"] != "dead" else 1
            ring = np.array([fr[y + dy, x + dx, c] for dy, dx in RING], np.float32) / 65535
            med = float(np.median(ring)); v = fr[y, x, c] / 65535
            if s["kind"] == "dead":
                ok = med >= 0.05; hit = med - v >= 0.05
            else:
                ok = med <= 0.95; hit = v - med >= 0.05
            could[i] += ok; stood[i] += ok and hit
        if t in crops:
            for s in spots:
                x0, y0 = max(0, s["x"] - 7), max(0, s["y"] - 7)
                cr = (fr[y0:y0 + 15, x0:x0 + 15] >> 8).astype(np.uint8)
                cr = cv2.copyMakeBorder(cr, 0, 15 - cr.shape[0], 0, 15 - cr.shape[1], cv2.BORDER_CONSTANT)
                crops[t].append(cv2.resize(cr[..., ::-1], (120, 120), interpolation=cv2.INTER_NEAREST))
    for i, s in enumerate(spots):
        share = stood[i] / could[i] if could[i] else 0.0
        s["genuine_share"] = round(float(share), 3)
        s["frames_could"] = int(could[i])
        s["verdict"] = "possible real fault" if could[i] >= 3 and share >= 0.95 else "scene"
    res = {"source": os.path.basename(a.source), "size": [w, h], "pix_fmt": pf, "frames": n, "read": idx,
           "bits_read": 16 if bpc == 2 else 8, "finder": info, "spots": spots,
           "scene_undoubted": sum(1 for s in spots if s["verdict"] == "scene" and s["doubt"] == "none"),
           "scene_doubted": sum(1 for s in spots if s["verdict"] == "scene" and s["doubt"] != "none"),
           "possible_real": sum(1 for s in spots if s["verdict"] != "scene")}
    json.dump(res, open(os.path.join(a.out, f"real_{name}.json"), "w"), indent=1)
    if spots:
        rows = []
        for i, s in enumerate(spots[:60]):
            lab = np.zeros((120, 260, 3), np.uint8)
            col = (0, 0, 255) if (s["doubt"] == "none" and s["verdict"] == "scene") else (0, 200, 255) if s["doubt"] == "none" else (200, 200, 200)
            for j, txt in enumerate([f"{s['x']},{s['y']} {s['kind']}", f"doubt: {s['doubt']}", s["verdict"],
                                     f"stood {s['genuine_share']:.2f} of {s['frames_could']}"]):
                cv2.putText(lab, txt, (6, 24 + 26 * j), cv2.FONT_HERSHEY_SIMPLEX, 0.55, col, 1, cv2.LINE_AA)
            rows.append(np.hstack([crops[t][i] for t in sorted(crops)] + [lab]))
        cv2.imwrite(os.path.join(a.out, f"real_{name}_loupes.png"), np.vstack(rows))
    print(f"{name}: {len(spots)} spots ({info}); scene undoubted {res['scene_undoubted']}, scene doubted "
          f"{res['scene_doubted']}, possible real {res['possible_real']}", flush=True)


if __name__ == "__main__":
    main()
