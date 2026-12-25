#!/usr/bin/env bash
# The ffmpeg the Linux package carries (25 Dec 2026): one x86-64 build, pinned by hash.
#
#   scripts/fetch_linux_ffmpeg.sh      # prints its folder: ffmpeg, ffprobe, LICENSE.txt, SOURCE.txt
#
# package_linux.sh runs it unless LINUX_FFMPEG_DIR is set. BtbN's GPL build of ffmpeg 8.1.2, the version the Windows
# and macOS packages carry: libx265, prores_ks and zscale are in it, everything but glibc and libgcc is linked in, and
# it is built for glibc 2.28, as RUDRA is. Not Jellyfin's, as on the Mac: its Linux build has libfdk-aac, whose
# licence does not go with the GPL. The release is a month's last build, which BtbN keeps for two years.
# Another FFMPEG_RELEASE or FFMPEG_VERSION needs its own FFMPEG_SHA256.
set -euo pipefail
cd "$(dirname "$0")/.."
RELEASE=${FFMPEG_RELEASE:-autobuild-2026-08-31-13-27}
VERSION=${FFMPEG_VERSION:-n8.1.2-50-g1a748fe2cd}
SHA256=${FFMPEG_SHA256:-c733b4b2951e5957e15505f788b2c65a7a41b6da4b289e295852cc38079b4d2b}
BRANCH=${VERSION#n}
BRANCH=$(cut -d. -f1,2 <<<"${BRANCH%%-*}")   # n8.1.2-50-g...: 8.1
NAME=ffmpeg-$VERSION-linux64-gpl-$BRANCH
URL=https://github.com/BtbN/FFmpeg-Builds/releases/download/$RELEASE/$NAME.tar.xz
DEPS=$PWD/tmp/native_deps
DIR=$DEPS/ffmpeg-linux-$VERSION
ARCHIVE=$DEPS/$NAME.tar.xz

# Checked before it takes its name, and again on every run: a cached archive is never trusted by its name.
check() {
  local got
  got=$(sha256sum "$1" | cut -d' ' -f1)
  [ "$got" = "$SHA256" ] && return 0
  echo "ffmpeg $VERSION SHA-256 is $got, expected $SHA256 (a different file: not packaged). Delete $1 to download it again." >&2
  return 1
}
mkdir -p "$DEPS" "$DIR"
if [ ! -f "$ARCHIVE" ]; then
  echo "download $URL" >&2
  curl -fsSL --retry 3 -o "$ARCHIVE.part" "$URL"
  check "$ARCHIVE.part"
  mv "$ARCHIVE.part" "$ARCHIVE"
fi
check "$ARCHIVE"
tar -xJf "$ARCHIVE" -C "$DIR" --overwrite --no-same-owner --strip-components=2 "$NAME/bin/ffmpeg" "$NAME/bin/ffprobe"
chmod 755 "$DIR/ffmpeg" "$DIR/ffprobe"
cp docs/licenses/GPL-3.0.txt "$DIR/LICENSE.txt"
cat > "$DIR/SOURCE.txt" <<EOF
ffmpeg $VERSION for Linux x86-64, BtbN's GPL build, from
$URL
(SHA-256 of the archive: $SHA256).
RUDRA's package changes nothing in it.

It is licensed under the GNU GPL version 3 (LICENSE.txt). RUDRA runs it as a separate
program and is not linked to it. ffmpeg's source is commit ${VERSION##*-g} of
https://github.com/FFmpeg/FFmpeg; the scripts that build it, with the version of each
library in it and where that library's source is:
https://github.com/BtbN/FFmpeg-Builds/tree/$RELEASE
FXTD Studios will also provide the corresponding source on request
(https://github.com/FXTD-Studios/RUDRA/issues) for three years from this release.
EOF
echo "$DIR"
