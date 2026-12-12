# RUDRA HDR quality assurance: specification

12 Dec 2026. Status: **specification, report schema version 2**. Milestones M1 and M4 implement the reference meter in
Python (`rudra/qa/hdr_qa.py`, thresholds in `configs/qa_hdr_report.json`, tests in `tests/test_hdr_qa.py`). The
native port (M2) and its integration into renders (M3) are proposals.

## 1. Purpose

Every render gets a report that says what was measured about the picture, how sure RUDRA is of what it rebuilt, and
which parts were inferred rather than read from the source. One machine-readable file (JSON) and one human-readable
file (Markdown) per render, on every route (EXR master, movie, sequence).

Today these numbers exist in pieces:
- `rudra/qc.py` / `deliver/qc.hpp`: per-frame QC of one reconstruction against its SDR (do-no-harm, chroma shift,
  noise, clip gain, invalid values).
- `deliver/video_qc.hpp`: container, tags, timestamps, SEI, audio and decode for movies.
- `video/src/convert.cpp`: per-frame `flicker_ev` and `local_flicker_ev` for movie exports only.
- `deliver/master.cpp`: the pixel classes and confidence (`rudra.class`, `rudra.confidence`) for EXR masters.
- `app/qc_report.cpp`: for the learned route's masters, the share outside P3-D65, MaxCLL specks, frames whose MaxFALL
  jumps more than half a stop against both neighbours, and the AI fill's flicker.
- `tools/step10_flicker.py`: the research flicker gate, on clipped still pixels only.

This spec doesn't replace any of them. It adds the **sequence** level that's missing: continuity, temporal stability
across every luminance band, gamut and clipping over the shot, metadata cross-checks, and the provenance shares. Each
number is labelled with the kind of fact it is.

## 2. The four kinds of fact (mandatory)

Every value in a report sits in exactly one of these sections. The section names are part of the schema.

| Section | Contains | Example | Never contains |
|---|---|---|---|
| `source` | What the input says about itself, read, not computed from the render | frame count, size, declared colour tags, the share of source pixels at code ≥ 250 | anything from the render |
| `measured` | Properties of the rendered pixels, computed exactly | MaxCLL, share outside P3-D65, NaN count, p95 flicker on still pixels | estimates of truth |
| `estimated` | RUDRA's own scores of how well the SDR constrains what it rebuilt | mean `rudra.confidence` over changed pixels | probabilities: the confidence is a constraint score, not a calibrated probability (`core/composite.hpp`) |
| `inferred` | How much of the picture was extrapolated or generated | shares of the `estimated` and `generated` pixel classes, the `rudra.reconstructed` share | the words "recovered" or "restored" |

The Markdown report repeats the section names as headings. Its wording for inferred pixels is fixed: "extrapolated
where the SDR held no information" (class 3) and "generated: plausible, not recovered" (class 4). A test enforces
that the report never calls inferred pixels recovered.

## 3. Inputs

| Input | Required | Notes |
|---|---|---|
| Rendered frames, `(H, W, 3)` float | yes | In their stored encoding. Linear only in v1 (EXR masters). Movies are decoded to linear first, which is a later milestone |
| `encoding.primaries` | yes | `rec2020`, `ap0`, `ap1`, `rec709`, `p3d65`. No default: unknown primaries are refused, not assumed |
| `encoding.unit_nits` | yes | Nits that 1.0 stands for. RUDRA's scene-linear masters use 203 (`core/color.hpp` `kDiffuseWhite`) |
| `encoding.referred` | yes | `scene` or `display`. A display-referred MaxCLL isn't compared with a scene-referred one |
| Frame numbers | no | From file names. Gaps become `missing_frames` |
| Source codes, `(H, W, 3)` 8-bit | no | Needed for still-pixel flicker, source facts and bands. Without them those checks are `not_measured`, with the reason |
| Pixel class plane | no | `PixelClass` 0–4 per pixel (`rudra.class` × 4 in a master) |
| Confidence plane | no | `rudra.confidence` |
| Reconstruction mask | no | `rudra.reconstructed` (learned route) |
| Declared metadata | no | `maxcll`, `maxfall` and their `referred` |
| Mastering peak | no | Nits. Turns on the "at the delivery peak" clipping measure |
| Cuts | no | Frame indices that start a shot. Otherwise detected (§4.7) |

## 4. Measures (version 1)

Luminance `Y` uses Rec.2020 weights after converting to Rec.2020. MaxRGB is max(R, G, B) in the stored primaries,
in nits, as CTA-861.3 and `rudra/delivery/metadata.py` use it.

### 4.1 Frame integrity (`measured.integrity`)
- Missing frame numbers inside the first–last range.
- Frames whose size or channel count differs from the first.
- Frames that couldn't be read (CLI only).

### 4.2 Invalid values (`measured.invalid`)
- **Failed (limit 0):** NaN and ±Inf in the stored values (as `rudra/qc.py` counts them), and **negative luminance**.
  Light can't be negative, so a negative luminance is a sign error. The learned route's own appearance check uses the
  same rule ("no new negative luminance", provenance `new_negative_luminance`).
- **Counted, not failed:**
  - negative components in the stored primaries. These are colours outside that gamut, and ACEScg masters are signed
    by contract;
  - pixels outside AP0's triangle. ACEScg's own red and green primaries sit just outside it, so a saturated but
    valid ACEScg value lands there.

*How this definition was settled.* It changed twice on 12 Dec 2026, during the first real-data runs, and both changes
are recorded here. The limit stayed 0 throughout.
- **Run 1** counted any negative stored component as a failure, which is `configs/qc_reconstruction.json`'s rule for
  RUDRA's Rec.2020 output. It failed an ACEScg master for one pixel, AP1 (130, 72, −0.08), whose luminance is
  positive.
- **Run 2** failed negative AP0 components instead. That flagged 148,665 pixels whose AP1 values were all
  non-negative, because AP1's red primary lies outside AP0's red–green edge.
- **The rule above** follows the product's existing physical rule. Both other counts stay in every report.

Both superseded runs are kept in `reports/qa_m1/superseded/`.

### 4.3 Luminance distribution (`measured.luminance`)
- Per frame: `rudra.delivery.metadata.analyze_frame` on MaxRGB nits (min, average, max, the nine percentiles).
- Sequence: MaxCLL and MaxFALL from `maxcll_maxfall` (CTA-861.3, ceiling). For a scene-referred master these are
  scene values, labelled as such, not display metadata.
- The p99.98 of MaxRGB, and the "speck ratio" MaxCLL / max(p99.98, 203). Above 4 with MaxCLL > 1,000 nits, MaxCLL is
  set by a few pixels (`app/qc_report.hpp` `kQcSpeckRatio`, `kQcSpeckMinNits`).

### 4.4 Highlight clipping (`measured.clipping`)
- **Plateau share**: pixels whose MaxRGB is within 1e-4 (relative) of the frame's own maximum, counted only when that
  maximum is above diffuse white. A large plateau is a ceiling: the highlight was clipped a second time.
- **At the delivery peak**: with a mastering peak, the share of pixels whose MaxRGB ≥ the peak. These are clipped or
  tone-mapped by the delivery.
- **Source clipped share** (in `source`): pixels whose source max code is ≥ 250, for context.

### 4.5 Gamut excursions (`measured.gamut`)
Each pixel is converted from the stored primaries to Rec.709, P3-D65 and Rec.2020 (`rudra.delivery.colorspace`,
Bradford). A pixel is outside a gamut when its smallest component there is below `-tol × max(|components|)`, with
tol = 1e-3, and its luminance is above 0.01 × diffuse white, so near-black noise doesn't count. The report gives the
share per frame and the worst frame. The review limit for P3-D65 is 1 % of pixels (`app/qc_report.hpp`
`kQcOutOfP3ReviewPct`).

### 4.6 Temporal stability (`measured.temporal`)
Three measures. All reset at cuts (§4.7): the first frame of a shot is never compared with the frame before it.

**Analysis size.** The 0.10-stop limit was set on frames 960 wide (`tools/step10_flicker.py --width`). A wider render's
light, and the source codes with it, are area-averaged to that width before the temporal measures
(`temporal_analysis_width`). The gate rebuilt its frames at 960, while this averages a full-size render, so the two
are close but not identical. The report records the size it used.

Below the clip, a block of the analysis grid counts as still only when **every** full-size source pixel in it is
bit-identical. Codes that match after averaging can hide pixels that moved. Run 1 (full size) and run 2 (averaged
codes) measured the shadows of the same render at p95 0.05 and 0.36 stop, and the difference was source motion, not
processing. The clipped band keeps the gate's own rule on the averaged codes.

1. **Exposure change** (output only, always measured): |Δ mean log2 Y| between consecutive frames, over pixels with
   Y > 0. It includes legitimate scene change, so it's reported, never gated.
2. **Still-pixel flicker by band** (needs the source): over pixels whose source codes hold still, |Δ log2 Y_out|.
   Bands come from the source's max code in the current frame:

   | Band | Source max code | Still means | Why |
   |---|---|---|---|
   | `clipped` | ≥ 250 | every channel moved ≤ 2 codes | **Identical to the Step 10 gate's meter** (`tools/step10_flicker.py` `Meter`, the definition every 1.5 flicker gate used). A test holds the two equal |
   | `highlights` | 192–249 | every channel moved 0 codes | Exact stillness, so any change in the output was made by processing, with no assumption about the source curve |
   | `midtones` | 64–191 | 0 codes | as above |
   | `shadows` | 1–63 | 0 codes | as above. Code 0 is left out, because log of a crushed black is noise |

   For each band, the p50, p95 and maximum (from a histogram with 0.001-stop bins, 0–4 stops, as `Meter` builds it)
   and the **number of pixels measured**. A band with fewer than `temporal_min_pixels` measured pixels is
   `not_measured`, never a pass. Reporting the count is what stops a meter from passing because it measured nothing.
3. **Exposure flicker relative to the source** (M4; needs the source and its declared transfer and primaries, never
   assumed): the movie export's own measure, `rudra/video.py` `exposure_cells` (as `video/src/convert.cpp` ports
   it). That is log2 of a 36 × 64 area thumbnail of each luminance, with 1.0 = diffuse white and the source read
   through its transfer as `transfer_to_linear` reads it. The global value is |(Δ mean of the render's cells) −
   (Δ mean of the source's cells)|; the local value is the mean over cells of the same difference. A fade in the
   source is therefore not flicker, and a pulse the source doesn't have is. Reported as p95, maximum and mean over
   frame pairs; never compared across a cut. **REVIEW only** above 0.10 stop until a limit is registered on B0.

### 4.7 Cuts (`source.cuts` or `measured.cuts`)
Given cuts are used as they are. Otherwise `rudra.delivery.metadata.detect_shots` runs on the output's per-frame
statistics (threshold 0.35, the product's own shot detector for dynamic metadata). The report records which one.

### 4.8 Provenance shares (`estimated`, `inferred`)
With a class plane: the share of each class (`preserved`, `follows`, `reconstructed`, `estimated`, `generated`), per
frame and over the sequence. `inferred.share` = `estimated` + `generated`. With a confidence plane: the mean confidence
over pixels that aren't `preserved` or `follows`. With `rudra.reconstructed`: the share > 0.

### 4.9 Metadata correctness (`measured.metadata`)
Declared MaxCLL and MaxFALL against the measured ones, when both have the same `referred`. The tolerance is the
larger of 1 nit and 0.5 %, because a half-float EXR quantises the values the master measured in float32. A difference
in `referred` is reported as "not comparable", not as a failure.

### 4.10 Structure and detail against the source (`measured.structure`, M4)
Per frame, at full size, on pixels whose source max code is 16–249, that lie at least three blur radii from any pixel
that isn't, and whose source luma varies by at least 2 codes over the blur radius (texture, not 8-bit steps that Clean
skies removes on purpose):
1. **The render's own tone curve is fitted from the source.** The render's log2 luminance is averaged in 64 bins of
   the source's log2 luminance (read through its transfer), both blurred to four times the detail radius. The fit
   therefore sees levels, not fine detail. A curve, an exposure or a fade changes nothing; a blur or noise in the
   render can't bend the fit to hide itself. Beyond the fitted range the curve continues along its end slopes.
2. **Fine detail** is each image minus a Gaussian blur of 2 px: the render's log2 luminance, and the source mapped
   through the fitted curve.
3. **Detail ratio** = RMS of the render's fine detail ÷ RMS of the source's. 1.0 is the source's own detail; under 1
   is detail lost or codec noise cleaned, which a person decides between; over 1 is detail, noise or sharpening
   added. **Correlation** of the two fine-detail images: under 0.90, the detail isn't the source's (misalignment,
   ghosting, replaced texture, noise).

Without a declared transfer the source's luma code stands in. That's an approximation, and the basis says so: the
curve's bend and colour detail move the ratio by up to about 0.1. All three checks are **REVIEW only**, with
provisional limits (0.85, 1.25, 0.90) set before any real footage was measured, until registered on B0.

### 4.11 Not in version 2 (always listed under `not_measured`)
- Motion consistency (needs the motion module; planned with the temporal engine).
- Movies (needs a linear decode; planned with M3).

## 5. Checks and verdict

Each check has an id, its section, a value, a limit, a verdict (`PASS`, `REVIEW`, `FAIL`, `NOT_MEASURED`) and the
reason from the config.

| Check | Verdict rule (limits in `configs/qa_hdr_report.json`) |
|---|---|
| `integrity.missing_frames` | FAIL if any |
| `integrity.size_mismatch` | FAIL if any |
| `invalid.nan`, `invalid.inf`, `invalid.negative_luminance` | FAIL above 0 |
| `temporal.still_p95.<band>` | FAIL above 0.10 stop (the 1.5 flicker gate); NOT_MEASURED below the pixel minimum or without a source |
| `gamut.outside_p3d65` | REVIEW above 1 % in any frame |
| `luminance.maxcll_speck` | REVIEW when the ratio is above 4 and MaxCLL is above 1,000 nits |
| `clipping.plateau` | REVIEW above 0.5 % of a frame |
| `temporal.source_relative_exposure` | REVIEW above 0.10 stop p95 (provisional); NOT_MEASURED without the source's transfer and primaries |
| `structure.detail_lost`, `structure.detail_added`, `structure.correlation` | REVIEW below 0.85, above 1.25, below 0.90 (provisional); NOT_MEASURED with no frame of 1,000 textured pixels |
| `metadata.maxcll`, `metadata.maxfall` | FAIL outside the tolerance. With nothing declared there is no check; a declaration of a different `referred` is recorded as "not comparable" with its reason, not checked |

The overall verdict is `FAIL` if any check fails, otherwise `REVIEW` if any check needs review, otherwise `PASS`.
`complete` is `false` whenever any check is `NOT_MEASURED`, and the Markdown report says which ones, at the top.
Thresholds are never widened to make a render pass. Each carries its reason and its source, as
`configs/qc_reconstruction.json` does.

## 6. Report schema (version 2)

Version 2 (M4, 12 Dec 2026) adds `measured.temporal.source_relative_exposure`, `measured.structure` and their checks.
Version 1 had neither.

```json
{
  "schema": "rudra.hdr_qa", "version": 2,
  "tool": {"name": "rudra.qa.hdr_qa", "rudra_version": "1.5.0", "config_sha256": "…"},
  "render": {"frames": 97, "width": 1920, "height": 1080, "encoding": {"primaries": "ap1", "unit_nits": 203, "referred": "scene"}},
  "source": {"present": true, "clipped_share": 0.012, "cuts": {"from": "detected", "frames": [0]}},
  "measured": {"integrity": {}, "invalid": {}, "luminance": {}, "clipping": {}, "gamut": {}, "temporal": {},
               "structure": {}, "metadata": {}},
  "estimated": {"mean_confidence_changed": 0.61},
  "inferred": {"share": 0.004, "estimated_share": 0.003, "generated_share": 0.001},
  "checks": [{"id": "temporal.still_p95.clipped", "section": "measured", "value": 0.041, "limit": 0.10,
              "verdict": "PASS", "reason": "…"}],
  "not_measured": [{"what": "motion_consistency", "kind": "not_in_v1", "why": "needs the motion module"}],
  "verdict": "PASS", "complete": false
}
```

Keys are added only by raising `version`. A reader must refuse a version it doesn't know.

## 7. Where it runs

| Stage | What | Status |
|---|---|---|
| M1 | Python reference: library and `python -m rudra.qa.hdr_qa` on EXR sequences | **Implemented** (this change) |
| M2 | C++ port in `core/qa_metrics.*` and `deliver/qa_report.*`, held to the Python by goldens (`tools/emit_qa_golden.py`) | Proposed |
| M3 | Written beside every master and movie (`<render>_qa.json`, `_qa.md`); in Queue results; movies decoded to linear | Proposed, **needs approval**: it adds files to every render |
| M4 | Structure and detail against the source; source-relative exposure flicker | **Implemented** (12 Dec 2026, schema version 2) |

## 8. Tests (M1)

`tests/test_hdr_qa.py` has 22 tests (17 from M1, 5 from M4), all passing on 12 Dec 2026 (Python 3.10, numpy 2.2.6, in
the device VM). They use synthetic frames with known answers. They test the **meter's correctness**, not image quality, and are never cited as
evidence of real-world quality:
- a still sequence has zero flicker in every band;
- a 0.2-stop pulse on still mid-tones is found in that band only;
- the `clipped` band's histogram equals `tools/step10_flicker.Meter`'s, bin for bin, on the same frames;
- a cut resets the comparison, and detection finds it;
- NaN, Inf and negative luminance fail; a colour outside the stored gamut is counted, not failed;
- a missing frame number and a size change fail;
- a pixel outside P3-D65 is counted, and dark noise isn't judged;
- MaxCLL and MaxFALL equal `metadata.maxcll_maxfall`;
- declared metadata within tolerance passes, outside it fails, and a different `referred` isn't compared;
- class shares add to 1, the inferred share is estimated + generated, and neither report says "recovered";
- unknown primaries, a non-positive unit and an unknown `referred` are refused;
- a band with too few pixels, or no source, is `NOT_MEASURED`, and the report is then not `complete`;
- a wide render is measured in time at the analysis width, and below the clip a block is still only if every pixel
  in it is;
- every limit in the config names its source;
- the command line writes both reports and refuses to overwrite them;
- M4: a fade in the source is not flicker, while a pulse the source doesn't have is flagged; detail follows the
  source at any exposure and through another tone curve (ratio 1.000), and a blur is caught; added noise raises the
  ratio and lowers the correlation; the source's transfer is never assumed, and the luma-code fallback stays within
  0.1.

## 9. First real-data run (informational)

`reports/qa_m1/water_learned_master/`: the meter on an existing render found in `tmp/09V_test/learned_v5/water/`. It
is a learned ACES 2.0 master from 23 Nov 2026 (model contract `aces2_ap1_reconstruction_v9_full_context_experimental`,
an experimental build, not 1.5's shipped output): 97 frames at 2560 × 1440, ACEScg, with the source's 8-bit frames
beside it.

| | Result |
|---|---|
| Integrity, NaN/Inf, negative luminance | PASS (7 stored negatives and 148,665 pixels outside AP0, counted) |
| Outside P3-D65 | worst frame 0.014 % (PASS) |
| Still-pixel flicker p95 at 960 × 540 | shadows 0.029, mid-tones 0.002, highlights 0.004 (PASS); **clipped 0.642 stop (FAIL)** |
| Verdict | **FAIL**; incomplete only for planned items (no class plane in this master) |

**With M4** (`reports/qa_m1/water_learned_master_m4/`, the same render, source read as BT.1886 / Rec.709, as its
provenance names it; 156 s for 97 frames):

| | Result |
|---|---|
| Exposure flicker beyond the source's own change | p95 0.065 stop, max 0.084 (frame 76): PASS. Cell by cell p95 0.199 stop |
| Detail ratio | median 0.909, worst 0.8505 (frame 23), most 0.940: PASS, the worst frame 0.0005 above the 0.85 review line, which was set before this run and not changed |
| Structure correlation | median 0.986, worst 0.979: PASS |
| Measured pixels | about 696,000 textured pixels a frame |

Reading of M4: the render follows the source's exposure, and its fine detail is the source's (correlation ≥ 0.98), at
about 91 % of its strength. The meter can't tell detail lost from codec noise cleaned, and this model's lock
dequantises 8-bit steps by design, so a person has to look at frame 23.

Reading of M1: below the clip, where the source is bit-identical, this render is steady. Where the source clips and holds
still, its reconstructed highlights change by more than half a stop between frames at the 95th percentile. The
numbers describe that one file and aren't a claim about 1.5. The water shot is one of the 10 check shots, which are
spent as a test set: nothing was tuned on it, and the meter's limits come from the existing gates. The M1 run took 119 s
for 97 frames on the device VM's CPU (about 1.2 s a frame at 2560 × 1440); with M4, 156 s (about 1.6 s a frame).
