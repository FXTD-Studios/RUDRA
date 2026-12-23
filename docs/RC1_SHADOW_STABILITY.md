# RC1 shadow stability experiment

**Hold production adoption.** Amendment 21 passed the seven-scene development checks, synthetic controls and offline lag checks. Its native C++ filter reproduced the reference on all 336 frames. The opt-in CLI exporter also reproduced all 336 frames. Multi-rate qualification remains open. Renderer defaults are unchanged.

## Native export verification, 21 December 2026

Amendment 22 adds `--shadow-filter patch` for limited-range BT.709 yuv420p Rec.709 SDR to PQ or HLG. It reads original luma alongside RGB, retains two frames of lookahead, and flushes at cuts, shot changes and EOF. Corrected PQ values feed display-light metadata and HLG before delivery dither. Sidecar exposure flicker still measures the pre-master picture. Use decoded output for qualification. This experimental path adds decoding, buffering and latency.

The development CLI SHA-256 was `fa8fb7557212c32edaecfc77b3096fbbfd77e36470506a63a116158cf8b6108c`. All 309,657,600 decoded RGB pixels matched the amendment 21 oracle, including the black mask. Cuts and shadow p95 matched. Dry Cracked Lake, Moonless Golf and Syferfontein measured 0.061, 0.061 and 0.097 stop. The four controls measured 0.032, 0.058, 0.035 and 0.011. The intermittent sample count in the report covers one branch of the filter.

The short nine-frame fixture includes one-, two- and three-frame shots. Baseline and rebuilt default decoded frames and frame reports matched in FFV1 RGB16, HDR10 and HLG. Patch mode preserved frame order, cuts and transfer tags and rejected full-range input. The flat fixture exercises boundaries and signaling only. The 53 targeted native tests passed. Evidence is in `reports/rc1_app_audit/g02-export` under `panel/export-parity.json`, `smoke2/smoke.json` and `native.log`.

Amendment 23 uses the same binary for both paths. Each multi-rate input must match every decoded 4:2:0 byte of the corresponding 24 fps development input. Results are checkpointed in `G:/datasets/g02_phase_b_patch22`. A failed batch stops the run and leaves remaining scenes untested.

### First three multi-rate batches

The three previously failing scenes passed all individual checks at 24, 30 and 60 fps. The measured pairs per rate were identical before and after correction. This is an interim result on selected development clips. The full panel and aggregate PU21 checks are still required.

| Scene | Shipped p95 at 24 / 30 / 60 fps | Patch p95 at all three rates | Pairs per rate |
|---|---|---:|---:|
| Dry Cracked Lake | 0.151 / 0.144 / 0.130 | 0.061 | 7,203 |
| Moonless Golf | 0.960 / 0.961 / 0.961 | 0.061 | 18,082 |
| Syferfontein | 4.000 / 4.000 / 4.000 | 0.097 | 1,652 |

### RC2 follow-up on missing measurements

The diagnostic continuation finished 288 unique comparisons over 96 development clips at 24, 30 and 60 fps. Twenty-one distinct clips had measurable shadows, exceeding the registered minimum of 20. The nine originally failing measurements passed with the patch. No previously measurable shadow comparison lost coverage.

| Phase B shadow band | Passed | Failed | Not measured | Worst measured p95 (stops) |
|---|---:|---:|---:|---:|
| Default | 54 | 9 | 225 | 4.000 |
| Patch | 63 | 0 | 225 | 0.097 |

The only recorded paired failures were the nine bilateral missing fits below. All nine also lacked measurable shadow support. The 279 complete comparisons had mean fitted PU21 changes of −0.00000017 dB at −3 EV and −0.00000783 dB at +3 EV. Those means exclude missing values and cannot certify the original all-row condition. See `G:/datasets/g02_phase_b_patch22/diagnostic.json` and the per-rate result files. The diagnostic job exited with the expected nonzero status and the opt-in patch remains off by default.

The registered Phase B stopped after 33 comparisons. On Approaching Storm (1000–1047), neither arm produced a fitted PU21 score at any of the three rates. The diagnostic continuation subsequently found the same gap on Bloem Hill and Plains Sunset (both 1000–1047). The exposure fit requires 50 usable midtone samples in a frame. The maximum was 21 for Approaching Storm, zero for Bloem Hill and one for Plains Sunset.

The [independent comparison](../tools/audit_1_5/shadow_absolute.py) decoded both arms again, verified the prior hashes and compared 48 RGB16 frames per rate and scene. Every pair was identical, covering 432 frame pairs across nine comparisons. Both arms therefore also give the same absolute PU21 scores at –3 and +3 EV using physical nits and the corpus diffuse white of 203 nits. These supplemental values are recorded in `build/rc2/absolute-pu-nine.json`. The fitted scores remain unavailable. The diagnostic continuation preserves all failures and cannot grant release approval.

## What causes the instability?

The [seven-clip comparison](RC1_PICTURE_ACCEPTANCE.md) showed that a full-resolution chroma input did not clear two failures. The old three-frame filter requires exactly matching decoded RGB and excludes very low codes. The archived cleanup-off and static-hold-off variants also failed on all three scenes.

On the original 4:2:0 development masters, the 8-bit source luma plane was unchanged across every contributing pixel of all 7,735 above-limit shadow pairs in the three failing clips. Only 1,335 of those pairs had identical decoded RGB throughout the sampled area. These measurements use the original registered still-pixel selection, so they do not imply that luma is a reliable motion detector for arbitrary footage.

## Test

[Amendment 2](../configs/experiments/g02_dev48_1_5.json) was recorded before this offline run. The test limits a pixel's change to 0.06 stop relative to its previous corrected luminance when the luma code stays fixed, maximum decoded RGB remains below 64/255 and no channel changes by more than 3/255. It preserves current chromaticity before quantization and releases at black, cuts and failed conditions. Only decoded inputs, shot boundaries and lossless master samples feed the correction. Original images and HDR references are for scoring.

Seven 48-frame clips at 1280 × 720 and 24 fps. The registered 960-pixel-wide analysis and p95 threshold are unchanged.

| Scene | Baseline p95 | Trial p95 | Eligible pairs in both |
| --- | ---: | ---: | ---: |
| Dry Cracked Lake | 0.151 | 0.061 | 7,203 |
| Moonless Golf | 0.960 | 0.061 | 18,082 |
| Syferfontein 18D Clear | 4.000 | 1.401 | 1,652 |
| Derelict Overpass | 0.032 | 0.032 | 17,645 |
| Kloofendal | 0.055 | 0.058 | 1,702,883 |
| Winter Sky | 0.036 | 0.035 | 17,993 |
| Qwantani Sunset | 0.011 | 0.011 | 1,900 |

4.000 is the histogram ceiling. All seven baseline band percentiles matched the prior RC1 scores. Cut lists and eligible pair counts stayed identical. No additional band failed. The largest increase in shadow motion error was 0.00793 stop or less. Mean PU21 losses were below 0.000003 dB at both exposures. These results do not override a failed shadow check.

## Remaining failure

Of 1,652 Syferfontein pairs, 185 still exceeded 0.10 stop. All 185 were below 0.01 nit in both frames. In 160, at least one contributing full-resolution HDR pixel crossed between zero and positive luminance. In 180, every contributing source luma code was at or below limited-range black (16). The counts overlap. This does not establish physical visibility. The next experiment should isolate the effect of chroma reconstruction at the black boundary using controlled neutral and colored fades with a reference. A longer hold could retain a light after it disappears.

Three small tests covered release, reset, black, color ratios, ramps and reversals. The full 18 lag controls, multi-rate panel and frozen benchmark were not run because the candidate failed the initial rejection screen. Original failures remain open.

## Amendment 3 — preserve exact black

**Rejected.** A replay of amendment 2 found a decoded RGB crossing between black and positive light in 155 of the 185 above-limit pairs. The first local trial stopped at Moonless Golf frame 1 because the amendment 2 limiter could round a positive pixel to black. Amendment 3 now restores the original pixel in that case. The old amendment 2 path remains available to reproduce its scores.

At unchanged Y=16 and decoded peaks up to 3/255 in both frames, the trial adjusts light across overlapping 2×2 blocks containing a crossing. Both sums must be positive. Three updates aim for a 0.06-stop step with additional gain limited to 0.5–2×. The rerun verified identical black masks on all 336 frames and unchanged shadow sample counts and cut lists.

| Clip | Amendment 2 p95 | Amendment 3 p95 |
|---|---:|---:|
| Dry Cracked Lake | 0.061 | 0.061 |
| Moonless Golf | 0.061 | 0.062 |
| Syferfontein | 1.401 | 0.788 |
| Derelict Overpass | 0.032 | 0.032 |
| Kloofendal | 0.058 | 0.058 |
| Winter Sky | 0.035 | 0.035 |
| Qwantani Sunset | 0.011 | 0.011 |

Syferfontein's p95 fell, but the count above 0.10 stop rose from 185 to 204 of 1,652 (12.35%). All 204 were below 0.01 nit in both frames. Of these, 151 included a decoded RGB crossing and 150 included an HDR crossing. These groups overlap. No other screen check failed. Seven unit tests passed, including moving colored points, gain limits and PQ rounding. Full lag controls and the frozen benchmark remain untouched.

### Controlled decoder check

A 64×32 limited-range BT.709 pattern held Y at 16 and Cr at 128. Only the right half changed Cb from 128 through 131 and back. The G02 decode path left the neutral left half black with 4:4:4. With centered 4:2:0, 32 pixels there became positive at each nonneutral step. Peak RGB16 codes were 0, 136, 271, 407, 271, 136, 0. This demonstrates a possible input contribution. It does not establish that all scene failures originate there.

Next isolate chroma siting and interpolation on matched neutral and colored moving edges with known reference values before testing another temporal correction. Reject any variant that erases real near-black color or shifts edge positions.

## Amendment 4 — decoder placement and interpolation

**Keep the decoder unchanged.** FFmpeg 8.1.2 reported unspecified chroma location on both 4:2:0 inputs. Automatic decoding matched explicit left bilinear byte for byte on the synthetic sequence. This observation does not identify the original sampling grid.

We encoded 64×64 moving edges through the development scale and FFV1 settings. The reference was RGB black against gray (4) or a single primary (4 or 8), moving one pixel per frame on both axes and reversing. All 62 neutral profiles passed with no displaced edges, leakage or loss. The 4:4:4 control also passed all 372 colored profiles. Shifts count profiles where the first half-height primary sample missed the source edge. Leakage counts any positive RGB16 in a black position along the center scanline. No filter turned a colored foreground sample fully black on these synthetic edges.

| Decode | Color shifts | Scanline leaks | Scene black lifted | Scene faint lost | Stable crossings | Faint RGB MAE |
|---|---:|---:|---:|---:|---:|---:|
| Auto / left bilinear | 46 | 552 | 7,735 | 20,248 | 2,686 | 0.5844 |
| Center bilinear | 0 | 552 | 9,361 | 14,443 | 2,622 | 0.5468 |
| Left point | 124 | 366 | 3,755 | 37,142 | 2,213 | 0.7499 |
| Center point | 60 | 180 | 2,618 | 39,732 | 1,886 | 0.6033 |
| Left bicubic | 46 | 1,110 | 14,417 | 4,647 | 977 | 0.5515 |
| Center bicubic | 0 | 1,296 | 15,659 | 817 | 224 | 0.4905 |

Scene columns compare all 48 Syferfontein SDR frames with their original PNGs. There were 15,899 black pixel samples, 1,211,956 faint samples with peak RGB codes 1–8 and 47,034 consecutive faint pairs with identical source RGB. Crossings count transitions through zero on those pairs. MAE is in 8-bit RGB codes. These counts do not measure HDR flicker or physical visibility.

Of 6,832 encoded 2×2 blocks with four Y values of 16 and Cb/Cr of 128, only 967 were entirely black in the PNGs. The other 5,865 contained faint detail, including 2,956 containing both black and faint pixels. Those six codes alone cannot distinguish the originals. A blanket black clamp would erase detail. Center bicubic reduced crossings while lifting nearly every black sample. No alternative cleared all checks.

Next compare consecutive identical source RGB pairs with their encoded chroma neighborhoods to separate changes in the shared sample from changes introduced by adjacent samples. Keep any proposed correction offline until it passes the edge checks and the registered HDR screen.

## Amendment 5 — adaptive chroma rejection screen

**Rejected on black leakage and crossings.** The previous decoder comparisons reproduced exactly. This offline trial changes no renderer settings.

For the 47,034 identical faint RGB pairs, the encoded Y value never changed. Under the left bilinear sampling grid, the containing 2×2 block and its contributing neighbors changed as follows. A change means either Cb or Cr differed between frames.

| Changed chroma samples | Pairs | Decoded zero crossings |
|---|---:|---:|
| None | 8,873 | 0 |
| Containing block only | 4,759 | 645 |
| Neighbors only | 18,053 | 1,707 |
| Both | 15,349 | 334 |

The trial used centered bilinear interpolation. At Y=16, it suppressed a single code of diagonal chroma when the containing block and both adjacent samples were neutral. It used no previous frame or source PNG. All 62 neutral and 372 colored scanlines retained the foreground and edge position. There were 552 lifted black samples on colored scanlines, matching automatic decoding. Straight edges alone do not exercise the diagonal guard. Three unit tests also checked diagonal positions, protected samples and image boundaries.

| Syferfontein SDR | Black lifted | Faint lost | Stable crossings | Faint RGB MAE |
|---|---:|---:|---:|---:|
| Automatic | 7,735 | 20,248 | 2,686 | 0.5844 |
| Centered bilinear | 9,361 | 14,443 | 2,622 | 0.5468 |
| Centered with diagonal guard | 8,533 | 17,397 | 2,768 | 0.5469 |

Relative to centered bilinear alone, the guard removed 828 false positives at black but erased 2,954 additional faint samples. No HDR test or frozen evaluation followed. Before testing temporal reconstruction, measure how often a neighbor-only change reverses after one frame and include genuine single-frame colored flashes and moving corners as controls.

## Amendment 6 — one-frame chroma reversals

**Rejected.** Using the original left bilinear footprint, 1,669 of the 1,707 neighbor-only crossings had a following frame. In 117 cases all contributing chroma samples returned to their initial values. Only 47 also had identical source RGB across the three frames. Six of these were momentary drops to decoded black. The other 41 were momentary rises from decoded black.

The offline trial used the original decoded frames with one frame of lookahead. It replaced a transient zero-status change only at constant Y=16 with matching RGB and chroma on either side, unchanged containing chroma and a single one-code excursion in the contributing neighbors. It skipped cut boundaries and used no corrected history. The PNGs were used only for evaluation.

| Syferfontein SDR | Black lifted | Faint lost | Stable crossings | Faint RGB MAE |
|---|---:|---:|---:|---:|
| Automatic | 7,735 | 20,248 | 2,686 | 0.584417 |
| Temporal | 7,688 | 20,357 | 2,546 | 0.584427 |

Of 208 modified pixel samples, 157 had changing source RGB within the three-frame window. The crossing count is pair-based and includes either side of a correction. Its decrease alone does not establish that detail was restored.

Each synthetic family used 72 three-frame clips spanning RGB primaries, levels 2/4/8, four sizes and two offsets. Corner motion was unchanged. For both flashes and blinks, 35 clips changed with 408 modified pixels per family, including 32 within the actual square in each family. The guard can suppress a real flash or fill a real blink. All 13 shadow unit tests passed. No HDR run or production change followed.

Next trace the failing HDR area samples back to original RGB and the HDR reference to measure which fluctuations exceed reference motion before attempting further filtering. Keep the registered score and thresholds unchanged.

## Amendment 7 — comparison with HDR reference motion

**Release hold unchanged.** The original three 24 fps development masters reproduced their registered shadow p95 values and 7,735 above-limit pairs. The scorer selected identical SDR regions at full resolution and compared positive output luminances on its 960-wide grid. For the same frame pairs and locations, the diagnostic decoded co-timed HDR frames using the corpus storage metadata, converted linear Rec.709 to Rec.2020 luminance as in G02, then area-resized that luminance before taking signed log2 differences. All sampled reference luminances were positive.

| Clip | Above limit | Reference ≤0.10 | Reference >0.10 | Opposite while moving | Signed steps agree within 0.10 | Output magnitude exceeds reference by >0.10 |
|---|---:|---:|---:|---:|---:|---:|
| Dry Cracked Lake | 1,037 | 371 | 666 | 50 | 420 | 142 |
| Moonless Golf | 5,940 | 1,905 | 4,035 | 1,818 | 779 | 3,679 |
| Syferfontein | 758 | 338 | 420 | 202 | 83 | 577 |
| Total | 7,735 | 2,614 | 5,121 | 2,070 | 1,282 | 4,398 |

The last three columns are separate diagnostics and can overlap. The limit is in stops. Only 1,282 of the above-limit pairs agreed with the reference within 0.10 stop in signed change. The median absolute difference between signed steps was 0.122 stop for Dry Cracked Lake, 0.414 for Moonless Golf and 0.509 for Syferfontein. In Moonless Golf 5,933 pairs were below 0.01 nit in both output frames. In Syferfontein 751 were. These are conditional results on failed pairs. Scene-referred truth and graded display output have different tone responses, so a difference alone cannot establish a renderer defect or visible flicker.

The saved per-pair CSVs include the later zero-based frame number, analysis row and column, and both output and reference luminances. Independent ratio-based recalculation reproduced the counts. All 15 shadow tests passed. No threshold, renderer or frozen evaluation changed.

Next isolate where the opposite-direction changes first occur by comparing area luminance before and after 4:2:0 decoding and in matched 4:4:4 and 4:2:0 HDR masters at these same locations. Keep zero-valued samples explicit.

## Amendment 8 — matched 4:2:0 and 4:4:4 inputs

**Investigate processing after decode.** All three regenerated 4:4:4 masters reproduced the RC1 shadow p95 values. The archived 4:2:0 masters reproduced every selected output luminance from amendment 7 to relative tolerance 1e-6. The comparison holds the 2,070 opposite-direction pairs fixed. It does not select new failures on the 4:4:4 path.

| Clip | Selected pairs | 4:2:0 SDR already opposite | 4:2:0 SDR identical RGB | 4:4:4 HDR opposite over 0.10 stop | 4:4:4 HDR zero endpoint |
|---|---:|---:|---:|---:|---:|
| Dry Cracked Lake | 50 | 50 | 0 | 2 | 0 |
| Moonless Golf | 1,818 | 1,135 | 460 | 848 | 66 |
| Syferfontein | 202 | 140 | 37 | 77 | 52 |
| Total | 2,070 | 1,325 | 497 | 927 | 118 |

The SDR sign uses area-averaged linear Rec.709 luminance with no magnitude threshold. Of 1,325 opposite changes, 42 crossed zero. The other 745 pairs had 244 same-direction changes and 501 flat luminances, including 497 with identical RGB throughout the contributing area. Input sampling and reconstruction can both contribute to a single reversal.

All original PNG and decoded 4:4:4 footprints were bit-identical between the paired frames. Nevertheless, 927 4:4:4 HDR pairs had two positive endpoints and an opposite step larger than 0.10 stop. Of these, 54 had black decoded SDR throughout the footprint in both frames. A further 118 HDR pairs had at least one zero endpoint and were excluded from log-step comparisons. A zero endpoint does not count as a successful correction.

The test isolates a contribution after decoding, but surrounding pixels and frame history can change even for identical local inputs. It cannot identify a particular operation or establish visibility. Next compare the archived cleanup-off and static-hold-off outputs on the same 497 identical 4:2:0 input pairs, retaining zero endpoints and measuring both reference agreement and motion. Do not change global decoding defaults.

The CSVs under `reports/rc1_app_audit/g02-pair` contain per-stage luminances, with relative units for SDR and nits for HDR. The default run regenerates the 4:4:4 files using the hash-checked audit CLI in temporary storage.

## Amendment 9 — cleanup and static hold

**Keep both defaults.** On the 497 selected 4:2:0 pairs with unchanged decoded RGB and a shipped step opposing the reference by direction, disabling static hold preserved all 497 reversals above 0.10 stop. Disabling cleanup removed all 497 above-limit reversals. The FFV1 render reports identify the active cleanup as 8-bit debanding. This result isolates a dependency on the cleanup path for this subset. It does not establish the cause of every flicker failure.

| Clip | Selected | Reversals with hold off | Quiet positive pairs with cleanup off | Both frames black with cleanup off |
|---|---:|---:|---:|---:|
| Moonless Golf | 460 | 460 | 460 | 0 |
| Syferfontein | 37 | 37 | 12 | 25 |

Dry Cracked Lake contributed no qualifying pairs. All 25 black pairs already had black decoded SDR throughout both sampled areas. They were excluded from log-step statistics. Of the 472 positive cleanup-off pairs, 470 were exactly flat. None matched the signed reference change within 0.10 stop. The median absolute signed-step error fell from 0.609 to 0.290 stop for Moonless Golf and from 1.225 to 0.156 for Syferfontein, with only 12 remaining positive pairs in the latter comparison.

Whole-clip shadow p95 with cleanup disabled went from 0.960 to 0.988 for Moonless Golf and from the 4.000 histogram ceiling to 3.268 for Syferfontein. Disabling static hold yielded 0.967 and 4.000 respectively. Both switches slightly increased whole-clip shadow motion error on both scenes. Neither cleared the 0.10-stop limit. The 17 shadow unit tests passed. CSVs and the archived motion and level comparisons are under `reports/rc1_app_audit/g02-stages`.

Next test the existing opt-in source black protection with cleanup enabled, checking whether it preserves decoded black without suppressing faint detail, shrinking eligible coverage or worsening motion across all seven development clips.

## Amendment 10 — source black protection

**Rejected as a release fix. Keep protection opt-in.** The hash-checked RC1 CLI rendered all 336 frames from the archived 4:2:0 inputs. Only `protect_black` changed from the B0 grade. All seven reports confirmed 8-bit debanding, protection and static hold enabled.

| Clip | Shipped p95 | Protected p95 | Eligible before | Eligible after |
|---|---:|---:|---:|---:|
| Dry Cracked Lake | 0.151 | 0.151 | 7,203 | 7,203 |
| Moonless Golf | 0.960 | 0.947 | 18,082 | 18,042 |
| Syferfontein | 4.000 | 3.206 | 1,652 | 1,481 |

All four controls retained their p95 and coverage. All three prior failures exceeded 0.10 stop. Syferfontein lost 171 eligible pairs (10.35%, above the 1% tolerance), so the p95 reduction cannot be interpreted as a same-sample improvement. Whole-clip shadow motion p95, cuts and both PU21 means were unchanged. The largest shadow level MAE increase was below 0.000001 stop.

Of 39,668,281 decoded black pixel samples, 2,752,471 had positive HDR output with the shipped grade and zero did with protection. No new black outputs occurred among 2,100,427 decoded faint samples (positive peak up to 8/255). Against original PNGs, 9,698 faint samples newly went black. All were already black after decoding. The test measures complete loss to zero, not preservation of every shade.

At the 497 fixed amendment 9 pairs, 466 still reversed above the limit, six became quiet and 25 had zero endpoints. None matched the reference step within 0.10 stop. The separate synthetic dim-to-black check passed, including exact preservation of its positive samples, as did 19 unit tests. Results are under `reports/rc1_app_audit/g02-protect`.

Next characterize the 466 persistent reversals by decoded peak and surrounding debander activity before attempting a targeted change. Retain positive samples and check coverage separately from the p95 gate.

## Spatial footprint check

Across the 466 reversals left by source black protection, all contributing decoded center pixels stayed identical and all peaks were below 8/255. The maximum was 7.502 codes on Moonless Golf and 2.510 on Syferfontein. The surrounding 23×23 mean changed in all 466 cases. Replaying the spatial deband formula and the protected blend gave a median maximum channel change of 0.218 and 0.181 code respectively across each sampled 2×2 area. This is a formula replay, not a capture of intermediate native buffers. It supports testing stability of the deband contribution separately from temporal holds.

## Amendment 11 — intermittent near-black chroma

The offline trial reduced light by four stops before the amendment 2 limiter when an output pixel went black within two frames. The whole interval had to stay at limited-range Y code 16 with decoded RGB peak at most 3/255 and no cut. Neither the reference nor original PNGs informed the correction. Both shipped black and positive sample masks remained identical on every frame.

| Scene | Shipped p95 | Trial p95 | Eligible pairs in both |
|---|---:|---:|---:|
| Dry Cracked Lake | 0.151 | 0.061 | 7,203 |
| Moonless Golf | 0.960 | 0.062 | 18,082 |
| Syferfontein | 4.000 | 0.297 | 1,652 |
| Derelict Overpass | 0.032 | 0.032 | 17,645 |
| Kloofendal | 0.055 | 0.058 | 1,702,883 |
| Winter Sky | 0.036 | 0.035 | 17,993 |
| Qwantani Sunset | 0.011 | 0.011 | 1,900 |

**Rejected.** Syferfontein retained 151 changes above 0.10 stop. All were below 0.01 nit in both frames. In 125 cases at least one contributing native pixel crossed between zero and positive output. Across all seven clips no other amendment 2 check failed.

The same 216 synthetic 4:2:0 sequences used for the decoder screen were rendered with the audited CLI. The offline correction reduced light by over 0.10 stop at genuine positive source positions in 18 of 72 flash sequences, 18 of 72 blinks and 20 of 72 moving corners. Keeping positive output alone does not preserve intensity. Do not use this temporal attenuation in production.

Evidence is in `reports/rc1_app_audit/g02-intermittent`, including `summary.json`, `controls.json` and the Syferfontein residual replay.

## Amendments 12–14 — require a continuously lit neighbor

Of 125 residual Syferfontein pairs involving a crossing in amendment 11, 108 retained light at one or more native pixels throughout the pair. Amendment 12 requires a lit neighbor in a 3×3 area throughout the interval and scales intermittent energy to 1/64. Amendment 13 caps it at 1/128 of the weakest qualifying neighbor with gain bounded to [1/256, 1], and limits eligible Y=16 samples to 0.03 stop per frame. Amendment 14 keeps that cap and returns the step to 0.06 stop.

| Trial | Dry Cracked Lake | Moonless Golf | Syferfontein | Affected corners out of 72 | Rejection |
|---|---:|---:|---:|---:|---|
| 12 | 0.061 | 0.061 | 0.162 | 20 | Shadow p95 |
| 13 | 0.061 | 0.058 | 0.093 | 24 | Extra moving corners dimmed |
| 14 | 0.061 | 0.061 | 0.110 | 20 | Shadow p95 |

No trial dimmed a positive flash or blink by over 0.10 stop. All preserved the original support and the four other scenes passed. Amendment 13's seven-clip result alone would have passed. The independent corner check rejects it. On Syferfontein the relative cap increased the intended light of 424 selected samples and decreased 2,198 versus the fixed cap before quantization and temporal limiting.

The evidence folders are `g02-anchored`, `g02-relative` and `g02-cap-only` under `reports/rc1_app_audit`. Use `combined.json` to read the decision across both inputs. The historical `summary.json` contains the seven scene scores only.

## Amendment 15 — restrict the smaller step to a crossing

The offline candidate retained amendment 13's relative cap. It uses the 0.03-stop step only where both decoded peaks are at most 3/255, the source luma stays at 16 and a pixel within the 3×3 area crosses black. The normal 0.06-stop limit applies elsewhere when the amendment 2 conditions hold.

The seven shadow scores were 0.061 for Dry Cracked Lake, 0.061 for Moonless Golf, 0.097 for Syferfontein, 0.032 for Derelict Overpass, 0.058 for Kloofendal, 0.035 for Winter Sky and 0.011 for Qwantani Sunset. All eligible counts and cut lists were unchanged. None of the 72 flash or 72 blink sequences lost more than 0.10 stop at a genuine positive sample. The corner count remained at the allowed maximum of 20 out of 72, with 1,642 dimmed samples out of 242,604. This remains a detail risk. See `g02-mixed/combined.json` and `summary.json`.

The screen uses shipped PQ16 masters and the original limited-range source luma plane with two frames of lookahead. It does not establish native parity or qualify a default change. The wider multi-rate panel remains unverified.

### Recovery checks

All 18 standard synthetic controls had zero extra whole-frame lag. All 11 with enough shadow support also had zero extra local lag. The transient cap activated on 505 samples. See `g02-mixed/lag.json`.

A separate 3×3 algorithm test held a faint blue sample next to a steady light at limited-range Y=16. The positive decoded peak was one 8-bit code and the blue master value was PQ16 code 200. Amendment 15 reduced the first two samples to code 12. Feeding that value into the recursive limiter held it at 12 for the full 40-frame rise, retaining only 0.782% of intended light. This synthetic input directly exercises the correction and does not claim to reproduce a specific camera signal.

Amendment 16 required a nearby source luma change. It preserved all six original one-code cases. Introducing an independent neutral change in the same neighborhood reproduced the 40-frame failure. Neither version qualifies. Compare `g02-mixed/near-black-steps.json` with `g02-moving/near-black-steps.json` and `g02-moving/background-steps.json`.

Amendment 17 computes limiter history independently of the cap and confines attenuation to peaks below one 8-bit code. All twelve one-code cases retained the exact light. The sub-code step controls at RGB16 peaks 1, 64, 136 and 256 recovered after two frames. This is a maximum-delay case, so a genuine short sub-code flash could still be dimmed.

### Persistence on the development scenes

A replay of amendment 15 compared the same limiter with and without transient attenuation. More than two frames after the last cap at each pixel, Moonless Golf had 17,024 pixel samples dimmed by over 0.10 stop, including 16,180 dimmed by over four stops. Syferfontein had eight and seven respectively. Beyond ten frames the counts were 23 and 19 for Moonless Golf and zero for Syferfontein. These are full-resolution pixel samples, independent of the still-pair meter. See `g02-mixed/persistence.json`.

Amendments 16 and 17 measured 0.109 and 1.055 stop on Syferfontein. Both failed the scene check with 1,652 pairs preserved. Amendment 18 tests a separate uncapped history, at most two additional frames of feedback after the last cap, and a nearby color-change requirement. Two successive triggers can still dim a sustained light for up to four frames. This is a concern even when the larger synthetic lag panel passes.

### Release timing on the same development inputs

| Trial | How the correction ends | Syferfontein p95 | Simultaneous color rise |
|---|---|---:|---|
| 18 | Up to two frames after the last trigger | 0.097 | Four dimmed frames |
| 19 | First frame without a trigger | 0.155 | Two dimmed frames |
| 20 | Early release after two unchanged RGB intervals | 0.101 | Two dimmed frames |

All three retained the 1,652 Syferfontein pairs. Unrounded p95 was 0.096674 for amendment 18 and 0.100140 for amendment 20. One additional pair exceeded the limit (83 versus 82), and none moved back under. The additional change was 0.991 stop. See `g02-bounded/syfer-steps.csv` and `g02-settled/syfer-steps.csv`. This margin is too small to establish general performance. These are repeated development measurements.

Amendment 21 tests the same early release using the full 3×3 area that detects color changes. Its simultaneous rise check passed with two dimmed frames. The twelve single-color recovery cases retained all light. The moving-corner control still has 20 affected sequences.

### Amendment 21 native filter verification

All seven scenes passed in the offline comparison. Dry Cracked Lake and Moonless Golf measured 0.061 stop. Syferfontein measured 0.097 (unrounded 0.096674), with 82 of 1,652 pairs above the limit. The four control scores were unchanged from amendment 18. All eligible counts and cuts matched. The maximum shadow motion error increase was 0.007922 stop. All 18 synthetic controls showed zero extra whole-frame settling lag, and all 11 with enough shadow support showed zero extra local lag. The moving-corner count remains at the allowed maximum.

The C++ core filter accepts limited Y8, decoded RGB16 and uncapped PQ16 master frames. It uses up to two past and two future frames within a shot. The deterministic reference passed, then the development replay tested all 309,657,600 RGB pixels across the seven 48-frame clips. Every output code matched the Python reference exactly. The offline lag panel was not rerun through native export. This comparison supplies the existing master and decoded planes directly, so it does not verify the CLI decoder, metadata, full movie pipeline or playback.

Local evidence under `reports/rc1_app_audit/g02-patch` includes `combined.json`, `lag.json`, `syfer-steps.csv`, `native-parity.json` and the seven individual native XML reports. The test executable is separate from the staged app. The wider panel and frozen evaluation were not run.

## Reproduce

From the repository root with the project Python, FFmpeg and the local phase A masters. The baseline folder contains the 14 RC1 reports from the earlier shadow comparison. Use fewer jobs on systems with limited memory. Results are local under `reports/rc1_app_audit/g02-luma`.

```powershell
$root = "reports/rc1_app_audit"
$script = "tools/audit_1_5/shadow_luma.py"
foreach ($mode in @("anchored", "relative", "cap-only", "mixed", "moving", "independent", "bounded", "immediate", "settled", "patch")) {
    $dest = "$root/g02-$mode-repeat"
    New-Item -ItemType Directory -Path $dest
    if ($mode -in @("moving", "independent", "bounded", "immediate", "settled", "patch")) {
        .venv/Scripts/python.exe tools/audit_1_5/shadow_recovery.py $dest "--$mode"
        .venv/Scripts/python.exe tools/audit_1_5/shadow_recovery.py $dest "--$mode" --background
    }
    .venv/Scripts/python.exe tools/audit_1_5/shadow_transients.py build/rc1_app_audit/cli/Release/rudra-native.exe "$dest/controls.json" "--$mode"
    .venv/Scripts/python.exe $script "$root/pq-acceptance-g02" $dest "--$mode" --jobs 2
}
.venv/Scripts/python.exe tools/audit_1_5/shadow_mixed_lag.py "$root/g02-patch-repeat"
.venv/Scripts/python.exe tools/audit_1_5/shadow_native.py build/rc1_flash_app/tests/Release/rudra_tests.exe "$root/g02-patch-repeat"
.venv/Scripts/python.exe tools/audit_1_5/shadow_persistence.py "$root/g02-mixed-repeat"
.venv/Scripts/python.exe tools/audit_1_5/shadow_mixed_lag.py "$root/g02-mixed-repeat"
.venv/Scripts/python.exe tools/audit_1_5/shadow_recovery.py "$root/g02-mixed-repeat"
.venv/Scripts/python.exe $script "$root/pq-acceptance-g02" "$root/g02-intermittent-repeat" --intermittent --jobs 2
.venv/Scripts/python.exe $script "$root/pq-acceptance-g02" "$root/g02-intermittent-repeat" --intermittent --residual tif_syferfontein_18d_clear_4k_0-47_1
.venv/Scripts/python.exe tools/audit_1_5/shadow_transients.py build/rc1_app_audit/cli/Release/rudra-native.exe "$root/g02-intermittent-repeat/controls.json"
.venv/Scripts/python.exe tools/audit_1_5/test_shadow_luma.py
.venv/Scripts/python.exe $script "$root/pq-acceptance-g02" "$root/g02-luma-repeat" --jobs 4
.venv/Scripts/python.exe $script "$root/pq-acceptance-g02" "$root/g02-luma-repeat" --residual tif_syferfontein_18d_clear_4k_0-47_1
.venv/Scripts/python.exe tools/audit_1_5/shadow_edge.py
.venv/Scripts/python.exe tools/audit_1_5/shadow_siting.py "$root/g02-adaptive"
.venv/Scripts/python.exe tools/audit_1_5/test_shadow_siting.py
.venv/Scripts/python.exe -m unittest discover -s tools/audit_1_5 -p "test_shadow*.py"
.venv/Scripts/python.exe tools/audit_1_5/shadow_temporal.py "$root/g02-temporal"
.venv/Scripts/python.exe tools/audit_1_5/shadow_reference.py "$root/g02-reference"
.venv/Scripts/python.exe tools/audit_1_5/shadow_pair.py "$root"
.venv/Scripts/python.exe tools/audit_1_5/shadow_stages.py "$root"
.venv/Scripts/python.exe tools/audit_1_5/shadow_protect.py "$root"
.venv/Scripts/python.exe tools/audit_1_5/deband_footprints.py "$root"
.venv/Scripts/python.exe tools/audit_1_5/shadow_movie.py build/rc1_app_audit/cli/Release/rudra-native.exe
.venv/Scripts/python.exe $script "$root/pq-acceptance-g02" "$root/g02-local-repeat" --local --jobs 4
.venv/Scripts/python.exe $script "$root/pq-acceptance-g02" "$root/g02-local-repeat" --local --residual tif_syferfontein_18d_clear_4k_0-47_1
```
