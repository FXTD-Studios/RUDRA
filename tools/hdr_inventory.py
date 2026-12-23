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


RESTRICTED = {"commercial_pending_counsel", "mixed_noncommercial_keep_in_place", "non_commercial_quarantined"}


def reg_key(entry: Path, reg_root: Path) -> str:
    """The registry's key for a folder: its path under the registry's own folder (PR #109 review: with --root
    G:/datasets/_noncommercial/sources the key is _noncommercial/sources/<name>, not sources/<name>)."""
    try:
        return entry.resolve().relative_to(reg_root.resolve()).as_posix()
    except ValueError:
        return f"{entry.parent.name}/{entry.name}"


def dedupe(out: Path) -> None:
    """One row per (root, folder): the last one written (a partial row replaced by its re-measurement)."""
    with out.open(encoding="utf-8", newline="") as f:
        rows = list(csv.DictReader(f))
    last = {}
    for r in rows:
        last[(r["root"], r["folder"])] = r
    if len(last) == len(rows):
        return
    with out.open("w", encoding="utf-8", newline="") as f:
        w = csv.DictWriter(f, fieldnames=FIELDS)
        w.writeheader()
        w.writerows(last.values())


def walk(folder: Path, budget_s: float) -> tuple[int, int, Counter, bool]:
    """(files, bytes, types, whole). whole is False when the time ran out or anything could not be read
    (PR #109 review: os.walk drops unreadable folders silently, and a failed stat went uncounted)."""
    files = size = 0
    types: Counter = Counter()
    t0 = time.monotonic()
    errors: list[OSError] = []
    for dirpath, _dirs, names in os.walk(folder, onerror=errors.append):
        for n in names:
            files += 1
            types[Path(n).suffix.lower() or "(none)"] += 1
            try:
                size += os.stat(os.path.join(dirpath, n)).st_size
            except OSError as e:
                errors.append(e)
            if time.monotonic() - t0 > budget_s:   # checked per file, not only per folder
                return files, size, types, False
    return files, size, types, not errors


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--root", action="append", required=True, type=Path)
    ap.add_argument("--out", required=True, type=Path)
    ap.add_argument("--registry", type=Path, default=None, help="datasets_registry.json (default: <root>/../datasets_registry.json)")
    ap.add_argument("--budget", type=float, default=100.0, help="seconds for this call; the rest is left for the next")
    ap.add_argument("--folder-budget", type=float, default=60.0, help="seconds per folder before it is recorded as partial")
    a = ap.parse_args(argv)
    # Only complete rows count as done: a partial (">=N") folder is measured again next time, and its old row is
    # replaced at the end (PR #109 review).
    done = set()
    if a.out.exists():
        with a.out.open(encoding="utf-8", newline="") as f:
            done = {(r["root"], r["folder"]) for r in csv.DictReader(f) if not str(r["files"]).startswith(">=")}
    a.out.parent.mkdir(parents=True, exist_ok=True)
    new = not a.out.exists()
    t0 = time.monotonic()
    left = 0
    with a.out.open("a", encoding="utf-8", newline="") as f:
        w = csv.DictWriter(f, fieldnames=FIELDS)
        if new:
            w.writeheader()
        for root in a.root:
            reg_path = a.registry or root.parent / "datasets_registry.json"
            reg, reg_root = registry(reg_path), reg_path.parent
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
                remaining = a.budget - (time.monotonic() - t0)
                if remaining <= 0:
                    left += 1
                    continue
                files, size, types, whole = walk(entry, min(a.folder_budget, remaining))
                lic = classify({"source_path": entry.as_posix()})
                status, note = reg.get(reg_key(entry, reg_root), ("", ""))
                # The registry's restriction wins over the path rule (PR #109 review: a mixed non-commercial
                # corpus whose path says "fxtd" was labelled commercial).
                ok = lic["commercial_ok"] and status not in RESTRICTED
                w.writerow({"root": root.as_posix(), "folder": entry.name, "files": files if whole else f">={files}",
                            "gb": round(size / 1e9, 2), "types": " ".join(f"{k}:{v}" for k, v in types.most_common(4)),
                            "source": lic["source"], "licence": lic["licence"], "commercial_ok": ok,
                            "registry_status": status, "registry_note": note})
                f.flush()
    dedupe(a.out)
    print(f"written {a.out}; folders left for the next call: {left}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
