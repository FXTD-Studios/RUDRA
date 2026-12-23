#!/bin/bash
# AI fill bootstrap for macOS and Linux (7 Nov 2026): what "Set up automatically" runs when this
# computer has no Python for the fill. Everything goes under ROOT (the app's own data folder), and
# nothing on the system changes:
#   ROOT/uv      uv, the Python installer (one fixed release, downloaded once and checked by SHA-256)
#   ROOT/python  a private Python 3.12 (uv's managed CPython)
#   ROOT/venv    the fill's environment: PyTorch, diffusers, OpenColorIO, OpenEXR, ...
# then rudra.genfill.setup checks the GPU and the disk and downloads Wan2.1-VACE-1.3B into BASE.
#   genfill_bootstrap.sh ROOT BASE REPO [--from FOLDER_OR_ZIP | --florence-from FOLDER_OR_ZIP]
# REPO: the folder that holds rudra/ (the app's python/ folder, or the repository). 1.3.2: the app runs this
# for RUDRA's own Python every time (each step is passed over when it is done), and with --from or
# --florence-from to install a model from a folder or zip once the Python is there.
# stdout: one JSON object per line for the app ({"event": "step" | "bootstrap" | ...}); the
# installers' own progress goes to stderr. Exit code: rudra.genfill.setup's (0 ready, 1 failed, 2 no GPU).
# RUDRA_TORCH_INDEX overrides where PyTorch comes from (default: PyPI on macOS, CUDA 12.8 on Linux).
set -euo pipefail
ROOT="$1"; BASE="$2"; REPO="$3"
EXTRA_FLAG="${4:---florence}"; EXTRA_PATH="${5:-}"
step() { printf '{"event": "step", "step": "bootstrap", "text": "%s"}\n' "$1"; }
fail() { printf '{"event": "done", "ok": false, "error": "%s"}\n' "$1"; exit 1; }
mkdir -p "$ROOT"
[ -f "$REPO/rudra/genfill/setup.py" ] || fail "no rudra/genfill in $REPO"

UV="$ROOT/uv/uv"
if [ ! -x "$UV" ]; then
  # uv is a program this script downloads and runs, so it is one fixed release, checked by its SHA-256
  # before it is unpacked (security review, 11 Nov 2026; it was releases/latest, unchecked). The hashes
  # are the release assets' digests as GitHub publishes them. A newer uv: change the version and all four.
  UV_VERSION=0.13.7
  case "$(uname -s)-$(uname -m)" in
    Darwin-arm64) T=aarch64-apple-darwin; H=81b811b57e4624df7ed3aac148e0359100d9962f3d9dce00aec533dc2e086731 ;;
    Darwin-x86_64) T=x86_64-apple-darwin; H=20c47e4c1f630b8abaff8c291fa9b9aa300fef92c4fbff95adf198b55287cda7 ;;
    Linux-x86_64) T=x86_64-unknown-linux-gnu; H=c5221ff41b7892bfc223543883600125f6a47fe845093e0f5bdff4f359196d83 ;;
    Linux-aarch64) T=aarch64-unknown-linux-gnu; H=71279f8d3c67241e807b9d8db872d1bf541579fb9f08b7d1eb1682196d1e57dc ;;
    *) fail "no uv build for $(uname -s) $(uname -m)" ;;
  esac
  step "Downloading uv, the Python installer (about 20 MB)"
  tmp="$ROOT/uv-download"; rm -rf "$tmp"; mkdir -p "$tmp" "$ROOT/uv"
  curl -fL --retry 3 -o "$tmp/uv.tar.gz" "https://github.com/astral-sh/uv/releases/download/$UV_VERSION/uv-$T.tar.gz" >&2 \
    || fail "could not download uv (network?)"
  if command -v sha256sum >/dev/null 2>&1; then got="$(sha256sum "$tmp/uv.tar.gz" | cut -d' ' -f1)"
  else got="$(shasum -a 256 "$tmp/uv.tar.gz" | cut -d' ' -f1)"; fi
  if [ "$got" != "$H" ]; then rm -rf "$tmp"; fail "the uv download is not the expected file (SHA-256 $got, expected $H): nothing was installed"; fi
  tar -xzf "$tmp/uv.tar.gz" -C "$tmp"
  found="$(find "$tmp" -type f -name uv | head -1)"
  [ -n "$found" ] || fail "the uv download has no uv in it"
  mv "$found" "$UV"; chmod +x "$UV"; rm -rf "$tmp"
fi
export UV_PYTHON_INSTALL_DIR="$ROOT/python" UV_CACHE_DIR="$ROOT/cache" UV_NO_PROGRESS=1

PY="$ROOT/venv/bin/python"
# 1.3.2: a venv that does not start (one half made) is made again.
if [ ! -x "$PY" ] || ! "$PY" -c "import sys" >/dev/null 2>&1; then
  step "Installing a private Python 3.12 for the AI fill"
  rm -rf "$ROOT/venv"
  "$UV" venv --seed --python 3.12 "$ROOT/venv" >&2 || fail "could not make the Python environment (see the log)"
fi
printf '{"event": "bootstrap", "python": "%s"}\n' "$PY"

if [ "$(uname -s)" = "Darwin" ]; then IDX="${RUDRA_TORCH_INDEX:-}"; else IDX="${RUDRA_TORCH_INDEX:-https://download.pytorch.org/whl/cu128}"; fi
if ! "$PY" -c "import torch" 2>/dev/null; then
  step "Installing PyTorch (about 2.5 GB on Linux with CUDA, 0.3 GB on a Mac)"
  if [ -n "$IDX" ]; then "$UV" pip install --python "$PY" "torch<2.16" --index-url "$IDX" >&2 || fail "PyTorch did not install (see the log)"
  else "$UV" pip install --python "$PY" "torch<2.16" >&2 || fail "PyTorch did not install (see the log)"; fi
fi
step "Installing the AI fill's Python packages"
# Fixed versions for every package (genfill_constraints.txt beside this script): the tested set, not the newest.
CONS="$(cd "$(dirname "$0")" && pwd)/genfill_constraints.txt"
if [ -f "$CONS" ]; then set -- -c "$CONS"; else set --; echo "no genfill_constraints.txt beside the bootstrap: installing unpinned versions" >&2; fi
"$UV" pip install --python "$PY" "$@" "numpy>=1.26,<3" "opencv-python-headless>=4.9" "OpenEXR>=3.2" "opencolorio>=2.5" \
  "safetensors>=0.4" "diffusers>=0.43.0" "transformers>=5.25.0" "peft>=0.13" "accelerate>=1.0" sentencepiece ftfy \
  "huggingface-hub>=2.4.0" "PyYAML>=6" "tqdm>=4.66" >&2 || fail "the AI fill's packages did not install (see the log)"

export PYTHONPATH="$REPO${PYTHONPATH:+:$PYTHONPATH}" PYTHONUNBUFFERED=1 PYTHONDONTWRITEBYTECODE=1
cd "$REPO"
set +e
# 1.2.6: Florence-2 for Suggest a prompt. 1.3.2: or a model from a folder or zip, with no download.
if [ -n "$EXTRA_PATH" ]; then
  "$PY" -m rudra.genfill.setup --base "$BASE" --json --skip-packages "$EXTRA_FLAG" "$EXTRA_PATH"
else
  "$PY" -m rudra.genfill.setup --base "$BASE" --json --skip-packages "$EXTRA_FLAG"
fi
exit $?
