# RUDRA 1.5 RC1 picture quality baseline

## SDR comparisons

The viewer previously shared a single SDR reading across both sides. On frame 0 of a 1920 × 1080 clip, comparing 100 against 203 nits changed 313,692 pixels on the left relative to the 100-nit standalone capture. Reversing the sources changed 315,330 on the right. This initial measurement excluded eight columns either side of the center.

The viewer now caches each reading independently for mixed SDR comparisons. Moving the divider uploads the columns that switched sides. The CPU view and offscreen compositor use the same pixel-center rule. Ordinary SDR versus model comparisons retain their previous path.

- 112 native tests passed across 42 suites. The mixed-wipe test checks six ordered pairs at five positions, including the edges and the center of an odd-width image.
- 11 live wipe captures yielded 22 exact side matches at 1110 × 972 RGBA8. This includes 25%, 75%, back to 50%, and returning to 100 nits versus RUDRA. The clip occupies columns 21 through 1088. The final check excludes three columns each side of the divider to omit the line and filtered edges.
- Four standalone views and three existing model wipes were byte-identical to the pre-fix PNGs.

Run RUDRA with `--view-check <folder>/report.json --movie <clip> --out <folder> --frame 0 --wipe-check --no-compression-check` on a visible desktop. Use a centered image with visible detail along both sides. Run `python tools/audit_1_5/wipe_quality.py <folder>` to compare captures. The local evidence folder is `reports/rc1_app_audit/pq-drag`.

## PQ master round trip

Six 512 × 288 testsrc2 frames at 24 fps were rendered with ACES v2, ONNX Runtime CPU, pq1000. The first run wrote RGB TIFF16 and ProRes 4444 XQ 12. A second run wrote DNxHR 444 12 from the same inputs and settings. Both streams decoded as yuv444p12le, limited range, BT.2020 non-constant luminance, ST 2084, BT.2020 primaries.

The reference is the TIFF converted to limited-range BT.2020 YCbCr and rounded to 12 bits. Errors are absolute code differences over 884,736 samples per component. Values in each cell follow Y / Cb / Cr order.

| Codec | Mean | 99th percentile | Maximum |
| --- | --- | --- | --- |
| ProRes 4444 XQ | 0.422 / 0.273 / 0.324 | 3 / 3 / 3 | 10 / 11 / 12 |
| DNxHR 444 | 0.528 / 0.381 / 0.374 | 5 / 5 / 4 | 19 / 16 / 19 |

Run `python tools/audit_1_5/pq_quality.py reports/rc1_app_audit` with FFmpeg and ffprobe on PATH. It reads the local pq-export and pq-dnx runs named pqtest.

These checks establish viewer consistency and codec error for the tested content. The viewer readback is 8-bit. It cannot measure monitor luminance or validate HDR mastering. The movie test measures encoding against the rendered reference. Highlight recovery, skin tones, texture, banding and temporal stability still need representative footage.
