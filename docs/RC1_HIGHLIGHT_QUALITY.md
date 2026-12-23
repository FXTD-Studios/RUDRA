# RUDRA 1.5 RC1 · Highlight recovery and clipping

Keep the current defaults. On these shots, increasing Highlight Detail amplifies genuine structure and unwanted variations together. The largest issue is variation introduced by analytic fill in fully white areas. A promising next experiment is to reduce inferred contrast in broad, smooth white interiors while keeping the falloff around small lights. This report makes no renderer changes.

## 10-bit video to PQ1000

Frame 48 from each 1920 × 1080 BT.709 clip was rendered through the packaged ACES v2 route with ONNX Runtime CPU to 16-bit PQ TIFF. Source white counts all three channels at or above 254/255 after limited-range Rec.709 decoding. Output peaks use the ST 2084 inverse per channel followed by linear BT.2020 luminance. Output ceiling counts use 999.9 nits to allow for quantization.

| Clip | Source white pixels | Peak Y in nits | Peak RGB channel in nits | Pixels at ceiling in any channel | All channels |
| --- | ---: | ---: | ---: | ---: | ---: |
| fire | 11 | 945.56 | 976.89 | 0 | 0 |
| testwindow | 1 | 886.62 | 997.21 | 0 | 0 |
| Porch | 6,004 | 964.41 | 997.35 | 0 | 0 |
| 09V | 1,787 | 966.50 | 1000.00 | 4 | 0 |

Porch reported two internal highlight ceiling hits. 09V reported 24 inverse-limit pixels. All four reported zero remaining display errors. These internal counters measure earlier processing stages. They cannot establish whether the delivered file clips or whether the original scene detail survived.

## Six paired Meridian shots

The selection uses the three distinct shots with the highest proportion of SDR pixels at or above 240 in all channels for each of the ACES 2 and hard-clip SDR generation curves in the frozen Step 10 set. Only the SDR was used for selection. The inputs include sharpening, resizing and compression damage. Each SDR input has a corresponding HDR reference.

The analytic comparisons use half-float linear AP0 masters and relative AP0 luminance, holding all other settings fixed. The ACES measurements in the JSON use display-referred PQ1000 and are kept separate. Differences between the two routes also include their output transforms.

Both endpoints of each horizontal or vertical pair must be in the same band. White means the lowest SDR channel is 254–255. Near white means it is 230–253. The statistic is the signed difference of log2 luminance in stops, independent of a uniform exposure offset.

- A matching edge has the same direction and at least half the reference contrast, where the reference difference is at least 0.05 stops. This includes overestimates.
- Added contrast counts output differences of at least 0.05 stops where the reference difference is at most 0.005 stops. Some may be intentional smooth shading.
- Mean absolute error covers all pairs in the band, including intermediate differences. Thresholds are diagnostics chosen for this audit. They are not calibrated visibility thresholds.

| Band and analytic setting | Matching edges | Added contrast | Mean absolute error in stops |
| --- | ---: | ---: | ---: |
| White, fill off | 0 / 35,387 | 0 / 73,125 | 0.14432 |
| White, default fill | 11,448 / 35,387 | 17,013 / 73,125 | 0.17108 |
| Near white, fill off | 2,084 / 80,469 | 5,249 / 35,020 | 0.09781 |
| Near white, default 1.0× | 2,381 / 80,469 | 5,355 / 35,020 | 0.09809 |
| Near white, 1.5× | 4,242 / 80,469 | 6,825 / 35,020 | 0.09934 |
| Near white, 2.0× | 6,328 / 80,469 | 8,355 / 35,020 | 0.10087 |

The white results are concentrated in two shots. Frame 40590 accounts for 10,611 of 11,448 matching edges. Frame 42930 accounts for 10,528 of 17,013 added differences. The latter has no reliable midtone exposure fit, so its absolute exposure score is omitted. The local differences remain measurable. Inspect both shots before tuning. Fully clipped input contains no reliable original texture, so matching a reference edge may be coincidental. These pooled counts do not establish a general preference across scenes or temporal stability.

## Reproduction

Run from the repo with the project Python environment, FFmpeg on PATH and the local Step 10 corpus available. The script expects the packaged CLI, dist/models/RUDRA_ACES_2 and D:/video. A fresh render needs a new output directory and approximately 210 MB.

```powershell
.venv/Scripts/python.exe tools/audit_1_5/highlight_quality.py reports/rc1_app_audit/pq-highlights
.venv/Scripts/python.exe tools/audit_1_5/test_highlight_quality.py
```

The first command scores existing captures. For a fresh run, change the output folder and append `--render <path-to-rudra-native.exe>`. Per-shot measurements are in scores.json, pooled counts in totals.json and the source selection in pairs.json.
