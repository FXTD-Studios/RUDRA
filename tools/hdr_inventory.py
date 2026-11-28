"""Inventory of the HDR footage RUDRA may train on (1.5 plan, Step 3). Read-only.

One row per top-level folder under each root: files, size, file types, and the licence class from
pipeline/licences.py (path rules) overridden by G:/datasets/datasets_registry.json where it names the folder.
Resumable: folders already in the CSV are skipped, so a long walk can run in several short calls.

    python tools/hdr_inventory.py --root G:/datasets/sources --root G:/datasets/corpora --out reports/hdr_inventory_1_5.csv
"""
from __future__ import annotations

import argparse
import csv
import json
import os
import sys
import time
from collections import Counter
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from pipeline.licences import classify  # noqa: E402

FIELDS = ["root", "folder", "files", "gb", "types", "source", "licence", "commercial_ok", "registry_status", "registry_note"]


def registry(path: Path | None) -> dict[str, tuple[str, str]]:
    if not path or not path.exists():
        return {}
    data = json.loads(path.read_text(encoding="utf-8"))
    out = {}
    for status in ("commercial_clear", "commercial_pending_counsel", "mixed_noncommercial_keep_in_place", "non_commercial_quarantined"):
        for folder, note in (data.get(status) or {}).items():
            out[folder.replace("\\", "/").strip("/")] = (status, note)
    return out


def walk(folder: Path, budget_s: float) -> tuple[int, int, Counter, bool]:
    files = size = 0
    types: Counter = Counter()
    t0 = time.monotonic()
    for dirpath, _dirs, names in os.walk(folder):
        for n in names:
            files += 1
            types[Path(n).suffix.lower() or "(none)"] += 1
            try:
                size += os.stat(os.path.join(dirpath, n)).st_size
            except OSError:
                pass
        if time.monotonic() - t0 > budget_s:
            return files, size, types, False
    return files, size, types, True


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--root", action="append", required=True, type=Path)
    ap.add_argument("--out", required=True, type=Path)
    ap.add_argument("--registry", type=Path, default=None, help="datasets_registry.json (default: <root>/../datasets_registry.json)")
    ap.add_argument("--budget", type=float, default=100.0, help="seconds for this call; the rest is left for the next")
    ap.add_argument("--folder-budget", type=float, default=60.0, help="seconds per folder before it is recorded as partial")
    a = ap.parse_args(argv)
    done = set()
    if a.out.exists():
        with a.out.open(encoding="utf-8", newline="") as f:
            done = {(r["root"], r["folder"]) for r in csv.DictReader(f)}
    a.out.parent.mkdir(parents=True, exist_ok=True)
    new = not a.out.exists()
    t0 = time.monotonic()
    left = 0
    with a.out.open("a", encoding="utf-8", newline="") as f:
        w = csv.DictWriter(f, fieldnames=FIELDS)
        if new:
            w.writeheader()
        for root in a.root:
            reg = registry(a.registry or root.parent / "datasets_registry.json")
            entries = []
            for p in root.iterdir():
                try:
                    if p.is_dir():
                        entries.append(p)
                except OSError as e:  # a broken link or an unreadable folder: recorded, not fatal
                    if (root.as_posix(), p.name) not in done:
                        w.writerow({"root": root.as_posix(), "folder": p.name, "files": "unreadable", "gb": 0,
                                    "types": f"error {e.errno}", "source": "", "licence": "", "commercial_ok": "",
                                    "registry_status": "", "registry_note": ""})
                        done.add((root.as_posix(), p.name))
            for entry in sorted(entries):
                key = (root.as_posix(), entry.name)
                if key in done:
                    continue
                if time.monotonic() - t0 > a.budget:
                    left += 1
                    continue
                files, size, types, whole = walk(entry, a.folder_budget)
                lic = classify({"source_path": entry.as_posix()})
                status, note = reg.get(f"{root.name}/{entry.name}", ("", ""))
                w.writerow({"root": root.as_posix(), "folder": entry.name, "files": files if whole else f">={files}",
                            "gb": round(size / 1e9, 2), "types": " ".join(f"{k}:{v}" for k, v in types.most_common(4)),
                            "source": lic["source"], "licence": lic["licence"], "commercial_ok": lic["commercial_ok"],
                            "registry_status": status, "registry_note": note})
                f.flush()
    print(f"written {a.out}; folders left for the next call: {left}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
