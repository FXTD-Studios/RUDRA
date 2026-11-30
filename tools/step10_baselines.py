#!/usr/bin/env python3
"""1.5 Step 10 baselines, measured before any training (configs/experiments/step10_time_aware_residual_1_5.json).

On the frozen frames (configs/compare_set_step10.json: Meridian test, moves test), each method's HDR against the
truth, scored as Step 9 scored the shoulder (tools/step9_baselines.py): luminance PU21-PSNR at -3 and +3 EV after one
exposure fitted on the mid-tones (codes 40-110), plus ColorVideoVDP on the RGB picture when pycvvdp is installed.
Methods:

  analytic_shoulder  the 1.5 default: BT.1886 times 2^(2 t^3) above code 165, per channel (core/source_curve.cpp)
  analytic_bt1886    plain BT.1886 (for reference)
  learned_aces2      today's learned ACES 2.0 route, rendered by rudra-native on the PC (--learned <EXR folder>)
  step10             a trained Step 10 model (--checkpoint runs/<run>/best.pt): the gate's candidate; a moves frame is
                     rebuilt from its clip's frames around it, a Meridian frame (sampled every 30th) from itself repeated

    python tools/step10_baselines.py inputs --out bench/step10/input709          # the SDR frames, for rudra-native
    python tools/step10_baselines.py score [--learned bench/step10/learned] [--cvvdp] [--budget 160]
    python tools/step10_baselines.py report --write-registration

score is resumable (a cache per frame); re-run until it says "all frames scored". HDR truth and FXTD/Netflix
luminance in BT.2020, the moves in BT.709 primaries, as in Step 9.
"""
from __future__ import annotations

import argparse
import json
import sys
import time
from collections import defaultdict
from pathlib import Path

import cv2
import numpy as np

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO))
sys.path.insert(0, str(REPO / "tools"))   # not "from tools import": another package may be called tools
import step9_baselines as b9  # noqa: E402

SET = REPO / "configs" / "compare_set_step10.json"
EXP = REPO / "configs" / "experiments" / "step10_time_aware_residual_1_5.json"
CACHE = REPO / "reports" / "step10_baselines_cache.jsonl"
WIDTH = 960                      # ColorVideoVDP needs a real picture, not Step 9's 480-wide thumbnails
M709_2020 = np.array([[0.6274, 0.3293, 0.0433], [0.0691, 0.9195, 0.0114], [0.0164, 0.0880, 0.8956]], np.float32)
AP1_2020 = np.array([[1.0258, -0.0200, -0.0058], [-0.0022, 1.0046, -0.0024], [-0.0050, -0.0253, 1.0303]], np.float32)


def items():
    return json.loads(SET.read_text(encoding="utf-8"))["items"]


def root_of(it) -> Path:
    return Path(b9.remap(it["hdr_path"], MAPS)).parent.parent


def read(it):
    sdr = cv2.imread(b9.remap(it["sdr_path"], MAPS), cv2.IMREAD_COLOR)
    hdr = cv2.imread(b9.remap(it["hdr_path"], MAPS), cv2.IMREAD_UNCHANGED)
    if sdr is None or hdr is None:
        return None
    h, w = sdr.shape[:2]
    size = (WIDTH, max(1, round(h * WIDTH / w)))
    codes = cv2.resize(sdr[..., ::-1].astype(np.float32) / 255.0, size, interpolation=cv2.INTER_AREA)
    lin = b9.decode_hdr_u16(hdr[..., ::-1], b9.storage_for(root_of(it))).astype(np.float32)
    lin = cv2.resize(lin, size, interpolation=cv2.INTER_AREA)
    if it["kind"] != "meridian":          # the moves' HDR is BT.709 primaries; Meridian's is BT.2020
        lin = lin @ M709_2020.T
    return codes, np.maximum(lin, 0.0) * 203.0


def analytic(codes: np.ndarray, shoulder: bool) -> np.ndarray:
    disp = np.power(codes, 2.4)
    if shoulder:
        t = np.clip((codes - 165.0 / 255.0) / (1.0 - 165.0 / 255.0), 0.0, 1.0)
        disp = disp * np.exp2(2.0 * t ** 3)
    return (disp @ M709_2020.T) * 203.0


def file_id(it) -> str:
    """The frame's file name stem: the moves' asset_id is their whole SDR path (G:\\...\\moves\\sdr\\tif_...), which as a
    file name under bench/ pointed back at the corpus itself (1 Dec 2026: their inputs were never written)."""
    return Path(str(it["asset_id"]).replace("\\", "/")).name


def learned(it, folder: Path, size) -> np.ndarray | None:
    hits = sorted(p for p in folder.rglob("*.exr") if p.stem.startswith(file_id(it)))
    if not hits:
        return None
    from rudra.delivery.exr import read_exr
    rgb = np.asarray(read_exr(hits[0])[0], np.float32)[..., :3]
    rgb = cv2.resize(rgb, size, interpolation=cv2.INTER_AREA)
    return np.maximum(rgb @ AP1_2020.T, 0.0) * 203.0       # ACEScg scene-linear, white 1.0 -> nits


def fit(pred_y, true_y, codes_max):
    mid = (codes_max >= b9.MID[0] / 255.0) & (codes_max <= b9.MID[1] / 255.0) & (pred_y > 0) & (true_y > 0)
    if mid.sum() < 50:
        return None
    return float(2 ** (np.median(np.log2(true_y[mid])) - np.median(np.log2(pred_y[mid]))))


_MODEL = {}
_CLIPS = {}


def step10_pred(it, codes, args) -> np.ndarray | None:
    """The candidate's HDR for this frozen frame (BT.2020 nits), from its window of frames."""
    import torch
    from training.step10_common import window_of
    from training.step10_model import Step10Net
    if "net" not in _MODEL:
        ck = torch.load(args.checkpoint, map_location=args.device, weights_only=True)
        net = Step10Net(width=ck["config"]["width"]).to(args.device).eval()
        net.load_state_dict(ck["model"])
        _MODEL["net"] = net
    size = (codes.shape[1], codes.shape[0])
    frames = [codes]
    if it["kind"] == "moves":
        if not _CLIPS:
            root = Path(b9.remap(json.loads(SET.read_text(encoding="utf-8"))["inputs"]["moves_video_manifest"], MAPS))
            for line in root.read_text(encoding="utf-8").splitlines():
                if line.strip():
                    c = json.loads(line)
                    _CLIPS[c["clip_id"]] = c["sdr_frames"]
        clip = _CLIPS[it["shot"]]
        frames = []
        for p in window_of(clip, int(it["frame"])):
            im = cv2.imread(b9.remap(p, MAPS), cv2.IMREAD_COLOR)
            frames.append(cv2.resize(im[..., ::-1].astype(np.float32) / 255.0, size, interpolation=cv2.INTER_AREA))
    else:
        frames = window_of(frames, 0)
    x = torch.from_numpy(np.stack(frames)).permute(0, 3, 1, 2)[None].to(args.device)
    h, w = x.shape[-2:]
    ph, pw = (-h) % 8, (-w) % 8                                   # the U-Net halves three times
    x = torch.nn.functional.pad(x.flatten(0, 1), (0, pw, 0, ph), mode="replicate").unflatten(0, (1, len(frames)))
    with torch.no_grad():
        hdr = _MODEL["net"].hdr(x)[0, :, :h, :w].permute(1, 2, 0).float().cpu().numpy()
    return hdr


def score_one(it, args, jod):
    r = read(it)
    if r is None:
        return {"asset_id": it["asset_id"], "error": "unreadable"}
    codes, true = r
    W = b9.W2020
    ty = true @ W
    m = codes.max(-1)
    out = {"asset_id": it["asset_id"], "kind": it["kind"], "shot": it["shot"], "methods": {}}
    preds = {"analytic_shoulder": analytic(codes, True), "analytic_bt1886": analytic(codes, False)}
    if args.learned:
        lp = learned(it, Path(args.learned), (codes.shape[1], codes.shape[0]))
        if lp is not None:
            preds["learned_aces2"] = lp
        else:   # recorded, so a resumed run does not ask for it again (and the report says it is missing)
            out["methods"]["learned_aces2"] = {"skipped": "no learned render for this frame"}
    if args.checkpoint:
        preds["step10"] = step10_pred(it, codes, args)
    for name, p in preds.items():
        k = fit(p @ W, ty, m)
        if k is None:
            out["methods"][name] = {"skipped": "too few mid-tone pixels"}
            continue
        p = p * k
        res = b9.score(p @ W, ty, m)
        if jod is not None:
            res["cvvdp"] = jod(p, true)
        out["methods"][name] = res
    return out


def cmd_inputs(args):
    out = Path(args.out)
    out.mkdir(parents=True, exist_ok=True)
    n = 0
    for it in items():
        src = Path(b9.remap(it["sdr_path"], MAPS))
        dst = out / f"{file_id(it)}.png"
        if not dst.exists():
            dst.write_bytes(src.read_bytes())   # the SDR as the corpus stores it: 8-bit BT.709 display codes
        n += 1
    print(f"{n} SDR frames in {out} (the learned route reads them with --source-display bt1886)")
    return 0


def cmd_score(args):
    jod = None
    if args.cvvdp:
        from rudra.delivery.bench import _cvvdp_fn
        jod = _cvvdp_fn()
        if jod is None:
            sys.exit("--cvvdp: pycvvdp (ColorVideoVDP) is not available here")
    done = {}
    if CACHE.is_file():
        for line in CACHE.read_text(encoding="utf-8").splitlines():
            if line.strip():
                e = json.loads(line)
                done[e["asset_id"]] = e
    rendered = {p.stem for p in Path(args.learned).rglob("*.exr")} if args.learned else set()

    def wants_learned(it) -> bool:   # not scored yet, or skipped earlier and rendered since
        m = done[it["asset_id"]].get("methods", {}).get("learned_aces2")
        return m is None or ("skipped" in m and any(r.startswith(file_id(it)) for r in rendered))

    want = [it for it in items() if it["asset_id"] not in done or
            (args.learned and wants_learned(it)) or
            (args.checkpoint and "step10" not in done[it["asset_id"]].get("methods", {})) or
            (args.cvvdp and not all("cvvdp" in v for v in done[it["asset_id"]].get("methods", {}).values() if "skipped" not in v))]
    t0, n = time.monotonic(), 0
    CACHE.parent.mkdir(parents=True, exist_ok=True)
    with CACHE.open("a", encoding="utf-8") as f:
        for it in want:
            if args.budget and time.monotonic() - t0 > args.budget:
                break
            f.write(json.dumps(score_one(it, args, jod)) + "\n")
            f.flush()
            n += 1
    left = len(want) - n
    print(f"scored {n}; " + ("all frames scored" if left == 0 else f"{left} left: run again"))
    return 0


def summarise():
    last = {}
    for line in CACHE.read_text(encoding="utf-8").splitlines():
        if line.strip():
            e = json.loads(line)
            last[e["asset_id"]] = e
    table = defaultdict(lambda: defaultdict(list))
    for e in last.values():
        for name, res in e.get("methods", {}).items():
            for k, v in res.items():
                if isinstance(v, (int, float)) and v == v:
                    table[(e["kind"], name)][k].append(float(v))
    return {f"{kind}/{name}": {k: {"mean": round(float(np.mean(v)), 3), "n": len(v)} for k, v in d.items()}
            for (kind, name), d in sorted(table.items())}, len(last)


def cmd_report(args):
    s, n = summarise()
    L = ["# Step 10 baselines (1.5), measured before training", "",
         f"Frozen frames scored: {n} of {len(items())} (configs/compare_set_step10.json).", "",
         "| set / method | PU21 -3 EV (dB) | PU21 +3 EV (dB) | CVVDP (JOD) | error above code 140 (stops) | frames |",
         "|---|---|---|---|---|---|"]
    for key, d in s.items():
        g = lambda k: f"{d[k]['mean']:.2f}" if k in d else "—"
        L.append(f"| {key} | {g('pu_-3ev')} | {g('pu_+3ev')} | {g('cvvdp')} | {g('stops_above_140')} | "
                 f"{d.get('pu_-3ev', {}).get('n', 0)} |")
    rep = REPO / "reports" / f"{args.name}.md"
    rep.write_text("\n".join(L) + "\n", encoding="utf-8")
    (REPO / "reports" / f"{args.name}.json").write_text(json.dumps(s, indent=1), encoding="utf-8")
    print("\n".join(L))
    if args.write_registration and args.name != "step10_baselines_1_5":
        sys.exit("--write-registration is for the baselines run only (no --name)")
    if args.write_registration:
        if n < len(items()):
            sys.exit(f"not every frozen frame is scored ({n} of {len(items())}): the registration is not written")
        d = json.loads(EXP.read_text(encoding="utf-8"))
        d.setdefault("baselines_measured", {})["frozen_frames"] = {
            "measured": time.strftime("%Y-%m-%d"), "tool": "tools/step10_baselines.py", "results": s}
        EXP.write_text(json.dumps(d, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
        print(f"written into {EXP.relative_to(REPO)} (baselines_measured.frozen_frames)")
    return 0


def main(argv=None) -> int:
    global MAPS
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--path-map", action="append", default=[], help="FROM=TO, e.g. 'G:\\datasets=/mnt/g/datasets'")
    ap.add_argument("--cache", default=None, help="the score cache (default reports/step10_baselines_cache.jsonl); "
                                                  "use one per candidate checkpoint")
    sub = ap.add_subparsers(dest="cmd", required=True)
    i = sub.add_parser("inputs"); i.add_argument("--out", required=True)
    s = sub.add_parser("score"); s.add_argument("--learned"); s.add_argument("--cvvdp", action="store_true")
    s.add_argument("--checkpoint", help="a trained Step 10 model (best.pt): scored as method step10")
    s.add_argument("--device", default="cpu")
    s.add_argument("--budget", type=float, default=0.0)
    r = sub.add_parser("report"); r.add_argument("--write-registration", action="store_true")
    r.add_argument("--name", default="step10_baselines_1_5", help="reports/<name>.md and .json")
    a = ap.parse_args(argv)
    MAPS = [tuple(m.split("=", 1)) for m in a.path_map]
    global CACHE
    if a.cache:
        CACHE = Path(a.cache)
    return {"inputs": cmd_inputs, "score": cmd_score, "report": cmd_report}[a.cmd](a)


MAPS: list = []

if __name__ == "__main__":
    raise SystemExit(main())
