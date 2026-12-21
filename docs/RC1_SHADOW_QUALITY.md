# RUDRA 1.5 RC1 · Shadows and black levels

The analytic master and movie grade JSON accept `"protect_black": true`. This is optional and off by default. Use it to keep decoded black at zero during 8-bit Clean Skies processing. For the desktop source curve, specify `"source_curve": "bt1886_shoulder"` explicitly in the CLI. The video grade also needs `"analytic": true`.

After spatial and temporal cleanup the renderer blends the cleaned RGB with the decoded RGB using a shared smooth weight. The weight rises from zero at black to one at the first nonzero 8-bit code, based on the largest channel. Temporal history stays independent of the output blend. Higher-depth inputs bypass the 8-bit filter. The desktop UI and defaults are unchanged. Later grading, dithering, encoding or display processing can still affect black.

## Measurements

Twelve 1280 × 720 Meridian SDR/HDR pairs from the skin audit went through the analytic renderer, BT.1886 Shoulder, linear Rec.2020 float32 EXR. All 12 default output luminance arrays matched the previous package exactly. Four shots provided most of the deep shadows.

| Measurement | Default | Protected | Cleanup disabled |
| --- | ---: | ---: | ---: |
| Black source pixels above 1e-9 nit out of 908,846 | 381,325 | 0 | 0 |
| Highest rendered black in nits | 0.00007872 | 0 | 0 |
| Nonzero samples crushed to black out of 533,944 at codes 1–7 | 0 | 0 | 0 |
| Mean absolute neighboring contrast error in stops | 0.42352 | 0.42352 | 0.43744 |

The protected output matched default luminance at every nonzero source pixel. The initial fade through code 8 increased contrast error to 0.43331 stops, so the final fade ends at code 1. Contrast uses 955,393 horizontal and vertical pairs whose maximum RGB codes are both 1–7. Errors compare log2 luminance differences with the paired HDR reference after the Step 10 midtone exposure fit, adding 0.001 nit before the logarithm. This diagnostic does not establish perceptual visibility or recovery of texture already lost in black.

The 8-bit and 16-bit grayscale ramps retained 64 increasing sample levels. The 16-bit ramp adds one low bit to nonzero steps to distinguish it from padded 8-bit data. Protection left the entire 16-bit ramp unchanged.

An eight-frame H.264 fixture used lossless coding with explicit limited-range Rec.709 decoding, temporal cleanup active, static hold disabled and an FFV1 RGB16 PQ output. The left patch stepped from code 1 to 0 for two frames, then to 2. The default center reading on the two black frames was 48 then 32 in 16-bit PQ codes. With protection both were zero. All nonzero source pixels matched in every RGB channel. The internal package smoke check and 162 targeted native tests passed.

## Reproduction

Run from the repository root with the local Step 10 corpus, FFmpeg and the project Python environment. The optional previous binary must have its runtime dependencies available on PATH.

```powershell
$cli = "build/rc1_app_audit/cli/Release/rudra-native.exe"
.venv/Scripts/python.exe tools/audit_1_5/shadow_quality.py $cli reports/rc1_app_audit/shadow-recheck
.venv/Scripts/python.exe tools/audit_1_5/shadow_movie.py $cli
```

The original per-frame results are in reports/rc1_app_audit/pq-shadows-final/scores.json. Append `--previous <earlier-cli>` to the first Python command for a default-output comparison.
