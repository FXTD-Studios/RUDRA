"""Step 24 real-glass set: pick the frames to matte and write the previews the matte page shows.

Reads the PRIVATE map configs/local/glass_shots_1_5.json (label -> source file; git-ignored) and writes, per label,
under <root>/<label>/:
    shot.json            label, kind, category, bit depth, size, fps, the chosen frame indices, source hash
    preview/fNNNNNN.jpg  an 8-bit display copy of each chosen frame (PQ shots tone-mapped for display only)
    mattes/              filled in later by the matte page (tools/reflection_matte_server.py)

Nothing written here holds a source file name: public files and the frozen set use the labels only.
Frames are spread evenly over the shot, skipping the first and last 5 %. Scoring reads the SOURCE frames by index;
the previews are only for drawing.

    python tools/reflection_matte_prep.py                       # every label, skips labels already prepared
    python tools/reflection_matte_prep.py --labels g14 g15 --force
    python tools/reflection_matte_prep.py --freeze               # once every frame has its matte: write the frozen set
    python tools/reflection_matte_prep.py --path-map "D:\\v03\\watch=/mnt/watch" --root /mnt/g/...   (another OS)
"""
from __future__ import annotations

import argparse
import hashlib
import json
import subprocess
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
MAP = REPO / "configs" / "local" / "glass_shots_1_5.json"
PREVIEW_MAX_W = 2048


def probe(ff: str, src: Path) -> dict:
    fp = str(Path(ff).with_name(Path(ff).name.replace("ffmpeg", "ffprobe"))) if "ffmpeg" in Path(ff).name else "ffprobe"
    r = subprocess.run([fp, "-v", "error", "-select_streams", "v:0", "-count_packets", "-show_entries",
                        "stream=width,height,r_frame_rate,nb_read_packets,pix_fmt,color_transfer",
                        "-of", "json", str(src)], capture_output=True, text=True, check=True)
    s = json.loads(r.stdout)["streams"][0]
    num, den = s["r_frame_rate"].split("/")
    return {"w": int(s["width"]), "h": int(s["height"]), "fps": round(int(num) / int(den), 3),
            "frames": int(s["nb_read_packets"]), "pix_fmt": s.get("pix_fmt", ""),
            "pq": s.get("color_transfer") == "smpte2084"}


def pick(n_frames: int, k: int) -> list[int]:
    if n_frames <= k:
        return list(range(n_frames))
    a, b = int(n_frames * 0.05), max(int(n_frames * 0.95) - 1, int(n_frames * 0.05))
    return sorted({round(a + (b - a) * i / (k - 1)) for i in range(k)})


def file_hash(p: Path, limit: int = 64 << 20) -> str:
    h = hashlib.sha256()
    with p.open("rb") as f:
        h.update(f.read(limit))
    h.update(str(p.stat().st_size).encode())
    return h.hexdigest()[:16]


def passthrough(ff: str) -> list[str]:
    """ffmpeg 5.1+ spells it -fps_mode passthrough; 4.x only knows -vsync 0 (the same), which 9 no longer takes."""
    v = subprocess.run([ff, "-hide_banner", "-h", "full"], capture_output=True, text=True).stdout
    return ["-fps_mode", "passthrough"] if "-fps_mode" in v else ["-vsync", "0"]


def extract(ff: str, src: Path, idx: list[int], out: Path, pq: bool, w: int) -> None:
    out.mkdir(parents=True, exist_ok=True)
    sel = "+".join(f"eq(n\\,{i})" for i in idx)
    scale = f"scale={min(w, PREVIEW_MAX_W)}:-2:flags=bicubic"
    if pq:   # display only: PQ / P3 -> SDR BT.709, Hable
        tone = ("zscale=tin=smpte2084:min=bt2020nc:pin=smpte432:rin=full:t=linear:npl=203,format=gbrpf32le,"
                "zscale=p=bt709,tonemap=hable:desat=0,zscale=t=bt709:m=bt709:r=tv,format=yuv420p,")
    else:
        tone = ""
    tmp = out / "_n%04d.jpg"
    subprocess.run([ff, "-v", "error", "-y", "-i", str(src), "-vf", f"select='{sel}',{tone}{scale}",
                    *passthrough(ff), "-q:v", "2", str(tmp)], check=True)
    made = sorted(out.glob("_n*.jpg"))
    if len(made) != len(idx):
        raise SystemExit(f"{out}: expected {len(idx)} frames, got {len(made)}")
    for p, i in zip(made, idx):
        p.replace(out / f"f{i:06d}.jpg")


def freeze(root: Path, labels: list[str]) -> int:
    """Freeze the set before its first score: labels, frames, source hashes and matte hashes. No file names."""
    out = REPO / "configs" / "compare_set_reflection_1_5.json"
    if out.exists():
        raise SystemExit(f"{out} exists: the set is frozen. A new set needs a new name and registration.")
    shots, missing = [], []
    for label in labels:
        s = json.loads((root / label / "shot.json").read_text(encoding="utf-8"))
        mattes = {}
        for i in s["frames"]:
            j, png = root / label / "mattes" / f"f{i:06d}.json", root / label / "mattes" / f"f{i:06d}.png"
            if s["kind"] == "negative":
                continue
            if not (j.exists() and png.exists()):
                missing.append(f"{label}:{i}")
                continue
            d = json.loads(j.read_text(encoding="utf-8"))
            mattes[str(i)] = {"empty": d.get("empty", False), "sha256": hashlib.sha256(png.read_bytes()).hexdigest()[:16]}
        shots.append({k: s[k] for k in ("label", "kind", "category", "bits", "w", "h", "fps", "n_frames", "pq",
                                          "frames", "source_hash")} | ({"mattes": mattes} if mattes else {}))
    if missing:
        print(f"{len(missing)} frames still need a matte (or 'No reflection here'): {' '.join(missing[:40])}")
        return 1
    doc = {"_note": "Step 24 real-glass scoring set, frozen before the first score. Labels only; the label -> source "
                    "map is private (configs/local). Scoring reads the source frames by index and the hand mattes "
                    "under the set root. Never tuned on.",
           "set_root_env": "RUDRA_REFLECTION_REAL_ROOT", "frozen": __import__("datetime").date.today().isoformat(),
           "glass_shots": sum(x["kind"] == "glass" for x in shots),
           "negative_shots": sum(x["kind"] == "negative" for x in shots), "shots": shots}
    out.write_text(json.dumps(doc, indent=1), encoding="utf-8")
    print(f"frozen: {out} ({doc['glass_shots']} glass, {doc['negative_shots']} negatives)")
    return 0


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--labels", nargs="*")
    ap.add_argument("--force", action="store_true")
    ap.add_argument("--root", help="output root (default: the map's root)")
    ap.add_argument("--path-map", action="append", default=[], help="OLD=NEW prefix swap for source paths")
    ap.add_argument("--ffmpeg", default="ffmpeg")
    ap.add_argument("--freeze", action="store_true", help="write configs/compare_set_reflection_1_5.json (labels only)")
    a = ap.parse_args(argv)
    m = json.loads(MAP.read_text(encoding="utf-8"))
    root = Path(a.root or m["root"])
    if a.freeze:
        return freeze(root, sorted(m["shots"]))
    k = int(m.get("frames_per_shot", 8))
    for label, s in m["shots"].items():
        if a.labels and label not in a.labels:
            continue
        d = root / label
        if (d / "shot.json").exists() and not a.force:
            print(f"{label}: prepared, skipped")
            continue
        src = s["file"]
        for pm in a.path_map:
            old, new = pm.split("=", 1)
            if src.startswith(old):
                src = new + src[len(old):].replace("\\", "/")
        src = Path(src)
        p = probe(a.ffmpeg, src)
        idx = pick(p["frames"], k)
        extract(a.ffmpeg, src, idx, d / "preview", p["pq"], p["w"])
        (d / "mattes").mkdir(exist_ok=True)
        info = {"label": label, "kind": s["kind"], "category": s["category"], "bits": s["bits"],
                "w": p["w"], "h": p["h"], "fps": p["fps"], "n_frames": p["frames"], "pq": p["pq"],
                "frames": idx, "source_hash": file_hash(src),
                "preview_w": min(p["w"], PREVIEW_MAX_W)}
        (d / "shot.json").write_text(json.dumps(info, indent=1), encoding="utf-8")
        print(f"{label}: {s['kind']:8s} {s['category']:12s} {p['w']}x{p['h']} {p['frames']} frames -> {idx}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
