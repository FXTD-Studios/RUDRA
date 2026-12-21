# RUDRA 1.5 RC1 · Texture, sharpness, noise and banding

## Recommendation

Keep the default cleanup for general use. For faint repeating lines in an 8-bit analytic master or movie, try the following grade parameters.

```json
{
  "analytic": true,
  "source_curve": "bt1886_shoulder",
  "clean_skies": true,
  "protect_texture": true
}
```

The optional setting restores source RGB after spatial debanding where five adjacent scanlines share a local brightness peak or trough. The check runs horizontally and vertically at distances of 1, 2, 4 and 8 pixels. It runs before temporal denoising. It cannot reconstruct texture already missing in the source. It can retain patterned noise and adds processing cost. There is no desktop control or change to renderer defaults. The learned ACES route and deeper inputs bypass this 8-bit cleanup.

## Controlled results

A 1024-pixel-wide neutral chart was rendered through BT.1886 Shoulder to float32 linear Rec.2020 EXR. The samples were below the shoulder and converted back to equivalent 8-bit codes. The ramp spans 32 codes, the line patterns alternate 96 and 97, and the noise patch uses rounded Gaussian noise with a fixed seed.

| Measurement in code values | Default | Protection | Cleanup off |
| --- | ---: | ---: | ---: |
| Ramp RMS error from ideal gradient | 0.17263 | 0.17263 | 0.28896 |
| Largest neighboring ramp step | 0.55649 | 0.55649 | 1.00001 |
| Noise standard deviation | 0.69517 | 0.69544 | 0.75927 |
| Hard edge contrast | 80 | 80 | 80 |
| Edge overshoot | 0 | 0 | 0 |
| One-pixel stripe contrast | 0.55646 | 1.00000 | 1.00000 |
| Two-pixel stripe contrast | 0.55649 | 1.00000 | 1.00000 |
| Four-pixel stripe contrast | 0.56039 | 1.00000 | 1.00000 |
| Eight-pixel stripe contrast | 0.56169 | 1.00000 | 1.00000 |

A lossless 8-bit Rec.709 FFV1 clip moved two-pixel stripes one pixel per frame. On all eight frames the measured stripe contrast in RGB16 PQ output rose from 103 to 167 codes, matching cleanup off. The sampled gradient row matched the default exactly. This isolates spatial filtering. It does not measure flicker in compressed footage or playback speed.

## Paired footage

Twelve Meridian shots used the same source list as the skin audit. All twelve default master luminance arrays matched the preceding internal package exactly. For each image, local detail is log2 luminance minus a Gaussian blur of that signal, sigma 1 pixel. Samples require the surrounding 7 × 7 region to have maximum SDR code 32–160 and reference luminance at least 0.1 nit. The table gives pooled mean absolute differences from HDR reference detail, in stops.

| Reference detail | Samples | Default | Protection | Cleanup off |
| --- | ---: | ---: | ---: | ---: |
| At least 0.05 stop | 2,765,688 | 0.137908 | 0.137907 | 0.137860 |
| At most 0.005 stop | 163,266 | 0.043454 | 0.043454 | 0.043668 |

The natural footage showed negligible aggregate change. The controlled stripe result supports treating this as a targeted option. The ramp is a numerical banding check. No new perceptual banding score or calibrated display assessment is claimed.

## Reproduction

Run from the repository root with FFmpeg, the project Python environment and the local Step 10 paired corpus. Use `--chart-only` for the first script without that corpus. Add `--previous <earlier-cli>` for default comparisons.

```powershell
$cli = "build/rc1_app_audit/cli/Release/rudra-native.exe"
.venv/Scripts/python.exe tools/audit_1_5/texture_quality.py $cli reports/rc1_app_audit/texture-recheck
.venv/Scripts/python.exe tools/audit_1_5/texture_movie.py $cli
```

The original scores are in reports/rc1_app_audit/pq-texture/scores.json.
