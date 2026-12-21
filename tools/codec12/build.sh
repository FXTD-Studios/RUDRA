#!/usr/bin/env bash
# Run inside Ubuntu with the POSIX MinGW-w64 toolchain on PATH.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
archive=$(realpath "${1:?supply ffmpeg-8.1.2.tar.xz}")
output=$(realpath -m "${2:?supply destination path for rudra-12.exe}")
echo "464beb5e7bf0c311e68b45ae2f04e9cc2af88851abb4082231742a74d97b524c  $archive" | sha256sum -c -
work=$(mktemp -d "$HOME/rudra-codec12-build-XXXXXXXX")
echo "Retaining corresponding source and build logs in $work"
tar -xf "$archive" -C "$work"
cd "$work/ffmpeg-8.1.2"
patch -p1 --fuzz=0 < "$here/ffmpeg-8.1.2.patch"
./configure --arch=x86_64 --target-os=mingw32 --cross-prefix=x86_64-w64-mingw32- --disable-x86asm --disable-autodetect --disable-doc --disable-debug --disable-network --disable-everything --disable-ffplay --disable-ffprobe --enable-ffmpeg --enable-protocol=file,pipe --enable-demuxer=rawvideo --enable-decoder=rawvideo --enable-encoder=prores_ks,dnxhd --enable-muxer=mov,mxf --enable-filter=scale,format,setparams --enable-bsf=prores_metadata --extra-ldflags=-static >configure.log 2>&1 || { tail -20 configure.log; tail -16 ffbuild/config.log; exit 1; }
make -j8 ffmpeg.exe >build.log 2>&1 || { tail -12 build.log; exit 1; }
cp ffmpeg.exe "$output"
