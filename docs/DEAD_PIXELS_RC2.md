# Dead Pixels | RUDRA 1.5 RC2 verification

**Keep Experimental, import scanning off by default, and review candidates before applying fixes.** Two of four registered criteria still fail. A suggested spot is a candidate for review. Persistent scene lights can look like sensor defects.

## Camera profiles and adaptive sampling

**From 1.5.2 Camera pixel profiles is hidden in the app.** On a dark, still clip the finder marks every spot as one that could be the scene, so none is ticked and dark calibration cannot start. With 24 planted faults, two ordinary H.264 clips confirmed 8 to 16 of them. What follows describes the feature as it was in 1.5.0 and 1.5.1.

The finder starts with up to 12 samples. For intermittent evidence it can fill gaps up to 24 and then 48 distinct samples where the shot and memory budget allow. The replay below predates this change. Its scores do not establish accuracy for adaptive sampling or camera profiles.

Use **Camera pixel profiles** only for the same sensor, crop, orientation and frame size. RUDRA checks dimensions. The operator checks camera and framing. Record checked detections from two recordings with the same position and defect type. The first and last sampled images identify repeat captures, so matching endpoints can also exclude different clips. Manual marks do not count.

For dark calibration, record with the lens covered. The check requires at least eight dark samples and at least eight observations of a hot or stuck pixel. A black pixel cannot be established this way. Export or import a JSON map to move a profile. **Review on shot** stages confirmed positions. Inspect them before choosing Fix.

The 11 DeadPixelsApp tests passed in the Windows Release build, including duplicate captures, invalid maps, dark calibration, mismatched dimensions, review without applying a fix and a 48-sample intermittent case. These are functional tests. Physical camera calibration remains unverified.

## Detector replay

The replay used the [A1 scoring rules](../configs/experiments/a1_dead_pixels_heldout_1_5.json), the 96-frame local A1 sequences and their existing visibility labels. It covers six moving shots, two static versions, pixel and Bayer simulation, two decode depths where applicable, 144 evaluation rows and six original sources for real-light checks. The same material informed development, so this is regression evidence. A new held-out evaluation is still needed before promotion. The original registration and results are unchanged.

| Measure | Earlier A1 | RC2 replay | Release criterion |
|---|---:|---:|---|
| Obvious defects | 79.75% | 90.65% (84.66–96.49%) | Fail. At least 95%, lower bound at least 90% |
| Visible defects | 74.41% | 84.28% (77.54–90.53%) | Fail. At least 85%, lower bound at least 80% |
| Control rows with confident false alarms | 2 | 0 | Pass |
| Real lights classified confidently | 1 | 0 | Pass |

The first two measures pool lossless, ProRes 422 HQ and camera H.264. Web HEVC improved from 58% to 80% obvious and from 49% to 67% visible. Scores include unchecked candidates. The replay does not measure how many defects a user would correct without reviewing the list.

The cost is more review. Across the 60 moving control rows in the primary reading, unplanted candidates rose from 1 to 30. All 30 were unchecked. Across the 12 static control rows the count rose from 150 to 333, all unchecked. Counts include repeated views of the same underlying shots. On the planted moving cases 1,432 detections near known defects were flagged for review. The remaining hard cases include weak, dark and debayered defects, especially in 09V and fire.

The final static-only guard ranks crowded lists by residual strength and retains up to 64 for inspection. Overload protection can still decline a scan. The static cases and six real-light checks were rerun after this change. All 120 moving evaluation rows had non-static scene flags for both control and planted inputs, so their results were retained.

## Desktop and correction

- On the 48-frame single-keyframe movie, a genuine hot pixel lasted all 48 frames and a second spot disappeared after frame 15. The desktop now checks 12 samples spanning the clip and offers only the persistent pixel at (110, 50). Short movies use a single decode when suitable. Longer or larger movies seek the selected frame indices.
- The detector checks the outer three pixels with inward sampling. Uncertain evidence stays unchecked. The 1440 × 900 offscreen capture confirmed that sample thumbnails and labels remain visible without overlap.
- Source identity combines the path with filenames, sizes and modification times. Old corrections without a matching revision are ignored on reload. Check those shots again. Metadata-preserving replacements can evade this check. A changed directory entry can invalidate a sequence correction.
- Small proxies receive a correction only where a matching residual is visible. Native tests cover the proxy mapping, the render request and a movie export. An exhaustive codec, queue and HDR playback matrix was outside this check.
- The Release checks include the detector, manual selection, source replacement, adjacent spots, evidence display, cancellation and the neighboring Clean Compression, Live Scan and Pixel Scan paths.

## Reproduction

Build the native Release tests and the [finder harness](../tools/dead_pixel_eval/dpfind.cpp) with the same detector. Use [evaluate_a1.py](../tools/dead_pixel_eval/evaluate_a1.py) on the existing A1 sets and [real_lights.py](../tools/dead_pixel_eval/real_lights.py) on the six original shots. Write to a fresh output directory, keeping prior results separate. Run [a1_report.py](../tools/dead_pixel_eval/a1_report.py) for the numerical gates. Its historical report header refers to the original revision and environment. Use this document for the RC2 run context.
