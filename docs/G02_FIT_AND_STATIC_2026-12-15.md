# G02 exposure fit, shadow correction and static controls

**Keep the shipped renderer.** The new correction passed White Studio and failed Rostock Arches. These are two previously examined development clips. The synthetic controls passed on both outputs. No original verdict, threshold, UI, default or frozen score changed.

## What moved the earlier picture scores?

The [registered audit](../configs/experiments/g02_fit_audit_1_5.json) reproduced the failed AgX blend using source and decoded pixel hashes. All historical fitted scores matched within 0.00001 dB. The exposure fit uses the median luminance of positive samples at original SDR peak codes 40–110. The earlier adjustment reached decoded code 127, so it could change the gain applied to the entire frame for scoring.

[Measured PU21 changes](../reports/h0/g02_fit_audit.jsonl) are means of nine paired frame differences, in dB. Fixed gain uses the shipped fit on both outputs. Refit is the additional change from fitting the candidate independently. These sum to the original score change before rounding. Unfitted compares both at unit gain.

| Clip | EV | Fixed gain | Refit | Original change | Unfitted |
|---|---:|---:|---:|---:|---:|
| White Studio | −3 | −0.0054 | −6.5364 | −6.5418 | +0.0002 |
| White Studio | +3 | −0.1459 | −6.8241 | −6.9699 | +0.0768 |
| Rostock Arches | −3 | −0.2014 | +6.1172 | +5.9158 | +0.0740 |
| Rostock Arches | +3 | −1.0406 | +14.4048 | +13.3642 | +0.8580 |

The median fitted multiplier on White Studio moved from 1.599 to 1.069. Only −3 EV met the registered definition of a fit-driven loss. At +3 EV the fixed-gain loss alone exceeded 0.10 dB. Rostock's apparent improvement reversed at fixed gain at both exposures. The earlier pass remains on record. The three comparisons answer different questions. None alone establishes perceived quality.

At fixed gain, unchanged pixels contributed zero change in squared PU error. All pixels at decoded peak 128 or higher were identical. The earlier blend changed 11,515 original samples at or above code 64 on White Studio and 2,664,441 on Rostock. This explains why the term shadow-only was too broad for that experiment.

## Single-master correction below decoded code 40

The [new prototype](../configs/experiments/g02_anchored_toe_1_5.json) lifts dark RGB values by a common gain capped at two stops, tapering to unity at the lower exposure-fit boundary. It applies the previous three-frame shadow filter, protects zero and codes 40 and above, then rounds to PQ16. It uses only the decoded SDR, shipped master and cut list. The reference and PNG masks are restricted to evaluation.

| [Measured endpoint](../reports/h0/g02_anchored_toe.jsonl) | White Studio | Rostock Arches |
|---|---:|---:|
| Shadow mean absolute error, stops | 4.0003 → 2.4383 | 2.3473 → 2.3434 |
| Still p95, stops | 0.118 → 0.069 | 0.013 → 0.013 |
| Still pairs | 6,577 | 45,297 |
| Moving residual p95, stops | 2.1753 → 1.3575 | 0.6547 → 0.6506 |
| +3 EV fitted and fixed gain change, dB | +0.26527 | +0.00013 |
| Changed decoded samples at or above 40 | 0 | 0 |
| Changed original PNG samples at or above 40 | 427 | 4,838 |
| Changed original PNG samples at or above 64 | 0 | 2 |
| Decision | Pass | Fail |

Both −3 EV changes were below 0.000001 dB in magnitude. Neither clip lost unfitted PU21, support or cut consistency. The neutral ramp was monotone. Rostock missed the 20% error reduction and failed original midtone protection. The decoded code and original PNG masks can disagree after video conversion. The filter cannot rely on access to the original PNG in production. The experiment combined two changes, so the individual contribution of each cannot be inferred from this comparison.

## Independent static controls

The [registered chart](../configs/experiments/g02_anchor_static_1_5.json) used 48 frames per rate at 640×360. Six known static patches per rate included three dark levels and a white patch. A moving bright rectangle and moving dark edge occupied separate regions. [All 18 patch/rate combinations](../reports/h0/g02_anchor_static.jsonl) had 243,648 positive pairs each per output and p95 exactly zero on both outputs. At 24, 30 and 60 fps each run had 40,200 input changes inside the moving shadow region, zero delayed releases relative to the instantaneous correction, no protected pixel changes and no extra cuts.

The chart did not provoke baseline flicker. Identical geometry per frame changes physical motion speed with frame rate. The release check measures extra filter memory after a decoded change. It cannot detect motion hidden behind identical SDR codes or certify a real clipped light.

## Next decision

Estimate 1–2 engineering days for a registered development comparison of lift alone, filter alone and both on additional AgX scenes with adequate support. Keep original PNG protection, fitted scores, fixed-gain scores and motion tests separate. Require an independent failing baseline and matched colour controls before any integration. Real locked-off lights and moving controls are still needed for G04.

The three runners under tools/t3 are fit_audit.py, anchored_toe.py and anchor_static.py. The first two use the original AgX pilot render directory. JSON evidence is local under reports/h0, which Git ignores.
