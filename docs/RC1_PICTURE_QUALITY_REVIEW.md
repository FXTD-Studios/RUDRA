# RUDRA 1.5 RC1 picture-quality review

The [extended picture acceptance review](RC1_PICTURE_ACCEPTANCE.md) records remaining shadow and delivery failures. Final approval is on hold.

Keep the existing renderer defaults. The internal Windows package passed the automated review. The default renderer failed three of seven selected shadow checks and three of ten highlight checks. HEVC delivery also introduced excess dark-scene flicker. The optional adaptive flash correction is in a separate [Windows staging folder](RC1_TEMPORAL_QUALITY.md#staged-windows-verification). For affected shots, try the optional adaptive export mode first. The other controls address different problems and can change detail or color elsewhere.

## What to use

| Symptom | Suggested action | Evidence and limits |
| --- | --- | --- |
| Stationary reflections or lights flicker | Try `--bright-hold adaptive` on analytic video export | [Full clips](RC1_TEMPORAL_QUALITY.md) passed the 0.10-stop limit on 10/10 with adaptive and 7/10 by default. 03V improved from 0.247 to 0.082. Check genuine lighting changes for lag. |
| A broad clipped window or sky gains unsupported shading | Try `clip_fill_large_max_ev=0.5` | [Highlight comparison](RC1_LARGE_HIGHLIGHTS.md) reproduced all 17 results. Across the 11 additional frames the cap removed 54% of added edges but also lost 39% of matching edges. |
| A bright face looks too saturated | Compare `shoulder_sdr_chroma=true` with the SDR grade | [Twelve shots](RC1_SKIN_QUALITY.md) reproduced the earlier scores. Median HDR color error improved from 10.90 to 10.70 while median hue error rose from 10.15° to 11.55°. This affects all colors. |
| Faint lines disappear during 8-bit cleanup | Try `protect_texture=true` | [Texture tests](RC1_TEXTURE_QUALITY.md) restored one-code stripe contrast and retained ramp smoothing. Patterned noise may survive too. |
| Decoded black lifts during 8-bit cleanup | Try `protect_black=true` | [Shadow tests](RC1_SHADOW_QUALITY.md) found zero lifted black pixels with protection and no changes at nonzero source pixels in the still comparison. The default lift was below 0.00008 nit. |
| Checking HDR levels | Retain the current sequence delivery settings | [Mastering checks](RC1_HDR_MASTERING.md) found no brightness reversals at 1,000, 2,000 or 4,000 nits. HDR10 and HLG matched the expected neutral patch codes. ProRes 4444 and 422 HQ stayed within one 10-bit code on this route. |

## Combined movie check

The packaged CLI rendered a 12-frame 384 × 192 losslessly encoded 8-bit Rec.709 pattern through analytic BT.1886 Shoulder, Clean Skies and chroma carry. Each master used RGB16 PQ FFV1. At both 1,000 and 4,000 nits the test rendered all five options, omitted one at a time, omitted all and repeated the combination. Both replays matched every decoded RGB sample. Each omission changed the expected region. Removing black protection raised the dark field maximum from code 0 to 48 on the 16-bit scale.

The pattern includes a clipped window with an exterior gradient. A flat surround did not exercise the cap in the initial trial. Changes can extend outside the intended region. For example, switching black protection also changed some window pixels. This checks that the controls work together and render consistently. It does not demonstrate that enabling all five improves a real shot.

Run from the repository root with FFmpeg on PATH. Supply the packaged CLI path in `$cli`.

```powershell
foreach ($peak in 1000,4000) {
    .venv/Scripts/python.exe tools/audit_1_5/combined_quality.py $cli "reports/rc1_app_audit/combined-$peak.json" --peak $peak
    if ($LASTEXITCODE) { throw "Combined render failed at $peak nits" }
}
```

## Verification scope

All 271 targeted native tests across 71 suites passed. Local results are under `reports/rc1_app_audit/pq-final`. The latest pass reran highlight, color, shadow, texture, HDR delivery and combined checks. It uses the [previous viewer captures and 12-bit ACES codec comparison](RC1_PICTURE_QUALITY_BASELINE.md) and the full-length temporal run from the same revision. The desktop UI and renderer defaults remain unchanged.

The [Windows display check](RC1_DISPLAY_VERIFICATION.md) verified the HDR signal path and monitor switching. For final visual approval, compare a bright face, moving glints, a window and a dark fade on a calibrated HDR display. The subsequent [GPU preview check](RC1_GPU_PREVIEW.md) verified the opt-in Rec.709 hold calculation on four Windows graphics backends. The ten temporal clips were used for tuning, so unseen shots still need review.
