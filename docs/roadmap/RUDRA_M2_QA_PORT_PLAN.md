# M2: the QA meter in C++ (gap G08), port plan (15 Dec 2026)

Goal: `rudra/qa/hdr_qa.py` (schema `rudra.hdr_qa` v2, about 900 lines) runs natively. The acceptance in
docs/roadmap/RUDRA_HDR_QA_SPEC.md and the 2.0 plan is byte-identical canonical JSON against Python goldens on
Windows, Linux and macOS. M3 (a QA report beside every render) and E4 (running MaxCLL/MaxFALL) build on it.

## What counts as canonical

- **The report as `QaMeter.report()` returns it**, serialized as the CLI writes it: `json.dumps(report, indent=1)`
  plus a newline.
- **Two fields are set to fixed values on both sides:** `tool.name` = "canonical" and `tool.rudra_version` = null.
  They name the program, not the measurement. `tool.config_sha256` stays.
- **Goldens come from the reference environment only** (the repo's `.venv` on Ahmed's PC, its NumPy and OpenCV
  pinned and recorded in the golden manifest). Never from a cloud copy.

`tools/emit_qa_golden.py` writes the cases and
the goldens to `native/tests/golden/qa_meter/` (inputs as .npy, read by platform/npy.hpp).

## What the Python meter depends on, and where the native side stands

| Python | Used for | Native today | Exactness risk |
|---|---|---|---|
| float32 `x @ W2020` | luminance | — | numpy's float32 dot order; must match, with no FMA contraction |
| `metadata.analyze_frame`, `maxcll_maxfall` | MaxRGB stats, log histogram, MaxCLL/MaxFALL | `core/measure.hpp` (a port) | low, but its parity with metadata.py must be re-checked by these goldens |
| `colorspace.rgb_to_rgb_matrix` | gamut matrices, AP0 | `core/color.hpp`, `gamut.hpp` | matrices must be the same float32 values |
| `np.histogram` on 0.001-stop bins | flicker quantiles | — | bin edges are float64; a float32 value on an edge must land as numpy puts it |
| float32 `mean()` (pairwise summation) | mean log2 Y | — | numpy sums float32 pairwise in blocks of 8 × 16; port the same order |
| `cv2.resize(..., INTER_AREA)` | analysis width 960 | `core/video_predict.hpp area_resize` is torch's adaptive pool, **not** OpenCV's | **high**: reimplement OpenCV's area weights and sum order |
| `cv2.GaussianBlur(sigma)` float32 | structure and texture | none in core | **high**: OpenCV's kernel size rule, BORDER_REFLECT_101, separable float32 order |
| `cv2.dilate` square | structure exclusion | none | low (binary max) |
| `np.interp`, `np.bincount` | structure curve fit | — | medium: float64 order |
| `video.exposure_cells`, `transfer_to_linear` | M4 exposure flicker | `video_predict.hpp exposure_cells` | low (already a port) |
| Python float repr in `json.dumps` | output | `js_format.hpp` is JavaScript's rule, not Python's | must add Python's repr (shortest round-trip, exponent below 1e-4 and from 1e16) |

## Slices, each held to goldens before the next starts

1. **Numerics and JSON.**
   - `_round` (6 significant digits) and Python's float repr.
   - The JSON writer in `indent=1` form.
   - Luminance, invalid counts, plateau, at-peak, gamut shares, the 0–4 stop histogram and its quantile.
   - Goldens for the cases without a source.
2. **Temporal.**
   - Cut detection, still masks, the four bands, exposure change.
   - OpenCV-exact area resize.
   - Goldens for the cases with a source, including one wider than 960.
3. **M4.** Exposure cells, then structure and detail (OpenCV-exact Gaussian blur, dilate, the 64-bin curve fit).
4. **Report assembly.** Every check, verdict and section; the markdown report.
5. **Integration.** The `rudra-native qa` verb (shared with W2), the app's Check page, then M3.
6. **CI.** The golden test on Windows, Linux and macOS.

The C++ goes in `native/core` (`qa_metrics.hpp/.cpp`) with no new dependency. OpenCV stays out of the native build.
The two OpenCV operations are reimplemented from their documented algorithms, not copied.

## The risk Ahmed should know about now

OpenCV picks SIMD code paths by CPU at run time. Its float32 Gaussian blur and area resize can differ in the last bit
between machines. If they do, the Python meter itself won't give byte-identical reports on two PCs, and no port can
match one golden on three OSes. Slice 2 will measure this directly, by emitting the goldens twice with
`cv2.setUseOptimized(False)` and `True` on the same PC and comparing.

If they differ, the canonical form needs a decision. Options include pinning the Python reference to OpenCV's plain
path, or comparing those fields within a stated tolerance. That decision is Ahmed's; the acceptance is not loosened
here.

## Measured 15 Dec 2026: what OpenCV's code path changes

Run on Ahmed's PC: `tmp\M2_GOLDENS_1_5.cmd` (Python 3.13.2, NumPy 2.5.1, OpenCV 5.0.0, Windows AMD64). It emitted the
seven goldens with `cv2.setUseOptimized(True)` and again with `False`.

- **Identical either way (3 of 7):** invalid_gamut, gaps_and_size, provenance.
- **Different (4 of 7):** still_bands, wide_resize, cuts_given and cuts_detected, in **the M4 structure measures
  only**:
  - `detail_ratio` and `structure_correlation` differ in the 6th significant digit (about 1e-6 relative).
  - `structure_pixels` differs by one pixel in about 30,000 (the texture mask's threshold on a blurred variance).
- **Identical in every case:** the still-pixel flicker bands, exposure change, luminance, MaxCLL/MaxFALL, clipping,
  gamut, the area resize at 960 px (wide_resize) and every verdict.

So the flicker gate and every limit-bearing measure are reproducible across OpenCV's paths. The Gaussian blur is not,
in its last bits. Byte-identical canonical reports therefore needed a decision on the structure fields.

**Decision (Ahmed, 15 Dec 2026): pin to plain OpenCV.**
- `rudra/qa/hdr_qa.py` runs its structure blur and dilate on OpenCV's plain path (`_blur`, `_dilate`). Its
  structure values shift once, in the 6th digit. No threshold changed.
- The goldens are re-emitted.
- The C++ port reproduces the plain algorithm.
- `tests/test_emit_qa_golden.py` holds that a report no longer depends on OpenCV's code path.
- Byte-identical stays the rule for every field.
