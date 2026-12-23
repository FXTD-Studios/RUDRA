# RUDRA 1.5 RC1 · Temporal stability

## Use

The native video exporter now accepts `--bright-hold adaptive`. Use this optional mode for near-clipped reflections, water or lights whose reconstructed color and brightness fluctuate. It requires static hold and nonzero temporal smoothing. Both are already enabled by default. The existing off and on modes, desktop UI and playback renderer are unchanged. For the separate opt-in Rec.709 preview, see [GPU preview verification](RC1_GPU_PREVIEW.md).

Adaptive mode checks the largest change across decoded RGB channels. Its extra hold applies to bright pixels. It releases smoothly between 2.5 and 6 code values on an 8-bit scale and between 2 and 3 stops of reconstructed luminance change. For stationary highlights it limits inferred gain changes to 0.06 stop per frame. When every channel stays near white across both frames, inferred color smoothing starts at 95% and reaches full weight at 97%. In that range the motion release gradually shifts to 4–7.5 codes, so compression noise around the clipping threshold is less likely to interrupt the hold. Detected cuts and explicit shot boundaries clear the history.

The mode stores two additional float RGB frames, about 47 MiB at 1080p and 190 MiB at UHD. The per-frame limit can delay genuine lighting changes inside clipped areas. Check moving glints and flashes on the intended frame rate. The later GPU check covers the hold calculation and short proxy playback. Full-resolution playback speed remains unverified.

## Coherent flash trial

The separate `build/rc1_flash` trial changes adaptive hold only. For near-white pixels, it measures the minimum signed change across every RGB channel in the surrounding 3×3 patch. A shared change above two codes on the 8-bit scale releases the hold, with complete release by 2.25 codes. Isolated changes do not trigger this rule. The feature remains opt-in.

The native test used a 10-bit limited-range neutral patch rising to code 940 for one frame. At 24 fps, for a 12-code rise the original adaptive peak was 0.070 stop versus 0.218 without hold. The revised adaptive peak was 0.218 with no tail. For steps of 8, 12, 20, 32 and 80 codes the revised peak, peak position and maximum five-frame tail matched the hold-off control at 24, 30 and 60 fps. A four-code rise remained attenuated (0.017 versus 0.039 stop at 24 fps). The existing default and bright modes matched the audited CLI byte for byte on the decoded transition sequence. All 14 VideoPredict tests passed.

The expanded GPU parity test includes adjacent areas of complete and partial release. Direct3D 11 and 12 initially diverged at the boundary with nested shader loops. Explicit taps restored agreement on both, Vulkan and OpenGL under the original tolerances. Results are in `reports/rc1_app_audit/flash`. The revised CLI (SHA-256 `e1092a8c3f78acfe9a0dc1e1910029a77806ce619253b77ef14159aadcdcb207`) then passed both Row 20 checks on all 1,045 frames across the ten full clips. The source and executable hashes were rechecked. The maximum p95 was 0.082 stop on 03V. Porch measured 0.035 and water 0.057. Individual results are under `reports/rc1_app_audit/flash/full`. These clips are the existing development panel. The table below is retained for the earlier binary.

## Staged Windows verification

The internal 21 December build uses `build/rc1_flash_app`. Qt ShaderTools is now discovered in the common parent directory so desktop dependency collection can resolve the GPU library. The new configuration no longer reports the missing target. All four GPU backends passed parity again, including the adaptive case. All 14 VideoPredict checks passed.

The isolated staging folder is `dist/rehearsal/dd6b23879c4646a883dd6bc639d05401/RUDRA-1.5.0-windows-x64`. The application and CLI hashes matched the rebuild. The application started, ACES started and the package-weight check passed. This is an unsigned local staging folder without an installer or ZIP.

| File | SHA-256 |
|---|---|
| RUDRA.exe | `96bfec1be4872657a889c367124bc5c30fe6ded33e16cd36c5158a39c1d027b5` |
| rudra-native.exe | `b1b3636cb148c64244df330db1edfba6746ffe361a8ab02da8aa982875b19ece` |

All six targeted desktop checks passed with the audited 02V CRF 28 fixture. When the test was also run on the original 10-bit HEVC 02V clip, the cleanup assertion timed out. Both grid measurements were 1.03 and the app reported no grid to clean (threshold 1.10). This precondition differs from the test's compressed H.264 input. The original input log is `app-staged.log`. A follow-up added a separate clean-input regression check with `RUDRA_CLEAN_CLIP=D:/video/02V.mp4` and retained the positive test using `RUDRA_HARD_CLIP=reports/rc1_app_audit/02V-28.mp4`. Both and the five other checks passed in `app-staged-both.xml`. The compressed input test now fails immediately if handed a file the application identifies as clean. The three flash and three transition reports from the staged CLI matched the development reports byte for byte. Both legacy modes also reproduced the earlier audited CLI's decoded frames and cut lists on the transition stimulus. See `reports/rc1_app_audit/flash/app-staged-28.xml`, `app-hold.xml`, `app-*.log` and `staged/`. The full staged replay passed both Row 20 checks on all ten clips and 1,045 frames. All ten source hashes, the staged executable hash and every numeric result except elapsed time were checked against the development replay. The highest p95 was 0.082 stop on 03V. See `staged-full/`.

## Full-resolution export verification

The revised optional adaptive mode met both Row 20 numerical limits on all ten clips. The unchanged default exceeded 0.10 stop on 03V, Porch and water. Use adaptive for troublesome near-white flicker and inspect genuine light changes before delivery.

Each column covers 1,045 frames. We rendered nine 1920 × 1080 sources and one 2560 × 1440 source (water) to lossless RGB16 PQ at native size. The Row 20 meter scales the completed export and source to 960 pixels wide. It measures the 95th percentile of absolute frame-to-frame luminance change in stops where the brightest source channel reaches 250 and all channels change by at most two 8-bit codes. Lower is steadier. The limits are below 0.10 on each clip and no increase above 0.01 against the baseline.

| Clip | Frames | Pixel pairs | Default | First adaptive | Revised adaptive | Revised minus default |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 01V | 97 | 76,602 | 0.044 | 0.046 | 0.047 | +0.003 |
| 02V | 97 | 82,374 | 0.089 | 0.076 | 0.069 | -0.020 |
| 03V | 97 | 78,678 | 0.247 | 0.111 | 0.082 | -0.165 |
| 04V | 97 | 1,365,132 | 0.027 | 0.026 | 0.026 | -0.001 |
| 07V | 97 | 4,284,733 | 0.013 | 0.013 | 0.013 | +0.000 |
| 09V | 97 | 4,185,218 | 0.014 | 0.012 | 0.012 | -0.002 |
| fire | 97 | 64,638 | 0.064 | 0.058 | 0.057 | -0.007 |
| Porch | 97 | 534,854 | 0.141 | 0.035 | 0.035 | -0.106 |
| testwindow | 145 | 6,240,195 | 0.014 | 0.014 | 0.014 | +0.000 |
| water | 124 | 1,538,352 | 0.150 | 0.056 | 0.058 | -0.092 |

The first two columns of scores came from the internal RC1 build before the revision. The fresh default matched every historical baseline. The revised build changed the optional adaptive path only. Existing modes produced identical decoded frames and cut lists on the synthetic transition comparison. The revised build passed 61 targeted native tests. The clips guided tuning, so these results do not establish performance on unseen footage. The numerical checks do not qualify GPU playback or approve changing defaults.

Run `tools/audit_1_5/temporal_full.py <cli> <output-folder> --mode adaptive` with the project Python and FFmpeg on PATH. Use a separate folder and `--mode default` for the baseline. The script exits nonzero for scores outside the limits and writes per-clip JSON before reporting a failed score. Under `reports/rc1_app_audit`, see `pq-temporal-full-default`, `pq-temporal-full` and `pq-temporal-candidate` respectively for default, first adaptive and revised adaptive results.

## Earlier short samples with the first adaptive version

The original 10-bit SDR clips were scaled to 960 × 540 before reconstruction. The native CLI rendered BT.1886 Shoulder to lossless FFV1 RGB16 PQ. Each opening sample covers frames 0–23. Later samples cover 48–63, rendered from a fresh history. A sample counts when the current maximum SDR channel is at least 250 and each channel changes by at most 2 codes on an 8-bit scale. Cut frames and zero-luminance pairs are excluded. The statistic is the absolute frame-to-frame log2 luminance change, in stops. Smaller is steadier.

The project targets a 95th percentile below 0.10 stop. This is a short diagnostic with resizing before rendering and exact percentiles. The registered Row 20 test renders complete movies at native resolution before scaling and uses histogram percentiles. These measurements do not replace that release test.

| Clip | Frames | Pixel pairs | Default p95 | Adaptive p95 | Default p99 | Adaptive p99 |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| 01V | 0–23 | 14,456 | 0.0337 | 0.0415 | 0.0983 | 0.0652 |
| 02V | 0–23 | 19,796 | 0.0975 | 0.0765 | 0.1753 | 0.1424 |
| 03V | 0–23 | 25,088 | 0.3138 | 0.0774 | 0.4249 | 0.3052 |
| 04V | 0–23 | 227,897 | 0.0195 | 0.0195 | 0.0293 | 0.0282 |
| 07V | 0–23 | 1,033,477 | 0.0146 | 0.0147 | 0.0226 | 0.0223 |
| 09V | 0–23 | 985,724 | 0.0156 | 0.0137 | 0.0585 | 0.0243 |
| fire | 0–23 | 15,600 | 0.0624 | 0.0433 | 0.1302 | 0.1069 |
| Porch | 0–23 | 112,557 | 0.3116 | 0.0434 | 0.4053 | 0.0657 |
| testwindow | 0–23 | 984,755 | 0.0180 | 0.0182 | 0.0217 | 0.0220 |
| water | 0–23 | 322,643 | 0.2032 | 0.0572 | 0.3132 | 0.0822 |
| 03V | 48–63 | 10,980 | 0.3561 | 0.0745 | 0.4385 | 0.1125 |
| Porch | 48–63 | 88,542 | 0.2673 | 0.0342 | 0.3877 | 0.0579 |
| water | 48–63 | 180,340 | 0.2017 | 0.0599 | 0.3110 | 0.0827 |

The largest differences occur in Porch, water and 03V. In 03V occasional changes persist above 0.10 stop at the 99th percentile. The median behavior of all scene content cannot be inferred from this highlight-only metric. Intermediate trials on water measured 0.141 stop p95 with the gain limit alone and 0.057 with inferred color stabilization.

## Motion and transitions

An independent 60-frame 10-bit pattern included a static field, five hard cuts, a slow fade, a clipped rectangle moving eight pixels per frame, a local chroma switch and black. All three modes found the expected cuts at frames 5, 10, 26, 42 and 50. The first frame of each shot matched the static-hold-off comparison exactly. The static field stayed constant, the fade had zero reversals and the leading edge had zero pixel displacement error. The color switch had zero RGB code difference in its sampled interior. The fade differed by up to 0.0542 stop and motion by 0.0011 stop from the static-hold-off comparison. Black reached zero.

The internal package smoke test and 88 targeted native tests passed. The previous and current CLI produced identical decoded frames and cut lists in the two original modes for this pattern.

## Reproduction

Run from the repository root with FFmpeg, NumPy and the local D:/video clips. The CLI path below refers to the RC1 Release build. The test folder should be separate from the saved evidence.

```powershell
$cli = "build/rc1_app_audit/cli/Release/rudra-native.exe"
.venv/Scripts/python.exe tools/audit_1_5/temporal_quality.py $cli reports/rc1_app_audit/time-open --modes default adaptive
.venv/Scripts/python.exe tools/audit_1_5/temporal_quality.py $cli reports/rc1_app_audit/time-later --start 48 --frames 16 --clips water Porch 03V --modes default adaptive
.venv/Scripts/python.exe tools/audit_1_5/temporal_transitions.py $cli reports/rc1_app_audit/time-motion
```

Original JSON evidence is under reports/rc1_app_audit in pq-temporal (default), pq-temporal-rgb (final adaptive), pq-temporal-validation (later samples) and pq-temporal-packaged (transition tests). Intermediate adaptive trials in other folders are excluded.
