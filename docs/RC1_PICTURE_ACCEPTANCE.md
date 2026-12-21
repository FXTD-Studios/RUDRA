# RUDRA 1.5 RC1 picture acceptance

**Hold final picture approval.** The packaged CLI reproduced three development shadow failures. The experimental high-bitrate video encoder setting failed qualification. Keep the existing renderer and export defaults. No frozen or competitor clips were opened or scored. The checks below use existing development material and do not establish performance on unseen productions.

## G02 shadow stability

The [experimental native exporter](RC1_SHADOW_STABILITY.md) now matches the seven-scene correction reference exactly at 24 fps. This result applies only to the opt-in development CLI. The multi-rate gate remains open.

[Development registration, amendment 1](../configs/experiments/g02_dev48_1_5.json) specifies three failures and four controls. The original 96-clip development screen had 18 shadow passes, three failures and 75 clips without sufficient support. The subset below is diagnostic. It cannot estimate failure prevalence.

The internal RC1 CLI (SHA-256 `639f3de47cc64ce54408c20df3103337fb5f185b506a24218e2d926ca43762a5`) rendered 14 lossless RGB16 PQ masters from the same 48-frame 1280 × 720 moves at 24 fps. All seven 4:2:0 reruns reproduced the archived p95 and verdict in every band. The comparison changes only the source chroma sampling. The registered shadow limit is 0.10 stop.

| Scene | 4:2:0 p95 | 4:4:4 p95 | 4:4:4 result |
| --- | ---: | ---: | --- |
| Dry Cracked Lake | 0.151 | 0.080 | Pass |
| Moonless Golf | 0.960 | 0.362 | Fail |
| Syferfontein 18D Clear | 4.000 | 2.971 | Fail |
| Derelict Overpass | 0.032 | 0.032 | Pass |
| Kloofendal 48D Partly Cloudy | 0.055 | 0.046 | Pass |
| Winter Sky | 0.036 | 0.036 | Pass |
| Qwantani Sunset | 0.011 | 0.011 | Pass |

4.000 is the histogram ceiling. Chroma subsampling contributes to the changes, but full chroma resolution leaves two failures. Winter Sky also retained a clipped-band failure at 0.305 stop in both runs. The [ten-clip adaptive hold result](RC1_TEMPORAL_QUALITY.md) covers a different panel and bright-pixel metric.

### Brightness of the shadow changes

A second measurement reused the original shipped masters and the QA meter's eligible pixel pairs. It reproduced all three shadow p95 results. The last two columns refer only to pairs exceeding 0.10 stop.

| Scene | Eligible pairs | Above limit | Both frames below 0.01 nit | p95 absolute change in nits |
| --- | ---: | ---: | ---: | ---: |
| Dry Cracked Lake | 7,203 | 1,037 | 0 | 0.007068 |
| Moonless Golf | 18,082 | 5,940 | 5,933 | 0.000514 |
| Syferfontein | 1,652 | 758 | 751 | 0.000409 |

A large relative change can correspond to a small absolute change near black. Visibility is unverified. Keep all three failures. Investigate Dry Cracked Lake separately from the two near-black scenes. Test a proposed correction on 4:2:0 inputs with motion, cut, ramp and lag controls before considering a default change. Register the candidate before the 24, 30 and 60 fps panel. The one-time evaluation remains unused.

The [offline luma-guided trial](RC1_SHADOW_STABILITY.md) cleared two of three shadow failures. A second trial preserved exact black but left Syferfontein at 0.788 stop against the 0.10 limit. Both trials were rejected. The [decoder comparison](RC1_SHADOW_STABILITY.md#amendment-4--decoder-placement-and-interpolation) found no global interpolation setting that preserved both edge position and near-black detail. The [adaptive diagonal guard](RC1_SHADOW_STABILITY.md#amendment-5--adaptive-chroma-rejection-screen) also failed the SDR screen, increasing crossings from 2,686 to 2,768. The [one-frame trial](RC1_SHADOW_STABILITY.md#amendment-6--one-frame-chroma-reversals) reduced crossings but altered actual flashes and blinks and lost more faint samples. The [HDR reference comparison](RC1_SHADOW_STABILITY.md#amendment-7--comparison-with-hdr-reference-motion) found opposite-direction changes in 2,070 of 5,121 failing pairs with reference movement above 0.10 stop. The [matched-input trace](RC1_SHADOW_STABILITY.md#amendment-8--matched-420-and-444-inputs) found 927 of these pairs still reversed by more than 0.10 stop after 4:4:4 decoding with unchanged local RGB. The [cleanup comparison](RC1_SHADOW_STABILITY.md#amendment-9--cleanup-and-static-hold) isolated a dependency on debanding for 497 selected 4:2:0 reversals. Disabling it still failed the whole-clip gate. [Source black protection](RC1_SHADOW_STABILITY.md#amendment-10--source-black-protection) eliminated decoded black lift but left 466 reversals and reduced Syferfontein coverage by 10.35%. The [intermittent chroma trial](RC1_SHADOW_STABILITY.md#amendment-11--intermittent-near-black-chroma) preserved all eligible pairs and lowered Syferfontein to 0.297 stop. It still failed and dimmed real flash detail. [Amendment 15](RC1_SHADOW_STABILITY.md#amendment-15--restrict-the-smaller-step-to-a-crossing) subsequently passed the seven-clip offline screen and its synthetic controls, with 20 of 72 moving corners affected. The 18 standard lag checks passed but a separate near-black step stayed dim for 40 frames. This candidate was rejected. [Amendment 21](RC1_SHADOW_STABILITY.md#amendment-21-native-filter-verification) subsequently passed the development screen and lag checks. Its C++ core matched every reference pixel on all 336 frames. The opt-in native exporter matched all 336 frames. Full multi-rate qualification remains open.

## G03 delivery

The [registered five-second Meridian excerpts](../configs/experiments/g03_long_check_1_5.json) cover 60, 330 and 480 seconds at HD and UHD. I rechecked the 24 archived encodes against their saved input streams and score records. All decoded with FFmpeg error checking and matched the expected video tags, profile and frame counts. Each prepared source and its outputs contained 299 frames, one fewer than the planned 300. No frames were removed for scoring. The discrepancy is already present in the prepared sources.

| Setting | Within 0.10 stop | Within peak bitrate budget |
| --- | ---: | ---: |
| HDR10 default | 3/6 | 6/6 |
| HDR10 QP1 | 3/6 | 0/6 |
| HLG default | 2/6 | 6/6 |
| HLG QP1 | 2/6 | 1/6 |

Flicker values come from the saved development scores. Packet timing and one-second bitrate peaks were independently re-read and matched those scores. These were existing files, not new encodes from the latest binary. QP1 reached 757.19 Mbit/s on the first UHD HDR10 excerpt against a 160 Mbit/s budget. Keep QP1 experimental. Any capped encoder trial requires its own amendment. Recheck source preparation and the exact release build before final sign-off.

## Corrected 300-frame source preparation

The earlier 299-frame series is retained as historical evidence. At 60000/1001 fps, a duration cut after input seeking did not yield the registered count. The first archived HD excerpt began at 0.017 s. A separate check also found that forcing output-only BT.709 metadata on the untagged source altered decoded pixels. The corrected preparation assigns the known limited BT.709 interpretation before any scale operation, resets timestamps and takes 300 consecutive frames without duplication. That is 5.005 seconds of material.

All six corrected excerpts matched an independent extraction that seeks one second earlier. Every UHD frame matched direct YUV decode. Every HD frame matched same-matrix limited-range Lanczos scaling. All 1,800 frame hashes matched, and all packet times were within 0.501 ms of the expected cadence. FFprobe reports 19001/317 for the Matroska streams, so validation uses actual timestamps instead of requiring a particular fraction. The old 299 frames were not identical prefixes of these new clips. Do not combine the two series or transfer the archived scores.

The registered preparation, native and proxy checks use separate outputs. Proxy trials begin with an already quantized PQ16 master, with HLG reconstructed from that master. They isolate compression and dither behavior and cannot qualify the final native path. See [the registration](../configs/experiments/g03_long_check_1_5.json) and the local `reports/rc1_app_audit/g03-300-tagged/preparation.json`.

### Corrected HD native delivery

The original internal RC1 CLI rendered three new HD masters and six default HEVC exports. Each output decoded through all 300 frames with the correct timing, dimensions and expected tags. The two delivery formats used identical eligible pairs on each scene. Concurrent tests make these runs unsuitable for final performance claims.

| Start in seconds | Pairs | HDR10 p95 | HLG p95 | HDR10 peak Mbit/s | HLG peak Mbit/s |
|---|---:|---:|---:|---:|---:|
| 60 | 164,916,211 | 0.074 | 0.091 | 5.227 | 10.143 |
| 330 | 208,596,013 | 0.062 | 0.072 | 3.443 | 4.994 |
| 480 | 17,148,113 | 0.104 | 0.127 | 2.074 | 3.109 |

All six met the level 4.1 bitrate limit. The 480-second scene still failed both flicker checks. In the matched proxy comparison, fixing the dither phase produced 0.102 and 0.126 there. Adding capped slow CRF1 produced 0.128 and 0.134 despite peaks of 20.579 and 23.170 Mbit/s. Both candidates fail. Capped CRF1 is a separate trial from archived fixed QP1. No HEVC settings changed.

### Compression isolation on the 480-second HD scene

The independent scorer reproduced 17,148,113 pairs and the native scores in both transfers. Without dither or HEVC, the matched PQ16 proxy measured 0.036 stop in both 4:2:0 and 4:4:4 at 10 bits, and 0.010 at 16-bit 4:4:4. The same undithered 4:2:0 samples after medium CRF12 measured 0.103 in HDR10 and 0.126 in HLG. Capped slow CRF1 measured 0.127 and 0.132. Higher bitrate alone did not correct the temporal error.

The first raw NUT round trip lost transfer and primaries metadata. The validator rejected that encode. The repeat explicitly restored the labels with automatic conversion filters disabled. Only the tagged outputs were scored. The proxy omits native dynamic metadata and uses a reconstructed HLG signal. It supports a compression diagnosis only.

### Prediction, quantization and motion controls

All tests below use the same 300-frame HD scene at 480 seconds. Each transfer retained 17,148,113 eligible still pairs. The six lossy diagnostic settings failed the original flicker limit. Neither disabling B frames nor assigning more bits to dark regions proved sufficient.

| Trial | HDR10 p95 | HLG p95 | HDR10 peak Mbit/s | HLG peak Mbit/s |
|---|---:|---:|---:|---:|
| Equal frame-type offsets | 0.143 | 0.134 | 24.516 | 15.511 |
| Forward prediction | 0.153 | 0.150 | 25.014 | 16.552 |
| Forward with lossless coding units allowed | 0.153 | 0.149 | 25.058 | 16.598 |
| Capped CRF0 | 0.135 | 0.136 | 20.805 | 24.306 |
| Capped CRF0 with dark bias | 0.140 | 0.142 | 28.228 | 31.680 |
| Capped CRF0 with uniform quantization | 0.135 | 0.136 | 41.739 | 40.766 |
| Lossless diagnostic | 0.036 | 0.036 | 143.504 | 129.209 |

The lossless encodes reproduced all decoded YUV bytes by SHA-256 and matched the pre-encoder scores. Both exceeded 50 Mbit/s. The uniform capped trial lowered p95 motion error from 0.483 to 0.209 stop in HDR10 and 0.476 to 0.259 in HLG. These measurements use 20,640,041 pairs with master movement above 0.10 stop. Better motion reproduction did not translate into better still-pixel stability.

For native HLG, 725,448 out of 1,547,906 above-limit pairs fell in the 0.05 to under 0.10 nit band. The corresponding HDR10 count was 203,700 of 904,729. Per-band counts and frame indices are saved in `g03-300-tagged/*.bands.json`. These are encoded-signal measurements. They do not establish visibility on a calibrated display.

### Luma and chroma isolation

[Amendment 10](../configs/experiments/g03_long_check_1_5.json) used the plain CRF12 and bit-exact HEVC decodes of the same undithered input. Substituting decoded planes leaves the same 17,148,113 eligible pairs in every comparison. Both controls reproduced their prior scores.

| Decoded planes | HDR10 p95 (stop) | HLG p95 (stop) |
|---|---:|---:|
| CRF12 | 0.103 | 0.126 |
| Exact Y, CRF12 Cb/Cr | 0.036 | 0.037 |
| CRF12 Y, exact Cb/Cr | 0.103 | 0.126 |
| Exact Y and Cb/Cr | 0.036 | 0.036 |

The excess change on this dark HD excerpt follows the encoded luma plane. The substituted frames are diagnostic only. They do not demonstrate an encoder that meets the bitrate and motion requirements. Reproduce with `tools/g03/plane_check.py reports/rc1_app_audit/g03-300-tagged` using the project Python. See `m480_hd.*.planes.json` in that directory.

### Grain tuning rejected

Amendment 11 tested x265 grain tuning at medium CRF12 on the verified undithered feed. Both encodes signaled High tier level 4.1. Motion error fell to 0.349 stop in HDR10 and 0.406 in HLG, but still-pixel change increased in both. The trial fails at the original 0.10-stop limit.

| Transfer | Plain p95 | Grain p95 | Grain peak Mbit/s |
|---|---:|---:|---:|
| HDR10 | 0.103 | 0.180 | 13.226 |
| HLG | 0.126 | 0.174 | 9.623 |

See `tools/g03/grain_trial.py` and `g03-300-tagged/proxy/m480_hd.*_grain.json`. No production settings changed.

### Second HEVC encoder

Amendment 12 repeated the matched HD comparison on an RTX 4080 SUPER using NVENC P7 HQ. Round-tripping the P010 packing reproduced every 10-bit input code by SHA-256. Both settings signaled Main 10 High tier 4.1 and stayed under 50 Mbit/s. All four exceeded the 0.10-stop limit on the same 17,148,113 pairs, so none advanced to motion or metadata qualification.

| VBR quality | HDR10 p95 | HLG p95 | HDR10 peak Mbit/s | HLG peak Mbit/s |
|---|---:|---:|---:|---:|
| CQ10 | 0.111 | 0.126 | 13.561 | 13.061 |
| CQ1 | 0.105 | 0.123 | 13.576 | 13.140 |

See `tools/g03/nvenc_trial.py` and `g03-300-tagged/proxy/m480_hd.*_nv*.json`. This diagnostic does not qualify a hardware export route.

### Quantization and luma scaling

Amendment 14 failed preflight. The encoder rejected a negative minimum QP. A separate 320 × 180 synthetic run printed CQP −6 and terminated with Windows exit code −1073741819 before reporting frame averages. No such setting is used by the application. Amendment 15 was rejected when FFmpeg trace_headers flagged an out-of-range reference in the repeated 32 × 32 scaling matrix.

Amendment 16 used distinct inter and intra 32 × 32 luma scaling values. Both 300-frame streams passed header parsing and the Main 10 High tier level 4.1 checks. The same 17,148,113 still pairs and 20,640,041 motion pairs were measured in each transfer. Motion error and suppression improved over both controls. Still-pixel change exceeded 0.10 stop in both, so the candidate fails.

| Transfer | Still p95 (stop) | Motion error p95 (stop) | Suppressed pairs | Peak Mbit/s |
|---|---:|---:|---:|---:|
| HDR10 | 0.121 | 0.287 | 8,847,703 | 40.562 |
| HLG | 0.130 | 0.293 | 8,390,348 | 41.727 |

See `tools/g03/scaling_trial.py` and `g03-300-tagged/proxy/m480_hd.*_scale89.json`. The rejected header trace is saved as `m480_hd.hlg_scale8.mp4.trace`.

### Block coding, regional allocation and prediction

The following m480_hd diagnostics used the same verified undithered YUV input and retained 17,148,113 still pairs and 20,640,041 moving pairs in each transfer. All six High tier level 4.1 exports decoded with the expected timing and tags. All exceeded 0.10 stop.

| Trial | HDR10 / HLG still p95 | HDR10 / HLG motion error p95 | HDR10 / HLG peak Mbit/s |
|---|---|---|---|
| 17, RD6 with transform skip and lossless blocks enabled | 0.139 / 0.137 | 0.278 / 0.290 | 31.773 / 34.768 |
| 18, luma-selected regions | 0.119 / 0.136 | 0.235 / 0.279 | 42.074 / 41.503 |
| 19, restricted motion prediction | 0.123 / 0.136 | 0.502 / 0.489 | 2.868 / 4.568 |

Trial 17 verified both bitstream flags. They do not establish how many blocks used lossless coding. Trial 18 requested a quantization offset for 1,647 HDR10 and 1,630 HLG blocks. The candidate failed before the zero-offset comparison, so its results do not isolate the region effect. Trial 19 confirmed all six prediction parameters in each stream. It also exceeded the motion error of both controls.

See `tools/g03/{block_lossless,roi_trial,local_prediction}.py`, the shared checks in `paired_proxy.py`, and the `rd6cu`, `roi18` and `local19` reports in `g03-300-tagged/proxy`.

### Where luma changes occur

Amendment 20 reproduced the 299 frame-pair counts of the plain CRF12 control in each transfer. Of 886,992 HDR10 pairs above the limit, 776,666 (87.56%) had identical original 10-bit Y values. Only 5,663 had a fully unchanged 3 × 3 Y neighbourhood. For HLG the corresponding counts were 1,369,200 (92.79%) and 31,228 out of 1,475,660. In HLG, 695,099 violations involved a decoded Y change of just one code. The counts show that a detector requiring unchanged neighbours would miss most affected samples. See `tools/g03/luma_steps.py` and `m480_hd.*.luma_steps.json`.

Amendment 21 tested a one-code correction on small, isolated temporal reversals before medium CRF6. The first HLG output lost its transfer and primaries tags and was excluded. Explicit input labels with automatic conversions disabled fixed the tags. Both repeated 300-frame proxies signaled Main 10 High tier level 4.1 and retained 17,148,113 still pairs and 20,640,041 moving pairs.

| Transfer | Changed Y samples | Still p95 | Motion error p95 | Suppressed pairs | Peak Mbit/s |
|---|---:|---:|---:|---:|---:|
| HDR10 | 9,784,531 | 0.105 | 0.389 | 10,885,461 | 6.846 |
| HLG | 8,740,825 | 0.126 | 0.389 | 10,174,182 | 9.193 |

Both fail the still gate. The trial changed compression settings as well as input pixels, so the motion improvement cannot be attributed to the correction alone. No production change. See `tools/g03/reversal_trial.py` and `g03-300-tagged/proxy/m480_hd.*_reverse21_tagged.json`.

### Cost of exact luma

In amendment 13, medium x265 lossless with both chroma planes fixed to neutral code 512 still required 122.740 Mbit/s peak for HDR10 and 109.639 Mbit/s for HLG. The respective means were 76.785 and 69.286 Mbit/s. All 300 decoded Y planes in each file matched the original by SHA-256. Both averages already exceed the HD peak budget. Trading chroma fidelity for exact luma in this setting cannot meet that budget. This control measures one encoder configuration and is not a bound on other approaches. See `tools/g03/luma_cost.py` and `m480_hd.*.y_cost.json`.

### Completed native delivery comparison

All twelve default exports decoded 300 frames each and met the registered peak budgets. Seven passed the 0.10-stop flicker limit. Five failed, including both transfers at both sizes in the dark 480-second excerpt. These are the audited RC1 CLI results. The optional adaptive flash build has separate evidence.

| UHD start (s) | HDR10 p95 | HLG p95 | HDR10 peak Mbit/s | HLG peak Mbit/s |
|---|---:|---:|---:|---:|
| 60 | 0.086 | 0.101 | 25.476 | 59.721 |
| 330 | 0.064 | 0.075 | 11.107 | 32.721 |
| 480 | 0.113 | 0.131 | 6.289 | 8.989 |

All twelve MP4 files signal Main tier in their HEVC decoder configuration. The registered budget uses the High tier ceiling. Re-reading every MP4 and including the final frame in sliding one-second peaks reproduced the saved values (`delivery-recheck-12.json`). Neither this check nor the tier flag alone certifies decoder buffer conformance.

## Other limits

- [Clipped motion](HANDOFF_1_5_H54.md) remains a documented limitation. The offline stabilizer was never promoted.
- [Shot detection](G09_V07_2026-12-17.md) missed low-contrast edits. Prefer an edit list and verify any automatic boundaries.
- Locked-off real camera references and calibrated panel measurements remain unverified. The [LG display check](RC1_DISPLAY_VERIFICATION.md) establishes software output only.

## Local evidence

Under `reports/rc1_app_audit`, see `pq-acceptance-g02/summary.json`, the 14 per-render reports, `g02-detail.json` and `g03-verify.json`. G02 used `tools/t3/g02_dev48.py` functions render_one and score_one with the seven rows of `G:/datasets/g02_dev48_1_5/phase_a_manifest.jsonl`, the storage description from `G:/datasets/corpora/rudra_g02_dev48_1_5`, and variants shipped and yuv444_in. Reproduce the supplemental checks from the repository root with the project Python and FFmpeg on PATH.

```powershell
.venv/Scripts/python.exe tools/audit_1_5/shadow_detail.py G:/datasets/g02_dev48_1_5 reports/rc1_app_audit/g02-detail-repeat.json
.venv/Scripts/python.exe tools/audit_1_5/verify_g03.py G:/datasets/g03_long_1_5 reports/rc1_app_audit/g03-verify-repeat.json
```
