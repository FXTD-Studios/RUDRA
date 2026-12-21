# RC1 HDR mastering verification

The internal Windows RC1 package passed the native linear Rec.2020 EXR sequence delivery checks. No UI, renderer default, peak setting or codec selection changed.

## Highlight roll-off

When the shoulder rounded luminance to the target peak, saturated pixels reverted to channel scaling. This caused a sudden drop in brightness. The luminance fit now reaches white at the endpoint. The default sequence path also evaluates PQ in double precision before rounding to RGB16. The explicit scale mode retains its previous PQ arithmetic.

Eight ramps from 0 to 10,000 nits covered grey, RGB, CMY and a warm mixture. The independent reference uses a knee at 75% of peak. Measurements are decoded FFV1 RGB16 luminance in nits.

| Peak | Largest previous drop | Largest corrected drop | Maximum corrected reference error |
| --- | --- | --- | --- |
| 1,000 | 322.00 | 0 | 0.0696 |
| 2,000 | 118.60 | 0 | 0.1397 |
| 4,000 | 0.566 | 0 | 0.2821 |

Six Meridian samples at 640 × 360 gave 0.0622 nit maximum and 0.000644 nit mean absolute luminance error at the 1,000-nit setting.

## Encoded outputs

The previous packed RGB48 to limited-range YUV conversion raised neutral levels by up to three codes. Sequence YUV outputs now use planar RGB16 and FFmpeg zscale for the Rec.2020 matrix and range conversion. This requires FFmpeg with zscale.

Ten neutral patch centers in a seven-frame sequence were compared with the nearest 10-bit limited-range codes. The peak patch uses 4,000 nits before the shoulder.

| Output | Maximum code error | Peak code |
| --- | --- | --- |
| HDR10 Main 10 | 0 | 723 |
| HLG Main 10 | 0 | 940 |
| ProRes 4444 | 0.5 | 722.5 |
| ProRes 422 HQ | 1 | 722 |

At peak, HDR10 changed from code 725 to 723. The nearest representable PQ value decodes to about 1,004.2 nits. HLG changed from 943 to 940 at system gamma 1.2. ProRes 4444 uses 10-bit encoder input here. Its decoded 12-bit samples are divided by four for comparison. This test does not demonstrate true 12-bit input.

All four outputs carried the expected range, primaries, matrix and transfer tags. HDR10 carried a 1,000-nit mastering maximum and MaxCLL/MaxFALL of 1,000/348, matching the sequence including the chart. HLG carried no HDR10 static metadata.

## Evidence and limits

144 targeted native tests and the model-free package smoke test passed. Run `tools/audit_1_5/hdr_quality.py <cli> <report-folder>` with the project Python environment, local Meridian media and FFmpeg tools. The package results are in `reports/rc1_app_audit/pq-hdr-packaged`. The earlier ramp results and pre-conversion HEVC measurements are in `pq-hdr-before` under the same parent.

This checks file values and metadata. It does not certify monitor appearance, every export route, moving chroma detail or full-resolution temporal stability.
