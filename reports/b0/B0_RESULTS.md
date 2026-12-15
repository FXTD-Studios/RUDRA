# B0: shipped RUDRA 1.5 on BM1's frozen test clips (13 Dec 2026)

Shipped CLI, analytic route, the app's default Source (BT.1886 shoulder), HDR10; 192 clips of 48 frames from 96 fresh
ambientCG scenes (camera moves, mix2 SDR). Scored once by tools/b0/run.py; per-clip rows in G:/datasets/b0_1_5/b0_scores.jsonl.

- Clips scored: 190 of 192 (2 skies with too few mid-tones for the exposure fit: tif_EveningSkyHDRI018B_0-47_1, tif_NightSkyHDRI001_0-47_1)
- Luminance PU21-PSNR, mean over clips: -3 EV 60.1 dB, +3 EV 39.0 dB

| scene kind | clips | -3 EV mean | -3 EV worst | +3 EV mean | +3 EV worst |
|---|---|---|---|---|---|
| DaySky | 2 | 64.2 | 62.1 | 33.3 | 31.4 |
| IndoorEnvironment | 10 | 52.4 | 41.1 | 36.1 | 27.4 |
| EveningEnvironment | 2 | 53.5 | 52.4 | 36.3 | 31.9 |
| NightEnvironment | 6 | 54.7 | 34.7 | 37.3 | 24.2 |
| DayEnvironment | 144 | 58.4 | 31.6 | 37.6 | 21.4 |
| NightSky | 23 | 73.6 | 43.5 | 48.3 | 27.7 |
| EveningSky | 3 | 77.0 | 66.1 | 50.9 | 40.1 |

## QA meter on the outputs

Verdicts: 93 FAIL, 36 REVIEW, 63 PASS. Every FAIL is still-pixel flicker:
- temporal.still_p95.shadows: 59 clips
- temporal.still_p95.clipped: 40 clips
- temporal.still_p95.midtones: 8 clips

Still-pixel flicker (p95 in stops per clip; the gate is 0.10):

| band | clips with still pixels | median p95 | clips over 0.10 |
|---|---|---|---|
| shadows | 146 | 0.129 | 98 |
| midtones | 160 | 0.051 | 30 |
| highlights | 102 | 0.034 | 1 |
| clipped | 84 | 0.158 | 62 |

REVIEW items: structure.correlation 33, structure.detail_lost 32, gamut.outside_p3d65 14, structure.detail_added 12, luminance.maxcll_speck 6

Worst clips at +3 EV: DayEnvironmentHDRI018_0-47_1 21.4; DayEnvironmentHDRI094_1000-1047_1 21.5; DayEnvironmentHDRI008_1000-1047_1 21.5; DayEnvironmentHDRI075_0-47_1 21.7; DayEnvironmentHDRI097_1000-1047_1 22.6; DayEnvironmentHDRI048_1000-1047_1 22.8; DayEnvironmentHDRI016_1000-1047_1 23.2; DayEnvironmentHDRI015_0-47_1 24.1

## Limits
- Camera moves through still panoramas: no parallax, no moving subjects, no faces, fire or water. Still pixels are few on a moving camera, so flicker is measured where the source holds still.
- The SDR-look breakdown (which mix2 path made each clip) is still to come.
- The app's Auto per-shot Reinhard pick (row 72) is not in the CLI, so this is the default every user gets.

## Amendment, 13 Dec 2026 18:55: B0 v1 ran a path most users never take

The input movies were FFV1 4:4:4 at 10 bits (tools/b0/run.py, yuv444p10le), so RUDRA read every clip as a 10-bit
source: clean skies' debanding (8-bit sources only) never ran, while the 10-bit dither of the HDR10 delivery did. Users'
SDR is 8-bit. Nothing in RUDRA was changed and no setting was chosen from these numbers. B0 v2 renders the same 192
clips as 8-bit 4:2:0 FFV1 (the default now, --pix-fmt yuv420p) into G:/datasets/b0_1_5_v2 and is scored once there;
v2 is the baseline 1.5 changes are held to, and v1 stays here as the 10-bit-source reading.

## B0 v2 (8-bit 4:2:0 inputs), scored once 13 Dec 2026 22:00: the baseline

190 of 192 clips (the same two skies). PU21 -3 EV 60.1 dB, +3 EV 39.0 dB: per clip within 0.9 dB of v1 (mean
+0.03 / +0.00). QA meter: 94 FAIL, 34 REVIEW, 64 PASS; every FAIL is still-pixel flicker (shadows 60 clips, clipped 41,
midtones 9). Median still-pixel p95: shadows 0.139 stop (100 clips over 0.10), midtones 0.051, highlights 0.034,
clipped 0.170 (62 over 0.10). So the 8-bit path (clean skies' debanding) barely moves these numbers, and v1's reading
of the flicker stands. Per clip: G:/datasets/b0_1_5_v2/b0_scores.jsonl.
