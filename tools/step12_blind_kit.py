#!/usr/bin/env python3
"""1.5 Step 12: the blind viewing kit (configs/experiments/step12_blind_viewing_1_5.json, clips in
configs/step12_blind_viewing_clips.json). Everything the session needs except the people, the room and the display.

    python tools/step12_blind_kit.py check  --candidates <candidates.csv>       # part B: the rule, in the order added, until 12
    python tools/step12_blind_kit.py fill                                       # part A hashes (v02/04 too), part C from its rule
    python tools/step12_blind_kit.py trials --renders <folder> --out <kit>      # side-by-side HDR10 trial files + catch trials
    python tools/step12_blind_kit.py freeze --out <kit>                         # hash every trial file: no render redone after this
    python tools/step12_blind_kit.py sheets --out <kit> --viewers 20            # each viewer's order, the operator's sheet, the sealed key
    python tools/step12_blind_kit.py score  --out <kit> --answers <answers.csv> # the gate on part B; parts A and C reported
    python tools/step12_blind_kit.py display-check --out <kit>                  # the display's check file (PQ steps, 10 % window)

On the MacBook Pro (amendment_2026_12_10_mac_display): copy the whole kit folder to the Mac, set Displays > Preset to
"HDR Video (P3-ST 2084)", and run `zsh sheets/mac/viewer_NN_play.zsh` in Terminal. Each trial opens in QuickTime Player
full screen and looping; when the viewer has answered, the operator presses Cmd+W and the next trial opens.

candidates.csv: file,licence,scene   (scene: day_exterior | interior_night | other), one row per candidate, in the order
Ahmed adds them. The RUDRA renders (from the app, Auto, Display peak 1,000 nits, HDR10) are <renders>/<clip id>.mp4 (or
.mov); for part C (stills) <renders>/<asset_id>.mp4 / .mov / .png / .tif holding the PQ picture.

Conditions on the screen (registered): RUDRA's HDR10 as rendered; the SDR original decoded with BT.1886 (gamma 2.4) and
placed with SDR white at 203 nits (BT.2408), BT.709 primaries inside BT.2020, in the same PQ container; part C also the
colorist's HDR grade. Trials are one side-by-side HDR10 file each (3840 x 1080; each half 1920 x 1080), left and right
from the seed. Every pair exists both ways round; each viewer sees each pair twice, once each way.
"""
from __future__ import annotations

import argparse
import csv
import functools
import hashlib
import json
import os
import random
import subprocess
import sys
import time
from collections import defaultdict
from pathlib import Path

import numpy as np

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO / "tools"))
EXP = REPO / "configs" / "experiments" / "step12_blind_viewing_1_5.json"
CLIPS = Path(os.environ.get("RUDRA_BLIND_CLIPS") or REPO / "configs" / "step12_blind_viewing_clips.json")   # tests point it elsewhere
SEED = 20261204
HALF_W, H = 1920, 1080
WINDOW = 96            # 4 s at 24 fps
STILL_FRAMES = 144     # 6 s at 24 fps
SDR_WHITE = 203.0
M709_2020 = np.array([[0.6274, 0.3293, 0.0433], [0.0691, 0.9195, 0.0114], [0.0164, 0.0880, 0.8956]])
X265_HDR10 = ("hdr10=1:colorprim=bt2020:transfer=smpte2084:colormatrix=bt2020nc:range=limited:"
              "master-display=G(8500,39850)B(6550,2300)R(35400,14600)WP(15635,16450)L(10000000,1):max-cll=1000,400:log-level=error")


# ================================================================================================ helpers
def sha256(p: str | Path) -> str:
    h = hashlib.sha256()
    with open(p, "rb") as f:
        for b in iter(lambda: f.read(1 << 20), b""):
            h.update(b)
    return h.hexdigest()


def probe(p: str | Path) -> dict:
    r = subprocess.run(["ffprobe", "-v", "error", "-select_streams", "v:0", "-count_packets", "-show_entries",
                        "stream=codec_name,width,height,pix_fmt,r_frame_rate,nb_read_packets,color_transfer,color_primaries",
                        "-of", "json", str(p)], capture_output=True, text=True, check=True)
    s = json.loads(r.stdout)["streams"][0]
    num, den = (s.get("r_frame_rate") or "24/1").split("/")
    s["fps"] = float(num) / max(float(den), 1.0)
    s["frames"] = int(s.get("nb_read_packets") or 0)
    s["bits"] = 16 if any(t in s.get("pix_fmt", "") for t in ("10", "12", "16", "p010")) else 8
    return s


def window_of(frames: int) -> tuple[int, int]:
    """The registered cut rule: the 96-frame window at the middle; 96 or fewer: the whole shot."""
    if frames <= WINDOW:
        return 0, max(frames - 1, 0)
    s = (frames - WINDOW) // 2
    return s, s + WINDOW - 1


def pq_encode(nits: np.ndarray) -> np.ndarray:
    m1, m2, c1, c2, c3 = 2610 / 16384, 2523 / 32, 3424 / 4096, 2413 / 128, 2392 / 128
    y = np.clip(nits / 10000.0, 0.0, 1.0) ** m1
    return ((c1 + c2 * y) / (1.0 + c3 * y)) ** m2


def pq_decode(e: np.ndarray) -> np.ndarray:
    m1, m2, c1, c2, c3 = 2610 / 16384, 2523 / 32, 3424 / 4096, 2413 / 128, 2392 / 128
    p = np.clip(e, 0.0, 1.0) ** (1 / m2)
    return 10000.0 * (np.maximum(p - c1, 0.0) / (c2 - c3 * p)) ** (1 / m1)


def sdr_to_pq(rgb01: np.ndarray) -> np.ndarray:
    """The registered SDR condition: BT.1886 (gamma 2.4, black 0), white at 203 nits, BT.709 inside BT.2020, PQ."""
    return pq_encode((np.clip(rgb01, 0, 1) ** 2.4 * SDR_WHITE) @ M709_2020.T)


@functools.lru_cache(maxsize=1)
def passthrough() -> tuple[str, str]:
    """ffmpeg 5.1+ spells it -fps_mode passthrough; 4.x only knows -vsync 0 (the same), which 9 no longer takes."""
    v = subprocess.run(["ffmpeg", "-hide_banner", "-h", "full"], capture_output=True, text=True).stdout
    return ("-fps_mode", "passthrough") if "-fps_mode" in v else ("-vsync", "0")


class Reader:
    """Frames of a movie (or a still, repeated) as float RGB 0..1, fitted into HALF_W x H (letterboxed, black bars).
    pq=True: the source is HDR10 (BT.2020 non-constant luminance): the RGB stays PQ-coded."""

    def __init__(self, path: str | Path, start: int, count: int, pq: bool):
        self.count = count
        s = probe(path)
        w, h = int(s["width"]), int(s["height"])
        k = min(HALF_W / w, H / h)
        self.sw, self.sh = max(2, int(round(w * k)) // 2 * 2), max(2, int(round(h * k)) // 2 * 2)
        mat = "bt2020nc" if pq else "bt709"
        vf = (f"select='between(n\\,{start}\\,{start + count - 1})',setpts=N/24/TB," if s["frames"] > 1 else "") + \
             f"scale={self.sw}:{self.sh}:flags=lanczos:in_color_matrix={mat},format=rgb48le"
        args = ["ffmpeg", "-v", "error", "-i", str(path), "-vf", vf, *passthrough(), "-f", "rawvideo", "-pix_fmt", "rgb48le", "-"]
        self.p = subprocess.Popen(args, stdout=subprocess.PIPE)
        self.still = s["frames"] <= 1
        self.last = None
        self.n = 0

    def __iter__(self):
        size = self.sw * self.sh * 6
        while self.n < self.count:
            if self.still and self.last is not None:
                yield self.last
                self.n += 1
                continue
            b = self.p.stdout.read(size)
            if len(b) < size:
                if self.last is None:
                    raise RuntimeError("no frames decoded")
                yield self.last         # a source shorter than the window: hold its last frame
                self.n += 1
                continue
            f = np.frombuffer(b, "<u2").reshape(self.sh, self.sw, 3).astype(np.float64) / 65535.0
            canvas = np.zeros((H, HALF_W, 3))
            y0, x0 = (H - self.sh) // 2, (HALF_W - self.sw) // 2
            canvas[y0:y0 + self.sh, x0:x0 + self.sw] = f
            self.last = canvas
            self.n += 1
            yield canvas
        self.p.kill()


def encode_pairs(out: Path, left, right, frames: int) -> None:
    """Two streams of PQ-coded RGB (0..1) side by side into one HDR10 HEVC (BT.2020 PQ, 4:2:0 10-bit)."""
    enc = subprocess.Popen(["ffmpeg", "-v", "error", "-y", "-f", "rawvideo", "-pix_fmt", "rgb48le", "-s", f"{2 * HALF_W}x{H}",
                            "-r", "24", "-i", "-", "-vf", "scale=out_color_matrix=bt2020nc:out_range=tv,format=yuv420p10le",
                            "-c:v", "libx265", "-preset", os.environ.get("RUDRA_BLIND_PRESET", "slow"), "-crf", "8", "-x265-params", X265_HDR10,
                            "-color_primaries", "bt2020", "-color_trc", "smpte2084", "-colorspace", "bt2020nc",
                            "-tag:v", "hvc1", str(out)], stdin=subprocess.PIPE)
    n = 0
    for a, b in zip(left, right):
        row = np.concatenate([a, b], axis=1)
        enc.stdin.write(np.clip(np.rint(row * 65535.0), 0, 65535).astype("<u2").tobytes())
        n += 1
        if n >= frames:
            break
    enc.stdin.close()
    if enc.wait() != 0:
        raise RuntimeError(f"encoding {out} failed")


def as_pq(stream):
    for f in stream:
        yield sdr_to_pq(f)


def dimmed(stream, factor=0.7):
    for f in stream:
        yield pq_encode(pq_decode(f) * factor)


def load_clips() -> dict:
    return json.loads(CLIPS.read_text(encoding="utf-8"))


def save_clips(d: dict) -> None:
    CLIPS.write_text(json.dumps(d, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")


def code250_share(path: str | Path, frame: int) -> float:
    """The share of pixels at luma code 250 or more on one frame, codes as the app reads them (8-bit units)."""
    s = probe(path)
    pf = "rgb24" if s["bits"] == 8 else "rgb48le"
    r = subprocess.run(["ffmpeg", "-v", "error", "-i", str(path), "-vf", f"select='eq(n\\,{frame})'", *passthrough(),
                        "-frames:v", "1", "-f", "rawvideo", "-pix_fmt", pf, "-"], capture_output=True, check=True).stdout
    w, h = int(s["width"]), int(s["height"])
    a = np.frombuffer(r, np.uint8 if s["bits"] == 8 else "<u2")[: w * h * 3].reshape(h, w, 3).astype(np.float64)
    if s["bits"] != 8:
        a = a * 255.0 / 65535.0
    y = a @ np.array([0.2126, 0.7152, 0.0722])
    return float((y >= 249.5).mean())


# ================================================================================================ commands
def cmd_check(a):
    """Part B: each candidate against the registered rule, in the order added, until 12; refusals and reasons kept."""
    d = load_clips()
    pb = d["part_B_fresh_shots"]
    if pb.get("frozen"):
        sys.exit("part B is frozen (renders exist): it cannot change now")
    known = {c.get("sha256") for c in d["part_A_check_shots"]["clips"]}
    taken, refused = list(pb.get("clips") or []), list(pb.get("refused") or [])
    seen = {c["sha256"] for c in taken} | {r.get("sha256") for r in refused}
    rows = list(csv.DictReader(open(a.candidates, encoding="utf-8-sig")))
    for row in rows:
        if len(taken) >= 12:
            break
        f = row["file"].strip()
        why = []
        try:
            s = probe(f)
            digest = sha256(f)
        except Exception as e:   # noqa: BLE001
            refused.append({"file": f, "why": f"unreadable: {e}"})
            continue
        if digest in seen:
            continue
        w, h, fps, n = int(s["width"]), int(s["height"]), s["fps"], s["frames"]
        if w < 1920 or h < 1080:
            why.append(f"{w}x{h}: under 1920x1080")
        if n / max(fps, 1e-6) < 4.0:
            why.append(f"{n / max(fps, 1e-6):.1f} s: under 4 s")
        if s.get("color_transfer") in ("smpte2084", "arib-std-b67") or s.get("color_primaries") == "bt2020":
            why.append("an HDR or BT.2020 source, not SDR Rec.709")
        if digest in known:
            why.append("a check shot (part A)")
        if not row.get("licence", "").strip():
            why.append("no licence recorded")
        st, en = window_of(n)
        share = code250_share(f, (st + en) // 2) if not why else 0.0
        if not why and share < 0.005:
            why.append(f"{share * 100:.2f} % of pixels at code 250 or more: under 0.5 %")
        entry = {"id": f"B{len(taken) + 1:02d}", "file": f, "sha256": digest, "licence": row.get("licence", "").strip(),
                 "scene": row.get("scene", "other").strip(), "format": f"{s['codec_name']} {w}x{h} {s['bits'] if s['bits'] == 8 else '10+'}-bit, "
                 f"{fps:g} fps, {n} frames", "window": [st, en], "code250_share": round(share, 4)}
        if why:
            refused.append({"file": f, "sha256": digest, "why": "; ".join(why)})
        else:
            taken.append(entry)
        seen.add(digest)
    pb["clips"], pb["refused"] = taken, refused
    day = sum(c["scene"] == "day_exterior" for c in taken)
    night = sum(c["scene"] == "interior_night" for c in taken)
    pb["mix"] = {"day_exterior": day, "interior_night": night, "rule_met": len(taken) == 12 and day >= 4 and night >= 4}
    save_clips(d)
    print(f"part B: {len(taken)} of 12 taken ({day} day exteriors, {night} interiors / night), {len(refused)} refused")
    for r in refused[-10:]:
        print("  refused:", r["file"], "-", r["why"])
    if len(taken) == 12 and not pb["mix"]["rule_met"]:
        print("  12 taken but the mix rule (4 + 4) is not met: add day exteriors or interiors / night and run check again"
              " (the 12 taken stay; the rule reads the order added)")
    return 0


def cmd_fill(a):
    """Part A's hashes and windows (v02/04 included) and part C's frames from its rule."""
    d = load_clips()
    for c in d["part_A_check_shots"]["clips"]:
        if not os.path.isfile(c["file"]):
            print("missing:", c["file"])
            continue
        s = probe(c["file"])
        digest = sha256(c["file"])
        if c.get("sha256", "").startswith("filled"):
            c["sha256"] = digest
        elif c.get("sha256") != digest:
            sys.exit(f"{c['id']}: the file is not the registered one (sha256 differs)")
        if not isinstance(c.get("window"), list):
            c["window"] = list(window_of(s["frames"]))
        if str(c.get("format", "")).startswith("filled"):
            c["format"] = f"{s['codec_name']} {s['width']}x{s['height']}, {s['fps']:g} fps, {s['frames']} frames"
    pc = d["part_C_meridian_stills"]
    if not isinstance(pc.get("clips"), list):
        import cv2
        items = [i for i in json.loads((REPO / "configs" / "compare_set_step10.json").read_text(encoding="utf-8"))["items"]
                 if i["kind"] == "meridian"]
        scored = []
        for it in items:
            im = cv2.imread(it["sdr_path"], cv2.IMREAD_UNCHANGED)
            if im is None:
                continue
            a8 = im.astype(np.float64) * (255.0 / 65535.0 if im.dtype == np.uint16 else 1.0)
            y = a8[..., ::-1] @ np.array([0.2126, 0.7152, 0.0722])
            scored.append(((y >= 249.5).mean(), it))
        scored.sort(key=lambda t: -t[0])
        chosen, shots = [], set()
        for share, it in scored:
            if it["shot"] in shots:
                continue
            chosen.append({"id": "C_" + it["asset_id"], "asset_id": it["asset_id"], "shot": it["shot"], "sdr_path": it["sdr_path"],
                           "hdr_path": it["hdr_path"], "sdr_sha256": it["sdr_sha256"], "code250_share": round(float(share), 4)})
            shots.add(it["shot"])
            if len(chosen) == 8:
                break
        pc["clips"] = chosen
    save_clips(d)
    print("filled: part A", len(d["part_A_check_shots"]["clips"]), "clips; part C", len(pc["clips"]), "frames")
    return 0


def render_of(renders: Path, key: str) -> Path:
    for ext in (".mp4", ".mov", ".mkv", ".png", ".tif", ".tiff"):
        p = renders / (key + ext)
        if p.is_file():
            return p
    raise FileNotFoundError(f"no RUDRA render for {key} in {renders}")


def grade_frames(it: dict):
    """Part C's anchor: the colorist's HDR grade (the corpus's HDR frame) as PQ, fitted like the others."""
    import step16_source_curve as sd
    import cv2
    got = sd.read_frame(it["sdr_path"], it["hdr_path"], "2020", HALF_W)
    if got is None:
        raise RuntimeError("cannot read " + it["hdr_path"])
    nits = got[1]
    h, w = nits.shape[:2]
    k = min(HALF_W / w, H / h)
    sw, sh = int(round(w * k)), int(round(h * k))
    pic = pq_encode(cv2.resize(nits.astype(np.float32), (sw, sh), interpolation=cv2.INTER_AREA).astype(np.float64))
    canvas = np.zeros((H, HALF_W, 3))
    canvas[(H - sh) // 2:(H - sh) // 2 + sh, (HALF_W - sw) // 2:(HALF_W - sw) // 2 + sw] = pic
    for _ in range(STILL_FRAMES):
        yield canvas


def cmd_trials(a):
    d = load_clips()
    out = Path(a.out)
    (out / "trials").mkdir(parents=True, exist_ok=True)
    man_p = out / "manifest.json"
    man = json.loads(man_p.read_text(encoding="utf-8")) if man_p.exists() else {"trials": {}}
    if man.get("frozen"):
        sys.exit("the kit is frozen: no trial file is made again after the renders are hashed")
    renders = Path(a.renders)
    rng = random.Random(SEED)
    jobs = []
    for part, block in (("A", d["part_A_check_shots"]["clips"]), ("B", d["part_B_fresh_shots"]["clips"])):
        for c in block:
            jobs.append((part, c, [("rudra", "sdr")]))
    for c in d["part_C_meridian_stills"].get("clips") or []:
        jobs.append(("C", c, [("rudra", "sdr"), ("rudra", "grade"), ("grade", "sdr")]))
    for part, c, pairs in jobs:
        key = c.get("asset_id") or c["id"]
        r = render_of(renders, key)
        if part == "C":
            src, st, count = c["sdr_path"], 0, STILL_FRAMES
        else:
            src, (st, en) = c["file"], c["window"]
            count = en - st + 1
            if probe(r)["frames"] not in (probe(src)["frames"], count):
                sys.exit(f"{key}: the render's frame count is neither the shot's nor the window's")
        rst = st if part != "C" and probe(r)["frames"] == probe(src)["frames"] else 0
        streams = {
            "rudra": lambda: Reader(r, rst, count, pq=True),
            "sdr": lambda: as_pq(Reader(src, st, count, pq=False)),
            "grade": lambda: grade_frames(c),
        }
        for x, y in pairs:
            for left, right in ((x, y), (y, x)):
                name = f"{part}_{c['id']}_{left}-{right}.mp4"
                path = out / "trials" / name
                if not path.exists():
                    encode_pairs(path, streams[left](), streams[right](), count)
                man["trials"][name] = {"part": part, "clip": c["id"], "left": left, "right": right, "pair": f"{x}|{y}"}
                print("  ", name, flush=True)
    # catch trials (one shot from part A, the seed's pick): SDR against itself, RUDRA against itself 30 % darker on one side
    c = rng.choice(d["part_A_check_shots"]["clips"])
    st, en = c["window"]
    count = en - st + 1
    r = render_of(renders, c["id"])
    rst = st if probe(r)["frames"] == probe(c["file"])["frames"] else 0
    for name, left, right, info in (
            ("CATCH_sdr-sdr.mp4", lambda: as_pq(Reader(c["file"], st, count, False)), lambda: as_pq(Reader(c["file"], st, count, False)),
             {"expected": "none"}),
            ("CATCH_bright-dim.mp4", lambda: Reader(r, rst, count, True), lambda: dimmed(Reader(r, rst, count, True)),
             {"expected": "left"}),
            ("CATCH_dim-bright.mp4", lambda: dimmed(Reader(r, rst, count, True)), lambda: Reader(r, rst, count, True),
             {"expected": "right"})):
        path = out / "trials" / name
        if not path.exists():
            encode_pairs(path, left(), right(), count)
        man["trials"][name] = {"part": "catch", "clip": c["id"], **info}
        print("  ", name, flush=True)
    man_p.write_text(json.dumps(man, indent=1), encoding="utf-8")
    print(f"{len(man['trials'])} trial files in {out / 'trials'}")
    return 0


def cmd_freeze(a):
    out = Path(a.out)
    man = json.loads((out / "manifest.json").read_text(encoding="utf-8"))
    if man.get("frozen"):
        print("already frozen", man["frozen"])
        return 0
    for name, t in man["trials"].items():
        t["sha256"] = sha256(out / "trials" / name)
    man["frozen"] = time.strftime("%Y-%m-%d %H:%M")
    man["build"] = a.build
    (out / "manifest.json").write_text(json.dumps(man, indent=1), encoding="utf-8")
    d = load_clips()
    d["part_B_fresh_shots"]["frozen"] = man["frozen"]
    save_clips(d)
    print("frozen:", man["frozen"], f"({len(man['trials'])} files hashed)")
    return 0


def order_for(viewer: int, man: dict) -> list[str]:
    """Every pair twice (once each way round), shuffled from seed + viewer, no clip twice in a row; the two catch
    trials (SDR-SDR, and one of the bright/dim pair) placed in the second and last thirds."""
    rng = random.Random(SEED + viewer)
    names = [n for n, t in man["trials"].items() if t["part"] != "catch"]
    for _ in range(2000):
        rng.shuffle(names)
        if all(man["trials"][names[i]]["clip"] != man["trials"][names[i + 1]]["clip"] for i in range(len(names) - 1)):
            break
    seq = list(names)
    catch = ["CATCH_sdr-sdr.mp4", rng.choice(["CATCH_bright-dim.mp4", "CATCH_dim-bright.mp4"])]
    n = len(seq)
    seq.insert(rng.randrange(n // 3, 2 * n // 3 + 1), catch[0])
    seq.insert(rng.randrange(2 * n // 3, n + 1), catch[1])
    return seq


def cmd_sheets(a):
    out = Path(a.out)
    man = json.loads((out / "manifest.json").read_text(encoding="utf-8"))
    if not man.get("frozen"):
        sys.exit("freeze first: the trial files are hashed before any viewer")
    (out / "sheets").mkdir(exist_ok=True)
    key = {}
    for v in range(1, a.viewers + 1):
        seq = order_for(v, man)
        key[v] = seq
        with open(out / "sheets" / f"viewer_{v:02d}_playlist.m3u", "w", encoding="utf-8") as f:
            for name in seq:
                f.write(f"../trials/{name}\n")
        with open(out / "sheets" / f"viewer_{v:02d}_answers.csv", "w", newline="", encoding="utf-8") as f:
            w = csv.writer(f)
            w.writerow(["viewer", "group", "trial", "q1_rather_watch(left/right/none)", "q2_wrong(none/left/right/both)", "q2_words"])
            for i in range(1, len(seq) + 1):
                w.writerow([v, "", i, "", "", ""])
    # the sealed key: which file each viewer's trial was (the operator opens it only after the session)
    (out / "sheets" / "SEALED_key.json").write_text(json.dumps(key, indent=0), encoding="utf-8")
    write_mac_scripts(out, key)   # the MacBook Pro's player (amendment_2026_12_10_mac_display)
    print(f"{a.viewers} viewers: playlists and answer sheets in {out / 'sheets'}; each sees {len(key[1])} trials. "
          "Keep SEALED_key.json closed until every session is done.")
    return 0


def boot(cells: dict, draws: int = 20000, seed: int = SEED) -> tuple[float, float, float]:
    """cells: (viewer, clip) -> list of per-trial values. The mean, and its 95 % interval resampling viewers and clips
    together (both with replacement)."""
    viewers = sorted({v for v, _ in cells})
    clips = sorted({c for _, c in cells})
    s = np.zeros((len(viewers), len(clips)))
    n = np.zeros_like(s)
    vi, ci = {v: i for i, v in enumerate(viewers)}, {c: i for i, c in enumerate(clips)}
    for (v, c), vals in cells.items():
        s[vi[v], ci[c]] += sum(vals)
        n[vi[v], ci[c]] += len(vals)
    mean = float(s.sum() / n.sum())
    rng = np.random.default_rng(seed)
    out = np.empty(draws)
    for k in range(draws):
        rv = np.bincount(rng.integers(0, len(viewers), len(viewers)), minlength=len(viewers))
        rc = np.bincount(rng.integers(0, len(clips), len(clips)), minlength=len(clips))
        wgt = np.outer(rv, rc)
        out[k] = (s * wgt).sum() / max((n * wgt).sum(), 1e-12)
    return mean, float(np.percentile(out, 2.5)), float(np.percentile(out, 97.5))


def cmd_score(a):
    out = Path(a.out)
    man = json.loads((out / "manifest.json").read_text(encoding="utf-8"))
    key = {int(k): v for k, v in json.loads((out / "sheets" / "SEALED_key.json").read_text(encoding="utf-8")).items()}
    rows = []
    for p in ([Path(a.answers)] if Path(a.answers).is_file() else sorted(Path(a.answers).glob("viewer_*_answers.csv"))):
        rows += list(csv.DictReader(open(p, encoding="utf-8-sig")))
    norm = lambda s: (s or "").strip().lower()
    by_viewer = defaultdict(list)
    for r in rows:
        v = int(r["viewer"])
        i = int(r["trial"]) - 1
        name = key[v][i]
        by_viewer[v].append((name, man["trials"][name], norm(r[list(r)[3]]), norm(r[list(r)[4]]), r.get("group", "")))
    excluded = []
    for v, trials in by_viewer.items():
        fails = 0
        for name, t, q1, q2, _ in trials:
            if t["part"] == "catch" and q1 != t["expected"]:
                fails += 1
        if fails >= 2:
            excluded.append(v)
    pref = defaultdict(lambda: defaultdict(list))      # part -> (viewer, clip) -> values
    art = defaultdict(lambda: defaultdict(list))       # part -> (viewer, clip) -> rudra_wrong - sdr_wrong
    groups = defaultdict(list)
    for v, trials in by_viewer.items():
        if v in excluded:
            continue
        for name, t, q1, q2, g in trials:
            if t["part"] == "catch" or t.get("pair") != "rudra|sdr":
                continue
            side = "left" if t["left"] == "rudra" else "right"
            val = 0.5 if q1 in ("none", "no preference", "") else (1.0 if q1 == side else 0.0)
            pref[t["part"]][(v, t["clip"])].append(val)
            groups[(t["part"], g or "unknown")].append(val)
            rw = q2 in ("both", side)
            sw = q2 in ("both", "right" if side == "left" else "left")
            art[t["part"]][(v, t["clip"])].append(float(rw) - float(sw))
    res = {"excluded_viewers": excluded, "viewers": len(by_viewer) - len(excluded)}
    for part in sorted(pref):
        res[part] = {"preference": boot(pref[part]), "artefact_rudra_minus_sdr": boot(art[part])}
    gate = None
    if "B" in res:
        p, ad = res["B"]["preference"], res["B"]["artefact_rudra_minus_sdr"]
        gate = bool(p[0] > 0.5 and p[1] > 0.5 and ad[0] <= 0.10 and ad[2] < 0.15)
    res["gate_part_B"] = gate
    res["by_group"] = {f"{k[0]}|{k[1]}": float(np.mean(v)) for k, v in groups.items()}
    (out / "result.json").write_text(json.dumps(res, indent=1), encoding="utf-8")
    f3 = lambda t: f"{t[0]:.3f} [{t[1]:.3f}, {t[2]:.3f}]"
    L = ["# Step 12 blind viewing: result", "", f"Viewers scored: {res['viewers']} (excluded by the catch trials: {excluded or 'none'}).", "",
         "| part | RUDRA preferred (0.5 = no preference) | artefacts, RUDRA minus SDR |", "|---|---|---|"]
    for part in sorted(pref):
        L.append(f"| {part} | {f3(res[part]['preference'])} | {f3(res[part]['artefact_rudra_minus_sdr'])} |")
    L += ["", "Gate (part B, fresh shots): preference above 0.5 with the interval's lower end above 0.5, and artefacts no more than "
          "the SDR's + 0.10 with the upper end below 0.15.", "",
          f"**Gate: {'passes' if gate else 'does not pass' if gate is not None else 'not scored (no part B answers)'}.**"]
    (out / "result.md").write_text("\n".join(L) + "\n", encoding="utf-8")
    print("\n".join(L))
    return 0


# ================================================================================================ the display
CHECK_STEPS = (0.1, 0.5, 1, 2, 5, 10, 20, 50, 100, 203, 500, 1000)   # nits, left half, left to right


def check_frames():
    """The display check (amendment_2026_12_10_mac_display): the left and right halves, PQ-coded RGB 0..1.
    Left: 12 bars on black at CHECK_STEPS nits; every bar must be told from its neighbours (no crushed blacks, no
    clipping below 1,000 nits). Right: a 16:9 window covering 10 % of the whole 3840 x 1080 frame at 1,000 nits, with a
    203-nit patch (SDR white) below it, for a probe or the eye."""
    left = np.zeros((H, HALF_W, 3))
    bw = HALF_W // len(CHECK_STEPS)
    for i, nits in enumerate(CHECK_STEPS):
        left[H // 4: 3 * H // 4, i * bw + 8: (i + 1) * bw - 8, :] = pq_encode(np.array(float(nits)))
    right = np.zeros((H, HALF_W, 3))
    area = 0.10 * (2 * HALF_W) * H
    win_h = int(round((area * 9 / 16) ** 0.5))
    win_w = int(round(area / win_h))
    y0, x0 = (H - win_h) // 2 - 60, (HALF_W - win_w) // 2
    right[y0: y0 + win_h, x0: x0 + win_w, :] = pq_encode(np.array(1000.0))
    right[y0 + win_h + 30: y0 + win_h + 110, HALF_W // 2 - 80: HALF_W // 2 + 80, :] = pq_encode(np.array(SDR_WHITE))
    return left, right


def cmd_display_check(a):
    out = Path(a.out)
    out.mkdir(parents=True, exist_ok=True)
    left, right = check_frames()
    n = 240   # 10 s at 24 fps
    dst = out / "display_check.mp4"
    encode_pairs(dst, (left for _ in range(n)), (right for _ in range(n)), n)
    (out / "display_check.txt").write_text(
        "display_check.mp4, 10 s, played like a trial (full screen; on the Mac, the HDR Video (P3-ST 2084) preset).\n"
        "Left half, bars left to right (nits): " + ", ".join(f"{n:g}" for n in CHECK_STEPS) + ".\n"
        "  Pass by eye: each bar differs from the one beside it; the first bars (0.1, 0.5, 1) are not black; 500 and 1000 differ.\n"
        "Right half: a window covering 10 % of the frame at 1,000 nits; below it a 203-nit patch (SDR white).\n"
        "  With a probe: the window reads 950 to 1,050 nits and the patch 193 to 213; keep the readings with the results.\n",
        encoding="utf-8")
    print(f"{dst} and display_check.txt written")
    return 0


MAC_PLAY = """on run argv
    set p to POSIX file (item 1 of argv)
    tell application "QuickTime Player"
        activate
        close every document saving no
        set d to open p
        set looping of d to true
        present d
        play d
    end tell
end run
"""


def write_mac_scripts(out: Path, key: dict) -> None:
    """sheets/mac/viewer_NN_play.zsh: the viewer's trials in order, each in QuickTime Player full screen and looping;
    Cmd+W after the answers opens the next one."""
    mac = out / "sheets" / "mac"
    mac.mkdir(parents=True, exist_ok=True)
    (mac / "play_trial.applescript").write_text(MAC_PLAY, encoding="utf-8", newline="\n")
    for v, seq in key.items():
        lines = ["#!/bin/zsh",
                 f"# viewer {v:02d}: {len(seq)} trials in this viewer's order (step12_blind_kit.py sheets).",
                 "# Displays > Preset: HDR Video (P3-ST 2084). Cmd+W in QuickTime after the answers opens the next trial; Ctrl+C stops.",
                 'here="${0:A:h}"; trials="$here/../../trials"',
                 "i=0"]
        lines.append("for f in " + " ".join(f'"{n}"' for n in seq) + "; do")
        lines += ['  i=$((i+1)); echo "trial $i of ' + str(len(seq)) + '"',
                  '  osascript "$here/play_trial.applescript" "$trials/$f" || exit 1',
                  "  sleep 1",
                  "  while [[ $(osascript -e 'tell application \"QuickTime Player\" to count documents') -gt 0 ]]; do sleep 0.3; done",
                  "done",
                  'echo "viewer done"']
        (mac / f"viewer_{v:02d}_play.zsh").write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    c = sub.add_parser("check"); c.add_argument("--candidates", required=True)
    sub.add_parser("fill")
    t = sub.add_parser("trials"); t.add_argument("--renders", required=True); t.add_argument("--out", required=True)
    f = sub.add_parser("freeze"); f.add_argument("--out", required=True); f.add_argument("--build", default="")
    s = sub.add_parser("sheets"); s.add_argument("--out", required=True); s.add_argument("--viewers", type=int, default=20)
    r = sub.add_parser("score"); r.add_argument("--out", required=True); r.add_argument("--answers", required=True)
    d = sub.add_parser("display-check"); d.add_argument("--out", required=True)
    a = ap.parse_args(argv)
    return {"check": cmd_check, "fill": cmd_fill, "trials": cmd_trials, "freeze": cmd_freeze, "sheets": cmd_sheets,
            "score": cmd_score, "display-check": cmd_display_check}[a.cmd](a)


if __name__ == "__main__":
    raise SystemExit(main())
