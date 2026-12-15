# RUDRA competitive analysis (SDR to HDR, December 2026)

12 Dec 2026. Two of the six products are called Tool C and Tool D here (the release check keeps their names out of
the repository; the named copy is kept outside it). Competitor facts come from the vendors' own pages where possible, and otherwise from trade press. Each
is linked, and what a page didn't say is marked **unverified**. Nothing here was tested hands-on. RUDRA's column
comes from `RUDRA_FEATURE_GAP_AUDIT.md`, which cites its evidence in the repository.

Legend: **Y** documented · **P** partial or limited · **N** documented as absent or not applicable · **?** not stated
in the sources found (unverified) · RUDRA labels as in the audit (I implemented, X experimental, M missing).

## 1. The products

| Product | What it is | Where it runs | Sources |
|---|---|---|---|
| **Tool C** | Learned SDR→HDR reconstruction. Highlight and shadow luminance masks with optional text prompts, and a seed. Writes 16-bit half EXR (ACES2065-1, ACEScg or linear Rec.709), highlight/shadow mattes and an HLG review movie. 2.0 adds 2160p and 480 frames | Tool C's cloud app only (not Tool C's studio app) | vendor documentation and product pages (links kept out of the repository) |
| **Runway Ruby** | SDR→HDR "colour grading model". Runway says nothing is re-rendered: pixels and audio pass through and are extended into headroom. Writes HDR10, HLG, ProRes 422/422 HQ/4444 (alpha), and EXR (linear BT.2020 or ACEScg) with provenance sidecars. Up to 30 s and 4K | Runway app, API (`/v1/video_to_hdr`), Adobe plug-ins, MCP | [product](https://runway.com/product/ruby), [help](https://help.runwayml.com/hc/en-us/articles/54749891346579-Creating-HDR-videos-with-Runway-Ruby) |
| **Topaz Hyperion 2.5** | Learned inverse tone mapping with no controls ("one click"). 10-bit ProRes and 16-bit EXR (linear BT.2020 in the cloud; ACES 2065-1 locally on Pro). Max 3840 × 3840; 12–16 GB VRAM | Topaz Video desktop, cloud, third-party APIs | [docs](https://docs.topazlabs.com/topaz-video/filters/sdr-to-hdr/hyperion-2), [developer](https://developer.topazlabs.com/video-models/video-utilities/hyperion-2.5-sdr-to-hdr-new) |
| **Tool D** | IC-LoRA on a 22B open video model. Writes 16-bit half EXR (ACEScg, ACEScct, linear sRGB, ACES2065-1) plus a video | fal.ai API, Tool D's studio app, ComfyUI workflow with downloadable weights | vendor documentation and product pages (links kept out of the repository) |
| **DaVinci Resolve (20.x)** | A grading system, not a reconstruction model. RCM has "Use Inverse DRT for SDR to HDR Conversion" and a 203-nit reference. Scopes have an HDR (ST.2084/HLG) scale. HDR10+ analysis; Dolby Vision (Studio) | Desktop | [manual: RCM](https://www.steakunderwater.com/VFXPedia/__man/Resolve18-6/DaVinciResolve18_Manual_files/part301.htm), [manual: HDR scopes](https://www.steakunderwater.com/VFXPedia/__man/Resolve18-6/DaVinciResolve18_Manual_files/part319.htm), [20.3: HDR10+ in MP4/MOV](https://digitalproduction.com/2025/12/01/resolve-20-3-brings-32k-support-metadata-tools-and-stability-fixes.md) |
| **Colorfront Transkoder 2026** | A mastering and transcoding system. SDR→HDR through the Colorfront Engine (perceptual colour-volume mapping); SDR→Dolby Vision with XML that round-trips to the SDR; Upmap HDR; MaxCLL/MaxFALL visualisation; DV L6 sanity checks; IMF/DCP; multi-GPU | Desktop / facility | [product](https://colorfront.com/SOFTWARE/Transkoder), [SDR to Dolby Vision](https://colorfront.com/COLORFRONT%20ENGINE/Dolby%20Vision), [Transkoder 2025 QC and Upmap](https://digitalmediaworld.tv/production/colorfront-develops-new-ai-tools-and-automation-for-mastering-and-qc) |

The manual pages cited for Resolve are version 18.6 mirrors. The RCM inverse-DRT and HDR scope-scale features are
documented there and are assumed still present in 20.x (**unverified** against the 20.x manual).

## 2. Matrix

### A. Reconstruction

| | RUDRA | Tool C | Runway Ruby | Topaz H2.5 | Tool D | Resolve | Colorfront |
|---|---|---|---|---|---|---|---|
| Highlight recovery (clipped areas) | I analytic clip fill; I learned (ACES-made SDR); X AI fill (generative) | Y (learned) | P ("nothing re-rendered": extends range, no stated inpainting) | Y (ITM) | Y (generative LoRA) | N (curve only) | N (mapping) |
| Highlight roll-off control | I (delivery shoulder, peak fit) | ? | N (format is the only setting) | N | ? | Y | Y |
| Shadow reconstruction | P | Y (shadow mask) | ? | Y (claimed) | Y (claimed) | N | N |
| Colour preservation of unclipped pixels | I (bit-exact baseline, hue keep, QC limits) | ? | Y (claimed) | ? | ? | Y (deterministic) | Y |
| Scene-referred output | I (ACES/linear, 1.0 = 203 nits) | Y | Y | Y | Y | Y | Y |
| Material-aware | M | ? | ? | ? | ? | N | N |
| Semantic light detection | M (Step 13 failed) | ? (prompts guide it) | ? | ? | ? | N | N |
| Reference-guided | I (graded HDR frame → curve fit) | N (text prompts only) | N | N | N | Y (manual grading) | P (round-trip to an SDR master) |
| Reconstruction confidence / provenance per pixel | I (`rudra.class`, `rudra.confidence`, `rudra.generated`, Invented view) | P (highlight/shadow mattes) | P (provenance sidecar; per-pixel **?**) | N | N | N | N |
| Deterministic | I (analytic and learned); AI fill takes a seed | P (seed) | ? | ? | P (seed via workflow) | Y | Y |

### B. Temporal

| | RUDRA | Tool C | Runway | Topaz | Tool D | Resolve | Colorfront |
|---|---|---|---|---|---|---|---|
| Motion compensation | P (compression clean only) | ? (2.0 claims less ghosting in fast motion; not independently verified) | ? | ? | Y (video model) | N | ? |
| Flicker suppression | P (scalar holds, static hold) | ? | ? | ? | ? | N | ? |
| Scene-cut handling | I | ? | ? | ? | ? | Y (scene detect) | Y |
| Reflection handling | X | N | N | N | N | N | N |
| Published temporal metric | P (export report flicker, research gates) | N | N | N | N | — | — |

No competitor publishes a temporal-stability number. Every "?" above is a claim RUDRA can't compare against without
a hands-on test.

### C. Professional controls and monitoring

| | RUDRA | Tool C | Runway | Topaz | Tool D | Resolve | Colorfront |
|---|---|---|---|---|---|---|---|
| HDR waveform in nits | I (log-nits, 0.05–4,000) | N (EV slider) | N | N | N | Y | Y |
| PQ / HLG scope scale | P (PQ parade on the learned route; no HLG) | N | N | N | N | Y | Y |
| False colour | I (nits zones) | N | N | N | N | P | ? |
| Gamut warnings | I (outside P3-D65 / Rec.2020, OCIO out-of-gamut) | N | N | N | N | Y | Y |
| MaxCLL / MaxFALL | I | N | ? | N | N | Y (HDR10+ analysis) | Y (visualised) |
| Local controls / masks | P (4 painted bands, luminance qualifiers) | P (two luminance thresholds) | N | N | N | Y | P |
| Shot-specific presets | I (shot grades, conform, Auto) | N | N | N | N | Y | Y |

### D. Colour management

| | RUDRA | Tool C | Runway | Topaz | Tool D | Resolve | Colorfront |
|---|---|---|---|---|---|---|---|
| ACES 2065-1 | I | Y | ? | Y (local Pro) | Y | Y | Y |
| ACEScg | I | Y | Y | ? | Y | Y | Y |
| ACEScct | I (ProRes log) | N | N | N | Y (EXR) | Y | Y |
| Linear BT.2020 | I | N (linear Rec.709 instead) | Y | Y (cloud) | N (linear sRGB) | Y | Y |
| OCIO | P (viewer; config written; no OCIO output path) | N | ? | N | ? (OpenImageIO for EXR) | Y | ? |
| Input colour validation | P (Rec.709 assumed for untagged, reported) | ? | Y (rejects HDR input) | ? | ? | Y | Y |

### E. Delivery

| | RUDRA | Tool C | Runway | Topaz | Tool D | Resolve | Colorfront |
|---|---|---|---|---|---|---|---|
| EXR | I | Y | Y | Y | Y | Y | Y |
| HDR10 (with static metadata) | I | N (HLG review movie only) | Y (metadata **?**) | P (ProRes PQ) | P (video) | Y | Y |
| HLG | I | Y (review) | Y | N | ? | Y | Y |
| ProRes 422 HQ / 4444 | I | N | Y | P (10-bit ProRes) | N | Y | Y |
| Dolby Vision | I (8.1 RPU + XML, no trims) | N | N | N | N | Y (Studio) | Y (incl. DV 2) |
| HDR10+ | I (JSON for x265 / hdr10plus_tool) | N | N | N | N | Y | Y |
| Alpha | P | ? | Y (EXR, ProRes 4444) | ? | ? | Y | Y |
| Audio | P | ? | Y | ? | ? | Y | Y |
| Provenance metadata | I | N | Y (sidecar) | N | N | N | ? |
| Batch / CLI / API | I (Queue, `rudra-native`, `rudra batch`) | N (UI) | Y (API, SDKs) | Y (API) | Y (API, ComfyUI) | Y (scripting API) | Y |
| Length limit | none | 480 frames | 30 s | none stated | ? | — | — |

### F. Pipeline

| | RUDRA | Tool C | Runway | Topaz | Tool D | Resolve | Colorfront |
|---|---|---|---|---|---|---|---|
| Resolve / Nuke | I (OFX in code; in-host 1.5 check open) | N (EXR import guide) | P (Premiere/AE plug-ins) | N (no SDR→HDR in its Resolve/AE plug-ins) | P (ComfyUI) | host | ? |
| Local / offline | Y | N | N | Y (desktop) | Y (open weights in ComfyUI; licence **?**) | Y | Y |
| Licence / cost | Apache 2.0, free | credits | plan + API | licence + credits | API per second | free / Studio | facility licence |

## 3. What this means for RUDRA

**Where RUDRA already leads.**
- **Honesty about inferred pixels.** No competitor writes a per-pixel class and confidence. Tool C's two mattes come
  closest. This is RUDRA's clearest differentiator and fits the brief's rule that inferred detail is never called
  recovered.
- **Delivery and QC breadth.** HDR10, HLG, ProRes, DPX/LogC4, Dolby Vision 8.1, HDR10+, AMF, and QC that reads every
  file back. Among the reconstruction tools, only Runway comes near on formats, and none ships metadata QC. RUDRA's
  peers here are Resolve and Colorfront, which are mastering systems, not reconstruction tools.
- **Local, free, no frame or length caps**, with a CLI and OFX. Tool C is cloud-only with a 480-frame cap; Runway is
  hosted with a 30-second cap.
- **Measurement and governance.** 301 registered experiments, and failures reported publicly. No competitor publishes
  held-out numbers.

**Where competitors are ahead, and whether it matters.**

| Gap | Who has it | Matters? | Why |
|---|---|---|---|
| Generative highlight reconstruction quality on everyday (non-ACES) SDR | Tool C, Tool D, Topaz | **Yes, but carefully** | RUDRA's analytic route is deterministic and honest. Its learned model fits only ACES-made SDR, and AI fill is opt-in. The competitors' claimed quality is unmeasured. RUDRA should measure them on its benchmark (`RUDRA_HDR_BENCHMARK_SPEC.md`), not copy them |
| Temporal stability claims (Tool C "reduced ghosting") | Tool C | **Yes** | RUDRA has a known flicker miss on 3 of 10 check shots. Temporal stability is Phase 1 |
| HLG / PQ scope scales | Resolve, Colorfront | **Yes** | RUDRA delivers HLG but can't monitor it |
| API, SDKs, MCP | Runway, Topaz, Tool D | **Partly** | Studios need a stable machine contract. RUDRA has a CLI but no versioned JSON API. A cloud API isn't needed |
| Linear Rec.709 EXR (Tool C), linear sRGB (Tool D) | Tool C, Tool D | **Low** | A narrow-gamut linear master loses what RUDRA reconstructs outside Rec.709. ACEScg and linear Rec.2020 cover the use |
| DV trims, DV 2, IMF/DCP packaging, PSE detection | Colorfront | **No for 2.0** | Mastering-house scope. RUDRA should hand off to these tools cleanly (correct metadata and sidecars), not rebuild them |
| Text prompts steering reconstruction | Tool C | **Low** | RUDRA's AI fill already takes prompts, and its own release notes say prompts have little effect. Artist control through measurable parameters is more valuable |
| Multi-GPU transcoding | Colorfront | **Low** | RUDRA's master path is CPU fp32 by design. Parallelism across shots helps more than splitting a frame across GPUs |

## 4. Proposed features this analysis rejects

| Proposal | Why it's rejected |
|---|---|
| Make generative reconstruction the default | Violates "never silently replace source content". AI fill stays opt-in and marked |
| A cloud processing tier | Conflicts with RUDRA's privacy position (no account, no telemetry), and nothing in the audit needs it |
| Length or frame caps like the competitors' | They're product limits, not features |
| A "peak luminance" control that just scales the image | The brief forbids brightness controls dressed up as reconstruction. RUDRA's peak is a delivery parameter (`shoulder_to_peak`), which is right |
| Marketing claims of "true 16-bit" | Half-float EXR is a container. What matters is measured reconstruction, which RUDRA reports |
| Dense optical flow as the background motion for reflection | Step 26d, Experiment 1: inside glass it latches onto the reflection (0.116 vs 0.059 stop) |
| Hold-Base temporal freezing | Step 26d assessment: it freezes a wrong Base under movers |
| Per-shot global validity scores (ECC) | Step 26d assessment: a global score can't protect a local region |
| Splitting one frame across multiple GPUs | No evidence the master path is GPU-bound. Parallelism across shots is simpler and scales |
| Rebuilding IMF/DCP or DV trim authoring | Out of scope; RUDRA hands off to mastering tools |

## 5. What a fair comparison needs (and doesn't exist yet)

- The same source clips run through each tool. Only Runway, Topaz (API) and Tool D (fal.ai) can be scripted. Tool C is
  UI-only, and uploading footage needs the owner's approval and licences that allow it.
- Scoring in linear light against true HDR (PU21-PSNR, ColorVideoVDP), plus the QA meter's temporal measures, on the
  benchmark's held-out scenes.
- Licences: commercial terms for each output. Netflix Open Content (CC BY 4.0) can be used, and the attribution goes
  in the report.
- A precedent already exists in the project notes (24 Nov): a head-to-head on the ten check shots was planned and
  needed a fal.ai key and the owner's approval. Those shots are now spent as a test set, so the comparison should use
  the benchmark's competitor split instead.
