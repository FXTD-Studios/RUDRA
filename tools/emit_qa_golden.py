"""Goldens for M2, the C++ QA meter (docs/roadmap/RUDRA_M2_QA_PORT_PLAN.md): deterministic cases, their inputs as .npy
files (read natively by platform/npy.hpp, as the other goldens in native/tests/golden), and the canonical report of
rudra/qa/hdr_qa.py for each.

    .venv\\Scripts\\python.exe tools\\emit_qa_golden.py --out native\\tests\\golden\\qa_meter
    .venv\\Scripts\\python.exe tools\\emit_qa_golden.py --out <dir> --check     # emit again in memory and compare
    .venv\\Scripts\\python.exe tools\\emit_qa_golden.py --out <dir2> --no-cv-optimized   # OpenCV's plain code paths

Run it only in the reference environment (the repo's .venv). The manifest records Python, NumPy and OpenCV versions
and whether OpenCV's optimized paths were on, so a golden never silently changes meaning.

Canonical report: QaMeter.report() as the CLI writes it (json.dumps(report, indent=1) + newline), with tool.name set
to "canonical" and tool.rudra_version to null, the two fields that name the program rather than the measurement.

Case layout (<out>/<case>/):
    case.json             the meter's arguments and, per frame, the files and shapes that feed add()
    f000.rgb.npy ...      (H, W, 3) float32, the rendered frame
    f000.codes.npy ...    (H, W, 3) uint8, the source codes, when given
    f000.class.npy / .conf.npy / .recon.npy   provenance inputs (uint8 / float32 / uint8), when given
    golden.json           the canonical report
"""
from __future__ import annotations

import argparse
import hashlib
import json
import platform
import sys
from pathlib import Path

import numpy as np

REPO = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO))


def _gradient_codes(h: int, w: int) -> np.ndarray:
    """Source codes that cover every band: a horizontal ramp 0..255 with a vertical colour tilt."""
    x = np.linspace(0, 255, w)[None, :].repeat(h, 0)
    tilt = np.linspace(-6, 6, h)[:, None]
    c = np.stack([x + tilt, x, x - tilt], -1)
    return np.clip(np.round(c), 0, 255).astype(np.uint8)


def _codes_to_nits(codes: np.ndarray, peak: float = 1000.0) -> np.ndarray:
    """A plain expansion of BT.1886 codes to display nits (Rec.2020 numbers): not RUDRA's, only a stand-in render."""
    lin = (codes.astype(np.float64) / 255.0) ** 2.4
    return (lin * 203.0 + np.where(codes >= 250, (codes.astype(np.float64) - 249) / 6 * (peak - 203.0), 0.0)).astype(np.float32)


def case_still_bands(rng) -> dict:
    """Still background across every band, a moving block, light noise in the render's shadows; source given with
    its transfer, so the bands, M4's exposure cells and structure all run."""
    h, w, n = 144, 256, 5
    base = _gradient_codes(h, w)
    tex = rng.integers(-3, 4, (h, w, 3))
    base = np.clip(base.astype(np.int16) + tex, 0, 255).astype(np.uint8)
    frames = []
    for i in range(n):
        codes = base.copy()
        x0 = 20 + 12 * i
        codes[60:100, x0:x0 + 40] = 128
        nits = _codes_to_nits(codes)
        shade = codes.max(-1) < 64
        nits[shade] *= np.float32(1.0) + rng.normal(0, 0.02, (int(shade.sum()), 1)).astype(np.float32)
        frames.append({"rgb": nits, "codes": codes, "frame_number": 100 + i})
    return {"encoding": ["rec2020", 1.0, "display"], "peak": 1000.0, "cuts": None,
            "source_transfer": "rec709", "source_primaries": "rec709", "frames": frames}


def case_invalid_gamut(rng) -> dict:
    """ACEScg scene-referred (1.0 = 203 nits): NaN, Inf, negative stored and luminance values, colours outside
    Rec.709 and P3, a clipped plateau above diffuse white; no source."""
    h, w, n = 96, 128, 3
    frames = []
    for i in range(n):
        x = rng.uniform(0.0, 4.0, (h, w, 3)).astype(np.float32)
        x[:8, :8] = np.array([3.0, 0.0, 0.0], np.float32)          # saturated red, outside Rec.709
        x[8:12, :20, 1] = -0.2                                      # negative stored green
        x[12:14, :6] = np.array([-1.0, -1.0, -1.0], np.float32)     # negative luminance
        x[40:60, 40:80] = 12.0                                      # a plateau
        if i == 1:
            x[0, 100] = np.nan
            x[1, 100] = np.inf
        frames.append({"rgb": x, "frame_number": i})
    return {"encoding": ["ap1", 203.0, "scene"], "peak": None, "cuts": None,
            "source_transfer": None, "source_primaries": None, "frames": frames}


def _two_shots(rng, h=96, w=160, n=6, cut=3):
    base = _gradient_codes(h, w)
    frames = []
    for i in range(n):
        codes = base if i < cut else np.clip(base.astype(np.int16)[:, ::-1] // 3, 0, 255).astype(np.uint8)
        nits = _codes_to_nits(codes) * np.float32(1.0 + 0.01 * rng.standard_normal())
        frames.append({"rgb": nits.astype(np.float32), "codes": codes, "frame_number": i})
    return frames


def case_cuts_given(rng) -> dict:
    return {"encoding": ["rec2020", 1.0, "display"], "peak": 1000.0, "cuts": [3],
            "source_transfer": "gamma24", "source_primaries": "rec709", "frames": _two_shots(rng)}


def case_cuts_detected(rng) -> dict:
    return {"encoding": ["rec2020", 1.0, "display"], "peak": 1000.0, "cuts": None,
            "source_transfer": "gamma24", "source_primaries": "rec709", "frames": _two_shots(rng)}


def case_wide_resize(rng) -> dict:
    """Wider than the 960-px analysis width, so the area resize runs on luminance, codes and the still mask."""
    h, w, n = 64, 1000, 3
    base = _gradient_codes(h, w)
    frames = []
    for i in range(n):
        codes = base.copy()
        codes[:, 300 + 7 * i:330 + 7 * i] = 200
        frames.append({"rgb": _codes_to_nits(codes), "codes": codes, "frame_number": i})
    return {"encoding": ["rec2020", 1.0, "display"], "peak": 1000.0, "cuts": None,
            "source_transfer": None, "source_primaries": None, "frames": frames}


def case_gaps_and_size(rng) -> dict:
    """Frame numbers with a gap, and one frame of another size (counted, not compared)."""
    frames = []
    for k, num in enumerate((10, 11, 13, 14)):
        h, w = (64, 96) if k != 2 else (48, 96)
        frames.append({"rgb": rng.uniform(0, 300, (h, w, 3)).astype(np.float32), "frame_number": num})
    return {"encoding": ["rec2020", 1.0, "display"], "peak": None, "cuts": None,
            "source_transfer": None, "source_primaries": None, "frames": frames}


def case_provenance(rng) -> dict:
    """Pixel classes, confidence and the learned route's mask, as the learned route hands them over."""
    h, w, n = 64, 96, 3
    frames = []
    for i in range(n):
        cls = rng.integers(0, 5, (h, w)).astype(np.uint8)
        frames.append({"rgb": rng.uniform(0, 800, (h, w, 3)).astype(np.float32), "frame_number": i,
                       "class": cls, "conf": rng.uniform(0, 1, (h, w)).astype(np.float32),
                       "recon": (cls >= 2).astype(np.uint8)})
    return {"encoding": ["rec2020", 1.0, "display"], "peak": 1000.0, "cuts": None,
            "source_transfer": None, "source_primaries": None, "frames": frames}


CASES = {"still_bands": case_still_bands, "invalid_gamut": case_invalid_gamut, "cuts_given": case_cuts_given,
         "cuts_detected": case_cuts_detected, "wide_resize": case_wide_resize, "gaps_and_size": case_gaps_and_size,
         "provenance": case_provenance}


def canonical(report: dict) -> str:
    r = json.loads(json.dumps(report))
    r["tool"]["name"] = "canonical"
    r["tool"]["rudra_version"] = None
    return json.dumps(r, indent=1) + "\n"


def run_case(c: dict) -> dict:
    from rudra.qa.hdr_qa import Encoding, QaMeter, _clean, load_config
    meter = QaMeter(Encoding(*c["encoding"]), load_config(None), c["peak"], cuts=c["cuts"],
                    source_transfer=c["source_transfer"], source_primaries=c["source_primaries"])
    for f in c["frames"]:
        meter.add(f["rgb"], frame_number=f.get("frame_number"), source_codes=f.get("codes"),
                  pixel_class=f.get("class"), confidence=f.get("conf"), reconstructed=f.get("recon"))
    return _clean(meter.report())


SUFFIX = {"rgb": "rgb.npy", "codes": "codes.npy", "class": "class.npy", "conf": "conf.npy", "recon": "recon.npy"}
DTYPE = {"rgb": "<f4", "codes": "u1", "class": "u1", "conf": "<f4", "recon": "u1"}


def write_case(d: Path, name: str, c: dict, golden: str) -> dict:
    d.mkdir(parents=True, exist_ok=True)
    frames = []
    for i, f in enumerate(c["frames"]):
        entry = {"frame_number": f.get("frame_number")}
        for k in SUFFIX:
            if k in f:
                arr = np.ascontiguousarray(f[k]).astype(DTYPE[k])
                p = d / f"f{i:03d}.{SUFFIX[k]}"
                np.save(p, arr, allow_pickle=False)
                entry[k] = {"file": p.name, "shape": list(arr.shape), "dtype": DTYPE[k],
                            "sha256": hashlib.sha256(arr.tobytes()).hexdigest()}
        frames.append(entry)
    spec = {"case": name, "encoding": {"primaries": c["encoding"][0], "unit_nits": c["encoding"][1],
                                       "referred": c["encoding"][2]},
            "mastering_peak_nits": c["peak"], "cuts": c["cuts"], "source_transfer": c["source_transfer"],
            "source_primaries": c["source_primaries"], "frames": frames}
    (d / "case.json").write_text(json.dumps(spec, indent=1) + "\n", encoding="utf-8")
    (d / "golden.json").write_text(golden, encoding="utf-8", newline="\n")
    return {"case": name, "golden_sha256": hashlib.sha256(golden.encode("utf-8")).hexdigest()}


def environment(cv_optimized: bool) -> dict:
    import cv2
    return {"python": platform.python_version(), "numpy": np.__version__, "opencv": cv2.__version__,
            "opencv_optimized": cv_optimized, "machine": platform.machine(), "system": platform.system()}


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--out", type=Path, required=True)
    ap.add_argument("--seed", type=int, default=20261215)
    ap.add_argument("--check", action="store_true", help="emit in memory and compare with the goldens in --out")
    ap.add_argument("--no-cv-optimized", action="store_true", help="cv2.setUseOptimized(False) before measuring")
    a = ap.parse_args(argv)
    import cv2
    cv2.setUseOptimized(not a.no_cv_optimized)
    results, bad = [], []
    for k, (name, make) in enumerate(CASES.items()):
        c = make(np.random.default_rng(a.seed + k))
        golden = canonical(run_case(c))
        if a.check:
            have = (a.out / name / "golden.json").read_text(encoding="utf-8")
            if have != golden:
                bad.append(name)
            results.append({"case": name, "same": have == golden})
        else:
            results.append(write_case(a.out / name, name, c, golden))
    if a.check:
        print(json.dumps(results, indent=1))
        return 1 if bad else 0
    from rudra.qa.hdr_qa import SCHEMA, VERSION, load_config
    manifest = {"what": "M2 goldens: canonical rudra.qa.hdr_qa reports for deterministic cases",
                "schema": SCHEMA, "version": VERSION, "seed": a.seed, "config_sha256": load_config(None)["_sha256"],
                "environment": environment(not a.no_cv_optimized), "cases": results}
    (a.out / "manifest.json").write_text(json.dumps(manifest, indent=1) + "\n", encoding="utf-8")
    print(json.dumps(manifest, indent=1))
    return 0


if __name__ == "__main__":
    sys.exit(main())
