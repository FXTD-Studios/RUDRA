# RUDRA 2.0 architecture

12 Dec 2026. Status: **proposal**, except where a row says otherwise. It extends the 1.5 layers in
`docs/NATIVE_ARCHITECTURE.md`; it doesn't replace them. Every new subsystem sits in an existing layer and keeps the
layer rule (`tools/check_layers.py`), the one-spec/two-backends parity rule, the Python-golden rule, and P5: refuse,
and say why.

## 0. The ideas 2.0 adds to the 1.5 design

1.5 rests on `fields = infer(model, sdr)` once, and `picture = composite(sdr, fields, params)` on every edit. 2.0 keeps
that and adds three ideas:

1. **Every stage says what it did to every pixel.** A stage returns its change plus a class and a constraint score,
   the same `PixelClass` and `confidence` the master already writes (`core/composite.hpp`). Stages combine
   deterministically. A generative stage always fills `generated`. Nothing is called recovered.
2. **Time is a stage of its own, and it acts only on the reconstruction, never on what the source pins.** The
   temporal engine filters the *reconstruction residual* (HDR − corrected baseline) along trajectories it trusts.
   Where the SDR pins a value, or where motion isn't trusted, the output is bit-exact with the per-frame result.
3. **Nothing ships without a measurement that can fail it.** The QA meter (M1, `rudra/qa/hdr_qa.py`) becomes a stage
   of every render and the gate of every temporal change.

## 1. Where everything goes

```mermaid
flowchart TB
  subgraph app["app/ (Qt)"]
    UI[Look · Check · Deliver · Queue]
    MON[Monitoring: scopes, false colour, HLG/PQ, gamut]
    MASKUI[Mask editor and tracker UI]
  end
  subgraph engine["engine/"]
    SES[Session / Project]
    AJ[AnalysisJob - new]
    MJ[MasterJob · AcesV2Job]
    TJ[TemporalPass - new]
  end
  subgraph video["video/"]
    CONV[convert · queue_runner]
    LEDGER[Frame ledger - new]
  end
  subgraph deliver["deliver/"]
    WR[EXR · video · DV · HDR10+]
    QA[qa_report - new, port of rudra/qa]
    VQC[video_qc]
  end
  subgraph core["core/ (no Qt, no GPU, no OpenCV)"]
    IA[input_analysis - new]
    REC[composite · source_curve · clip_fill · reference_fit]
    STG[ReconstructionStage contract - new]
    TMP[temporal/: motion, validity, trajectory filter - new]
    QM[qa_metrics - new]
    MSK[masks v2 - new schema]
    SC[scopes · view · view_ocio]
  end
  infer[infer/: LibTorch · ORT · OCIO]
  media[media/: probe · decode · still_metadata]
  UI --> SES --> MJ --> REC
  AJ --> IA
  MJ --> STG --> TMP
  TJ --> TMP
  CONV --> QA --> QM
  MJ --> QA
  MON --> SC
  MASKUI --> MSK
  IA --> media
  MJ --> infer
```

| Subsystem | Layer and files | Builds on |
|---|---|---|
| A. Input analysis | `core/input_analysis.*` (pure), `engine/analysis_job.*` | `media/video_probe`, `still_metadata`, `core/block_grid`, `dead_pixels`, `highlight_end`, `auto_settings::clip_shape`, `video/convert detect_cuts`, `core/motion_clean` (vectors) |
| B. Reconstruction | `core/stage.hpp` (contract), existing `composite`, `clip_fill`, `reference_fit`, `aces_v2*`, genfill | 1.5 routes, unchanged by default |
| C. Temporal | `core/corner_track.*` (T1, done: the background homography), `core/temporal/{validity,trajectory}.*`, `engine/temporal_pass.*` | `core/motion_clean` (block matching), Step 26d research (`tools/step26d/`) |
| D. Finishing | `core/grade.hpp` (existing), `deliver/sequence_encode` peak fit | 1.5 controls |
| E. Monitoring | `core/scopes.*` (scales), `render/shaders/display.frag` (HLG path), `app/scope_widgets.*` | 1.5 scopes |
| F. Masks | `core/masks.hpp` → masks v2 schema; `core/temporal/track.*` | `core/masks`, region editor, OFX mask clip |
| G. Colour and delivery | `deliver/formats.*` (registry), `infer/ocio_output.*` (optional) | `deliver/exr`, `video_encode`, `dolby_vision`, `view_ocio` |
| QA | `rudra/qa/` (reference, **M1 implemented**), `core/qa_metrics.*`, `deliver/qa_report.*` | `deliver/qc`, `video_qc`, `metadata` |
| Production | `video/ledger.*`, `deliver/queue.hpp` state v2 | `deliver/queue.hpp`, `app/batch_*` |

## A. Input analysis engine

**Job.** Answer, before any processing, "what is this file, and what will RUDRA have to infer?" One `AnalysisReport`
per shot, kept with the project, shown in the Source card's **File report** and in the Queue's preflight.

**Reference implemented (A1, 12 Dec 2026):** `rudra/qa/input_analysis.py` (`python -m rudra.qa.input_analysis INPUT`), with 8 tests in `tests/test_input_analysis.py`. It reads a movie as the app decodes it, or a folder of frames, and writes `<shot>_input_analysis.json` and `.md`.
- **Cuts:** the product's own rule (`ShadowSmoother` on the canonical-code thumbnail).
- **Noise:** Immerkaer's estimate per luma band, within 10 % on synthetic grain.
- **Motion:** phase-correlation global motion, plus the share that moves on its own and the share that holds still.
- **Levels:** clipping, the largest clipped area, crushed shares, and the fully clipped areas RUDRA will extrapolate.
- **Colour identity:** each part `tagged`, `user`, `format` or `unknown`, naming what 1.5 would assume, never taking it.

On the three Netflix Open Content dev clips (`reports/a1_input_analysis/`):
- all three are untagged, so transfer and primaries read **unknown**;
- 2–7 % of pixels hold still, which is how little a still-pixel flicker meter can see on moving footage;
- FoodMarket moves 8.8 px a frame, with 34 % of the frame moving on its own (people and parallax).
Still open: parity of the cut list with the native `detect_cuts`, which needs the Windows build.

| Item | Source of truth today | 2.0 |
|---|---|---|
| Transfer, primaries, matrix, range, bit depth | `video_probe`, `still_metadata` | One `ColourIdentity {value, how_known: tagged/assumed/user, evidence}` |
| Clipping distribution | `auto_settings::clip_shape`, `fill_region` | Per-shot share at code ≥ 250 and 255, the largest region, on N frames |
| Highlight and shadow distribution | `highlight_end` (12 frames) | Same reader, more statistics |
| Scene cuts | `detect_cuts` (movie export only) | Run once in analysis; stored; used by every route |
| Motion | none | Block-matching vectors from `motion_clean` on a thumbnail: global speed and the share of local motion |
| Noise and compression | `block_grid`, Compression QC | Noise σ per luminance band (needed by the temporal engine) |
| Reconstruction regions | `fill_region`, clip masks | What will be extrapolated, so the user knows before the render |

**Unknown colour policy (needs approval).** Today an untagged movie is read as BT.709 and the UI says "Not tagged"
(`video_probe.cpp` `open_video_source_sdr`, `source_panel.cpp`). The brief says not to assume. The proposal:
- `how_known = assumed` stays the *viewing* default, so playback works;
- **Deliver and the Queue refuse** an assumed identity until the user confirms it once per shot (one click: "This is
  Rec.709"), and the confirmation is recorded in provenance;
- the CLI already refuses (Python) or must be made to (native) unless flags are given.

This changes default behaviour, so it isn't implemented without approval (engineering rule 7).

## B. Reconstruction engine

The 1.5 routes stay what they are: analytic (Source curve + clip fill), learned ACES 2.0, and AI fill. 2.0 makes the
contract between them explicit rather than adding routes:

```cpp
struct StageResult {                    // core/stage.hpp (proposed)
    NetworkLinearImage picture;         // after this stage
    PlanarBuffer changed;               // |Δ| in stops against the stage's input, 1 plane
    std::vector<std::uint8_t> cls;      // PixelClass, the same 0..4 as classify_pixels
    PlanarBuffer confidence;            // constraint score, never a probability
    PlanarBuffer generated;             // > 0 only for generative stages
};
```

- **Deterministic by default.** Analytic, learned and temporal stages are pure functions of their inputs and
  settings. Generative stages take a seed, record it, and always fill `generated`.
- **Confidence-aware composition.** A later stage may not raise a pixel's class above what its evidence supports: a
  temporal stage that averages an `estimated` pixel along a trusted trajectory may mark it `reconstructed` only where
  a valid observation pinned it in another frame.
- **Material-aware and semantic stages** stay research (Step 13 failed). The contract leaves a slot for a classifier
  stage that only *routes* other stages and never invents light on its own.
- **Reference guidance** stays the global curve fit (`reference_fit`). A regional extension (per mask) is a Phase 4
  item and reuses the same per-code fit inside a mask.

## C. Temporal reconstruction engine (Phase 1)

**What's measured to be wrong.** On real exports of 1.5, 03V, water and Porch are above 0.10 stop of p95 flicker
(release notes). The M1 meter finds a fault of the same kind in one experimental learned master of water (23 Nov):
clipped still pixels at 0.64 stop p95, while the bands below the clip, where the source is bit-identical, stay under
0.03. In that file the instability is in what's *reconstructed*, where the SDR gives nothing to hold on to. B0 (the
baseline on 1.5's shipped routes) has to confirm whether the same holds for 1.5 before T3 is registered.

**Design: filter the reconstruction, not the picture.**

```mermaid
flowchart LR
  F[frames t-r..t+r] --> M[A. motion: background homography + local planar refinement]
  M --> V[B. validity per observation: static / scene / invalid]
  V --> T[C. trajectory filter of the residual R = HDR - baseline]
  T --> G[D. guard: bit-exact where the SDR pins the value or nothing is valid]
  G --> Q[E. QA meter: all bands, no worse than per-frame]
```

1. **Motion (from Step 26d, Experiment 1).** The background motion is a homography from tracked corners. It followed
   the true background better (0.059 stop inside panes) than ECC (0.072) or dense flow (0.116, which latches onto
   reflections). A local planar refinement per region handles parallax. Dense flow is used only to *recognise*
   one-layer motion, as 26d does.
2. **Validity per observation, not per shot.** Each neighbour k at pixel x is `static`, `scene` (a reliable single
   motion explains it), `invalid` (occlusion, flow failure, outside the frame) or, for reflection only, `two-layer`.
   26d showed that global ECC can't protect a local mover.
3. **Trajectory filter of the residual.** For pixels where the SDR is clipped (class `estimated`), the residual R is
   averaged over *valid* observations along the trajectory. The weights come from the noise measured per band (A).
   No order statistics: 26d measured their 1.4σ bias.
4. **Guard.** Where the SDR pins the value (classes `preserved`, `follows`, `reconstructed`), the output is the
   per-frame result, bit for bit. A cut resets everything. With no valid observation, the per-frame result stands.
   "Couldn't decide" is a recorded outcome, never a silent fallback.
5. **Gate.** The QA meter's bands, with V5's coverage rule from 26d: the share of clipped still pixels the filter
   actually acted on is reported and has a floor, so the filter can't pass by switching itself off.

**What this rejects (with evidence):** hold-Base freezing (26d §5); the darkest-of-stack estimator (26 and 26b
bias); dense flow as the background model (26d Exp 1); frame stacking of the whole picture (Step 28 failed: aligning
cost more detail than it recovered); a learned time-aware residual before the data exists (Step 10 failed).

**Reflection** stays a separate consumer of A and B (Step 26d is its research). It ports only after it passes both
the reflection-quality gate and the no-reflection gate.

## D. HDR grading and finishing

| Control | Physical meaning | Today | 2.0 |
|---|---|---|---|
| Exposure | 2^EV on scene light | `grade.hpp` | unchanged |
| Highlight intensity | Strength of the reconstruction residual | `GradeParams.residual strength` | unchanged; labelled "of what was reconstructed" |
| Roll-off and peak | Delivery shoulder into the mastering peak, hue kept | `shoulder_to_peak`, `PeakFit` | Show the knee on the waveform |
| Diffuse white | BT.2408 203 nits | constant `kDiffuseWhite` | **Delivery-time** scaling only (e.g. 100 or 203 for HLG). The working space keeps 203, so masters stay comparable |
| Shadow recovery | `RecoveryMode::Shadows` | exists | unchanged |
| Saturation, gamut compression | Hue-preserving, in delivery | `PeakFit::KeepLuminance` | Add an ACES-2.0-style gamut compression as an *option* in delivery, measured by the QA gamut shares |
| Local strength | Region EV bands with masks | 4 bands | masks v2 (F) |

Rejected: any "peak" or "HDR amount" slider that rescales the whole image and is presented as reconstruction.

## E. Professional monitoring

- **One source of truth.** Scopes read the composite in the **output** encoding chosen in Deliver (PQ, HLG, scene
  linear): `core/scopes` gets a `ScopeScale {LogNits, PqCode, HlgCode}`, and `render/` the same in the display pass.
  A parity test holds the waveform values against `core::measure` on the same frame.
- **HLG.** A display path for HLG (`OutputPath::Hlg`): BT.2100 OOTF at the display's peak, so an HLG delivery can be
  judged. On an SDR screen, the existing simulation.
- **Parade on every route.** It's on the learned route's card today. Move it into `ScopePlot`.
- **MaxCLL/MaxFALL over the shot.** Running values from the QA meter's per-frame statistics, not only the frame on
  screen.
- **False colour** keyed to the mastering peak as well as fixed nits zones.

## F. Masking and regional reconstruction

**Masks v2 schema (one document for the app, Resolve and Nuke):**
`<shot>.rudramask.json` lists masks (id, kind: painted/shape/luminance/matte-input, invert, feather in and out,
keyframes, tracker reference, the stage it gates), with painted planes in an RGBA16 PNG sequence. Existing 1.5 masks
(an RGBA8 PNG, 4 bands) load as v2 masks 1–4, so old projects don't change. OFX keeps the host's mask clip as a
"matte-input" mask; the host's own tracker still drives it.

**Tracking** reuses the temporal motion module: a mask follows the local homography of its region, with a
per-keyframe confidence and the same QA band measure applied inside it (temporal mask stability).

Constraint: the Nuke Mask input and the Resolve Mask variant keep their 1.5 behaviour (engineering rule 4).

## G. Colour management and delivery

- **Format registry** (`deliver/formats.*`). Each output is one declarative entry: container, codec, primaries,
  transfer, bit depth, alpha, audio, metadata, the QC it must pass, and the **round-trip test** it must pass before
  it can be offered.
- **OCIO output (optional).** Render through a named view or colour space of a user OCIO config, for studios with
  their own show LUTs. Off by default, and recorded in provenance. RUDRA's own transforms stay the reference.
- **Alpha and audio** declared per format; QC checks them (as `video_qc` already does for movies).
- **Provenance** already exists (sidecar, AMF). 2.0 adds the analysis report's colour identity and the QA report's
  hash.

## QA subsystem

See `RUDRA_HDR_QA_SPEC.md`. The reference is implemented (M1). The C++ port is `core/qa_metrics.*` (pure statistics,
no OpenCV: area resize is in `core/resample`) plus `deliver/qa_report.*` (JSON and Markdown), held to the Python by
goldens. It runs after every master, movie and Queue shot, and its JSON hash goes into the sidecar.

## Production pipeline

- **Frame ledger** (`video/ledger.*`): for each output frame, its state (pending, written, verified, failed), its hash
  and its error. Kept beside the queue state (`<queue>.state.json` v2, readable by 1.5's reader as v1 fields plus an
  ignored key). This gives per-frame resume and **failed-frame retry**: only frames that are failed or missing render
  again, and the QA report is rebuilt from the ledger.
- **Cancellation and pause** exist (stop tokens, Queue Pause). 2.0 makes pause resumable at the frame.
- **Integrity** (frame order, timecode, rate, audio sync) is verified by the QA integrity checks and `video_qc`.

## Performance and hardware

| Item | Decision |
|---|---|
| CPU masters | Keep (P7: the file doesn't depend on the driver). Parallelise across tiles and frames, as `core/parallel.hpp` does |
| Multi-GPU | **Across shots only**: one inference worker per GPU, each with its own backend session and device index. No splitting of one frame. Not assumed to scale linearly; measured |
| Network distribution | Not built. The CLI and the per-frame ledger let a studio's farm split a shot by frame range (a documented recipe, no RUDRA server) |
| VRAM-aware selection | A table per backend: model × precision × tile size by free VRAM, measured on the target cards. It replaces ad hoc fallbacks; the AI fill's low-memory retry stays |
| Linux GPU inference | ORT CUDA/ROCm on Linux (the 1.5 Linux build runs the learned model on the CPU) |

## Compatibility

- Nothing in this document changes a 1.3.x or 1.5 default without its own approval: the temporal pass, the
  unknown-colour refusal and the QA files beside renders are each opt-in until their gate passes and the owner
  approves.
- Project files gain keys; they don't lose or rename any. Queue state v2 is a superset of v1.
- Experimental code stays outside the product (`tools/`, `research/`) until it passes its registered gates.
