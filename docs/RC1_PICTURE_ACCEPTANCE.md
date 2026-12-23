# RUDRA 1.5 RC1 picture acceptance

**Final picture approval remains on hold for RC2.** The shadow correction and HEVC experiments are opt-in development work. The packaged defaults are unchanged. The tests use existing development material. No frozen or competitor clips were opened or scored. These results cannot establish performance on unseen productions or verify physical highlight separation on the LG.

## RC2 native development results (22 December 2026)

### G02 shadow stability

The [multi-rate report](RC1_SHADOW_STABILITY.md) covers 96 clips at 24, 30 and 60 fps. The patch corrected all nine measured failures. All 63 measurable comparisons across 21 distinct clips passed, with a worst p95 of 0.097 stop. The other 225 comparisons had insufficient shadow samples. The paired fitted PU21 check remains incomplete. Nine of 288 comparisons lack enough midtones in both arms for a valid fit. The supplemental absolute comparison cannot replace that check.

### G03 HEVC delivery

Three Meridian excerpts starting at 60, 330 and 480 seconds each cover 300 frames at 59.94 fps in HD and UHD, exported as HDR10 and HLG. The source is already compressed 8-bit Rec.709 4:2:0 SDR. These are repeated development comparisons on the same material used for tuning.

Build the native CLI with OpenCV and `-DRUDRA_EXPERIMENTAL_G03=ON` (off by default). Pass `--hevc-quality g03` explicitly. Only the dark UHD HLG test uses `--hevc-quality g03-dark`. The operator selects that profile. No filename, timestamp or automatic scene rule selects it in the exporter. The development pipeline applies a guarded luma correction to undithered 10-bit frames before x265 encoding. The HD HDR10 profile uses a temporal correction with a quiet-area guard after a noisy-detail test exposed a weakness in the earlier version.

In trials 77–78, 4×4 luma weight 9 reached 0.100 stop at 137.904 Mbit/s on the dark UHD HLG proxy. Weights 10 and 12 reached 0.101 and 0.102. Weight 9 passed at 330 seconds but regressed motion at 60 seconds. That limits the dark profile to separate evaluation. Trial 79 checked filter parity on the 300-frame UHD feed. The four native filter paths matched 108 generated sequences and rejected truncated input. Trial 80 checked short exports, AAC conversion, audio copy and default-output parity with RC2.

The original limits still apply. Still-region p95 must be at most 0.100 stop. One-second peak rates must stay within 50 Mbit/s for HD and 160 Mbit/s for UHD, at levels 4.1 and 5.1 respectively. Motion error, suppressed motion and each decoded plane's RMSE must be no worse than both matched controls. The audit also checks support, delivery tags, frame count, timing and decode QC.

**All 12 selected native exports passed.** The two dark HLG results sit exactly at the reported limit. This panel uses two manually selected profiles and several development builds. It does not qualify a single automatic preset.

| Size | Start (s) | Format | Baseline p95 | Selected p95 | Motion error p95 | Peak Mbit/s | Trial |
| --- | ---: | --- | ---: | ---: | ---: | ---: | ---: |
| HD | 60 | HDR10 | 0.074 | 0.073 | 0.307 | 29.235 | 82 |
| HD | 60 | HLG | 0.091 | 0.082 | 0.343 | 40.991 | 81 |
| HD | 330 | HDR10 | 0.062 | 0.056 | 0.320 | 16.114 | 82 |
| HD | 330 | HLG | 0.072 | 0.064 | 0.325 | 41.958 | 81 |
| HD | 480 | HDR10 | 0.104 | 0.096 | 0.360 | 9.273 | 82 |
| HD | 480 | HLG | 0.127 | 0.100 | 0.300 | 41.354 | 81 |
| UHD | 60 | HDR10 | 0.086 | 0.070 | 0.308 | 134.375 | 81 |
| UHD | 60 | HLG | 0.101 | 0.091 | 0.324 | 129.333 | 81 |
| UHD | 330 | HDR10 | 0.064 | 0.057 | 0.272 | 134.828 | 81 |
| UHD | 330 | HLG | 0.075 | 0.069 | 0.299 | 135.981 | 81 |
| UHD | 480 | HDR10 | 0.113 | 0.083 | 0.389 | 53.894 | 81 |
| UHD | 480 | HLG | 0.131 | 0.100 | 0.420 | 139.053 | 88 |

The three p95 columns are in stops. The baseline is the native control. All selected exports also passed the tagged control comparison. Trial 82 replaces the three HD HDR10 rows from trial 81. Trial 88 replaces only the dark UHD HLG row. Retain the earlier failed runs for comparison.

The first native dark UHD HLG export measured 0.101 stop. Serial encoding alone (83), positive chroma offsets with a smaller buffer (84), and a wider three-frame blend (85) also measured 0.101. Negative offsets (86) reached 0.102. Trial 87 replayed the filtered 84 feed with neutral chroma offsets, one frame thread, WPP off, a 145,000 kbit/s VBV rate and a 30,000 kbit buffer. Trial 88 reproduced that MP4 byte for byte from the original SDR excerpt using the clean development CLI. The two-code blend span remains in effect. The larger buffer allows short bursts within the measured peak limit.

Use [native_validation.py](../tools/g03/native_validation.py) with the registered sources, masters and controls in the panel root, the development CLI, a scratch directory and the size. Specify the series, format and start from the table. Add `--dark` only for trial 88. Use an empty output location for reruns. The [panel audit](../tools/g03/native_panel.py) reads the retained movies, QC reports and scores, checks the delivery properties and paired verdicts, and records SHA-256 hashes. The local result is `reports/rc1_app_audit/g03-300-tagged/panel88.json`.

## Earlier G02 shadow stability checks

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

### RC2 delivery follow-up on the 480-second HD excerpt

These are 300-frame proxy encodes using the same verified undithered input, with 17,148,113 eligible still pairs and 20,640,041 moving pairs per transfer. All entries below use medium CRF4 with 38,000/10,000 kbit VBV. None qualifies for default use. In amendment 22, the first stream left deblocking enabled and was excluded before scoring. The corrected stream verified all five bitstream flags.

| Amendment | HDR10 still p95 | HLG still p95 | Observation |
|---|---:|---:|---|
| 25, unfiltered control | 0.119 | 0.131 | Matched encoder settings |
| 22, 4 × 4 transforms | 0.114 | 0.127 | Both exceed the limit |
| 23, five-frame average | 0.094 | 0.122 | Erased one- and two-code flashes |
| 24, 3 × 3 motion check | 0.105 | 0.125 | Lost 480 mixed-motion samples |
| 26, 7 × 7 motion check | 0.095 | 0.119 | Lost 1,088 mixed-motion samples |
| 28, protect coherent 2 × 2 changes | 0.096 | 0.120 | Preserved all 8,160 mixed-motion samples |

The [mixed-motion fixture](../tools/g03/mixed_motion.py) places moving or pulsing bright and dark squares side by side. Before encoding, amendment 28 left every tested signal pixel unchanged and produced zero ghosts. The original single-direction flash and step tests also passed. This does not establish that every real flash or texture survives compression.

The [guarded filter](../tools/g03/coherent_trial.py) delivered 9.250 and 11.725 Mbit/s peak for HDR10 and HLG respectively. Motion error p95 was 0.360 and 0.372 stop. Suppressed pairs numbered 10,894,980 and 10,390,484. These counts improve on native and plain CRF12 but exceed the matched CRF4 control (10,345,259 and 9,655,306). Luma RMSE was 1.1636 and 0.8606 codes versus 1.1655 and 0.8597 for matched CRF4. All three planes had lower RMSE than native and plain CRF12. HLG remains over 0.10 stop. The following checks extend this HDR10 result to the other two HD excerpts.

The paired reports are under `reports/rc1_app_audit/g03-300-tagged`, including `m480_hd.*.rmse28.json` and `proxy/m480_hd.*_coherent28.json`. The pre-encode checks are in `build/rc2/mixed-motion.json` and `build/rc2/mixed-motion28.json`.

### Longer HLG window

[Trial 31](../tools/g03/deep_trial.py) required six of eight neighboring frames below luma code 110, including three of the four nearest. It retained all 8,160 synthetic signal samples across both transfer fixtures with no ghosts. The 300-frame HD HLG encode at 480 seconds still measured 0.120 stop p95 against the 0.100 limit. Motion error was 0.368 stop, with 10,314,278 suppressed samples out of 20,640,041 and a peak of 12.408 Mbit/s. Reject the longer window. It doubled the temporal radius without improving flicker. See `proxy/m480_hd.hlg_deep31.json`.

The development frame iterator accepts explicit cut positions and passes short shots through unchanged. Unit tests cover both radii. The excerpt runs used no supplied cuts. Automatic detection and native integration remain separate checks.

### HLG precision and spatial support

These HD development comparisons use the same 300 frames at 480 seconds, the same eligibility masks and the original 0.100-stop limit. Trial 32 used 4×4 transforms, explicit luma scaling weights of 4 intra and 5 inter, transform skip enabled, disabled deblocking and SAO, and capped medium CRF4. The HEVC headers confirm the transform limits and scaling list signaling. Trial 33 generated 1,488 ghost samples across both transfers and stopped before encoding. Trial 34 allowed spatial averaging only where at least two accepted neighbors differed. Trial 35 widened the admitted range. Trial 36 pooled accepted temporal samples over 5×5 regions below code 100 with at least one accepted difference.

| HLG variant | Flicker p95 | Motion error p95 | Suppressed moving pairs | Peak Mbit/s |
|---|---:|---:|---:|---:|
| 32 precise encoding only | 0.123 | 0.298 | 8,803,913 | 39.058 |
| 34 spatial, standard CRF4 | 0.118 | 0.371 | 10,440,948 | 11.920 |
| 34 spatial, fine | 0.109 | 0.310 | 9,820,844 | 35.403 |
| 35 expanded, fine | 0.109 | 0.312 | 9,891,524 | 35.311 |
| 36 pooled, fine | 0.108 | 0.308 | 9,819,971 | 35.469 |

All five failed flicker. The three filtered fine encodes improved all three plane errors against native and plain CRF12 on the identical undithered reference. The pooled encode measured 0.620 / 0.360 / 0.299 codes Y / Cb / Cr RMS. See `m480_hd.hlg.rmse-spatial34fine-spatial35fine-spatial36fine.json` in the tagged series. Lower RMS alone does not establish preservation of fine moving texture.

### HLG HD dark-scene proxy pass and detail regression

The first HD pass on the 480-second HLG excerpt was trial 47 at CRF2. Of 17,148,113 eligible still pairs, 845,165 exceeded 0.100 stops (4.93%). Motion error p95 was 0.299 stops and 9,848,289 of 20,640,041 moving pairs were suppressed. Y / Cb / Cr error measured 0.595 / 0.335 / 0.281 codes RMS against the undithered reference, below both controls. Peak bitrate was 41.411 Mbit/s. This is a development proxy on the same scene used for tuning.

| HD HLG experiment | p95 stops | Peak Mbit/s |
|---|---:|---:|
| 38, 7×7 pooling below code 110 | 0.106 | 34.730 |
| 39, increased compression in 1,017 dark blocks / matched control | 0.114 / 0.108 | 31.952 / 37.145 |
| 40, decreased compression / matched control | 0.108 / 0.105 | 41.185 / 36.176 |
| 41, include areas with nearby changes | 0.105 | 34.823 |
| 42, 9×9 support with one qualifying neighbor | 0.104 | 34.050 |
| 43, deblocking offsets +6 / +6 | 0.104 | 34.067 |
| 44, forward prediction without B frames | 0.121 | 41.626 |
| 46, eight fixed B frames with deblocking | 0.112 | 29.888 |
| 47, adaptive B frames, deblocking and CRF2 / CRF6 | 0.100 / 0.108 | 41.411 / 24.926 |

Trial 42 applies the 9×9 average only in near-black regions spanning at most 16 luma codes. It requires a nonzero accepted difference at the pixel or at least 16 accepted differences in the footprint. The change is limited to three codes there. Larger areas and a single qualifying neighbor can still soften texture in noisy footage. Review real moving details before adoption. The 8,160 synthetic mixed-motion samples passed before encoding. The clean fixtures do not measure this risk.

See [spatial trials](../tools/g03/spatial_trial.py), [regional checks](../tools/g03/shadow_roi.py) and [prediction trials](../tools/g03/prediction_trial.py). The passing evidence is in `proxy/m480_hd.hlg_rate47c2.json` and `m480_hd.hlg.rmse-rate47c2.json`. Trials 46 and 47 use the same cached filtered frames. Trial 48 builds a fresh feed from the PQ16 master.

Trial 49 obtained the same p95 of 0.100 at CRF0 and CRF1. Their peak rates were 41.364 and 41.296 Mbit/s. Trial 48 passed the 60-second HD proxy at 0.082 stops. **Withhold this filter.** [Trial 50](../tools/g03/noisy_detail.py) revealed signal loss before compression on backgrounds with independent ±1 luma noise. The clean test missed that loss. The test compares a five-frame sequence containing paired dark and light squares with the identical background without squares. Gain is the projection of the output difference on the added signal divided by signal energy. Across the 24 conditions and 12 noise realizations per condition, the average gains at amplitudes 1, 2 and 5 were 0.068, 0.251 and 0.639. Both one- and two-code moving signals vanished at sizes 2 and 4 pixels.

[Guard trials](../tools/g03/guard_trial.py) bypass processing in quiet areas. Three or two quiet frames within the five-frame window missed moving features. A single quiet frame in the local 5×5 footprint preserved clean and noisy signals but flicker was 0.102. Using the median quiet mask over 5×5 centers preserved the fixtures at 0.101. Both exceeded the limit. These synthetic checks cannot establish retention on unseen textures or real camera footage.

### Guarded HLG development result

Trial 55 bypasses filtering when at least 65 of the 81 nearby positions had a quiet 5×5 footprint in any of the five frames. A footprint is quiet when its local luma span is at most two codes. The new guard passed the clean and ±1 noise diagnostic without changing the measured signal or surrounding pixels. Trials 55 and 56 passed the three HD development excerpts with the same filter and capped CRF2. The 480-second excerpt served for tuning. These results do not qualify UHD or enable a preset.

| HD start (s) | Native p95 | Guarded p95 | Motion error p95 | Peak Mbit/s |
|---|---:|---:|---:|---:|
| 60 | 0.091 | 0.082 | 0.342 | 41.384 |
| 330 | 0.072 | 0.063 | 0.323 | 41.547 |
| 480 | 0.127 | 0.100 | 0.300 | 41.342 |

The dark excerpt passed by only 1,505 pairs below the maximum whole-number count. See `guard55/m060_hd.json`, `guard55/m330_hd.json`, `proxy/uniform55-detail.json`, `proxy/m480_hd.hlg_uniform55.json` and `m480_hd.hlg.rmse-uniform55.json`.

The [standalone C++ prototype](../tools/g03/native/compare.cpp) uses one shot per process. The [comparison](../tools/g03/check_native.py) passed 27 generated sequences, rejected truncated input and matched every byte of the 300 filtered frames (1,866,240,000 bytes). This verifies the YUV filter only. The application still uses its existing renderer, dither, spool and HEVC settings.

* Trial 58 reproduced the pre-encode hash but multithreaded x265 produced a different decoded hash. Its independent score still passed at 0.100 stops and 41.231 Mbit/s peak.
* Trial 59 used one frame thread with WPP off. Two encodes decoded identically, with 0.100 stops, motion error 0.299 stops and 41.318 Mbit/s peak. Throughput remains unverified. See `proxy/native57.json`, `proxy/m480_hd.hlg_native58.score.json`, `proxy/m480_hd.hlg_serial59a.json` and `proxy/m480_hd.hlg_serial59c.json`.

### UHD HDR10 follow-up

The 480-second UHD trial 30 increased flicker from 0.113 to 0.132 stops, despite reducing motion error from 0.493 to 0.392 stops, improving all plane errors and meeting the 160 Mbit/s ceiling with 37.337 Mbit/s peak. Over-limit pairs at 0.05 to 0.1 nits rose from 963,305 to 1,907,551. Reject the HD candidate for general use. See `uhd30/m480_uhd.json`. The 60-second excerpt passed at 0.085 stops with motion error 0.297 stops.

Trial 37 on the 480-second excerpt paired the guarded spatial filter with the fine encoder. Flicker rose to 0.133 stops despite motion error dropping to 0.314 stops and lower RMS errors on every plane. Peak bitrate was 136.062 Mbit/s. Reject this variant. See `uhd37/m480_uhd.json`. Trial 45 with a PQ-specific filter and standard medium CRF9 measured 0.110 stops at 12.413 Mbit/s peak. Motion error was 0.461 stops and the only paired failure was flicker. The guarded slow preset in trial 54 measured 0.111 stops, also failing. The 330-second excerpt in trial 30 passed with 0.062 stops. For HLG, trial 48 at 480 seconds measured 0.119 stops against native 0.131. It still failed flicker.

### UHD HDR10 development result

Trial 60 increased the admissible luma difference from 5 to 10 codes in the five-frame window. The 9×9 average below PQ code 220 requires a local span of at most 32 codes. Its correction is limited to six codes. The quiet-region bypass from 55 remains active. The 480-second test still suppressed too much motion at CRF9, 6, 4 and 2. At medium CRF0 with VBV 120000/32000 kbit and High tier level 5.1, the same filter passed all three development comparisons. The bitrate cost is substantial.

| UHD start (s) | Native p95 | Guarded p95 | Motion error p95 | Native peak Mbit/s | Guarded peak Mbit/s |
|---|---:|---:|---:|---:|---:|
| 60 | 0.086 | 0.070 | 0.308 | 25.476 | 135.051 |
| 330 | 0.064 | 0.057 | 0.272 | 11.107 | 134.654 |
| 480 | 0.113 | 0.083 | 0.388 | 6.289 | 56.205 |

[Trials 63 and 66](../tools/g03/uhd_precision.py) checked the saved native p95 and support, remeasured the reference plane errors against both controls, then scored each candidate over all 300 frames. The dark result suppressed 56,491,001 moving pairs against 56,968,129 in the stricter control. Evidence is in `pq63/m480_uhd.c0.json`, `pq66/m060_uhd.c0.json` and `pq66/m330_uhd.c0.json`.

For trial 70, the native prototype reproduced the 224,466,565 changed luma samples and matched all 7,464,960,000 bytes of the filtered UHD input including chroma. See `proxy/native70.json`. The prototype does not establish end-to-end application parity.

### UHD HLG development comparisons

Trial 48 reduced the 60-second p95 to 0.087 but increased motion suppression and Cr RMS error. The 330-second test passed at 0.066. Trial 65 used the uniform-area guard with standard transforms. The 60-second excerpt passed at CRF4 (0.091 stops, 129.106 Mbit/s peak) and CRF8 (0.094, 113.420 Mbit/s). Trial 68 at CRF4 passed at 330 seconds with 0.069 stops and 135.963 Mbit/s peak. It still failed at 480 seconds with 0.121 stops.

The 480-second HLG trials 60, 62 and 64 explored low-light spatial smoothing. The best measured p95 was 0.107. The single-code hold in 67 yielded 0.109 and the centered average in 69 yielded 0.111. The 0.100 limit is unchanged. See `large60hlg`, `dark62`, `hlg64`, `hlg65`, `hlg67`, `hlg68` and `hlg69` under the tagged series.

For the 480-second UHD HLG case, tests 71 and 72 measured 0.107 and 0.111. Trial 73 used a three-frame blend for small changes and measured 0.107. The separate [raw diagnostic](../tools/g03/raw_diagnostic.py) measured 0.081 stops before encoding and reproduced both support counts. Compression raised the over-limit count from 1,992,833 to 3,507,662. Trial 75 changed 4×4 luma weights to 3 and 2 with a 140000/16000 kbit buffer configuration, giving 0.109 and 0.111 stops. At CRF0, trial 76 obtained 0.103 with weight 6 and 0.101 with weight 8. Both failed. No changes to the limit or eligibility were made.

### HDR10 validation across HD excerpts

The unchanged amendment 28 correction passed the three HD proxy comparisons. Each export contained all 300 frames with the registered timing, Main 10 High tier level 4.1 and HDR10 colour tags. Relative to both native and plain CRF12 controls, each candidate retained support, reduced motion error and suppression, and reduced Y, Cb and Cr RMSE against the undithered reference. There is a size cost. On the 60-second excerpt, the one-second peak increased from 5.227 to 29.188 Mbit/s.

| Start (s) | Eligible pairs | Native p95 | Candidate p95 | Motion error p95 | Peak Mbit/s |
|---:|---:|---:|---:|---:|---:|
| 60 | 164,916,211 | 0.074 | 0.073 | 0.307 | 29.188 |
| 330 | 208,596,013 | 0.062 | 0.056 | 0.320 | 16.065 |
| 480 | 17,148,113 | 0.104 | 0.096 | 0.360 | 9.250 |

The [follow-up script](../tools/g03/hd_followup.py) uses the decoded RGB16 PQ reference. The 60- and 330-second results are under `reports/rc1_app_audit/g03-300-tagged/hd29`. This experiment leaves the native exporter unchanged. UHD, the native path including metadata, performance, and the separate HLG issue remain open.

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
