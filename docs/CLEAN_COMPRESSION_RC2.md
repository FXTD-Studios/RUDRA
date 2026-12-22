# Clean Compression | RUDRA 1.5 RC2

## Desktop verification

The Windows Release desktop action cleaned 15 encodes of six SDR shots. Each comparison uses 48 frames at 1920 × 1080 and a 10-bit 4:2:0 FFV1 reference. All 15 chose five-frame motion cleaning with no SPP or additional shadow smoothing. Each copy had 48 frames, 10-bit 4:2:0 output, matching range, matrix, primaries and transfer tags, and video timestamps within 1 ms of the input.

The table shows change in PSNR against the reference, in dB. Positive values indicate a closer match. The lifted measurement uses the same simulated three-stop exposure increase as [metrics.py](../tools/compression_eval/metrics.py).

| Shot and encode | Luma | Luma +3 stops | Chroma |
|---|---:|---:|---:|
| 01V x264 crf28 | +0.274 | +0.330 | +0.354 |
| 01V x265 crf30 | +0.164 | +0.204 | +0.298 |
| 02V x264 crf20 | +0.543 | +0.636 | +0.488 |
| 02V x264 crf28 | +0.253 | +0.276 | +0.139 |
| 02V x265 crf30 | +0.101 | +0.119 | +0.146 |
| 04V x264 crf28 | +0.177 | +0.182 | +0.111 |
| 04V x265 crf30 | +0.064 | +0.075 | +0.142 |
| 07V x264 crf20 | +0.543 | +0.515 | +0.722 |
| 07V x264 crf28 | +0.223 | +0.210 | +0.140 |
| 07V x265 crf30 | +0.105 | +0.089 | +0.156 |
| 09V x264 crf20 | +0.237 | +0.384 | +0.593 |
| 09V x264 crf28 | +0.131 | +0.184 | +0.173 |
| 09V x265 crf30 | +0.014 | +0.062 | +0.162 |
| fire x264 crf28 | +0.100 | +0.094 | +0.064 |
| fire x265 crf30 | +0.077 | +0.070 | +0.047 |
| **Mean** | **+0.200** | **+0.229** | **+0.249** |

The earlier [motion-only study](COMPRESSION_FULL_CLEAN_2026-12-05.md) tested a standalone filter. This run used freshly generated encodes and the application action. Differences in encoder builds and inputs can affect the score. These short objective comparisons do not establish subjective quality on all footage, grain retention on every shot, HDR display accuracy or export readiness.

## Regressions

The Release build passed 17 focused core tests and 24 desktop tests, including Live Scan and Pixel Scan. No tests in these selections skipped. The comparison ran before the final sidecar highlight-fill separation and still-sequence guard. The final build repeated the timing, HEVC and alpha regression tests.

- A 40-frame variable-rate H.264 clip with AAC previously drifted by 350 ms after normalizing the time origin. The spatial path now preserves the source timestamps. Maximum measured drift was 0.334 ms or less. Both tracks ended at 2.023 s after the muxer's common 23 ms shift. The AAC packet payload hashes matched.
- A separate HEVC clip had two AAC tracks with staggered starts. All 154 audio packet payload hashes matched. Maximum timing error relative to video was under 0.5 ms for each track. Repeating the action reused the verified copy.
- A 48-frame 10-bit HEVC source used motion cleaning. The source's highlight-fill classification is stored separately from the compression codec classification.
- A 12-bit 4:4:4 FFV1 movie with partial alpha stayed on the original. Unsupported formats bypass cleaning. This does not implement a new deep or alpha-capable filter.
- The raw motion encoder needs color information on both input and output. Without the input tags, a Rec.709 sample lost 1.66 dB in the first pass. The corrected 02V H.264 CRF 28 case gained 0.25 dB.
- Each clean owns a temporary cache directory. A completed copy is published only after verification and a successful atomic sidecar write. The reported block grid is sampled from the finished copy. Manual shadow settings remain available.

## Repeat the comparison

Use a new working directory for the reference preparation. Run the repository's [prep.py](../tools/compression_eval/prep.py) with the six original masters and FFmpeg on PATH. From the repository root, supply the Windows test executable and the resulting clips folder to [app_auto.py](../tools/compression_eval/app_auto.py). The test process needs the Qt plugins and native runtime dependencies on its search path.

```powershell
python tools/compression_eval/app_auto.py build/scope-dev/app/Release/rudra_app_tests.exe build/scope-dev/clean-audit/clips comparison.json
```

Each JSON result contains before, after and delta triples ordered as normal luma, lifted luma and chroma. The source clip inventory comes from the input records in the original benchmark results. Use a fresh clips directory when checking a changed filter to avoid reusing a verified cache copy.
