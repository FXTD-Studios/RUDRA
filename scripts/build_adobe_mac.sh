#!/usr/bin/env bash
# RUDRA.plugin for After Effects and Premiere Pro on a Mac (25 Dec 2026): Apple silicon and Intel, macOS 13.3 and later.
#
#   scripts/build_adobe_mac.sh                      # build and test -> dist/adobe/RUDRA.plugin and its zip
#   scripts/build_adobe_mac.sh --install            # and put it in Adobe's MediaCore folder (asks for your password)
#   scripts/build_adobe_mac.sh --sdk <zip|folder>   # Adobe's After Effects SDK for macOS, the first time
#
# It needs Xcode or its command line tools (xcode-select --install), CMake (brew install cmake) and Adobe's SDK, which
# Adobe gives to a signed-in Adobe ID and which is not in this repository. A zip is unpacked once into
# tmp/native_deps/AfterEffectsSDK and found there afterwards; without --sdk, AfterEffectsSDK*mac.zip in Downloads is taken.
# The tests open RUDRA's prompt and progress windows for a few seconds: leave the mouse and keys alone. SKIP_TESTS=1: none.
set -euo pipefail
cd "$(dirname "$0")/.."
say() { printf '\n== %s\n' "$*"; }
fail() { printf 'FAILED: %s\n' "$*" >&2; exit 1; }
[ "$(uname -s)" = Darwin ] || fail "this runs on a Mac (Windows: tmp/BUILD_ADOBE.ps1, scripts/PACKAGE_WINDOWS.ps1)"

INSTALL="" SDK=${RUDRA_AE_SDK_DIR:-}
while [ $# -gt 0 ]; do
  case "$1" in
    --install) INSTALL=1 ;;
    --sdk) [ $# -ge 2 ] || fail "--sdk needs the SDK's zip or folder"; SDK=$2; shift ;;
    *) fail "unknown option $1 (--sdk <zip|folder>, --install)" ;;
  esac
  shift
done
command -v cmake >/dev/null || fail "no cmake: brew install cmake"
xcrun --find Rez >/dev/null 2>&1 || fail "no Rez: install Xcode, or run xcode-select --install"

# The folder that holds Examples/Headers/AE_Effect.h, in $1 or a folder below it.
sdk_in() {
  local h
  h=$(find "$1" -maxdepth 5 -path '*/Examples/Headers/AE_Effect.h' -print -quit 2>/dev/null || true)
  if [ -n "$h" ]; then (cd "$(dirname "$h")/../.." && pwd); fi
}
KEEP=tmp/native_deps/AfterEffectsSDK
if [ -z "$SDK" ] && [ -z "$(sdk_in "$KEEP")" ]; then
  for z in tmp/native_deps/AfterEffectsSDK*mac.zip "$HOME"/Downloads/AfterEffectsSDK*mac.zip; do [ -f "$z" ] && SDK=$z; done
  [ -n "$SDK" ] || fail "no After Effects SDK for macOS: --sdk <the zip from Adobe's developer site>"
fi
if [ -f "$SDK" ]; then
  say "Unpack $(basename "$SDK")"
  mkdir -p "$KEEP"
  ditto -x -k "$SDK" "$KEEP"
  SDK=$KEEP
fi
AE=$(sdk_in "${SDK:-$KEEP}")
[ -n "$AE" ] || fail "no Examples/Headers/AE_Effect.h in ${SDK:-$KEEP}"
[ -f "$AE/Examples/Resources/AE_General.r" ] || fail "$AE is not the macOS SDK (no Examples/Resources/AE_General.r)"
echo "Adobe's SDK: $AE"

GEN=(); command -v ninja >/dev/null && GEN=(-G Ninja)
JOBS=${JOBS:-$(sysctl -n hw.ncpu)}
OPTIONS=(-DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_DEPLOYMENT_TARGET=13.3 -DRUDRA_BUILD_ADOBE=ON "-DRUDRA_AE_SDK_DIR=$AE"
  -DRUDRA_BUILD_OFX=OFF -DRUDRA_BUILD_APP=OFF -DRUDRA_BUILD_CLI=OFF -DRUDRA_BUILD_RENDER=OFF -DRUDRA_BUILD_HDR_PROBE=OFF
  -DRUDRA_WITH_OCIO=OFF -DRUDRA_WITH_OPENCV=OFF -DRUDRA_WITH_LIBTORCH=OFF -DRUDRA_WITH_ONNXRUNTIME=OFF -DRUDRA_OPENEXR_FETCH=ON)
configure() {   # <folder> <options...>
  local b=$1; shift
  mkdir -p "$b"
  cmake --fresh -S native -B "$b" ${GEN[@]+"${GEN[@]}"} "${OPTIONS[@]}" "$@" > "$b.configure.log" 2>&1 ||
    { tail -n 40 "$b.configure.log" >&2; fail "configure (all of it: $b.configure.log)"; }
}

say "RUDRA.plugin (arm64 + x86_64, macOS 13.3+)"
B=build/adobe_universal
configure "$B" "-DCMAKE_OSX_ARCHITECTURES=arm64;x86_64" -DRUDRA_BUILD_TESTS=OFF
cmake --build "$B" --target rudra_adobe_plugin --parallel "$JOBS" || fail "build RUDRA.plugin"
P=$B/adobe/RUDRA.plugin
BIN=$P/Contents/MacOS/RUDRA
[ -f "$BIN" ] || fail "no $BIN"
archs=" $(lipo -archs "$BIN") "   # not -verify_arch: Xcode's newer lipo refuses that call (25 Dec 2026)
for a in arm64 x86_64; do [[ "$archs" == *" $a "* ]] || fail "RUDRA.plugin is not universal:$archs"; done
symbols=$(nm -gU -arch arm64 "$BIN")
for s in _EffectMain _PluginDataEntryFunction2; do grep -q " T $s\$" <<<"$symbols" || fail "RUDRA.plugin does not export $s"; done
grep -aq "FXTD RUDRA SDR to HDR" "$P/Contents/Resources/RUDRA.rsrc" || fail "RUDRA.rsrc holds no PiPL: After Effects would not list the effect"
outside=$(otool -L "$BIN" | awk '/^\t/ {print $1}' | grep -vE '^/usr/lib/|^/System/|RUDRA' || true)
[ -z "$outside" ] || { printf '%s\n' "$outside"; fail "RUDRA.plugin links outside the system"; }

IDENTITY=${MAC_SIGN_IDENTITY:-}
say "Sign (${IDENTITY:-ad hoc})"
if [ -n "$IDENTITY" ]; then codesign --force --timestamp --options runtime --sign "$IDENTITY" "$P"
else codesign --force --sign - "$P"; fi
codesign --verify --strict "$P"

if [ -z "${SKIP_TESTS:-}" ]; then
  say "Its tests, in a stand-in for both hosts (windows open for a few seconds)"
  T=build/adobe_tests
  configure "$T" -DRUDRA_BUILD_TESTS=ON
  cmake --build "$T" --target rudra_adobe_host_tests rudra_adobe_ui_tests --parallel "$JOBS" || fail "build the tests"
  "$T/tests/conform/rudra_adobe_ui_tests" --gtest_brief=1 || fail "rudra_adobe_ui_tests"
  RUDRA_ADOBE_PLUGIN_UNDER_TEST="$PWD/$BIN" "$T/adobe/rudra_adobe_host_tests" --gtest_brief=1 || fail "rudra_adobe_host_tests"
fi

VERSION=$(cat "$P/Contents/Resources/version.txt")
OUT=dist/adobe
mkdir -p "$OUT"
rm -rf "$OUT/RUDRA.plugin"
cp -R "$P" "$OUT/"
ZIP=$OUT/RUDRA-$VERSION-macos-adobe-plugin.zip
rm -f "$ZIP"
ditto -c -k --keepParent "$OUT/RUDRA.plugin" "$ZIP"
say "Built: $OUT/RUDRA.plugin and $ZIP"

if [ -n "$INSTALL" ]; then
  open_hosts=$(ps -A -o comm= | awk -F/ '{print $NF}' | grep -E '^(After Effects|Adobe Premiere|Adobe Media Encoder)' | sort -u || true)
  [ -z "$open_hosts" ] || fail "close first: $(paste -sd, - <<<"$open_hosts")"
  DEST="/Library/Application Support/Adobe/Common/Plug-ins/7.0/MediaCore/FXTD"
  say "Install into $DEST (your Mac password)"
  sudo mkdir -p "$DEST"
  sudo rm -rf "$DEST/RUDRA.plugin"
  sudo cp -R "$OUT/RUDRA.plugin" "$DEST/"
  sudo xattr -dr com.apple.quarantine "$DEST/RUDRA.plugin" 2>/dev/null || true
  cmp "$OUT/RUDRA.plugin/Contents/MacOS/RUDRA" "$DEST/RUDRA.plugin/Contents/MacOS/RUDRA" || fail "the plug-in is not in $DEST"
  echo "Installed. After Effects: Effect > FXTD Studios > RUDRA SDR to HDR. Premiere Pro: search RUDRA in the Effects panel."
  CFG="$HOME/Library/Application Support/FXTD Studios/RUDRA/ofx_engine.json"
  [ -f "$CFG" ] || echo "Learned ACES 2.0 also needs RUDRA's own settings: in RUDRA, Help > Install the OFX plug-in writes them."
fi
