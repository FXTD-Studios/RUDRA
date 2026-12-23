# RUDRA feature gap audit (toward 2.0)

12 Dec 2026. Repository `feature/1.5` at `b2c6936`, plus the uncommitted worktree from earlier sessions (24 modified,
17 added and 5 untracked files, which this audit didn't change). It comes from reading the source, headers, configs, tests and reports. No native build was
run in this session, so native tests are cited by file and name, not re-run. The last recorded Windows run is in the
7 Dec handoff: core 649/649, app 296 of 297, with the one failure since fixed. Python tests that were run are named
where they are cited.

## Classification

| Label | Meaning |
|---|---|
| **IMPLEMENTED** | Production code found, with named tests that exercise it |
| **PARTIAL** | Exists, but an important part of the capability is missing |
| **EXPERIMENTAL** | Shipped behind an "Experimental" label, or research code that isn't in the product |
| **MISSING** | No implementation found |
| **BROKEN** | Exists and fails its own stated requirement |
| **UNVERIFIED** | Not enough evidence in this session to tell |

A documented feature isn't counted as implemented on the strength of its documentation. Each row below names the
code that backs its label.

---

## 1. Application architecture

| Capability | Status | Evidence |
|---|---|---|
| Layered native app (platform → core → infer/media/render/deliver → video → engine → app) | IMPLEMENTED | `docs/NATIVE_ARCHITECTURE.md` §2. Enforced by `tools/check_layers.py` and CI `native.yml` job `layers` |
| One composite, two backends, parity test | IMPLEMENTED | `core/composite.hpp` (CPU fp32) and `render/shaders/composite.frag`. Parity is checked by `native.yml` jobs `core` and `parity`, and by the GPU probe `render/probe/gpu_parity.cpp` |
| Python reference as the oracle (goldens) | IMPLEMENTED | `tools/emit_*_golden.py`; CI job "Every golden, from this Python" |
| Generations and cancellation (stale results dropped) | IMPLEMENTED | `engine/scheduling.hpp`, `engine/frame_engine.hpp`, `test_engine.cpp` |
| Out-of-process models (learned route, AI fill) | IMPLEMENTED | `app/aces_engine.*` → `rudra-native aces-v2-serve`; `app/genfill_job.*` → `python -m rudra.genfill.run` |
| Large UI files | Risk, not a status | `main_window.cpp`, `layout.cpp` and `tests/test_app.cpp` hold most app behaviour (`docs/ai/map/OPEN_QUESTIONS.md`). Every 2.0 UI change costs more because of this |

**Reading.** The architecture is sound and already holds every principle the 2.0 brief asks for: deterministic CPU
masters, provenance, and refusing rather than guessing. 2.0 should extend these layers, not replace them.

## 2. Image-processing engine and 3–4. Analytic reconstruction

| Capability | Status | Evidence |
|---|---|---|
| Source curves (BT.1886 shoulder default, Reinhard, ACES 2 SDR inverse, sRGB, AgX-like, camera log …) | IMPLEMENTED | `core/source_curve.cpp`, `test_source_curve.cpp`; Source menu gates in `configs/experiments/source_menu_curves_1_5.json` |
| Auto source per shot (shoulder vs Reinhard from highlight ends) | IMPLEMENTED | `core/highlight_end.hpp` (row 72, registered gate passed); `test_highlight_end` cases in `native/tests` |
| Hue keeping on the shoulder | IMPLEMENTED | `ShoulderHueKeep.*` tests (row 21b); `deliver/src/master.cpp` `shoulder_hue_keep_of` |
| Clip fill (partly/fully clipped, small/large regions, near-clip detail) | IMPLEMENTED | `core/clip_fill.hpp`, `test_clip_fill.cpp` |
| Shadow reconstruction | PARTIAL | `RecoveryMode::Shadows` in `core/composite.hpp`, plus Clean compression's shadow clean. The analytic route has no learned shadow model. On the learned ACES route, shadows come from the model |
| Highlight roll-off control | IMPLEMENTED (delivery) | `core/grade.hpp` `shoulder_to_peak` (hue-preserving), `core/hdr10.hpp` `PeakFit::{Scale, KeepLuminance}` |
| Calibration (3 anchors) | IMPLEMENTED | `core/calibration.hpp`, monotonicity refusal |
| Reference-guided reconstruction | IMPLEMENTED (tone curve only) | `core/reference_fit.hpp`: a per-code curve fitted to a graded HDR frame, made monotone by isotonic regression, with the residual reported. It is global. No spatial or regional reference guidance exists |
| Clean skies (deband + temporal denoise on 8-bit lossy) | IMPLEMENTED | `core/clean_skies.hpp`, gated in `step15_clean_skies_1_5.json` |
| Dead pixel finder and fix | EXPERIMENTAL in the worktree | `core/dead_pixels.cpp`. Held-out registration A1 **FAIL** (commit 84bdb62). The uncommitted worktree labels it Experimental |
| Keep super-whites (headroom) | IMPLEMENTED | `video/headroom_*`, `--headroom-check` workflow, `test_headroom_*.cpp` |
| Material-aware reconstruction | MISSING | None found. Research: none |
| Semantic light detection (lamp vs white surface) | MISSING (research failed) | `configs/experiments/step13_light_surface_1_5.json`: +0.16 dB at -3 EV against a +0.3 dB target, not shipped |
| Source curve found from the picture (general) | MISSING (research failed) | Step 16 detector, macro score 0.29 |

## 5. Learned ACES 2.0 pipeline

| Capability | Status | Evidence |
|---|---|---|
| RUDRA ACES 2 model, exact inverse of the ACES 2.0 SDR output with an appearance lock | IMPLEMENTED | `core/aces_v2*.cpp`, `core/aces_lock.cpp`, `engine/aces_v2_job.*`, `test_aces_v2.cpp`, `test_aces_lock.cpp`; CI `shipped_model.yml` |
| Backends: LibTorch CUDA/MPS/CPU, ONNX Runtime DirectML/CoreML/CPU, with fallback | IMPLEMENTED | `infer/src/libtorch_backend.cpp`, `onnxruntime_backend.cpp`, `self_test.cpp`; CI Gate A (LibTorch vs ORT) |
| Linux GPU inference | MISSING | README system requirements: on Linux the learned model runs on the CPU |
| Applicability check (route only for ACES-made SDR) | IMPLEMENTED | `core/auto_settings.hpp` route rule; `app/qc_report.cpp` "curve_mismatch" review line |
| Learned shoulder, time-aware residual, retrained highlight model | MISSING (gates failed) | Steps 9 and 10 and row 22: release notes, "What is not in 1.5" |

## 6. AI highlight and region reconstruction (AI fill)

| Capability | Status | Evidence |
|---|---|---|
| AI fill v5 (region re-render, highlights only), out of process | EXPERIMENTAL (shipped, labelled) | `rudra/genfill/run.py`, `app/genfill_*`; the README calls it experimental |
| Provenance of generated pixels | IMPLEMENTED | `rudra.generated` EXR channel; `PixelClass::Generated` (confidence 0) in `core/composite.hpp`; "Keep the unfilled picture as a layer" |
| Temporal settling of slow pumping; stripe check | IMPLEMENTED | Release notes 1.5, AI fill section; QC stripe limit 0.03 stop |
| Cut awareness inside the fill's window loop | PARTIAL (uncommitted) | `rudra/genfill/run.py` `is_cut`, with the new `tests/test_genfill_cuts.py` |
| Never silently replaces source | IMPLEMENTED | A render includes the fill only when Deliver's AI fill is ticked; `fill_region.hpp` limits the pixels that change |

## 7. Reflection reconstruction

| Capability | Status | Evidence |
|---|---|---|
| Single-frame split inside an artist region (app and OFX), keys, bit-exact at 100 % | EXPERIMENTAL (shipped, labelled) | `core/reflection.cpp` (1,673 lines), `app/reflection_panel.cpp`; 36 `TEST`s in `test_reflection.cpp`. It failed its manual-region gate: 0.84 vs 0.51 stop, and flicker on 6 of 10 shots |
| Whole-shot estimators, Steps 26 / 26b / 26c | EXPERIMENTAL (research only) | `tools/step26*_reflection_shot.py`. 26: FAIL, 26b: GOOD, 26c: FAIL (V4) |
| Motion-aware alignment and per-pixel validity (Step 26d, Experiments 1, 2, 2b, 2c and the window cap) | EXPERIMENTAL (research only, dev data) | `tools/step26d/*.py`, `reports/step26d/*`. Exp 1: specificity improved, recall 24 %. Exp 2: specificity met, recall 2.8 %. Window cap v1: W1 **fail** (0.934 > 0.85), W2 pass. Test files: `tests/test_step26d_*.py` |
| Automatic glass detection | MISSING (gate failed) | Step 24 detector: recall 0.53, precision 0.64 against 0.6 each |

**Reading.** The reflection prototypes are not production-ready, and none of them should reach the product until it
passes both a reflection-quality gate and a no-reflection gate (rule in `docs/ai/map/subsystems/reflection.md`). The
26d work is the right direction. Its own reports say recall, not specificity, is now the limit.

## 8. Temporal processing and frame alignment

| Capability | Status | Evidence |
|---|---|---|
| Scalar holds across a shot (shadow weight, anchor), reset at cuts | IMPLEMENTED | `core/video_predict.hpp` ShadowSmoother; `engine/playback_hold.hpp` (`kShotHoldSeconds = 0.25`), so playback matches export |
| Static-pixel hold in movie export | IMPLEMENTED | `video/src/convert.cpp` `smoother.hold_pixels` |
| Motion-compensated temporal clean (compression) | IMPLEMENTED (pre-process only) | `core/motion_clean.hpp`: pyramid block matching, half-pixel refinement, per-pixel match weight; `test_motion_clean.cpp` (5 tests). It runs on the source copy, not on the reconstruction |
| Motion-compensated **reconstruction** (fields or residuals filtered along motion) | MISSING | Not in `core/`, `video/` or `engine/`. Step 28 (frame stacking) and Step 10 (time-aware residual) failed their gates |
| Optical flow (dense) | MISSING in the product | Only in research (`tools/step26d/motion_confidence.py`, OpenCV DIS) |
| Occlusion detection | MISSING in the product | Research only (26d forward-backward error); `motion_clean` has a per-pixel mismatch weight, which partly covers it |
| Scene-cut detection | IMPLEMENTED | `video/convert.hpp` `detect_cuts` (threshold 0.15), `core/metadata.hpp` `detect_shots` (0.35); EDL/FCPXML shots in `deliver/conform.hpp` |
| Flicker measurement in render reports | PARTIAL | Movie exports: `video/src/convert.cpp` writes `flicker_ev` (global exposure change beyond the source's) and `local_flicker_ev`, per frame and per shot. Learned-route masters: `app/qc_report.cpp` flags frames whose MaxFALL jumps more than half a stop against both neighbours, and the AI fill's own flicker (gate T, clipped still pixels). No route measures flicker of still pixels across the luminance range |
| Flicker gate coverage | PARTIAL | `tools/step10_flicker.py` `Meter` counts only pixels the SDR clips (code ≥ 250) that hold still. The 26d assessment records that it can't see mid-tone flicker |
| Known flicker limit | BROKEN against its own target | Release notes 1.5: on real exports 03V 0.25, water 0.15 and Porch 0.14 stop p95, against a 0.10 target. Row 20's fix failed its gate |
| Moving light sources and highlights | PARTIAL | Clip fill works per frame, with scalar holds. Nothing follows a moving highlight |

## 9–10. Colour management, OCIO and ACES

| Capability | Status | Evidence |
|---|---|---|
| Typed encodings (Transfer, Primaries incl. AP0, AP1, AWG4, Adobe RGB) | IMPLEMENTED | `core/color.hpp` |
| Exact primary conversion (Bradford, matrices built at run time) | IMPLEMENTED | `core/gamut.hpp` `convert_primaries`, a port of `rudra/delivery/colorspace.py` |
| OCIO-managed viewer (ACEScg/ACES2065-1 working space, user config or `$OCIO`) | IMPLEMENTED | `core/view_ocio.hpp`, `infer/src/ocio_viewer.cpp`, `app/colour_view.cpp`; `test_view_ocio.cpp` |
| OCIO config written beside masters | IMPLEMENTED | `deliver/exr.hpp` `ocio_config_text()` |
| Outputs through a user OCIO config (named output transforms) | MISSING | Masters use RUDRA's own transforms. OCIO is used only to view |
| ACES AMF | IMPLEMENTED | `core/aces_amf.cpp`, `test_aces_amf.cpp` |
| Input colour from tags (video: ffprobe; stills: ICC, cICP, sRGB, cHRM) | IMPLEMENTED | `media/video_probe.cpp`, `media/still_metadata.hpp` |
| Behaviour for **unknown** input colour | PARTIAL: assumes Rec.709 and says so | Movies: `open_video_source_sdr` fills in transfer and primaries as rec709 and records them in `assumed`; the matrix is BT.709 from 720 lines (`media/src/sequence.cpp:493`). Stills: "An untagged file is Rec.709 … a profile that matches none … is reported and read as Rec.709" (`still_metadata.hpp`). The UI shows **Not tagged** (`source_panel.cpp:317`). The Python `rudra video` instead **refuses** untagged input unless overrides are given (`docs/PROJECT_OVERVIEW.md`, Input). The surfaces don't agree |
| Wide-gamut SDR input in OFX | PARTIAL | Release notes: P3 and Rec.2020 SDR are flagged, not converted |

## 11. Export (EXR, HDR10, HLG, ProRes, DPX)

| Capability | Status | Evidence |
|---|---|---|
| ACES 2065-1 EXR (ST 2065-4 container) | IMPLEMENTED | `deliver/exr.hpp`, `test_aces_deliver.cpp` |
| ACEScg EXR (half/float, ZIP/ZIPS, …) | IMPLEMENTED | `deliver/exr.hpp` `ExrCompression`; Queue presets |
| Linear Rec.2020 EXR (float32) | IMPLEMENTED | Deliver's "Rec.2020 linear, float32"; super-whites EXR |
| ACEScct, LogC4 (ProRes, DPX 10-bit) | IMPLEMENTED | `core/log_encode.hpp`, `test_log_encode.cpp` |
| HDR10 HEVC 10-bit with MaxCLL/MaxFALL and mastering display (Rec.2020 or P3-D65) | IMPLEMENTED | `deliver/video_encode.hpp`, `video/convert.hpp`, `deliver/video_qc.hpp`; `test_video_encode.cpp`, `test_video_qc.cpp` |
| HLG (BT.2100 inverse OOTF + OETF, system gamma) | IMPLEMENTED | `core/hdr10.hpp`; PROJECT_OVERVIEW, HLG |
| ProRes 422, 422 HQ, 4444, 4444 XQ (PQ) | IMPLEMENTED | `video_encode.hpp` profiles; Queue preset "ProRes 4444 XQ PQ 1,000 nits" |
| Dolby Vision profile 8.1 RPU + XML (CM v4.0) | IMPLEMENTED | `deliver/dolby_vision.hpp`, byte-identical to dovi_tool 2.3 (`conform/test_dolby_vision.cpp`). No trims (L2/L8) |
| HDR10+ scene JSON (x265 / hdr10plus_tool) | IMPLEMENTED | `core/metadata.hpp` `to_hdr10plus_x265_json` |
| Alpha | PARTIAL | ProRes 4444 straight alpha, checked to within 128/65535 (`media/video_alpha.hpp`); EXR straight alpha (`exr.hpp`, 1 Nov). Not lossless for arbitrary 16-bit alpha (documented). HDR10/HLG can't carry alpha (format limit) |
| Audio preservation | IMPLEMENTED for the movie→movie route | `video/convert.hpp`; `video_qc.hpp` checks audio streams, offsets, rate and codec. **UNVERIFIED** for the AI fill MOV (made from EXR frames) and for a sequence→movie on the Queue |
| Atomic publish, never overwrite | IMPLEMENTED | `video_encode.hpp` publish; "Files are written whole or not at all" |
| Provenance sidecar (model SHA, params, version) | IMPLEMENTED | `deliver/sidecars.hpp`, `master.cpp`; `test_master_provenance.cpp` |
| Round-trip validation of each format | PARTIAL | Video QC reads tags back and decodes every frame; `sequence_encode` reads tags back. There's no pixel round-trip test that EXR → HDR10 → decode stays within a PQ code budget on real footage |

## 12. OFX (Resolve and Nuke)

| Capability | Status | Evidence |
|---|---|---|
| RUDRA SDR to HDR effect: analytic and learned routes, Source, Strength, limits, Output space, Alpha, AI fill, Reflection | IMPLEMENTED in code | `native/ofx/plugin.cpp` (parameters from line 821); `conform/test_ofx_*.cpp` with a fake engine and host |
| Mask variant (luminance of the input) | IMPLEMENTED in code | Release notes 1.5, OFX |
| Verified in Resolve and Nuke for 1.5 | UNVERIFIED | `docs/ai/map/subsystems/ofx.md`: "None of these are proven against Resolve or Nuke: the in-host check is a pending release blocker" |
| Engine default disagreement (libtorch/cuda vs onnxruntime/cpu) | UNVERIFIED | `OPEN_QUESTIONS.md` item 2 |

## 13. Masking and region selection

| Capability | Status | Evidence |
|---|---|---|
| Luminance region qualifiers (highlight, shadow, band, softness, pick from picture) | IMPLEMENTED | `composite.hpp` regions; `test_region.cpp` |
| Painted masks per Region EV band (≤ 4), brush, bilinear at any size | IMPLEMENTED | `core/masks.hpp` (`kMaxMaskBands = 4`), `test_masks.cpp` (8 tests) |
| Reflection window: ellipse or free shape, keys, soft edges | EXPERIMENTAL | `app/region_editor.*`, `reflection_panel.cpp` |
| OFX mask input with invert | IMPLEMENTED in code | `plugin.cpp` `kMaskInvert`, `kMaskUse` |
| Mask tracking | MISSING | Keys interpolate linearly. In OFX, the host's tracker drives the Mask |
| Shared mask model across app, Resolve and Nuke | MISSING | App masks are an RGBA8 PNG per project, and OFX takes the host's clip. There is no common schema |
| Temporal mask stability measure | MISSING | — |

## 14. GPU acceleration and memory

| Capability | Status | Evidence |
|---|---|---|
| GPU viewer on Metal, D3D12, Vulkan, GL (QRhi) | IMPLEMENTED | `render/`, Gate B probe |
| GPU inference with CPU fallback | IMPLEMENTED | Backend selector (`NATIVE_ARCHITECTURE.md` §5.4) |
| Tiled inference with feathered stitching | IMPLEMENTED | `core/tiling.hpp`, `infer/src/tiler.cpp` |
| VRAM awareness | PARTIAL | AI fill moves its transformer off the GPU on 16 GB cards and retries once in low-memory mode; Queue waits while another program holds ≥ 6 GB or ≥ 50 % of the GPU. There is no VRAM-based choice of model or precision |
| Multi-GPU | MISSING | No device index or per-GPU scheduling in `infer`, `engine` or `app` |
| Network-distributed rendering | MISSING | — |
| Analytic route on GPU for masters | By design, no | Masters run `composite.cpp` on the CPU in fp32 so files don't depend on the driver (P7) |

## 15. Batch processing and render queues

| Capability | Status | Evidence |
|---|---|---|
| Queue tab (presets, preflight, disk and time estimate, GPU sharing, Pause/Stop) | IMPLEMENTED | `app/batch_*`, `batch_preflight.*`, `batch_page.cpp:858` |
| Durable queues, byte-compatible with `rudra batch`, lock, state, resume | IMPLEMENTED | `deliver/queue.hpp` (ADR-008), `test_queue.cpp` |
| Resume granularity | PARTIAL | Per clip: "interrupted clips restart from frame one" (`PROJECT_OVERVIEW.md`, Batch queues). A stopped Queue render keeps its frames, but no per-frame resume was found |
| Failed-frame recovery (retry only the bad frames) | MISSING | — |
| Shot detection and per-shot settings in one render | IMPLEMENTED | `conform.hpp`, `shot_grades.hpp`, `convert.hpp` `shots_file` |
| Output validation | IMPLEMENTED for movies, PARTIAL for EXR | Video QC (above). EXR masters get a sidecar and per-frame QC (`deliver/qc.hpp`); learned-route masters also get `app/qc_report.cpp` (P3 share, MaxCLL specks, MaxFALL spikes). Frame continuity and still-pixel flicker aren't checked |

## 16. Cache and temporary files

| Capability | Status | Evidence |
|---|---|---|
| Playback disk cache (half float, LRU, 64 GB default, write then rename) | IMPLEMENTED | `app/disk_cache.*` |
| Movie frame cache keyed by path/size/mtime/count | IMPLEMENTED | `media/sequence.cpp` |
| Staging directories for exports | IMPLEMENTED | `StagingDir` in `video/src/convert.cpp` |
| Cleanup after hard termination | PARTIAL | "Temporary folders may remain after a hard process termination" (`PROJECT_OVERVIEW.md`) |

## 17. Tests, benchmarks and CI

| Item | Status | Evidence |
|---|---|---|
| Native GoogleTest | IMPLEMENTED | 1,006 `TEST(` macros counted in `native/tests`, `native/tests/conform` and `native/app/tests/test_app.cpp` |
| Python tests | IMPLEMENTED | 291 files and 1,557 `def test_` functions in `tests/` |
| CI | IMPLEMENTED | `.github/workflows/{tests,native,security,shipped_model,release}.yml` |
| Registered experiments with frozen gates | IMPLEMENTED | 301 files in `configs/experiments/` |
| Reproducible benchmark framework across categories (fire, water, neon, faces, archival, AI-generated …) | PARTIAL | Quality benchmark and ablation (`training/quality_benchmark.py`, `recovery_ablation.py`), the 10 check shots, *Meridian* and *Sol Levante* pairs. No category-balanced suite with scene-level splits exists for 2.0 (see `RUDRA_HDR_BENCHMARK_SPEC.md`) |
| A frozen set that is still unspent | Available | The real-glass reflection set (`configs/compare_set_reflection_1_5.json`). The 10 check shots are spent as a test set (`reports/step26d/TECHNICAL_ASSESSMENT.md`) |

## 18. Experimental features and flags

| Feature | How it's isolated |
|---|---|
| Reflection | UI label "Experimental"; 100 % is bit-exact with the master |
| AI fill v5 | Off by default; set up separately; Deliver checkbox |
| Dead pixels | Labelled Experimental in the worktree after A1 failed |
| Step 26/26b/26c/26d reflection | `tools/` only, not linked into the app |
| Hybrid Source, learned shoulder, time-aware residual, compression model, flat skies, frame stacking, bright-still hold | Registered and failed; not in the product |

---

## Summary by the brief's six areas

| Area | Implemented | Partial | Experimental | Missing | Broken | Unverified |
|---|---|---|---|---|---|---|
| A. Reconstruction | highlight recovery, roll-off, colour preservation, scene-referred luminance, confidence (constraint score) | shadow reconstruction, reference guidance (global only) | AI fill | material-aware, semantic light | — | — |
| B. Temporal | scene cuts, scalar holds | flicker measurement and its coverage, moving highlights | reflection | motion-compensated reconstruction, optical flow, occlusion | the flicker target on 3 of 10 check shots | — |
| C. Controls and monitoring | nits waveform, vectorscope, false colour, gamut warnings, MaxCLL/MaxFALL, clipping lanes | RGB parade (learned route card), local controls (4 masks) | — | HLG monitoring and HLG scope scale, mask tracking | — | — |
| D. Colour | ACES 2065-1, ACEScg, ACEScct, linear Rec.2020, Rec.709, Rec.2020, P3, OCIO viewing | input validation for unknown tags | — | output through a user OCIO config | — | — |
| E. Delivery | EXR, HDR10, HLG, ProRes 422 HQ/4444, HDR metadata, provenance, batch, CLI | alpha (by format), audio (some routes), EXR sequence report | — | per-frame resume | — | audio on the AI fill and sequence→movie routes |
| F. Pipeline | CLI, OFX in code, queues, conform | — | — | SDK/API contract, OTIO | — | OFX in Resolve/Nuke for 1.5 |

## The gaps that matter most (ranked by evidence, not by competitors)

1. **No sequence-level QA that covers every pixel and every route.** Flicker is measured as exposure change for movie
   exports, as MaxFALL spikes for learned-route masters, and on clipped still pixels in research gates and the AI fill.
   Nothing measures still pixels across the luminance range, checks frame continuity, or separates measured, estimated
   and inferred facts in one report. Without that, no temporal work can be gated honestly. *Addressed by milestone M1
   in this change (a reference meter; see `RUDRA_HDR_QA_SPEC.md`).*
2. **Temporal stability of the reconstruction itself.** The flicker limit is missed on 3 of 10 check shots on the
   shipped build. Everything temporal today is either a scalar hold or a pre-process.
3. **The unknown colour-space policy.** Untagged input is assumed to be Rec.709 (and reported). The brief says not to
   assume this, and the Python CLI already refuses it. This needs a decision, because changing it changes defaults.
4. **HLG monitoring and scope scales.** RUDRA delivers HLG but can't monitor it: no HLG display path, and no HLG or PQ
   code scale on the waveform.
5. **Pipeline robustness.** Resume is per clip, there is no failed-frame retry, and there is no stable machine API or
   JSON contract for studio pipelines. OFX in-host verification for 1.5 is still open.

## What the audit did not cover

- Native build and test execution, packaging and in-host OFX: not possible from this session.
- `aces-v2-serve` protocol and POSIX child cleanup (`OPEN_QUESTIONS.md` item 3).
- The Batch run loop's error propagation, traced in full.
- Performance numbers beyond those already in the release notes.
