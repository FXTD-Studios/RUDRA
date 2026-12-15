# G03 encoder isolation and experimental QP4 delivery

**Decision on 15 December 2026** — Keep CRF 12 as shipped. Offer QP4 for evaluation on native CLI sequence deliveries when file size permits. It passed the development shadow test on four measurable scenes per format. Its narrowest margin was 0.000114 stop. Two other scenes had no eligible samples in the earlier test and remain unmeasured. No frozen scoring, product default, UI or video route changed.

## Using the experimental option

Use the following only for linear Rec.2020 sources where one unit is one nit. Supply the actual source interpretation for other material. Replace hdr10 with hlg for HLG.

```powershell
rudra-native deliver frames --output check_qp4 --target hdr10 --strict-colour --source-space rec2020 --nits-scale 1 --fps 24 --peak-nits 1000 --hevc-quality qp4 --qa-report on
```

The CLI JSON records `hevc_quality` as `qp4`. Omitting the option retains the existing command and JSON. The new mode uses x265 slow with a base QP of 4 and both psy-rd and psy-rdoq disabled. It is lossy and has no bitrate cap. Check actual bitrate and decoder compatibility before using the output for delivery. The QA report still measures the pre-encode master.

## Measurements

The values are p95 absolute shadow change in stops. Both adjacent master samples must be 0.05–10 nits, with absolute change at most 0.01 stop. Minimum support is 1,000 comparisons. The limit remains 0.10 stop per scene and format. Dashes indicate arms excluded by the registered confirmation plan.

| Scene | Format | Shipped CRF 12 | Lossless YUV | CRF 6 | QP4 |
|---|---|---:|---:|---:|---:|
| Artist Workshop | HDR10 | 0.222959 | 0.043405 | 0.153116 | 0.092544 |
| Artist Workshop | HLG | 0.178425 | 0.035960 | 0.120062 | 0.087059 |
| Hangar Interior | HDR10 | 0.212161 | 0.050284 | 0.139564 | 0.092677 |
| Hangar Interior | HLG | 0.177706 | 0.057386 | 0.121093 | 0.099886 |
| Basement Boxing Ring | HDR10 | 0.195348 | — | — | 0.076641 |
| Basement Boxing Ring | HLG | 0.163309 | — | — | 0.074886 |
| Empty Workshop | HDR10 | 0.162304 | — | — | 0.087085 |
| Empty Workshop | HLG | 0.137935 | — | — | 0.085469 |

The first two development scenes selected QP4. The last two confirmed it on different scenes whose earlier baseline was already known. Brown Photostudio 04 and Modern Buildings Night had zero eligible pairs. The additional 3×3 RGB-stable mask had enough support on Artist Workshop and Hangar Interior only. QP4 passed those four checks at 0.0428–0.0624 stop. All eight measurable outputs also passed the registered non-regression checks for suppressed changes, p95 residual on changing pairs and separate Y, Cb and Cr code RMSE. The 12-patch fade passed in both formats, as did the additional per-channel neutral and coloured checks.

## What changed in the picture and the cost

The lossless control reproduced every 10-bit 4:2:0 input code on the two selection scenes. Those samples already contain the effects of the transfer curve, quantization and chroma conversion. The shipped encode pushed the measured result above the limit on the same feed. This isolates a compression contribution on these clips. It does not establish a general 10-bit floor or identify which QP4 parameter contributed most.

| Four natural clips per format | Shipped MP4 total | QP4 MP4 total | Shipped → QP4 encode seconds | Changes reduced to ≤0.10 stop |
|---|---:|---:|---:|---:|
| HDR10 | 1,365,041 B | 5,379,414 B | 2.134 → 2.976 | 591,402 → 303,981 |
| HLG | 2,030,777 B | 6,403,300 B | 2.396 → 3.108 | 527,112 → 325,049 |

Each format had 8,064,750 measured larger changes. Combined size increased 3.47×. Elapsed FFmpeg replay time rose about 34% across eight nine-frame 720p exports. These single runs include process startup and exclude reconstruction, master analysis and QA. Sustained throughput and delivery compatibility are unverified.

## Audit trail

Windows Release passed 722 enabled native tests, with one ACES timing test disabled. The targeted Python suite passed 45 checks plus two additional per-channel colour tests. The layer check passed. CI YAML parsed locally. Remote CI and other platforms remain unverified.

1. The initial Artist Workshop HDR10 replay failed identity checks. The probe had inherited Rec.2020 mastering display coordinates instead of the CLI's P3-D65 override. Matching the CLI fixed the direct RGB replay. Separate raw YUV replay still failed. A split alone also left a mismatch. We retained these failures and restored the limited-range BT.2020 colour properties on the raw input before scoring.
2. The final probe splits the actual scale output in FFmpeg. The direct encode and tagged raw replay each had to match the prior decoded YUV bytes. The lossless controls also had to reproduce the captured feed exactly. The probe is an excluded development build target.
3. The rebuilt CLI matched all ten QP4 decoded hashes including the fade, plus four default replays on Artist Workshop and the fade. Checks included output format, frame count, tags, report stage and file hashes. Passing the delivery diagnostic does not clear incomplete QA or other gates.
4. Before wider adoption, measure longer footage with difficult gradients, motion and scene changes, inspect colour on a calibrated display, test real bitrate budgets and repeat on the separate video route. The video route uses a different conversion and can apply dither.

[Original paired results](G03_PAIRED_DELIVERY_2026-12-15.md) · [Experiment registration](../configs/experiments/g03_isolate_1_5.json) · [Capture correction](../configs/experiments/g03_input_tags_1_5.json) · [CLI verification plan](../configs/experiments/g03_cli_optin_1_5.json) · [Colour plan](../configs/experiments/g03_qp4_colour_1_5.json) · [28 measurements](../reports/h0/g03_isolation.jsonl) · [14 CLI checks](../reports/h0/g03_qp4_verified.jsonl)
