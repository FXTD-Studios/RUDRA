# G02 shadow band: what drives the master's shadow flicker (dev clips only, 14 Dec 2026)

Tool: `tools/t3/shadow_diagnose.py`. Data: the mix2 val split, the 47 clips made with the ACES 1, AgX, camera-log and
Hable looks (9 frames each). Every render is lossless (ffv1rgb16), so there is no encoder in the picture. No BM1 test
clip was read. Raw: `G:/datasets/t3_shadow_diagnose/` (shadow_diagnose.jsonl, shadow_diagnose_summary.json).

Only 14 of the 47 clips hold enough still shadow pixels for the meter to measure that band. Only 1 fails it as
shipped. So this run points to a cause; it sets no limit.

| setting | shadow p95: median / p90 (stops) | shadow FAIL | failing clip (white_studio_06, AgX) | clipped FAIL |
|---|---|---|---|---|
| shipped | 0.025 / 0.078 | 1 of 14 | 0.118 | 11 |
| no_clean (no debanding/denoise) | 0.023 / 0.067 | 0 | 0.095 | 11 |
| no_static (static hold off) | 0.041 / 0.077 | 1 | 0.162 | 12 |
| ts0 (per-frame values not held) | 0.041 / 0.077 | 1 | 0.162 | 12 |
| **ts1 (held 1 s instead of 0.25 s)** | **0.010 / 0.038** | **0** | **0.056** | 11 |
| no_cut (no cut detection) | 0.025 / 0.078 | 1 | 0.118 | 11 |

## What this shows (measured on these 14 clips)

1. **The static hold is what keeps shadows steady.** Its strength is set by the temporal-smoothing time constant.
   Turning the hold off, or setting the time constant to 0, gives the same numbers (0.041 median, 0.162 on the failing
   clip). That fits the code: the retention the hold uses comes from `temporal_smoothing`
   (`convert.cpp`, `retention_for`), so at 0 the hold does nothing.
2. **Holding longer helps most.** At 1 s instead of the shipped 0.25 s, median shadow flicker drops from 0.025 to
   0.010 and p90 from 0.078 to 0.038. The failing clip halves (0.118 to 0.056).
3. **Debanding plays a small part** (0.118 to 0.095 on the failing clip).
4. **Cut detection plays none** (identical to shipped): there are no false cuts in these clips.
5. **No setting moves the clipped band** (11–12 FAIL in all). That fits the scene-change explanation of the clipped
   FAILs, not a processing flicker.

## What it does not show yet

- **Cost.** A longer hold can lag real light changes, leave trails on moving edges, or soften genuine shadow motion.
  None of that was measured here. This run looked only at still pixels.
- **Fidelity to the truth.** PU21 was not measured per setting.
- **Clip length.** These clips are 9 frames. At 24 fps a 1 s time constant never settles inside them, so the effect on
  long shots is not known.
- **Sample size.** One failing clip and 14 measured clips.

The shipped `temporal_smoothing` (0.25 s) is a default. Changing it needs Ahmed's approval. A candidate is registered
in `configs/experiments/g02_temporal_smoothing_1_5.json` with the checks above, to run on dev before anything is
scored on BM1.
