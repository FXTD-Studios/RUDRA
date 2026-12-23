# G02 shadow brightness and filtering, 15 December 2026

**Keep both adjustments offline.** The lift alone passed zero of four complete brightness decisions. Combining it with filtering passed one. For stability alone, filtering passed three checks and had insufficient coverage on the fourth. No threshold, default, UI, frozen score or earlier verdict changed.

## What each adjustment did

The [registration](../configs/experiments/g02_lift_filter_1_5.json) separated the previous code-40 correction into a single-frame brightness adjustment and a three-frame filter restricted to decoded shadow codes below 40. The same 9-frame source and lossless master were used within each scene. The previous combined outputs for White Studio and Rostock reproduced exactly. Basement Boxing Ring and Pretville Street were new to this combination. Both had been used for earlier filter research and passed the shipped flicker gate.

[Measured still-shadow p95 in stops](../reports/h0/g02_lift_filter.jsonl). Lower is better. The limit remains 0.10.

| Scene | Still pairs | Shipped | Lift only | Filter only | Both |
|---|---:|---:|---:|---:|---:|
| White Studio | 6,577 | 0.118 | 0.118 | 0.069 | 0.069 |
| Rostock Arches | 45,297 | 0.013 | 0.013 | 0.013 | 0.013 |
| Basement Boxing Ring | 37,095 | 0.090 | 0.096 | 0.087 | 0.094 |
| Pretville Street | 6,378 | 0.040 | 0.042 | 0.033 | 0.037 |

The filter accounted for the full 0.049-stop reduction on White Studio. On Basement Boxing Ring, combining it with lift left flicker higher than shipped. The interaction between the two adjustments was at most 0.002 stop in magnitude on this statistic.

Mean absolute shadow brightness error in stops, measured against the HDR reference at the original PNG shadow coordinates without exposure fitting.

| Scene | Shipped | Lift only | Filter only | Both | Combined decision |
|---|---:|---:|---:|---:|---|
| White Studio | 4.0003 | 2.4387 | 3.9999 | 2.4383 | Pass on selected pilot |
| Rostock Arches | 2.3473 | 2.3434 | 2.3473 | 2.3434 | Failed gain and protection |
| Basement Boxing Ring | 4.8022 | 4.1372 | 4.8022 | 4.1372 | Failed gain and reversal checks |
| Pretville Street | 4.5468 | 4.0062 | 4.5468 | 4.0062 | Failed gain |

The lift missed the 20% reduction on both additional scenes. With and without filtering it introduced two median brightness drops across adjacent code bins on Basement Boxing Ring, at codes 16 and 29. This is a diagnostic across image colours, not proof of a nonmonotonic neutral ramp. On Rostock the lift changed two original PNG samples at or above code 64. Filtering alone preserved those samples. All arms respected decoded protection. No arm failed the picture, moving trail, colour-ratio or cut checks. The colour-ratio test measures post-rounding changes only and cannot certify perceived colour accuracy.

## Coverage and release decision

The [separate filter decision](../reports/h0/g02_lift_filter_summary.json) required at least 1,000 changed pixel-frame locations per clip. White Studio had 24,485, Basement Boxing Ring 55,518 and Pretville Street 28,007. Rostock had only 313 despite 45,297 still pairs. It remains incomplete. All four filter-only results failed the separate brightness target, as expected for temporal smoothing.

[Six other AgX clips](../reports/h0/g02_lift_filter_unsupported.json) lacked measurable baseline shadow support. Across the entire 86-clip development split only 23 had measured shadow verdicts and White Studio was the only failure. Changes in this selected sample cannot establish a general fix. The 46 original master failures remain on record.

**Next decision.** Retire this lift from consideration for a general default. Keep restricted filtering as a research candidate. Estimate 2–4 engineering days after footage is available to check new independent shadow failures, locked-off patches, controlled lighting changes and motion behind clipped sources. Require the same coverage and picture checks, the 0.10-stop limit and the existing lag tests. Until then no release credit.

## Reproduction

Run the tools.t3.lift_filter module with a fresh output directory on the existing development workstation. It writes the sample exclusions, per-clip evidence and summary. The historical checks verify stored picture scores and band verdicts for all clips. Full decoded master and candidate hash comparisons were available for the two repeat controls. The other two master file hashes are recorded for future checks. Raw results are local under the Git-ignored reports/h0 directory.
