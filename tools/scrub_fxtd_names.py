#!/usr/bin/env python3
"""Keep FXTD Studios datasets private in the public repository (6 Dec 2026, Ahmed: outside FXTD the footage is
"FXTD Studios datasets"; credit Netflix Open Content, Poly Haven and the others by name, never the productions).

The real names live only in configs/local/fxtd_names.json (git-ignored). This tool replaces them with neutral labels
(Set A, set B ...) in every tracked text file, renames tracked files whose path carries one, and writes the
expressions a history rewrite needs (git filter-repo), so the names leave the old commits too.

    python tools/scrub_fxtd_names.py                 # dry run: files and counts
    python tools/scrub_fxtd_names.py --apply         # rewrite the working tree (renames included)
    python tools/scrub_fxtd_names.py --filter-repo   # tmp/fxtd_scrub/: replace-text expressions and path renames
    python tools/scrub_fxtd_names.py --check         # exit 1 if any real name is left in a tracked file
"""
from __future__ import annotations

import argparse
import json
import os
import re
import subprocess
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
NAMES = REPO / "configs" / "local" / "fxtd_names.json"
SKIP_DIRS = {".git", "build", "node_modules", "__pycache__", ".venv", "venv"}


def load():
    if not NAMES.is_file():
        sys.exit(f"{NAMES} is missing: it holds the real names and is never committed")
    m = json.loads(NAMES.read_text(encoding="utf-8"))
    plain = [(a, b) for a, b in m.get("replace", [])]
    words = [(re.compile(rf"(?<![A-Za-z0-9]){re.escape(a)}(?![A-Za-z0-9])"), b, a) for a, b in m.get("replace_words", [])]
    return plain, words


def scrub(text: str, plain, words) -> tuple[str, int]:
    n = 0
    for a, b in plain:
        if a in text:
            n += text.count(a)
            text = text.replace(a, b)
    for rx, b, _ in words:
        text, k = rx.subn(b, text)
        n += k
    return text, n


def candidates() -> list[Path]:
    # 6 Dec 2026: what git would commit (tracked, plus untracked files not ignored), straight from git. The old walk fed
    # check-ignore through a text pipe; on Windows that sends CRLF, so nothing matched as ignored and the check scanned
    # (and --apply would have rewritten) ignored folders: tmp/ with Qt headers and venvs. It was also slow.
    r = subprocess.run(["git", "--no-optional-locks", "ls-files", "-z", "--cached", "--others", "--exclude-standard"],
                       cwd=REPO, capture_output=True, check=True)
    rel = sorted({x for x in r.stdout.decode("utf-8", "replace").split("\0") if x})
    return [REPO / p for p in rel if not p.startswith("configs/local/") and (REPO / p).is_file()]


def read_text(p: Path):
    try:
        if p.stat().st_size > 8_000_000:
            return None
        return p.read_bytes().decode("utf-8")
    except (UnicodeDecodeError, OSError):
        return None


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--apply", action="store_true")
    ap.add_argument("--filter-repo", action="store_true")
    ap.add_argument("--check", action="store_true")
    a = ap.parse_args(argv)
    plain, words = load()
    if a.filter_repo:
        d = REPO / "tmp" / "fxtd_scrub"
        d.mkdir(parents=True, exist_ok=True)
        lines = [f"literal:{x}==>{y}" for x, y in plain] + [f"regex:{rx.pattern}==>{y}" for rx, y, _ in words]
        (d / "replacements.txt").write_text("\n".join(lines) + "\n", encoding="utf-8")
        print(f"wrote {d / 'replacements.txt'} ({len(lines)} expressions): for --replace-text and --replace-message")
        return 0
    total, left, renames = 0, [], []
    for p in candidates():
        rel = p.relative_to(REPO).as_posix()
        new_rel, kr = scrub(rel, plain, words)
        if kr:
            renames.append((rel, new_rel))
        t = read_text(p)
        if t is None:
            continue
        s, k = scrub(t, plain, words)
        if k:
            total += k
            left.append((rel, k))
            if a.apply:
                p.write_bytes(s.encode("utf-8"))
    for rel, k in left:
        print(f"{k:5d}  {rel}")
    for o, n in renames:
        print(f"rename  {o}  ->  {n}")
        if a.apply:
            (REPO / n).parent.mkdir(parents=True, exist_ok=True)
            os.replace(REPO / o, REPO / n)
    print(f"{total} names in {len(left)} files; {len(renames)} paths" + ("" if a.apply else " (dry run)"))
    if a.check:
        return 1 if (left or renames) else 0
    if a.apply and renames:
        (REPO / "tmp" / "fxtd_scrub").mkdir(parents=True, exist_ok=True)
        (REPO / "tmp" / "fxtd_scrub" / "renames.txt").write_text("".join(f"{o}\t{n}\n" for o, n in renames), encoding="utf-8")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
