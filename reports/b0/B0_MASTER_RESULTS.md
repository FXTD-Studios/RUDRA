# B0 v2 read on RUDRA's lossless master: results (14 Dec 2026)

Registered before rendering: `configs/b0_master_flicker_1_5.json` (SHA-256 3687e129…). Tool: `tools/b0/master.py`.
The CLI is SHA-256 61c5a5b0…, the same build B0 v2 used. The QA meter config matched B0 v2's, as checked by the run.
The SDR inputs were B0 v2's own movies, so output format is the only difference. The run was scored once.
Raw data: `G:/datasets/b0_1_5_v2_master/` (b0_master_summary.json, b0_master_scores.jsonl, b0_master_compare.jsonl).

## Verdict: the registered gate FAILS

| | B0 v2 (HDR10) | B0 master (lossless) |
|---|---|---|
| clips with a still-pixel FAIL | 94 | **46** |
| clips passing every measured band | 81 | **129** |
| clips the meter could not measure in any band | 17 | 17 |
| FAIL by band: shadows / mid-tones / highlights / clipped | (see B0_RESULTS.md) | **9 / 0 / 0 / 38** (one clip fails both) |
| PU21 −3 EV / +3 EV (dB) | 60.1 / 39.0 | 60.2 / 39.0 |

The gate was "no clip FAILs a still-pixel band on the master". 46 clips do, so **G02 is FAIL**. This stays failed and
goes in the release notes. Every failing clip is listed below. No clip is REVIEW on a still-pixel band.

The other 48 of B0 v2's 94 FAILs pass on the master: their failure was the HDR10 encode, not RUDRA.

The encode doesn't change the picture score: PU21 is the same to 0.1 dB.

## Master against HDR10, per band (median p95 over clips, stops)

| band | master | HDR10 (B0 v2) | what it means |
|---|---|---|---|
| shadows | 0.019 | 0.139 | The encode adds about 7× the master's shadow flicker |
| mid-tones | 0.005 | 0.052 | The encode adds about 10× |
| highlights | 0.009 | 0.034 | The encode adds about 4× |
| clipped | 0.136 | 0.170 | Mostly RUDRA's own; the encode adds a little |

These medians include bands the meter marked NOT_MEASURED (too few still pixels), so they describe the set, not the
gate. The HDR10 column is reported as a delivery property, with no limit (policy of 14 Dec).

## What fails on the master

**Clipped band, 38 clips** (31 day, 4 indoor, 2 night, 1 evening; all environment scenes, no skies). The p95 ranges
from just over 0.10 up to 0.37 stop.

The 14 Dec dev-clip diagnosis found that on these moving-camera clips, the "still" clipped pixels are pixels stuck at
SDR code 255 while the scene moves behind them. The HDR truth itself changes there (1.10 stops on the dev clips), and
RUDRA's output changes less (0.15). So these FAILs are probably RUDRA following real scene change it can't see, not
added flicker. That is an open hypothesis, not a measured fact on the test set. The meter's still-pixel test (SDR code
unchanged) is not a stillness test above clip. This is recorded, not changed: the gate stays as registered. Changing
how clipped pixels are judged would be a new metric, and needs Ahmed's approval.

**Shadow band, 9 clips.** These are real master flicker, from RUDRA's own processing.

*Corrected 15 Dec 2026:* the first version of this table had its look and damage columns misaligned. A list in one
order was paired with clips sorted in another. The values below come from the keyed join in
`reports/h0/b0_integrity.json` (see `docs/H0_1_5_2026-12-15.md`), which supersedes them.

| clip | master p95 | HDR10 p95 | SDR look | transfer | SDR damage | graded |
|---|---|---|---|---|---|---|
| DayEnvironmentHDRI003 0-47 | 0.729 | 3.140 | ACES 1 | BT.1886 | none | no |
| DayEnvironmentHDRI101 1000-1047 | 0.638 | 2.319 | ACES 1 | BT.1886 | none | no |
| DayEnvironmentHDRI066 0-47 | 0.523 | 1.548 | AgX | sRGB | x265 | no |
| NightSkyHDRI003 1000-1047 | 0.479 | 3.066 | camera log | BT.1886 | JPEG | yes |
| DayEnvironmentHDRI069 0-47 | 0.418 | 2.069 | camera log | BT.1886 | JPEG | no |
| DayEnvironmentHDRI022 1000-1047 | 0.345 | 0.957 | AgX | sRGB | x265 | yes |
| DayEnvironmentHDRI073 1000-1047 | 0.304 | 1.010 | ACES 1 | BT.1886 | x264 | no |
| DayEnvironmentHDRI072 0-47 | 0.297 | 0.886 | Hable | sRGB | none | no |
| DayEnvironmentHDRI102 0-47 | 0.114 | 0.350 | ACES 1 | BT.1886 | none | no |

Four of the nine had no compression in the SDR, so this is not only source noise. Five are ACES 1 or AgX looks. The
14 Dec dev diagnosis put shadow flicker at 0.025 stop median on the master. These clips are the tail of that
distribution.

**Over the limit but not measured.** The meter left these bands NOT_MEASURED because too few still pixels were in them,
so they are neither pass nor fail. They are listed so nothing is hidden:
- **Clipped band, 19 clips:** DayEnvironmentHDRI006 1000-1047, 010 1000-1047, 013 0-47, 015 1000-1047, 025 0-47,
  034 1000-1047, 036 1000-1047, 046 1000-1047, 049 0-47, 062 0-47, 075 0-47, 083 0-47, 083 1000-1047, 093 0-47,
  099 0-47, 100 0-47; IndoorEnvironmentHDRI004 1000-1047; NightEnvironmentHDRI011 1000-1047; NightSkyHDRI008 0-47.
- **Shadow band, 5 clips.** The highest is NightEnvironmentHDRI011 0-47 at 2.17 stops.

## Speed (G13, first measured baseline)

| | |
|---|---|
| resolution | 1280 × 720, 48 frames a clip, 9,216 frames |
| route | analytic, CPU only, defaults of configs/b0_grade_1_5.json, lossless 16-bit output |
| seconds per frame, per render | median 2.05, p95 3.70 |
| renders side by side | 6 (--jobs 6) on Ahmed's PC |
| throughput | about 2.9 frames a second at 720p across 6 renders (worked out from the median; not measured directly) |
| render-process time, summed | 5.7 hours |

These times are taken with 6 renders sharing the machine. They are not the time one render takes alone. The first six
renders (1.0–1.9 s/frame) were not a true cold start. A single-render, cold-versus-warm and per-resolution baseline
(HD, UHD, 4K DCI) is still owed for G13.

## Every FAIL

| clip | band | master p95 (stops) | HDR10 p95 (B0 v2) |
|---|---|---|---|
| tif_DayEnvironmentHDRI102_1000-1047_1 | clipped | 0.369 | 0.363 |
| tif_DayEnvironmentHDRI045_1000-1047_1 | clipped | 0.317 | 0.327 |
| tif_DayEnvironmentHDRI073_0-47_1 | clipped | 0.290 | 0.296 |
| tif_DayEnvironmentHDRI078_1000-1047_1 | clipped | 0.287 | 0.285 |
| tif_DayEnvironmentHDRI019_1000-1047_1 | clipped | 0.280 | 0.283 |
| tif_DayEnvironmentHDRI068_0-47_1 | clipped | 0.279 | 0.279 |
| tif_DayEnvironmentHDRI002_0-47_1 | clipped | 0.278 | 0.272 |
| tif_DayEnvironmentHDRI039_1000-1047_1 | clipped | 0.266 | 0.255 |
| tif_IndoorEnvironmentHDRI016_1000-1047_1 | clipped | 0.258 | 0.249 |
| tif_DayEnvironmentHDRI042_0-47_1 | clipped | 0.253 | 0.250 |
| tif_DayEnvironmentHDRI086_0-47_1 | clipped | 0.225 | 0.221 |
| tif_DayEnvironmentHDRI100_1000-1047_1 | clipped | 0.221 | 0.220 |
| tif_DayEnvironmentHDRI088_0-47_1 | clipped | 0.214 | 0.232 |
| tif_DayEnvironmentHDRI015_0-47_1 | clipped | 0.210 | 0.208 |
| tif_DayEnvironmentHDRI028_1000-1047_1 | clipped | 0.204 | 0.262 |
| tif_IndoorEnvironmentHDRI011_0-47_1 | clipped | 0.202 | 0.198 |
| tif_DayEnvironmentHDRI027_1000-1047_1 | clipped | 0.195 | 0.190 |
| tif_DayEnvironmentHDRI109_0-47_1 | clipped | 0.188 | 0.188 |
| tif_EveningEnvironmentHDRI002_0-47_1 | clipped | 0.188 | 0.206 |
| tif_DayEnvironmentHDRI048_0-47_1 | clipped | 0.186 | 0.201 |
| tif_DayEnvironmentHDRI058_1000-1047_1 | clipped | 0.176 | 0.180 |
| tif_IndoorEnvironmentHDRI018_1000-1047_1 | clipped | 0.175 | 0.175 |
| tif_DayEnvironmentHDRI020_1000-1047_1 | clipped | 0.171 | 0.172 |
| tif_NightEnvironmentHDRI002_0-47_1 | clipped | 0.171 | 0.183 |
| tif_DayEnvironmentHDRI078_0-47_1 | clipped | 0.170 | 0.175 |
| tif_DayEnvironmentHDRI037_0-47_1 | clipped | 0.168 | 0.230 |
| tif_DayEnvironmentHDRI068_1000-1047_1 | clipped | 0.164 | 0.188 |
| tif_NightEnvironmentHDRI002_1000-1047_1 | clipped | 0.157 | 0.184 |
| tif_DayEnvironmentHDRI044_1000-1047_1 | clipped | 0.147 | 0.168 |
| tif_DayEnvironmentHDRI026_0-47_1 | clipped | 0.139 | 0.192 |
| tif_DayEnvironmentHDRI020_0-47_1 | clipped | 0.136 | 0.136 |
| tif_DayEnvironmentHDRI056_1000-1047_1 | clipped | 0.136 | 0.159 |
| tif_DayEnvironmentHDRI022_1000-1047_1 | clipped | 0.123 | 0.130 |
| tif_IndoorEnvironmentHDRI011_1000-1047_1 | clipped | 0.122 | 0.124 |
| tif_DayEnvironmentHDRI084_1000-1047_1 | clipped | 0.118 | 0.129 |
| tif_DayEnvironmentHDRI008_0-47_1 | clipped | 0.117 | 0.122 |
| tif_DayEnvironmentHDRI030_1000-1047_1 | clipped | 0.115 | 0.120 |
| tif_DayEnvironmentHDRI056_0-47_1 | clipped | 0.112 | 0.114 |
| tif_DayEnvironmentHDRI003_0-47_1 | shadows | 0.729 | 3.140 |
| tif_DayEnvironmentHDRI101_1000-1047_1 | shadows | 0.638 | 2.319 |
| tif_DayEnvironmentHDRI066_0-47_1 | shadows | 0.523 | 1.548 |
| tif_NightSkyHDRI003_1000-1047_1 | shadows | 0.479 | 3.066 |
| tif_DayEnvironmentHDRI069_0-47_1 | shadows | 0.418 | 2.069 |
| tif_DayEnvironmentHDRI022_1000-1047_1 | shadows | 0.345 | 0.957 |
| tif_DayEnvironmentHDRI073_1000-1047_1 | shadows | 0.304 | 1.010 |
| tif_DayEnvironmentHDRI072_0-47_1 | shadows | 0.297 | 0.886 |
| tif_DayEnvironmentHDRI102_0-47_1 | shadows | 0.114 | 0.350 |

## Next steps

1. **Shadow band, real defect (dev clips only).** Run `tools/t3/diagnose.py` with ffv1 output on dev clips with dark
   shadows and the ACES 1 / AgX looks. Switch off one part at a time (clean skies, static hold, debanding) to find the
   source. Register the fix before any test scoring.
2. **Clipped band.** On dev clips, compare each output pixel's frame-to-frame change with the truth's change at the
   same pixels. If RUDRA changes less than the truth, the meter is flagging scene change, not flicker. Then Ahmed
   decides whether the gate should judge clipped pixels against the truth. Until then, these FAILs stand.
3. **G13:** time one render alone at HD, UHD and 4K DCI, cold and warm.
