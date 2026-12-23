"""BM1, step 4: the fresh ambientCG panoramas, unpacked and screened before any of them is rendered.

    python tools/bm1/fresh_panoramas.py unpack --zips G:/datasets/sources/ambientcg_fresh_20261212_4k --out DIR
    python tools/bm1/fresh_panoramas.py screen --fresh DIR --known DIR [DIR ...] --out reports/bm1/fresh_screen

unpack takes the largest .exr from each zip (the panorama; the zips also hold previews) as <asset>.exr.
screen compares every fresh panorama with every panorama RUDRA already holds, and with each other, by
tools/audit_holdout_panorama_similarity.py's own signature (64x32, mean log light, best correlation over yaw). A pair
at or above the registered 0.98 flags the fresh one, which then stays out of the test set. The screen flags; it never
certifies independence (a crop or a different exposure of one place can pass). It writes scene_list.txt, the stems
that pass, for pipeline/render_hdri_moves.py --scene-list. It refuses to write into an existing --out.
"""
from __future__ import annotations

import argparse
import hashlib
import importlib.util
import json
import sys
import zipfile
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
CONFIG = REPO / "configs" / "benchmark_hdr_v1" / "fresh_render.json"


def _screen_lib():
    spec = importlib.util.spec_from_file_location("pano_sim", REPO / "tools" / "audit_holdout_panorama_similarity.py")
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)   # needs cv2, OpenEXR and Imath, as that tool does
    return mod


def pick_exr(names: list[str]) -> str | None:
    """The panorama in an ambientCG zip: its largest .exr by the zip's own sizes (names here are (name, size))."""
    exrs = [n for n in names if n[0].lower().endswith(".exr")]
    return max(exrs, key=lambda n: n[1])[0] if exrs else None


def unpack(zips: Path, out: Path) -> int:
    out.mkdir(parents=True, exist_ok=True)
    done = 0
    for z in sorted(zips.glob("*.zip")):
        asset = z.stem.rsplit("_", 1)[0]          # DayEnvironmentHDRI001_4K -> DayEnvironmentHDRI001
        target = out / f"{asset}.exr"
        if target.exists():
            done += 1
            continue
        with zipfile.ZipFile(z) as f:
            name = pick_exr([(i.filename, i.file_size) for i in f.infolist()])
            if not name:
                print(f"{z.name}: no .exr inside", file=sys.stderr)
                continue
            part = target.with_suffix(".exr.part")
            with f.open(name) as src, open(part, "wb") as dst:
                while block := src.read(1 << 20):
                    dst.write(block)
            part.replace(target)
            done += 1
    print(f"{done} panoramas in {out}")
    return 0


def flagged(scores: list[dict], threshold: float) -> dict[str, list[dict]]:
    """Each fresh panorama's pairs at or above the threshold, nearest first."""
    out: dict[str, list[dict]] = {}
    for r in scores:
        if r["score"] >= threshold:
            out.setdefault(r["fresh"], []).append(r)
    return {k: sorted(v, key=lambda r: -r["score"]) for k, v in out.items()}


def screen(fresh: Path, known: list[Path], out: Path, threshold: float) -> int:
    lib = _screen_lib()
    out.mkdir(parents=True, exist_ok=False)
    fresh_sigs = {p.stem: lib.signature(lib.load_rgb(p)) for p in sorted(fresh.glob("*.exr"))}
    known_paths = sorted({p for d in known for p in Path(d).rglob("*.exr")} - set(fresh.glob("*.exr")))
    scores, errors = [], []
    # within the fresh set too: two numbers of one place are one scene
    names = sorted(fresh_sigs)
    for i, a in enumerate(names):
        for b in names[i + 1:]:
            s, shift = lib.similarity(fresh_sigs[a], fresh_sigs[b])
            scores.append({"fresh": b, "known": f"fresh:{a}", "score": s, "yaw_shift_bins": shift})
    for n, p in enumerate(known_paths):
        try:
            k = lib.signature(lib.load_rgb(p))
        except Exception as ex:   # noqa: BLE001 -- a known panorama that cannot be read is reported, not skipped silently
            errors.append({"path": str(p), "error": repr(ex)})
            continue
        for f, sig in fresh_sigs.items():
            s, shift = lib.similarity(sig, k)
            scores.append({"fresh": f, "known": str(p), "score": s, "yaw_shift_bins": shift})
        if (n + 1) % 100 == 0:
            print(f"{n + 1}/{len(known_paths)} known panoramas screened", flush=True)
    flags = flagged(scores, threshold)
    passed = [f for f in names if f not in flags]
    (out / "scene_list.txt").write_text("".join(f"{f}.exr\n" for f in passed), encoding="utf-8")
    report = {"threshold": threshold, "fresh": len(names), "known": len(known_paths), "errors": errors,
              "flagged": flags, "passed": passed,
              "nearest": {f: sorted((r for r in scores if r["fresh"] == f), key=lambda r: -r["score"])[:3] for f in names},
              "fresh_sha256": {p.stem: hashlib.sha256(p.read_bytes()).hexdigest() for p in sorted(fresh.glob("*.exr"))},
              "scope": "Same-place low-resolution screen; flags candidates, never certifies independence."}
    (out / "report.json").write_text(json.dumps(report, indent=1), encoding="utf-8")
    print(f"{len(passed)} of {len(names)} pass; {len(flags)} flagged; {len(errors)} known panoramas unreadable")
    return 1 if errors else 0


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    u = sub.add_parser("unpack")
    u.add_argument("--zips", type=Path, required=True)
    u.add_argument("--out", type=Path, required=True)
    s = sub.add_parser("screen")
    s.add_argument("--fresh", type=Path, required=True)
    s.add_argument("--known", type=Path, nargs="+", required=True)
    s.add_argument("--out", type=Path, required=True)
    a = ap.parse_args(argv)
    if a.cmd == "unpack":
        return unpack(a.zips, a.out)
    threshold = json.loads(CONFIG.read_text(encoding="utf-8"))["screen"]["flag_threshold"]
    return screen(a.fresh, a.known, a.out, threshold)


if __name__ == "__main__":
    sys.exit(main())
