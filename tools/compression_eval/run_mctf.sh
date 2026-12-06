#!/bin/bash
# run_mctf.sh IN OUT [radius sigma csigma step block search strength]: decode -> mctf_cli -> FFV1 10-bit (1080p clips).
# Build mctf_cli first: g++ -O3 -std=c++20 -I../../native/core/include mctf_cli.cpp ../../native/core/src/motion_clean.cpp -pthread -o mctf_cli
IN=$1; OUT=$2; shift 2
ffmpeg -v error -i "$IN" -f rawvideo -pix_fmt yuv420p16le - | ./mctf_cli 1920 1080 "$@" | ffmpeg -v error -y -f rawvideo -pix_fmt yuv420p16le -s 1920x1080 -r 24 -i - -c:v ffv1 -level 3 -pix_fmt yuv420p10le "$OUT"
