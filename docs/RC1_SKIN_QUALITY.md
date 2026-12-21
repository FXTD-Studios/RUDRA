# RUDRA 1.5 RC1 · Skin tones and color

## Recommendation

Use the optional SDR chroma setting on a shot where bright faces or colors become excessively saturated under BT.1886 Shoulder and preserving the SDR grade is the priority. Keep the default for general reconstruction. The option affects all colors, including backgrounds. It does not detect faces.

The analytic master JSON accepts the following settings.

```json
{
  "source_curve": "bt1886_shoulder",
  "carry_chroma": true,
  "shoulder_sdr_chroma": true
}
```

The flag defaults to false. It requires the shoulder curve, enabled chroma carry and no calibration or reference fit. The default desktop source is BT.1886 Shoulder. The CLI continues to use plain BT.1886 when the source curve is omitted. Its still and movie messages now describe this accurately. Previous CLI highlight measurements with no explicit source used plain BT.1886.

The new option uses the plain BT.1886 channel ratios for the existing chroma blend. The original shoulder and grain pass set the luminance target. Matching Y with the source primaries prevents shifts from treating Rec.709 samples as Rec.2020. Manual grading and output conversion follow as usual. The option adds a temporary frame and another chroma pass when enabled. No desktop control, viewer change or learned ACES change is included.

## Evidence

Twelve different Meridian shots were selected using visual checks of cheek locations, including low-light and strongly colored scenes. The paired SDRs include different curves, compression and creative grades. Several are shots of the same subjects. This limited sample cannot establish performance for all skin tones.

The native CLI rendered 48 linear Rec.2020 float32 masters. Each shot used the desktop source curve with default settings, the new option, chroma carry off and shoulder hue preservation off. Default and optional package renders were also compared to the previous build on three shots. The three default RGB arrays were identical.

| Cheek measurement | Default | SDR chroma option |
| --- | ---: | ---: |
| Asset 0000521, excess chroma relative to graded SDR | 123.01% | <0.001% |
| Asset 0000521, absolute hue difference from graded SDR | 5.30° | <0.001° |
| Asset 0000521, color error against HDR | 33.01 | 7.00 |
| Median across 12 shots, color error against HDR | 10.90 | 10.70 |
| Median across 12 shots, absolute hue difference from HDR | 10.15° | 11.55° |

The graded inputs already differed from the HDR references by a median of 11.56° in cheek hue. The option preserved the input grade more closely. HDR color error increased by 1.05 on asset 0000303 and 1.77 on 0000268. The broad sample of every fourth pixel in each dimension gave median HDR color error of 15.56 by default and 15.53 with the option. This is a shot-specific choice.

Maximum change in output Y across all 12 frames above 0.1 nit was 0.00000025 stop or less. Tests also covered neutral patches, saturated primaries, incompatible requests, serialization, and omitting the flag by default. The targeted suite passed 158 tests in 59 suites. The internal package passed its smoke test.

## Measurement and reproduction

The SDR reference is Rec.709 at gamma 2.4 with 203-nit white. Each comparison matches luminance before computing chromatic error in the ICtCp plane using the project's ITP weights. Color error is the length of the weighted chroma difference, excluding intensity. Hue is the angular difference and chroma is the ratio of vector lengths. Hue and chroma comparisons exclude vectors shorter than three weighted units. HDR exposure uses the existing Step 10 midtone fit. Each shot contributes one median to the summary. These are pixel measurements without a calibrated monitor or motion evaluation.

```powershell
.venv/Scripts/python.exe tools/audit_1_5/skin_quality.py build/rc1_app_audit/cli/Release/rudra-native.exe reports/rc1_app_audit/pq-skin/recheck
```

Requires the local Step 10 paired corpus. The script includes the checked sample coordinates. The original results are in reports/rc1_app_audit/pq-skin/run4/scores.json and the local inspection plot is in reports/rc1_app_audit/pq-skin/patches.png.
