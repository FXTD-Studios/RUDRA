#!/usr/bin/env bash
# The ffmpeg the macOS package carries (24 Dec 2026): one static Apple silicon build, pinned by hash.
#
#   scripts/fetch_mac_ffmpeg.sh        # prints its folder: ffmpeg, ffprobe, LICENSE.txt, SOURCE.txt
#
# package_mac.sh runs it unless MAC_FFMPEG_DIR is set. Jellyfin's portable GPL build of ffmpeg: it has
# libx265, prores_ks and zscale, links only macOS's own libraries, and its minimum is macOS 12. The same
# ffmpeg version as the Windows package. Another FFMPEG_VERSION needs its own FFMPEG_SHA256.
set -euo pipefail
cd "$(dirname "$0")/.."
VERSION=${FFMPEG_VERSION:-8.1.2-5}
SHA256=${FFMPEG_SHA256:-b2ac80bb184e9a2f3f7c236876b2f56a5639596a95b42f41ced34fab66ad720d}
NAME=jellyfin-ffmpeg_${VERSION}_portable_macarm64-gpl.tar.xz
URL=https://github.com/jellyfin/jellyfin-ffmpeg/releases/download/v$VERSION/$NAME
DEPS=$PWD/tmp/native_deps
DIR=$DEPS/ffmpeg-mac-$VERSION
sha() { if command -v shasum >/dev/null; then shasum -a 256 "$1"; else sha256sum "$1"; fi | cut -d' ' -f1; }

mkdir -p "$DEPS"
# The archive is kept and checked on every run: a cached folder is never trusted by its name.
if [ ! -f "$DEPS/$NAME" ]; then
  echo "download $URL" >&2
  curl -fsSL --retry 3 -o "$DEPS/$NAME.part" "$URL"
  mv "$DEPS/$NAME.part" "$DEPS/$NAME"
fi
got=$(sha "$DEPS/$NAME")
if [ "$got" != "$SHA256" ]; then
  rm -f "$DEPS/$NAME"
  echo "ffmpeg $VERSION SHA-256 is $got, expected $SHA256 (a different file: not packaged)" >&2
  exit 1
fi
rm -rf "$DIR"
mkdir -p "$DIR"
tar -xJf "$DEPS/$NAME" -C "$DIR" ffmpeg ffprobe
chmod 755 "$DIR/ffmpeg" "$DIR/ffprobe"
cp docs/licenses/GPL-3.0.txt "$DIR/LICENSE.txt"
cat > "$DIR/SOURCE.txt" <<EOF
ffmpeg $VERSION for Apple silicon, Jellyfin's portable GPL build, from
$URL
(SHA-256 of the archive: $SHA256).
RUDRA's package changes nothing in it but the code signature.

It is licensed under the GNU GPL version 3 (LICENSE.txt). RUDRA runs it as a separate
program and is not linked to it. Its source, Jellyfin's changes to ffmpeg and the scripts
that build it with its libraries:
https://github.com/jellyfin/jellyfin-ffmpeg/tree/v$VERSION
FXTD Studios will also provide the corresponding source on request
(https://github.com/FXTD-Studios/RUDRA/issues) for three years from this release.
EOF
echo "$DIR"
