# RUDRA 2.0 product specification

12 Dec 2026. Status: **proposal**. Each feature below carries a label: **[1.5]** shipped and verified in code and
tests (`RUDRA_FEATURE_GAP_AUDIT.md`), **[1.5 Exp]** shipped as Experimental, **[M1 done]** implemented in this
change, **[2.0 Pn]** proposed for phase n, **[Research]** not committed to a release.

Note: the project's own record says 1.5 is "the final free release" (decision of 6 Dec 2026). This spec doesn't
decide how 2.0 is licensed or sold. Engineering rule 15 (Apache 2.0 and commercial compatibility) and rule 16 (no
non-commercial weights in commercial packages) apply whatever is decided.

## 1. What RUDRA 2.0 is

A desktop and pipeline tool that turns SDR stills and footage into HDR masters a colourist or compositor can trust.
It reconstructs light the SDR clipped, keeps everything the SDR holds, and says, pixel by pixel and frame by frame,
which is which.

**Principle:** Reconstruct light. Preserve the image. Control every stop.

## 2. Who it's for

| User | Needs | Where they use RUDRA |
|---|---|---|
| Colourist | A scene-referred master that grades like camera HDR, no surprises in highlights, honest scopes, HDR10/HLG/DV deliverables | App, the Resolve OFX |
| Compositor / VFX | ACEScg or linear EXR plates, mattes of what was reconstructed, frame-accurate sequences, the Nuke OFX | App, the Nuke OFX, CLI |
| Pipeline TD | A command line with a stable contract, queues that resume, reports a machine can read | CLI, queue files, QA JSON |
| Archive / restoration | Long shots, untagged or damaged sources, compression clean, dead pixels, provenance | App, Queue |
| AI-video finishing | 8-bit generated clips to 10/16-bit HDR deliverables | App, Queue |

## 3. Principles that override features

1. **Preserve.** What the SDR pins is preserved bit for bit, or within 0.1 stop where the curve says so. A test holds
   each route to it.
2. **Never silently invent.** Every extrapolated or generated pixel is marked (`rudra.class`, `rudra.generated`) and
   counted in the QA report. Generated content is opt-in.
3. **Deterministic.** Same inputs, same bytes on the CPU. Seeds are recorded.
4. **Refuse, and say why.** Unknown colour, VFR, interlace and a mismatched model are refused or require
   confirmation. Nothing is silently assumed.
5. **Measured.** Every default is backed by a registered gate on held-out data. Every render gets a QA report.
6. **Local.** No account, no upload, no telemetry.

## 4. Features

### Reconstruction
| Feature | Label |
|---|---|
| Analytic reconstruction: Source curves, BT.1886 shoulder with hue keep, clip fill, Auto source | [1.5] |
| Learned ACES 2.0 route for ACES-made SDR | [1.5] |
| Calibration (3 anchors) and reference fit to a graded frame | [1.5] |
| Per-pixel classes and constraint confidence in EXR masters (`rudra.class`, `rudra.confidence`) | [1.5] |
| AI fill v5 (highlights, prompt, seed, marked) | [1.5 Exp] |
| Reconstruction stage contract (change, class, confidence, generated per stage) | [2.0 P1] |
| Regional reference guidance (curve fit inside a mask) | [2.0 P4] |
| Material-aware and semantic light stages | [Research] (Step 13 failed its gate) |

### Temporal
| Feature | Label |
|---|---|
| Scalar holds per shot, reset at cuts; static-pixel hold; cut detection | [1.5] |
| Motion-compensated compression clean | [1.5] |
| Temporal reconstruction pass: residual filtered along trusted trajectories, bit-exact elsewhere | [2.0 P1] |
| Per-pixel validity (static/scene/invalid), occlusion handling, coverage reporting | [2.0 P1] |
| Reflection removal over a whole shot | [1.5 Exp] single frame; whole shot [Research] (Step 26d) |

### Quality assurance
| Feature | Label |
|---|---|
| Per-frame QC (do-no-harm, chroma, noise, invalid values); movie QC (tags, timestamps, SEI, audio, decode) | [1.5] |
| Sequence QA report (integrity, invalid, luminance, clipping, gamut, still-pixel flicker in four bands, metadata, provenance shares), JSON and Markdown | **[M1 done]** reference meter and CLI |
| QA report beside every render, in the Queue and in provenance | [2.0 P1] (M2 port, M3 integration, needs approval) |
| Structure and detail against the source; source-relative exposure flicker | **[M4 done]** in the reference meter (REVIEW-only limits until registered on B0) |

### Monitoring
| Feature | Label |
|---|---|
| Nits waveform, histogram, vectorscope, false colour, out-of-gamut, MaxCLL/MaxFALL, HDR card | [1.5] |
| RGB parade on every route; PQ and HLG scope scales; HLG display path; running MaxCLL/MaxFALL; false colour at the mastering peak | [2.0 P2] |

### Colour and delivery
| Feature | Label |
|---|---|
| ACES 2065-1, ACEScg, linear Rec.2020 EXR; ACEScct/LogC4 ProRes and DPX; HDR10; HLG; ProRes 422 HQ/4444/XQ; DV 8.1 RPU and XML; HDR10+ JSON; AMF; provenance | [1.5] |
| Unknown colour must be confirmed before delivery | [2.0 P3] (changes a default: needs approval) |
| Format registry with a round-trip test per format | [2.0 P3] |
| Output through a user OCIO config (optional) | [2.0 P3] |
| Alpha and audio declared and checked for every route | [2.0 P3] |

### Artist control
| Feature | Label |
|---|---|
| Luminance qualifiers, 4 painted mask bands, reflection window with keys | [1.5] |
| Masks v2: many masks, invert, feather in and out, one schema across the app and OFX | [2.0 P4] |
| Mask tracking from the temporal motion module | [2.0 P4] |

### Production
| Feature | Label |
|---|---|
| Queue (presets, preflight, GPU sharing, pause/stop), durable queues, conform from EDL/FCPXML, shot grades, CLI | [1.5] |
| Frame ledger: per-frame resume and failed-frame retry | [2.0 P5] |
| Stable machine contract: versioned JSON for jobs, reports and analysis; documented CLI exit codes | [2.0 P5] |
| Multi-GPU across shots; Linux GPU inference; VRAM-aware model selection | [2.0 P5] |
| OFX verified in Resolve and Nuke for every release | [2.0 P5] (a release gate, not a feature) |

## 5. Defaults policy

- A default changes only when (a) a registered gate on held-out data passes, (b) the QA meter shows no band worse
  than the old default on the benchmark, and (c) the owner approves. Until then the feature is off or labelled
  Experimental.
- A gate is never loosened after scores are seen.

## 6. Non-goals for 2.0

Cloud processing; generative reconstruction on by default; DV trims, DV 2, IMF/DCP authoring; splitting one frame
across GPUs; length or frame caps; a "make it HDR" brightness slider.

## 7. How 2.0 is judged

| Measure | Target | Source |
|---|---|---|
| Flicker (QA meter, still pixels, p95, every band) | ≤ 0.10 stop on every benchmark test shot, and never worse than 1.5 on any | `RUDRA_HDR_QA_SPEC.md`, `RUDRA_HDR_BENCHMARK_SPEC.md` |
| Reconstruction (PU21-PSNR at −3 and +3 EV; ColorVideoVDP) | No worse than 1.5 on any category; better on clipped categories with a 95 % interval above 0 | Benchmark |
| Coverage | The temporal pass acts on at least the registered share of clipped still pixels | Benchmark V5 rule |
| Do-no-harm | Unclipped pixels within 0.1 stop on every route | Existing QC |
| Delivery | Every offered format passes its round-trip test on every OS | Format registry |
