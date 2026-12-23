# RUDRA 1.5 release audit of AI Fill and Reflection

Windows working tree based on `4c575dc3`, 22 December 2026. The UI layout, model weights, grade defaults and encoder defaults are unchanged. The follow-up below adds two optional processing modes. Final release still depends on [standard HEVC verification](RC2_PHASE1_VERIFICATION.md).

## Findings and corrections

| Finding | Change | Evidence |
|---|---|---|
| A preview was indexed by frame and a completed fill was accepted by frame count. An unrelated shot of the same length could inherit the previous result. | Opening or clearing media invalidates viewer state. Late preview callbacks check the shot revision at master, fill and display completion. Completed jobs retain their review path. Queued shots cannot replace the open shot's viewer fill. | The desktop test replaces a one-frame folder, then reloads the same path. Both discard the seeded preview, mask, frames and cache while retaining the review path. |
| A short preview could override a newer completed fill. | When a full delivery covers the current shot, discard the pinned preview and rescan the output after the optional in-place move. Stop before starting a fill if the source changed during master generation. | Code review and desktop suite. An interactive shot switch during GPU generation still needs manual exercise. |
| The decoded fill cache retained every visited frame. | Bound cached RGB data to 128 MiB and 16 entries, evicting distant frames first. This limit excludes the pinned preview, model memory and active viewer buffers. | Bidirectional scrub test for small frames and full HD. The cache holds five 1920 × 1080 float RGB frames. |
| The generated matte and changed RGB count could differ. | Preserve `rudra.generated` and `generated_fraction` as coverage. Add `changed_pixels` and `changed_fraction` after gamut conversion and output quantization. Show both percentages at completion. | Decoded EXR comparisons for ACEScg float and ACES 2065-1 half plus a real v5 CUDA run. |
| A tracking pass could still match the same paths and grade after a reload. | Discard work from an earlier shot revision. Existing cancellation and key checks remain. | Source review, tracking tests and desktop regression suite. |

## AI Fill v5 picture check

Local RTX 4080 SUPER, Wan2.1 VACE 1.3B and [v5 weights](models/genfill_v5/report_v5.json) verified by SHA-256. The synthetic input used nine 320 × 192 grayscale PNG frames and matching float ACEScg test masters made from normalized code raised to 2.4. A large white patch and a four-pixel strip stayed still. A smaller white patch moved four pixels per frame. The production Python backend ran offline with the analytic route, seed 0, 20 steps, threshold 240, shadows off, 8-pixel feather and the desktop v5 finish settings. The test used empty prompts and the default 33-frame window on a short shot.

| Measure | Result |
|---|---:|
| Positive mask samples across all nine frames | 49,104 of 552,960 (8.88%) |
| Samples with a changed RGB value | 37,774 (6.83%) |
| Changes outside the mask | 0 |
| Maximum consecutive change in the fixed patch interior | 0.0056 stop |
| Maximum consecutive change in the moving patch interior | 0.1554 stop |
| Thin strip | Mask covered the strip, RGB stayed unchanged |

A repeat after the reporting changes reproduced every decoded RGB channel and generated matte exactly. The reported changed count agreed with decoded EXRs. The CUDA run reported 4.73 GB peak allocated and 5.01 GB reserved in swap mode. Initial model loading took 276 seconds. A warm repeat with four CPU threads loaded in 7.5 seconds. Cache state and thread count both changed, so this comparison cannot establish a speedup.

The patch metric is the maximum absolute step in log2 mean linear RGB in the patch interior. For frame i the moving sample covers columns 205+4i through 217+4i and rows 65 through 81. The fixed sample covers columns 55 through 114 and rows 50 through 84. The application flagged zero frames. The moving result warrants a motion-following stability test on real highlights. This diagnostic uses a different measurement from the HEVC flicker gate. No default smoothing or brightness change is justified by this short fixture alone.

## Reflection dimming and tracking

The analytic preview uses the master grading path. The master job assigns frame numbers for animated amount and window keys. [Tracking](RC1_REFLECTION_TRACKING.md) remains a single manually drawn window. A loss of texture can stop tracking, and motion behind glass can attract the tracker.

The existing 100-frame pan measured 0.013574 pixel maximum centre error. A new deterministic 352 × 192 test applies a 4-pixel horizontal and -2-pixel vertical shift, 2.005-degree rotation and 1.025× scale to a textured field. Ellipse, rectangle and free shape passed forward and reverse checks. Centre error stayed within 0.5 pixel per axis, angle within 0.5 degree and free vertices returned within one pixel. The blank-frame test preserved the last valid window. These tests establish geometry on synthetic texture. They do not establish separation quality on reflective glass.

The next picture comparison should include glass with independent background motion, a subject crossing a reflection, and a thin light against a dark surface. Check the tracked edge and brightness on both sides of the mask, compare the master to the paused viewer at keyed and intermediate frames, and preserve deliberate motion and grain.

## Verification record

- 85 native and 60 desktop tests passed using the Fill, Reflection and MaskTrack filters. Layer check passed.
- 77 Python tests passed across core, v5, settle, focus, flicker meter, run and EXR compression. The two bpy-dependent functions skipped by pytest passed separately inside Blender 5.1.2 in background mode.
- Local evidence is under `%TEMP%/rudra150-1f88c75d` in the two `*-fill2.xml` reports, `fill-py-final.log`, `blender-fill.log` and `fill-audit/{exact,verified}`. Models and render outputs are excluded from the source changes.

## Follow-up development measurements

Both corrections are experimental and disabled by default. To compare in the rebuilt desktop, set `RUDRA_ISOLATED_LIGHTS=1` and/or `RUDRA_PROTECT_GLASS=1` for that launch. The fill backend also accepts `--isolated-lights` with region re-render. Its JSON records `isolated_lights`. The analytic reflection request records `protect_shadows` when enabled and passes it through master JSON. These are launch settings. Set them again when reopening a project for comparison.

### AI Fill

The finish now considers nearly white connected shapes inside the current generation region. It uses a tapered contribution for an isolated narrow light lost to the blur. For a translated light with sufficient shape agreement it blends the current generated core's log luminance with its aligned previous value. The mask and chroma remain current. Duplicate shapes, large jumps and cuts can disable the match. This is a translation model and does not solve complex deformations.

| Nine-frame v5 CUDA check | Original | Candidate |
|---|---:|---:|
| Moving test patch, largest step in stops | 0.15545 | 0.07806 |
| Fixed test patch, largest step in stops | 0.00559 | 0.00559 |
| Four-pixel white strip, mean linear RGB relative to test white | 1.000 | 1.984 |
| Four-pixel white strip, largest step in stops | 0 | 0.02913 |
| Moving phone highlight, largest step in stops | 0.0059 | 0.0020 |
| Phone highlight interior, largest step in stops | 0.0345 | 0.0309 |
| Watch highlight, largest step in stops | 0.0051 | 0.0051 |

The strip gained brightness with a small temporal cost. The moving synthetic patch's mean increased from 5.626 to 5.871. No pixels changed outside the generated mask. The measured phone region had 29,518 RGB changes across nine frames. The already bright watch render was numerically unchanged. Both retained identical coverage masks. The first strict detector missed all sampled video candidates and was replaced before these results.

For the video checks, frames 50–58 of the watch and phone clips were resized to 832 × 464, with test masters built from code raised to 2.4. The measurement follows the largest connected area with all three source codes at least 250. Its interior is deeper than half its maximum distance from the edge. These tests cover the v5 backend with controlled masters. They do not qualify long shots, full-resolution generation or the learned ACES route.

### Reflection on glass

The new soft limit operates on strong estimated veil subtraction. Bright neutral glare gets more protection. Shadows keep a higher subtraction limit. The tests compare the native frame separator at maximum dimming to the original algorithm and to an interpolation of the original result matching the protected mean luminance.

Ten MP4 clips from the supplied folder contributed six frames each at 480 pixels wide. Frames 15, 55 and 95 informed the choice between a broad, narrow and adaptive correction. Frames 25, 70 and 110 were checked afterwards. These are additional frames from the same clips. The private clip names and media are excluded. No registered glass or negative-control material was scored. Four [published real photographs](https://github.com/ceciliavision/perceptual-reflection-removal/tree/master/test_images/real) were checked separately.

| Additional 30 frames | Original | Matched slider | Adaptive |
|---|---:|---:|---:|
| Channels falling below 1% of their input | 1.9305% | 0.2838% | 0.0555% |
| Mean dimming inside the window | 55.09% | 53.65% | 53.65% |
| Added veil, absolute linear luma error | 0.19128 | 0.18104 | 0.18096 |
| Added veil, absolute log luma error in stops | 1.43382 | 1.26364 | 1.27106 |

The clipping metric includes channels above 0.003 scene-linear within the hard interior of a feathered ellipse. A second pass adds a known Gaussian veil to the same frame and compares against that frame before addition. The added veil is 0.12 times RGB (0.85, 1, 1.1), attenuated by exp(-5 times squared normalized elliptical radius). Log error uses a 0.002 floor offset. Every tested output was finite and unchanged outside the window. On the four photographs, the added-veil linear error averaged 0.06610 originally and 0.06555 with protection.

The main gain is fewer crushed channels. The adaptive result leaves slightly more light, and the matched slider has a small advantage in log error on the additional video frames. The phone still shows a ring around a saturated reflection. No clean plate is available for the original reflections, so the measurements cannot establish faithful removal or restoration of hidden detail. Keep final picture approval open.

### Regression results

86 native tests, 60 desktop tests and 87 Python tests passed. The two Blender-only functions were exercised separately during the initial audit. Layering and whitespace checks passed. Evidence under the same temporary root includes `glass-real/final-stats.json`, `fill-audit/final4`, `fill-audit/0`, `fill-audit/6`, the two `*-lightsfinal.xml` files and `py-lights.log`.
