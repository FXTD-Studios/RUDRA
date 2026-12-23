# G03 paired delivery, 15 December 2026

**Fail.** Every measurable natural clip exceeded 0.10 stop in both native delivery formats. Keep the original gate and release hold. The synthetic fade passed. The development sample cannot establish population failure rates or a general ranking of formats.

[Registered protocol](../configs/experiments/g03_paired_delivery_1_5.json) · [Raw measurements](../reports/h0/g03_paired_delivery.jsonl) · [Runner](../tools/g13/paired_delivery.py)

## Decoded shadow stability

The same nine frames from each 720p 24 fps PQ16 master went to each strict CLI delivery as linear Rec.2020 float32 NPY at one nit per unit. The output metric is p95 absolute adjacent log luminance change in stops. Each input pair must stay within 0.05–10 nits and change by at most 0.01 stop. The 0.005 nit log floor and 1,000-pair minimum are unchanged. The secondary subset additionally requires every master RGB component throughout a 3×3 neighbourhood to remain within 0.01 stop. A dash means insufficient support.

| Scene | Pairs | HDR10 | HLG | Subset pairs | HDR10 subset | HLG subset |
|---|---:|---:|---:|---:|---:|---:|
| Artist Workshop | 96,296 | 0.223 | 0.178 | 1,251 | 0.141 | 0.084 |
| Basement Boxing Ring | 2,967 | 0.195 | 0.163 | 1 | — | — |
| Brown Photostudio 04 | 0 | — | — | 0 | — | — |
| Empty Workshop | 78,936 | 0.162 | 0.138 | 6 | — | — |
| Hangar Interior | 466,129 | 0.212 | 0.178 | 57,636 | 0.134 | 0.120 |
| Modern Buildings Night | 0 | — | — | 0 | — | — |

Artist Workshop and Modern Buildings Night repeat earlier development material. The Artist Workshop HDR10 result reproduced the prior 0.22295858 value. Its small HLG subset passed while the primary HLG result failed. Hangar Interior provides the strongest evidence that changing local colour alone cannot explain the failures. Even 3×3 support cannot rule out motion or coding influence outside the patch.

Across 8,064,750 pairs with master changes above 0.10 stop in the same brightness range, HDR10 reduced 591,402 to at most 0.10 (7.33%) and HLG reduced 527,112 (6.54%). These pooled counts give more weight to large scenes. They describe threshold crossings, not perceptual judgements. A smoothing change should be checked for suppressed motion as well as residual instability.

## Instrument and export checks

All 14 movies matched their SHA-256 reports, expected frame count, dimensions, 24 fps, HEVC, BT.2020 non-constant luminance matrix, limited 4:2:0 10-bit format and transfer. The reported pre-encode MaxRGB statistics matched between arms. FFmpeg zscale converted YUV to full-range RGB16 using the tagged transfer. PQ and the 1,000-nit HLG display function respectively supplied linear light. A pre-encode QA result cannot certify decoded stability.

All 12 patches per format passed on the neutral, warm and cool ramp with eight steps up and eight down. Values are the worst patch in stops.

| Control | Static p95 | Level error p95 | Largest signed-step error magnitude |
|---|---:|---:|---:|
| HDR10 | 0 | 0.0432 | 0.0506 |
| HLG | 0 | 0.0598 | 0.0679 |
| Limit | 0.10 | 0.15 | 0.10 |

Five local tests passed across the paired and neutral delivery suites. The synthetic checks include a 0.20-stop injection, frozen fade, equal-luminance colour change and missing coverage. Linux CI now includes the paired synthetic checks. Remote execution remains unverified.

## Next experiment

Use Hangar Interior and Artist Workshop for development. Capture the exact YUV feed immediately before compression in an isolated harness, compare it with lossless HEVC and the shipped encoder from the same bytes, and retain decoded colour, suppression, bitrate and time. Register these arms before running. The CLI sequence path uses FFmpeg scale while the video path uses zscale and can add dither. Keep those paths separate. The current end-to-end data do not isolate the codec, establish a format limit or justify any change to the shipped settings.
