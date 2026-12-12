# RUDRA 2.0 implementation plan

12 Dec 2026. Small, independently testable milestones. Each says what it's worth, what it costs, what it depends on,
what can go wrong with the picture, and what passes it. Estimates are engineering weeks for one person who knows the
codebase. They are not commitments.

Labels: **Done** (in this change) · **Next** · **Planned** · **Needs approval** (changes a default, adds files to
renders, spends GPU or long CPU time, or changes a public format).

## 0. The order, and why it differs from the brief

The brief's order is: reliability → monitoring → colour → artist control → workflow → research. The repository
evidence changes it in two places:

1. **The QA meter goes before any temporal work.** The only flicker meters today cover movie exports (global and local
   exposure) and clipped still pixels (`tools/step10_flicker.py`). A temporal change can't be gated on what can't be
   measured. *Done as M1.*
2. **Part of the input analysis moves into Phase 1.** The temporal engine needs cuts computed once for every route,
   and noise per luminance band (26d: order-statistic bias is a noise problem). Those come from the analysis engine
   (A1), so A1 comes before T1–T3. The rest of the analysis (the unknown-colour policy) stays in Phase 3.

```mermaid
flowchart LR
  M1[M1 QA reference ✔] --> M2[M2 QA native port]
  M1 --> B0[B0 baseline on 1.5]
  M2 --> M3[M3 QA beside every render]
  M1 --> M4[M4 source-relative measures ✔]
  A1[A1 analysis: cuts, noise, motion stats ✔ Python] --> T1[T1 motion module ✔ in core]
  T1 --> T2[T2 validity classes ⏸ parked]
  T2 --> T3[T3 trajectory filter, off by default]
  B0 --> T3
  M4 --> T3
  T3 --> T4[T4 default, needs approval]
  M2 --> E4[E4 running MaxCLL/MaxFALL]
  T1 --> K2[K2 mask tracking]
  M3 --> W1[W1 frame ledger]
  BM1[BM1 benchmark v1] --> B0
  BM1 --> T3
```

Milestone IDs: M = QA meter, B = baseline, BM = benchmark, A = analysis, T = temporal, E = monitoring, C = colour and
delivery, K = masks, W = production workflow, CMP = competitor comparison, R = research. The live task list is the
team sheet "RUDRA 1.5 - roadmap tasks".

## Phase 1: core production reliability

| # | Milestone | Status | Benefit | Complexity | Depends on | Perf cost | Risk to the picture | Tests | Acceptance |
|---|---|---|---|---|---|---|---|---|---|
| **M1** | QA reference meter (Python): integrity, invalid, luminance, clipping, gamut, still-pixel flicker in 4 bands, metadata, provenance shares; JSON + Markdown; CLI | **Done** | Every later gate has a meter that covers every band and reports its own coverage | S (done) | — | ~1.2 s/frame at 2560 × 1440, CPU | None: reads renders only | 17 unit tests (`tests/test_hdr_qa.py`), incl. bin-for-bin parity with the Step 10 meter | All pass (12 Dec). Real-data run in `reports/qa_m1/` |
| **B0** | Baseline: run M1 on 1.5's shipped output for the benchmark's `dev` shots and, as information, the ten check shots (analytic and learned) | Next, **needs approval** (CPU hours; renders on the PC) | Per-band numbers for 1.5, which T3 must not exceed | S (0.5 wk) | M1 | Renders + ~1 s/frame | None | — | A table per shot and band, committed under `reports/qa_baseline_1_5/` |
| **BM1** | Benchmark v1: manifests with scene IDs, the 16 categories, licences and hashes; train/dev/val/test/competitor splits by scene (`RUDRA_HDR_BENCHMARK_SPEC.md`) | **Partial: decision needed** (12 Dec). Registry and usage audit built (`configs/benchmark_hdr_v1/`): across all 87 corpus manifests, 1,398 source units, nearly all trained on; *Sol Levante* is already in `train`. On disk, only 1 ambientCG sky is fresh as a scene. A **provisional** test, not frozen-grade, is built from the least-used units: 7 still shots, hashed. A frozen `test` split needs new material: the owner shoot per category (shot list written), plus 109 ambientCG HDRIs that no manifest names (`ambientcg_fresh_candidates.json`). 158 scenes disagree on split between manifests | One fixed set that every candidate, and every competitor, is scored on | M (1.5 wk) | — | None | None | Manifest checks: no scene in two splits; every input hashed | Every test category has ≥ 4 shots or is marked "not covered"; spent sets stay out of `test` |
| **M2** | Native port: `core/qa_metrics.*` (statistics, no OpenCV; area resize via `core/resample`), `deliver/qa_report.*`; goldens from the Python (`tools/emit_qa_golden.py`) | Next | The app and CLI can produce the report without Python | M (2 wk) | M1 | Same as M1 in C++, multithreaded | None | Golden parity on the M1 test frames and on 3 real frames; CI `native.yml` core | Byte-identical JSON against the goldens on all 3 OSes |
| **M3** | QA beside every master, movie and Queue shot (`<render>_qa.json/.md`); a Queue column; the hash in the sidecar; off by default behind a setting until approved | Planned, **needs approval** | Every delivery carries its evidence | M (1.5 wk) | M2 | +1 file pair per render; ~5–10 % render time | None | App tests: a master writes it; a failed render doesn't; never overwritten | Report present and correct on EXR, HDR10, HLG, ProRes renders |
| **M4** | Source-relative measures: exposure flicker against the source (the movie export's own measure); structure and detail against the source, after fitting the render's own tone curve | **Done** (12 Dec; schema v2; 22 tests; water run: relative flicker p95 0.065, detail 0.91 median, correlation ≥ 0.98) | Separates RUDRA-made flicker from scene change; catches detail loss | M (2 wk) | M1 (Python first, then M2) | +20 % of meter time | None | Synthetic: a static scene with a global fade is not flicker; a blur is caught | Tests pass; the definitions are registered before use as gates |
| **A1** | Analysis report v1: cuts computed once (the product's own rule); noise σ per luminance band; global and local motion statistics; clipping and levels; what will be inferred; colour identity with `how_known` | **Done as a Python reference** (12 Dec): `rudra/qa/input_analysis.py`, 8 tests. Cut parity with the native `detect_cuts` not run yet (needs the Windows build) | T1–T3 inputs; the preflight shows what will be inferred | M (2 wk) | — | Seconds per shot (thumbnails) | None (report only) | Unit tests on synthetic noise and motion; golden for the cut list against `detect_cuts` | Same cuts as `detect_cuts` on the conform tests; σ within 10 % on synthetic grain |
| **T1** | Motion module in `core/`: a homography from Shi-Tomasi corners tracked by pyramidal Lucas-Kanade both ways, fitted by RANSAC (a C++ port of 26d's corner tracker, no OpenCV). Block-vector homographies were tried first and did not reach the gate | **Done in core** (12 Dec): `native/core/.../corner_track.hpp/.cpp` with 8 GoogleTest tests against an OpenCV 5.1 golden. A C++ port of 26d's corner tracker, no OpenCV: 0.0588 stop inside panes against H_feat's 0.0589 in the same run. Three block-vector designs failed the gate first (0.138, 0.0686, 0.0666). Bit-identical to the scored version on 864 pairs. The Windows (MSVC) build and ctest are not run yet (`reports/t1_motion/RESULTS.md` §12–13) T1e (12 Dec): a support figure flags homographies that follow something compact; it passed on a fresh mover set (0.49 % of pairs far off and unflagged, limit 2 %). Its port into core waits (§14–16) | The temporal pass and mask tracking share one motion model | L (3 wk) | A1 | ~50–100 ms/frame at 960 | None until used | Synthetic pans, parallax, an opaque mover; 26d's harness on dev | Background error ≤ 26d's corner homography (0.059 stop inside panes) on the same dev data |
| **T2** | Validity per observation (static / scene / invalid) with forward-backward checks; noise-calibrated thresholds from A1 | **Parked** (12 Dec, owner's choice) until B0 shows whether T3 is needed. Three versions scored once each. T2c (T1e's flag + a local-motion veto): false static 0.45 % (limit 1 %) and coverage 0.888 (floor 0.80) on fresh ground-truth clips, both PASS; real plates FAIL: FoodMarket 5.3 % static where dense flow says it moves (limit 1 %), and TunnelFlag refused entirely. G1 looks to need per-pixel motion (dense flow in core) or a review of its 1 px reference (`reports/t2_validity/RESULTS.md` §7–9) | No temporal change where motion isn't trusted | M (2 wk) | T1 | ~30 ms/frame | None until used | 26d's four synthetic shots (grain, opaque mover, transparent layer, FB error) ported | On dev: crowd and flag clips ≤ 1 % of pixels marked static where they move |
| **T3** | Trajectory filter of the reconstruction residual for `estimated` (clipped) pixels; bit-exact elsewhere; cut reset; coverage recorded. **Off by default**, Experimental | Planned | Attacks the known 1.5 flicker limit (03V 0.25, water 0.15, Porch 0.14) | L (4 wk) | T2, B0, M4 | ~150–250 ms/frame at 1080p | **Medium**: ghosting of moving highlights; a stale residual under a slow mover; texture loss in fire and water. Mitigated by validity classes, the bit-exact guard and the coverage floor | Unit: bit-exact outside `estimated`; cut resets; a moving lamp is not trailed. Registered gate on `val` then `test` | Registered before scoring: every band's p95 ≤ 0.10 on every test shot **and** no band worse than 1.5 (B0) + 0.01; PU21-PSNR at ±3 EV not worse (95 % CI); coverage ≥ the registered floor |
| **T4** | T3 as the default on the analytic route | Planned, **needs approval** | — | S | T3 passed | as T3 | as T3 | Release-gate re-run | Owner approval after T3's gate |

## Phase 2: professional monitoring

| # | Milestone | Benefit | Complexity | Depends on | Risk | Tests | Acceptance |
|---|---|---|---|---|---|---|---|
| E1 | `ScopeScale {LogNits, PqCode, HlgCode}` in `core/scopes` and `render`; the waveform reads the output encoding chosen in Deliver | Scopes match the deliverable | M (1.5 wk) | — | None | Golden: scope columns equal `core::measure` on a frame; GPU parity | Values match the CPU path within 1 code |
| E2 | HLG display path (`OutputPath::Hlg`, BT.2100 OOTF at the display peak) | HLG can be judged | M (1.5 wk) | E1 | Display only | HDR card through HLG against the BT.2100 equations | Card patches within 1 % of target on the probe |
| E3 | RGB parade on every route (move from the learned card into `ScopePlot`) | Colourists' standard scope | S (0.5 wk) | E1 | None | App test | Parade present on analytic and learned |
| E4 | Running MaxCLL/MaxFALL and false colour at the mastering peak, from the QA statistics | Shot-level light, not frame-level | S (1 wk) | M2 | None | Unit tests against M1 numbers | Equal to the QA report for the same frames |

## Phase 3: professional colour management

| # | Milestone | Benefit | Complexity | Depends on | Risk | Tests | Acceptance |
|---|---|---|---|---|---|---|---|
| C1 | Unknown colour must be confirmed before Deliver and the Queue; the confirmation recorded in provenance; the native CLI refuses an assumed identity without flags (as the Python CLI already does) | Honours "never assume Rec.709" | S (1 wk) | A1 | None to pixels; a workflow change | App and CLI tests | **Needs approval** (changes defaults) |
| C2 | Format registry with a round-trip test per format: EXR (ACES 2065-1, ACEScg, linear Rec.2020), HDR10, HLG, ProRes 422 HQ/4444/XQ, DPX LogC4, DV, HDR10+ | Formats offered only when proven | M (2 wk) | — | None | Encode → decode → compare in linear light within a per-format budget | Every format passes on Windows, macOS and Linux |
| C3 | Optional output through a user OCIO config's named view or colour space | Studios' show transforms | M (1.5 wk) | C2 | Wrong config = wrong picture; mitigated by provenance and C2 | OCIO reference comparison | Matches `ociocheck` / OCIO CPU processor within 1e-5 |
| C4 | Alpha and audio declared per format and checked on every route (incl. the AI fill MOV and sequence→movie, unverified today) | No silent loss | S (1 wk) | C2 | None | `video_qc` audio and alpha checks on each route | All routes pass |

## Phase 4: artist control

| # | Milestone | Benefit | Complexity | Depends on | Risk | Tests | Acceptance |
|---|---|---|---|---|---|---|---|
| K1 | Masks v2 schema (many masks, invert, feather in/out, keys) with 1.5 masks loading as masks 1–4 bit-exact | Local control without the 4-band limit | M (2 wk) | — | Regression of 1.5 masks; covered by the bit-exact load test | 1.5 project files render bit-exact | Nuke and Resolve mask behaviour unchanged |
| K2 | Mask tracking from T1 | Masks follow objects | M (2 wk) | T1, K1 | Drift; measured with the QA bands inside the mask | Synthetic pans, real dev shots | Drift ≤ 1 px over 100 frames on synthetic pans |
| K3 | Regional reference fit (curve fit inside a mask) | Matching a grade per region | S (1 wk) | K1 | Seams at mask edges; feather and QA structure check | Unit tests on `reference_fit` per mask | Residual reported per region |

## Phase 5: production workflow

| # | Milestone | Benefit | Complexity | Depends on | Risk | Tests | Acceptance |
|---|---|---|---|---|---|---|---|
| W1 | Frame ledger: per-frame resume and failed-frame retry; state v2 a superset of v1 | Long renders survive crashes; only bad frames re-render | M (2 wk) | M3 | None to pixels; state compatibility covered by tests | Kill mid-render, resume; corrupt one frame, retry | Resumed output byte-identical to an uninterrupted one |
| W2 | Machine contract: JSON schemas for jobs, analysis and QA; documented exit codes; `rudra-native qa` verb | Pipeline integration | S (1 wk) | M2, A1 | None | Schema validation tests | Schemas published in `docs/` and validated in CI |
| W3 | Multi-GPU across shots (one inference worker per device index) | Throughput on multi-GPU machines | M (2 wk) | — | None to pixels; determinism across devices checked | Same shot on two GPUs gives identical CPU masters | Measured speed-up reported, not assumed |
| W4 | Linux GPU inference (ORT CUDA/ROCm) | Parity with Windows/macOS | M (1.5 wk) | — | Backend parity | Gate A on Linux GPU | Within Gate A's tolerance |
| W5 | OFX in-host test kit for Resolve and Nuke (scripted where the host allows, a checklist where not) | Closes the 1.5 release blocker | S (1 wk) | — | None | Host scripts | Passes on each release candidate |
| CMP | Head-to-head with Runway Ruby, Topaz Hyperion 2.5, tool D and tool C on the benchmark's competitor split (`RUDRA_COMPETITIVE_ANALYSIS.md` §5) | Evidence instead of vendor claims | S (1 wk) | BM1, M4 | None | Same clips, decode and measures for every tool | Results published with tool versions, losses included. **Needs approval**: uploads to third parties and API costs |

## Phase 6: research (no release commitment)

| Item | Entry condition | Gate |
|---|---|---|
| Reflection over a whole shot (Step 26d continuation: Exp 2b/2c, window cap) | 26d's own plan | Both the reflection gate and the no-reflection gate, plus coverage V5 |
| Material and semantic light stages | A labelled real dataset (Step 13 lacked it) | Registered PU21 gain on held-out shots |
| A learned temporal residual | T3 shipped and the benchmark's `train` split large enough | Beats T3 on `test`, all bands |
| Specialised models (fire, water) | Benchmark categories show T3 can't reach the limit there | Per-category gate |

## First milestone: M1 (done in this change)

**Files.** `rudra/qa/__init__.py`, `rudra/qa/hdr_qa.py`, `configs/qa_hdr_report.json`, `tests/test_hdr_qa.py`,
`reports/qa_m1/`, and the seven documents in `docs/roadmap/`. No existing file was changed. Nothing in the app, the
OFX, the CLI or any default changes.

**Tests.** `python -m pytest tests/test_hdr_qa.py`: 17 passed, 12 Dec 2026, in the device VM (Python 3.10.12, numpy
2.2.6, OpenCV 4.x, pytest from `tmp/pylib`). Native tests were not run in this session.

**Real-data check (informational).** On an experimental learned master of the water shot (23 Nov 2026, 97 frames,
2560 × 1440), the verdict was FAIL. Clipped still pixels change by 0.642 stop at p95, against the 0.10 limit. The
other bands pass (shadows 0.029, mid-tones 0.002, highlights 0.004). There were no invalid values and 0.014 % of
pixels were outside P3-D65 at worst. The figures describe that one file, not 1.5. Details are in
`RUDRA_HDR_QA_SPEC.md` §9.

**What it took to get right on real data** (recorded so the same mistakes aren't repeated):
1. The invalid-value rule needed the product's own "negative luminance" definition. A stored-negative rule and an
   AP0 rule both flagged valid ACEScg colours. The limit stayed 0.
2. Temporal measures need the gate's analysis width (960). At full size the clipped band read 0.666 on the first 24
   frames, a different and stricter measure with no limit of its own.
3. Below the clip, stillness must be decided at full size. Averaged codes hid moving source pixels: shadows read 0.36
   p95 instead of 0.03.

**Next milestone.** M2 (native port) needs no approval, but needs a Windows build and test run by the owner. B0
(baseline) is the first that needs approval, because it renders the benchmark shots on the PC.

## Risks across the plan

| Risk | Where | Mitigation |
|---|---|---|
| Temporal filtering ghosts or freezes moving light | T3 | Validity classes, bit-exact guard, the coverage floor, QA bands per category (fire, water, metal) |
| The QA meter's own definitions drift | M2–M4 | Goldens; definitions registered before they become gates; superseded runs kept |
| A meter that measures nothing passes | All gates | Pixel counts and `NOT_MEASURED`, which is never a pass; V5 coverage |
| Spent test sets reused | Benchmark | Split rules in `RUDRA_HDR_BENCHMARK_SPEC.md` §4 |
| Defaults change silently | T4, C1, M3 | Each needs approval; release notes state the change |
| UI work slowed by huge files | E-, K- milestones | Put new UI in feature files (as 1.5 did for `playback`, `disk_cache`), not in `main_window.cpp` |
| Licensing | Benchmark, models | Licence per shot in manifests; no non-commercial weights in packages (rule 16) |
