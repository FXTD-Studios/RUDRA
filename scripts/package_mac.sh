#!/usr/bin/env bash
# The RUDRA beta for macOS (Apple silicon): a self-contained RUDRA.app in a DMG.
#
#   scripts/package_mac.sh                 # build, test, package -> dist/beta/RUDRA-<version>-macos-arm64.dmg
#   SKIP_TESTS=1 scripts/package_mac.sh    # without the app's Qt tests
#   SKIP_BUILD=1 scripts/package_mac.sh    # package what native_app.sh built last
#   PUBLIC_RELEASE=1 scripts/package_mac.sh   # 1.0.3+, what release.yml builds: no model weights at
#                                             # all (every model is an in-app download with its licence);
#                                             # refused if tools/check_package_weights.py finds any
# Beta 2 weights (sdr2hdr_*, non-commercial) are refused in every bundle unless
# ALLOW_NONCOMMERCIAL_WEIGHTS=1 (internal builds only). 1.0.0 to 1.0.2 shipped
# sdr2hdr_image_v8 from dist/models by mistake.
#
# The app is built by scripts/native_app.sh (Qt 6.8, ONNX Runtime with Core ML,
# OpenCV from source, all in tmp/native_deps). Into the bundle go:
#   Contents/Frameworks  Qt (macdeployqt) and ONNX Runtime
#   Contents/MacOS       RUDRA and rudra-native (the CLI: diff, video, deliver, batch)
#   Contents/Resources   the icon, the model package(s) from dist/models, LICENSE, NOTICE
# Signing (docs/MACOS_SIGNING.md):
#   MAC_SIGN_IDENTITY="Developer ID Application: <name> (<team>)"   a certificate in the keychain
#   and one way to notarize:
#     MAC_NOTARY_KEY=<AuthKey_XXXX.p8> MAC_NOTARY_KEY_ID=<key id> MAC_NOTARY_ISSUER=<issuer uuid>
#     MAC_NOTARY_PROFILE=<name>   (xcrun notarytool store-credentials <name> ...)
# With both, the app is signed with the hardened runtime, notarized and
# stapled, and so is the DMG: it opens with no warning. Without an identity it
# is signed ad hoc as before and macOS warns on first open (right-click > Open,
# or `xattr -dr com.apple.quarantine RUDRA.app`). An identity without
# notarization fails, since that build would warn too (ALLOW_UNNOTARIZED=1 to
# keep it for a local test).
# ffmpeg: the pinned static build of scripts/fetch_mac_ffmpeg.sh goes into
# Contents/MacOS/ffmpeg, which the app and the CLI put first on their PATH
# (platform/tools.hpp), signed with the app. MAC_FFMPEG_DIR=<folder> takes
# another one: a static arm64 ffmpeg and ffprobe with libx265, prores_ks and
# zscale, and their LICENSE. They must link nothing outside the system (a
# Homebrew ffmpeg does). MAC_FFMPEG_DIR=none leaves ffmpeg out: movies then
# need Homebrew's (`brew install ffmpeg-full`: the plain one has no zscale).
# After Effects and Premiere Pro (25 Dec 2026): RUDRA.plugin goes in when Adobe's SDK is there: RUDRA_AE_SDK_DIR=<folder>,
# or tmp/native_deps/AfterEffectsSDK, where scripts/build_adobe_mac.sh unpacks it. The SDK may not be passed on, so GitHub
# has none and its DMG carries no Adobe plug-in. NO_ADOBE=1 leaves it out.
set -euo pipefail
cd "$(dirname "$0")/.."
[ "$(uname -s)-$(uname -m)" = "Darwin-arm64" ] || { echo "package_mac.sh runs on Apple silicon" >&2; exit 2; }
PY=${PYTHON:-python3}
QT_VERSION=${QT_VERSION:-6.8.3}
ORT_VERSION=${ORT_VERSION:-1.24.4}   # 1.2.6: as native_app.sh builds with (1.22.0 here failed the v1.2.6 release run)
BUILD=build/native_app
QT_ROOT=$PWD/tmp/native_deps/Qt/$QT_VERSION/macos
ORT_ROOT=$PWD/tmp/native_deps/onnxruntime-osx-arm64-$ORT_VERSION
OCIO_ROOT=$PWD/tmp/native_deps/ocio-${OCIO_VERSION:-2.5.2}

say() { printf '\n== %s\n' "$*"; }
fail() { printf 'FAILED: %s\n' "$*" >&2; exit 1; }

BUNDLE_MODELS=1
[ -n "${PUBLIC_RELEASE:-}" ] && BUNDLE_MODELS=""
if [ -n "$BUNDLE_MODELS" ]; then
  ls dist/models/*/manifest.json >/dev/null 2>&1 ||
    fail "no model package in dist/models (scripts/native_gate_a.sh exports one)"
  if [ -z "${ALLOW_NONCOMMERCIAL_WEIGHTS:-}" ] &&
     find dist/models | grep -Eq '(^|/)(sdr2hdr_[^/]*|[^/]*shadow_v1[^/]*|[^/]*shadow_s[23][^/]*|[^/]*temporal_v1[^/]*)$'; then
    fail "dist/models holds non-commercial Beta 2 weights; the bundle is AGPL-3.0 (ALLOW_NONCOMMERCIAL_WEIGHTS=1 for an internal build only)"
  fi
fi

if [ -z "${SKIP_BUILD:-}" ]; then
  NO_LAUNCH=1 PYTHON="$PY" SKIP_TESTS="${SKIP_TESTS:-}" scripts/native_app.sh
fi
APP_SRC=$BUILD/app/RUDRA.app
CLI_SRC=$BUILD/cli/rudra-native
[ -d "$APP_SRC" ] && [ -x "$CLI_SRC" ] || fail "no build at $BUILD (run without SKIP_BUILD)"

VERSION=$(/usr/libexec/PlistBuddy -c "Print :CFBundleShortVersionString" "$APP_SRC/Contents/Info.plist")
NAME=RUDRA-$VERSION-macos-arm64
OUT=dist/beta/$NAME
say "Package $NAME"
rm -rf "$OUT" "dist/beta/$NAME.dmg"
mkdir -p "$OUT"
APP=$OUT/RUDRA.app
cp -R "$APP_SRC" "$APP"
cp "$CLI_SRC" "$APP/Contents/MacOS/rudra-native"
# 26 Nov 2026: the OFX plug-in for Resolve and Nuke, in Contents/PlugIns (signed with the app): Help > Install the OFX
# plug-in copies it into /Library/OFX/Plugins (app/ofx_install.hpp). ofx/nuke: Nuke's toolbar icon.
# 1.3.3 (30 Nov 2026, "Nuke from 13, Resolve from 20"): the plug-in runs inside the host's process, so it must have the
# host's architecture. Nuke 13 and 14 are Intel-only (Rosetta on Apple silicon), Resolve runs natively on both: the
# plug-in is built a second time, alone, universal (arm64 + x86_64), for macOS 13.3 and later (std::to_chars on
# floats, core/js_format.cpp, needs 13.3). It needs nothing of Qt, ONNX Runtime or OpenCV.
OFX_BUILD=build/ofx_universal
if [ -z "${SKIP_BUILD:-}" ] || [ ! -f "$OFX_BUILD/RUDRA.ofx.bundle/Contents/MacOS/RUDRA.ofx" ]; then
  say "OFX plug-in, universal (arm64 + x86_64, macOS 13.3+)"
  OFX_GEN=(); command -v ninja >/dev/null && OFX_GEN=(-G Ninja)
  mkdir -p "$OFX_BUILD"
  cmake --fresh -S native -B "$OFX_BUILD" ${OFX_GEN[@]+"${OFX_GEN[@]}"} -DCMAKE_BUILD_TYPE=Release \
    "-DCMAKE_OSX_ARCHITECTURES=arm64;x86_64" -DCMAKE_OSX_DEPLOYMENT_TARGET=13.3 \
    -DRUDRA_BUILD_OFX=ON -DRUDRA_BUILD_APP=OFF -DRUDRA_BUILD_CLI=OFF -DRUDRA_BUILD_TESTS=OFF -DRUDRA_BUILD_RENDER=OFF \
    -DRUDRA_BUILD_HDR_PROBE=OFF -DRUDRA_WITH_OCIO=OFF -DRUDRA_WITH_OPENCV=OFF -DRUDRA_WITH_LIBTORCH=OFF \
    -DRUDRA_WITH_ONNXRUNTIME=OFF -DRUDRA_OPENEXR_FETCH=ON > "$OFX_BUILD.configure.log" 2>&1 ||
    { tail -n 40 "$OFX_BUILD.configure.log" >&2; fail "configure the universal OFX plug-in"; }
  cmake --build "$OFX_BUILD" --target rudra_ofx_plugin --parallel "${JOBS:-$(sysctl -n hw.ncpu)}" ||
    fail "build the universal OFX plug-in"
fi
OFX_BIN=$OFX_BUILD/RUDRA.ofx.bundle/Contents/MacOS/RUDRA.ofx
[ -f "$OFX_BIN" ] || fail "no OFX plug-in at $OFX_BUILD/RUDRA.ofx.bundle"
archs=" $(lipo -archs "$OFX_BIN") "   # not -verify_arch: Xcode's newer lipo refuses that call (25 Dec 2026)
for a in arm64 x86_64; do [[ "$archs" == *" $a "* ]] || fail "the OFX plug-in is not universal:$archs"; done
mkdir -p "$APP/Contents/PlugIns/ofx/nuke"
cp -R "$OFX_BUILD/RUDRA.ofx.bundle" "$APP/Contents/PlugIns/ofx/"
cp native/ofx/nuke/* "$APP/Contents/PlugIns/ofx/nuke/"

# 25 Dec 2026: the After Effects and Premiere Pro plug-in, universal too; Help > Install copies it into Adobe's MediaCore.
ADOBE_BUNDLED=""
if [ -z "${NO_ADOBE:-}" ] && { [ -n "${RUDRA_AE_SDK_DIR:-}" ] || [ -d tmp/native_deps/AfterEffectsSDK ]; }; then
  say "After Effects and Premiere Pro plug-in, universal"
  SKIP_TESTS="${SKIP_TESTS:-}" scripts/build_adobe_mac.sh || fail "the After Effects and Premiere Pro plug-in (NO_ADOBE=1 packages without it)"
  mkdir -p "$APP/Contents/PlugIns/adobe"
  cp -R dist/adobe/RUDRA.plugin "$APP/Contents/PlugIns/adobe/"
  ADOBE_BUNDLED=1
else
  echo "no After Effects and Premiere Pro plug-in in this package (no Adobe SDK)"
fi

# ONNX Runtime and OpenColorIO (the learned ACES 2.0 engine) beside Qt, found
# through @rpath from both executables.
mkdir -p "$APP/Contents/Frameworks"
cp -a "$ORT_ROOT"/lib/libonnxruntime*.dylib "$APP/Contents/Frameworks/"
cp -a "$OCIO_ROOT"/lib/libOpenColorIO*.dylib "$APP/Contents/Frameworks/" || fail "no OpenColorIO in $OCIO_ROOT (scripts/build_ocio.sh)"
for exe in "$APP/Contents/MacOS/RUDRA" "$APP/Contents/MacOS/rudra-native"; do
  install_name_tool -add_rpath "@executable_path/../Frameworks" "$exe" 2>/dev/null || true
  # The build's absolute rpaths (tmp/native_deps) mean nothing on another Mac.
  for rp in $(otool -l "$exe" | awk '/LC_RPATH/ { getline; getline; print $2 }' | grep "^/" || true); do
    install_name_tool -delete_rpath "$rp" "$exe" 2>/dev/null || true
  done
done

say "Qt into the bundle (macdeployqt)"
"$QT_ROOT/bin/macdeployqt" "$APP" -executable="$APP/Contents/MacOS/rudra-native" -verbose=1

say "The learned ACES 2.0 engine starts from the bundle"
aces_usage=$("$APP/Contents/MacOS/rudra-native" aces-v2 --help 2>&1 || true)   # it exits non-zero after the usage
grep -q "usage: rudra-native aces-v2 <package>" <<<"$aces_usage" ||
  fail "the bundled rudra-native has no ACES 2.0 engine, or cannot load OpenColorIO / ONNX Runtime"

say "Models, licences"
mkdir -p "$APP/Contents/Resources/models"
if [ -n "$BUNDLE_MODELS" ]; then
  cp -R dist/models/. "$APP/Contents/Resources/models/"
  find "$APP/Contents/Resources/models" -name "*.safetensors" -delete -o -name "*.config.json" -delete
fi
cp LICENSE NOTICE "$APP/Contents/Resources/"
# 1.5 (8 Dec 2026, checklist row 64): the licence texts the components ask to travel with them (docs/licenses/README.md)
mkdir -p "$APP/Contents/Resources/licenses"
cp docs/licenses/* "$APP/Contents/Resources/licenses/"
[ -f "$ORT_ROOT/ThirdPartyNotices.txt" ] || fail "no $ORT_ROOT/ThirdPartyNotices.txt for the package's licenses folder"
cp "$ORT_ROOT/ThirdPartyNotices.txt" "$APP/Contents/Resources/licenses/onnxruntime-ThirdPartyNotices.txt"
# 7 Nov 2026: the Python side of the AI fill (rudra/, config/, the bootstrap), no weights; the app
# finds it in Resources/python and "Set up automatically" builds its own Python environment from it.
PYDIR="$APP/Contents/Resources/python"
mkdir -p "$PYDIR"
PYDIR=$(cd "$PYDIR" && pwd)   # absolute: the copy below runs inside rudra/ and config/ (8 Nov 2026)
for d in rudra config; do
  (cd "$d" && find . \( -name '*.py' -o -name 'model_manifest.json' \) -not -path '*/__pycache__/*' -print0 | while IFS= read -r -d '' f; do
     mkdir -p "$PYDIR/$d/$(dirname "$f")"; cp "$f" "$PYDIR/$d/$f"; done)
done
cp scripts/genfill_bootstrap.sh scripts/genfill_bootstrap.ps1 scripts/genfill_constraints.txt "$PYDIR/"
chmod +x "$PYDIR/genfill_bootstrap.sh"
[ -f "$PYDIR/rudra/genfill/run.py" ] || fail "the app has no Resources/python/rudra/genfill"
[ -f "$PYDIR/rudra/genfill/model_manifest.json" ] || fail "the app has no Resources/python/rudra/genfill/model_manifest.json"
if [ -n "$BUNDLE_MODELS" ] && [ -n "${ALLOW_NONCOMMERCIAL_WEIGHTS:-}" ] && [ -f checkpoints/LICENSE ]; then
  cp checkpoints/LICENSE "$APP/Contents/Resources/LICENSE-weights"
fi
[ -f docs/USER_GUIDE.md ] && cp docs/USER_GUIDE.md "$APP/Contents/Resources/User guide.md"

FFMPEG_BUNDLED=""
if [ -z "${MAC_FFMPEG_DIR:-}" ]; then
  say "ffmpeg (pinned)"
  MAC_FFMPEG_DIR=$(scripts/fetch_mac_ffmpeg.sh) || fail "the pinned ffmpeg (MAC_FFMPEG_DIR=none packages without it)"
fi
if [ "$MAC_FFMPEG_DIR" != none ]; then
  say "ffmpeg into the bundle ($MAC_FFMPEG_DIR)"
  for t in ffmpeg ffprobe; do [ -x "$MAC_FFMPEG_DIR/$t" ] || fail "MAC_FFMPEG_DIR has no executable $t"; done
  ls "$MAC_FFMPEG_DIR" | grep -qi '^licen[sc]e' || fail "MAC_FFMPEG_DIR has no LICENSE for the ffmpeg build (GPL: it must travel with it)"
  mkdir -p "$APP/Contents/MacOS/ffmpeg"
  cp "$MAC_FFMPEG_DIR/ffmpeg" "$MAC_FFMPEG_DIR/ffprobe" "$APP/Contents/MacOS/ffmpeg/"
  mkdir -p "$APP/Contents/Resources/ffmpeg-licence"
  find "$MAC_FFMPEG_DIR" -maxdepth 1 -type f \( -iname 'licen*' -o -iname 'readme*' -o -iname 'source*' \) \
    -exec cp {} "$APP/Contents/Resources/ffmpeg-licence/" \;
  for t in ffmpeg ffprobe; do
    outside=$(otool -L "$APP/Contents/MacOS/ffmpeg/$t" | tail -n +2 | awk '{print $1}' | grep -vE '^/usr/lib/|^/System/' || true)
    [ -z "$outside" ] || { printf '%s\n' "$outside"; fail "the bundled $t links outside the system (use a static build)"; }
  done
  "$APP/Contents/MacOS/ffmpeg/ffmpeg" -hide_banner -h encoder=prores_ks >/dev/null || fail "the bundled ffmpeg does not run"
  FFMPEG_BUNDLED=1
else
  echo "ffmpeg not bundled (MAC_FFMPEG_DIR=none): movies need Homebrew's ffmpeg-full"
fi

IDENTITY=${MAC_SIGN_IDENTITY:-}
notary_args=()
if [ -n "${MAC_NOTARY_PROFILE:-}" ]; then
  notary_args=(--keychain-profile "$MAC_NOTARY_PROFILE")
elif [ -n "${MAC_NOTARY_KEY:-}" ]; then
  [ -f "$MAC_NOTARY_KEY" ] && [ -n "${MAC_NOTARY_KEY_ID:-}" ] && [ -n "${MAC_NOTARY_ISSUER:-}" ] ||
    fail "MAC_NOTARY_KEY needs the .p8 file, MAC_NOTARY_KEY_ID and MAC_NOTARY_ISSUER"
  notary_args=(--key "$MAC_NOTARY_KEY" --key-id "$MAC_NOTARY_KEY_ID" --issuer "$MAC_NOTARY_ISSUER")
fi
if [ -n "$IDENTITY" ] && [ ${#notary_args[@]} -eq 0 ] && [ -z "${ALLOW_UNNOTARIZED:-}" ]; then
  fail "MAC_SIGN_IDENTITY is set but nothing to notarize with: a signed, unnotarized app still warns"
fi

# Notarize one file and wait; on rejection print Apple's log, which names the binary.
notarize() {
  say "Notarize $(basename "$1")"
  local out id
  out=$(xcrun notarytool submit "$1" "${notary_args[@]}" --wait --output-format json) || true
  echo "$out"
  id=$(printf '%s' "$out" | sed -n 's/.*"id"[^"]*"\([^"]*\)".*/\1/p' | head -1)
  if ! printf '%s' "$out" | grep -q '"status"[^"]*"Accepted"'; then
    [ -n "$id" ] && xcrun notarytool log "$id" "${notary_args[@]}" || true
    fail "notarization of $1 was not accepted"
  fi
}

if [ -n "$IDENTITY" ]; then
  say "Sign (Developer ID, hardened runtime)"
  sign() { codesign --force --timestamp --options runtime --sign "$IDENTITY" "$@"; }
  # Inside out, never --deep: every library and plug-in, then the frameworks,
  # then the second executable, then the app with its main executable.
  while IFS= read -r -d '' f; do sign "$f"; done < <(find "$APP/Contents" -type f \( -name "*.dylib" -o -name "*.so" \) -print0)
  for fw in "$APP"/Contents/Frameworks/*.framework; do [ -d "$fw" ] && sign "$fw"; done
  sign "$APP/Contents/PlugIns/ofx/RUDRA.ofx.bundle"   # 26 Nov 2026: the OFX plug-in, a bundle of its own
  if [ -n "$ADOBE_BUNDLED" ]; then sign "$APP/Contents/PlugIns/adobe/RUDRA.plugin"; fi
  sign "$APP/Contents/MacOS/rudra-native"
  if [ -n "$FFMPEG_BUNDLED" ]; then
    sign "$APP/Contents/MacOS/ffmpeg/ffmpeg"
    sign "$APP/Contents/MacOS/ffmpeg/ffprobe"
  fi
  sign "$APP"
  codesign --verify --deep --strict --verbose=2 "$APP"
  if [ ${#notary_args[@]} -gt 0 ]; then
    ditto -c -k --keepParent "$APP" "$OUT/RUDRA.zip"
    notarize "$OUT/RUDRA.zip"
    rm -f "$OUT/RUDRA.zip"
    xcrun stapler staple "$APP"
    verdict=$(spctl --assess --type execute --verbose=2 "$APP" 2>&1 || true)
    echo "$verdict"
    case "$verdict" in *"Notarized Developer ID"*) ;; *) fail "Gatekeeper does not accept the notarized app" ;; esac
  fi
else
  say "Sign (ad hoc: no MAC_SIGN_IDENTITY, macOS will warn on first open)"
  if [ -n "$FFMPEG_BUNDLED" ]; then codesign --force --sign - "$APP/Contents/MacOS/ffmpeg/ffmpeg" "$APP/Contents/MacOS/ffmpeg/ffprobe"; fi
  codesign --force --deep --sign - "$APP"
  codesign --verify --deep --strict "$APP"
fi

say "Check the bundle runs from where it is"
# Nothing may still point into the build tree or Homebrew.
leaks=$(for f in "$APP/Contents/MacOS/"* "$APP/Contents/Frameworks/"*.dylib; do [ -f "$f" ] && otool -L "$f" | tail -n +2; done |
        grep -E "$PWD|/opt/homebrew|/usr/local" || true)
[ -z "$leaks" ] || { printf '%s\n' "$leaks"; fail "the bundle links outside itself"; }
if [ -n "$BUNDLE_MODELS" ]; then
  "$APP/Contents/MacOS/rudra-native" info "$APP/Contents/Resources/models/$(ls "$APP/Contents/Resources/models" | grep -v models.json | head -1)" >/dev/null ||
    fail "rudra-native in the bundle cannot read its model"
else
  "$PY" tools/check_package_weights.py "$APP" || fail "the public bundle carries model weights"
fi
if [ -n "$FFMPEG_BUNDLED" ]; then
  # 24 Dec 2026: with the PATH Finder gives an app, which has no Homebrew: 1.5.0 found no ffmpeg there. The check
  # also decodes and encodes a small movie with it.
  ffcheck=$(env -u RUDRA_FFMPEG_DIR PATH=/usr/bin:/bin:/usr/sbin:/sbin "$APP/Contents/MacOS/rudra-native" ffmpeg-check --force) ||
    { printf '%s\n' "$ffcheck"; fail "the bundled ffmpeg does not pass ffmpeg-check"; }
  case "$ffcheck" in
    *RUDRA.app/Contents/MacOS/ffmpeg/ffmpeg*) ;;
    *) printf '%s\n' "$ffcheck"; fail "RUDRA does not use the bundled ffmpeg" ;;
  esac
fi
# The Cocoa platform: macdeployqt ships that one, not offscreen.
"$APP/Contents/MacOS/RUDRA" --theme-check "$OUT/theme-check.json" >/dev/null ||
  fail "RUDRA in the bundle does not start"
rm -f "$OUT/theme-check.json"

say "Disk image"
cp docs/READ_ME_FIRST.md "$OUT/Read me first.md" 2>/dev/null || true
cp docs/PRIVACY.md "$OUT/Privacy.md"   # 1.2.5: what RUDRA sends over the network
ln -s /Applications "$OUT/Applications"
# 30 Nov 2026: hosted macOS runners sometimes answer "hdiutil: create failed - Resource busy" (the v1.3.3 tag
# build); it clears on a retry.
for try in 1 2 3 4 5; do
  hdiutil create -volname "RUDRA $VERSION" -srcfolder "$OUT" -ov -format UDZO "dist/beta/$NAME.dmg" >/dev/null && break
  if [ "$try" -eq 5 ]; then echo "hdiutil create failed 5 times" >&2; exit 1; fi
  echo "hdiutil create failed (try $try of 5); retrying in $((try * 10))s"
  sleep $((try * 10))
done
if [ -n "$IDENTITY" ]; then
  codesign --force --timestamp --sign "$IDENTITY" "dist/beta/$NAME.dmg"
  if [ ${#notary_args[@]} -gt 0 ]; then
    notarize "dist/beta/$NAME.dmg"
    xcrun stapler staple "dist/beta/$NAME.dmg"
    xcrun stapler validate "dist/beta/$NAME.dmg"
    spctl --assess --type open --context context:primary-signature --verbose=2 "dist/beta/$NAME.dmg"
  fi
fi
shasum -a 256 "dist/beta/$NAME.dmg" | tee "dist/beta/$NAME.dmg.sha256"
echo
if [ -n "$IDENTITY" ] && [ ${#notary_args[@]} -gt 0 ]; then signed="Developer ID, notarized"
elif [ -n "$IDENTITY" ]; then signed="Developer ID, NOT notarized (warns on first open)"
else signed="ad hoc (warns on first open)"; fi
echo "Built: dist/beta/$NAME.dmg  [$signed]"
if [ -n "${GITHUB_STEP_SUMMARY:-}" ]; then echo "macOS DMG: $NAME.dmg, signed $signed" >> "$GITHUB_STEP_SUMMARY"; fi
