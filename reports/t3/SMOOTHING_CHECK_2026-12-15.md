# G02 dev check of temporal_smoothing 0.5 s and 1 s (15 Dec 2026)

Registered first: `configs/experiments/g02_temporal_smoothing_1_5.json`. Tool: `tools/t3/smoothing_check.py`. Data:
mix2 val split, 88 clips of 9 frames, all eight SDR looks, plus 18 synthetic 48-frame exposure clips. Every render is
lossless. No BM1 test clip was read. Raw: `G:/datasets/t3_smoothing_check/`.

## Results (measured)

| | shipped 0.25 s | 0.5 s | 1 s |
|---|---|---|---|
| shadow p95: median / p90 (24 clips measured) | 0.025 / 0.078 | 0.015 / 0.055 | 0.010 / 0.039 |
| mid-tone p95: median / p90 (44) | 0.004 / 0.008 | 0.002 / 0.005 | 0.002 / 0.003 |
| highlight p95: median / p90 (46) | 0.009 / 0.017 | 0.005 / 0.010 | 0.003 / 0.006 |
| FAIL: shadows / mid / high / clipped | 2 / 0 / 0 / 25 | 1 / 0 / 0 / 25 | 1 / 0 / 0 / 25 |
| PU21 −3 / +3 EV (mean of 88) | 51.24 / 34.09 | 51.24 / 34.09 | 51.24 / 34.09 |
| trail p95 (median of 88) | 0.6074 | 0.6075 | 0.6075 |
| lag as registered (frames) | 0 / 0 / 0 | 0 / 0 / 0 | 0 / 0 / 0 |
| tool's verdict | | PASS | PASS |

- **Still pixels are steadier** in every band with the longer holds, roughly halved at 0.5 s and down by 2–3× at 1 s.
- **Picture score and trails don't change.** Per clip, PU21 moved between −0.13 and +0.24 dB at 1 s. Trail p95 moved
  by at most +0.007.
- **One of the two shadow FAILs is fixed** (white_studio_06: 0.118 → 0.079 / 0.056). The other (0.135) doesn't move
  with any setting, so it has another cause.
- **The clipped band doesn't move** (25 FAIL in every setting), as in the diagnosis.

## The lag test was too weak: these passes are not evidence of no lag

The registered lag measure reported 0 frames for every setting, which means it never saw the hold. Looking at the
per-frame series:

- **The tolerance was larger than the effect.** It allowed 0.05 stop; the tails after a change are 0.01–0.03 stop on
  average.
- **"Settled" was not settled.** It used the mean of the last 8 of 48 frames. After the 2-stop ramp (ending at frame
  40), even shipped was still drifting there: 0.023 stop on average, up to 0.044.
- **The longer holds do lag.** Seven frames after the ramp ends, 1 s sits 0.055 stop below shipped on average (up to
  0.114), and 0.5 s sits 0.022 below (up to 0.045). After the 0.5-stop steps, the gaps are small (at most 0.015 stop).

So the candidates pass as registered, but the lag rule was not properly measured. No default change can rest on this.
The measure is corrected below, before anything is re-run. The pass rule itself (no more than 2 frames slower than
shipped) is unchanged.

## Data note for Ahmed

One of the mix2 val clips is from Tears of Steel (tears_of_steel_bridge, the unmoved shadow FAIL). Tears of Steel is
training-only by your rule. It has been in mix2's val split, so it was used for this dev measurement. It was not
published and nothing was deleted. Should Tears of Steel come out of the val split for future dev checks?
