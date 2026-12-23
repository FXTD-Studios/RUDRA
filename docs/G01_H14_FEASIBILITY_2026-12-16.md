# G01 H14 | Highlight feasibility, 16 December 2026

**Both diagnostics failed on both looks.** Access to true luminance makes the median brightness target easy to reach while leaving large errors on moving pixels. Neither result estimates the gain available to an SDR-only inverse.

| Look | Adjustment | Primary error before and after (stops) | Reduction | Motion failures / measured | Worst added motion error (stops) | New still failures |
|---|---|---|---:|---:|---:|---|
| ACES 1.3 | Direct | 0.489 to 0.000037 | 99.99% | 3/18 | 0.449 | 4 clipped |
| ACES 1.3 | Feather | 0.489 to 0.086 | 82.4% | 16/18 | 0.372 | 0 |
| ACES 2.1 | Direct | 1.278 to 0.000037 | >99.99% | 3/18 | 1.046 | 1 clipped |
| ACES 2.1 | Feather | 1.278 to 0.215 | 83.2% | 18/18 | 0.981 | 1 highlight |

The same 21 scenes qualified per version. Views 07, 14, 20 and 24 lacked 50 primary pixels. Motion was incomplete on 08, 09 and 21. Still highlights were unmeasured on 9 of 21 and 8 of 21 respectively. Each arm also exceeded the allowed 0.01-stop increase in still highlight p95 on multiple views. Feather reached 0.114 stop on 22_aces2 across 11,954 still pairs. Clipped-band failures remain meter findings on moving scenes. Real source stability remains unresolved.

Feather worsened mean p95 contrast error from 0.134 to 0.238 stop on ACES 1.3 and 0.131 to 0.362 on ACES 2.1. Both arms slightly increased ACES 1.3 hue error from 4.031 degrees to 4.038 direct and 4.036 feather. The registered rule permits no increase.

## Next decision

Keep the renderer unchanged. The comparison implicates spatial weighting in the added motion failures. It cannot establish which constraint explains the remaining direct failures. Before building another inverse, register a per-pixel decomposition of the direct residuals by decoded code boundary, brightness cap, gain limit and rounding. Require reconstruction of the measured residuals and preserve the full measured denominators. Estimate one engineering day on this development panel.

## What this checks

H14 uses 25 Poly Haven validation panoramas outside the 18 H9-H13 highlight scenes. The source pool appeared in earlier flicker work. Each panorama supplies a nine-frame virtual pan with two paired neutral looks at the same exposure. These are 25 scenes across 50 views. They cannot establish performance on camera noise, moving objects, original colourist trims or real clipped lights.

The two diagnostic corrections have access to true HDR luminance on every frame. Both keep original peak codes through 165 unchanged and require decoded peaks strictly between 165 and 250. Both limit the common RGB gain to two stops in either direction, cap adjusted RGB at 1,000 nits and round to PQ16. Direct uses the full permitted gain. Feather scales the adjustment in stops by H10's spatial weight. Neither can run from SDR alone.

The registered primary measure averages each scene's middle-frame median absolute log luminance error over reference highlights from 203 to 1,000 nits with original SDR peak below 250. Motion compares adjacent signed luminance changes against truth on primary pixels changing more than 0.10 stop. Each view needs 1,000 such pairs. A p95 increase above 0.02 stop fails. The separate stillness test retains the 0.10-stop limit and H9 coverage rules.

## Reproduction

Use [the registration](../configs/experiments/h14_feasibility_1_5.json) and [the runner](../tools/h0/h14_feasibility.py) with OCIO 2.6, OpenEXR support, FFmpeg, the pinned native binary and local development data. Run `python -m tools.h0.h14_feasibility <new-directory>`. The local evidence is copied to reports/h0/h14_feasibility.jsonl and reports/h0/h14_feasibility.json. The final panel integrity checks were verified against the saved rows. No frozen or comparison data was scored.
