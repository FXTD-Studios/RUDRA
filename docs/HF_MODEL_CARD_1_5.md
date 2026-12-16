---
license: agpl-3.0
library_name: rudra
pipeline_tag: image-to-image
base_model:
  - Wan-AI/Wan2.1-VACE-1.3B-diffusers
tags:
  - hdr
  - sdr-to-hdr
  - inverse-tone-mapping
  - aces
  - vfx
  - color-grading
  - lora
---

# RUDRA models — FXTD Studios

The models behind [RUDRA](https://github.com/FXTD-Studios/RUDRA), FXTD Studios'
SDR → scene-linear HDR reconstruction for VFX and grading. **GNU AGPL-3.0,
commercial use permitted.**

| Folder | What it is | Size |
|---|---|---|
| [`models/RUDRA_ACES_2/`](models/RUDRA_ACES_2) | **RUDRA ACES 2**: the learned ACES 2.0 reconstruction. 8-bit SDR in, an ACEScg master out, whose ACES 2.0 SDR view keeps the source's 8-bit codes. Ships as TorchScript and ONNX (DirectML/CPU). RUDRA 1.2.0 and later. | 2.2 MB |
| [`models/rudra_genfill_v5/`](models/rudra_genfill_v5) | **RUDRA AI fill v5**: a LoRA for Wan2.1-VACE-1.3B that redraws a whole bright region (a lamp, a window, a door, sun glare, thin objects against a clipped sky) from the source. **The AI fill of RUDRA 1.5**; RUDRA 1.3 and later run it. | 263 MB |
| [`models/rudra_genfill_v4/`](models/rudra_genfill_v4) | **RUDRA AI fill v4**, region re-render: kept for RUDRA 1.2.4 to 1.2.9, which run it. Replaced by v5. | 263 MB |
| [`models/rudra_genfill_v3/`](models/rudra_genfill_v3) | **RUDRA AI fill v3**: fills the *shape* inside fully clipped highlights, with a brightness estimator (`brightness.json`). Kept for RUDRA 1.0 to 1.3.3, which run it; RUDRA 1.5 no longer uses it. | 271 MB |

What ships with **RUDRA 1.5**: RUDRA ACES 2 and AI fill v5. v3 and v4 stay here, unchanged, for the older
RUDRA versions that download them; RUDRA 1.5 leaves them out of its own lists.

## Use

**In the RUDRA app** (RUDRA 1.5 on Windows, macOS and Linux):

- **RUDRA ACES 2:** File › Model packages, or Check this computer. Every file
  is checked against its SHA-256 before it is used.
- **AI fill v5:** File › Model packages › RUDRA AI fill v5, or tick AI fill in
  Check this computer and press **Install selected**: that also sets up the
  base model [Wan2.1-VACE-1.3B-diffusers](https://huggingface.co/Wan-AI/Wan2.1-VACE-1.3B-diffusers)
  and the Python it runs on (about 23 GB). AI fill needs an NVIDIA GPU with
  16 GB of memory (on a Mac, 16 GB of memory). A LoRA is used only when its
  SHA-256 is v5's.

  Then use Deliver › AI fill, or let Auto turn it on for a shot with a large
  blown-out area.

**From the command line** (RUDRA repository):

```bash
rudra-native aces-v2 models/RUDRA_ACES_2 <frames or movie> --out <dir>
python -m rudra.genfill.run --help    # the region fill's options (the app sets them for you)
```

## RUDRA ACES 2: what it guarantees, and its evidence

- **Codes kept:** the master's ACES 2.0 SDR 100-nit view gives back the
  source's 8-bit codes within 1 code, fully clipped pixels included.
- **2.0 (w4 + lock):** in partially clipped highlights the channels the camera
  recorded are held to the source (the lock), and only the clipped channel is
  rebuilt. Needs RUDRA 1.2.0 or later; older apps refuse the package.
- **Held-out test** (an FXTD Studios dataset, ARRI ALEXA LogC3, 56 cases from 18 scenes,
  registered before it was run, run once): better than the plain ACES 2.0
  inverse at −3 EV and +3 EV and in highlight colour; at the delivered
  exposure **within 0.1 code RMS of it, not better** (0.311 against 0.242).
  One production and one camera: a result on that footage, not on all footage.
- **Rebuilt highlights are estimates**, marked in the `rudra.reconstructed`
  EXR channel. Not camera RAW.

## What AI fill v3 guarantees (RUDRA 1.0 to 1.3.3)

v4 and v5 redraw a whole region instead, and do not keep the codes inside it: see their sections.

- **Codes kept:** no 8-bit code of the master's ACES 2.0 SDR 100-nit view
  changes. Pixels it does not touch are copied bit for bit.
- **Highlights only:** it fills only fully clipped areas (code 255), and adds
  at most +3 stops over the master.
- **Marked:** every generated pixel is marked in a `rudra.generated` EXR
  channel.
- **What it draws is plausible, not recovered.** It is experimental and off by
  default in the app.

## AI fill v4, region re-render (experimental, 15 Nov 2026)

Where v3 fills only fully clipped pixels, v4 draws the whole bright region again from the source:
its detail from the model, its colour and brightness led by the source, steadied over time. In
the app: Deliver › AI fill › Region re-render (v4), with a prompt naming what is there.

- **Codes NOT kept inside the region**, unlike v3. Outside it every pixel is the master's, bit
  for bit, and every generated pixel is marked in `rudra.generated`.
- **Tested** on the analytic BT.1886 route, on four shots and 29 held-out scenes
  (`registration_v4.json`, `report_v4.json`): PU21 at −3 EV −26.9 against plain BT.1886
  (95 % CI −33.9 … −19.6), better in 21 of 22 and in 7 of 7.
- **Known limits:** on fast-moving water the fill flickers slightly (0.11 EV p95 against a
  0.10 limit); in a smooth glare such as a hazy sun it sets the brightness and draws no texture.
  The decision rule was set after an earlier run was seen; the registration says so.
- Needs RUDRA 1.2.4 or later.

## AI fill v5 in RUDRA 1.5

- **The one AI fill.** v3 is retired in RUDRA 1.5; a project, preset or queued shot saved with v3 runs v5.
- **20 steps instead of 30 by default**: about a quarter faster on the 09V check shot (22 against 29
  minutes) with the same flicker and stripe checks passing.
- **Steadier on slow pumping**: a fill whose brightness drifts slowly over a shot is settled over time (check
  shot 04: 0.226 → 0.098 stop p95). The QC report also flags horizontal stripes in a fill (limit 0.03 stop).
- **Faster on 16 GB cards**: the transformer leaves the GPU while the VAE works; the picture is the same, bit for
  bit (one 33-frame window on an RTX 4080 SUPER: 131 s instead of 488 s; peak memory 12.7 GB instead of 16.2).
- The model file is the same as in RUDRA 1.3 (same SHA-256). A faster distilled v6 was trained and did not pass
  its gate, so it is not here.

## AI fill v5, region re-render (23 Nov 2026)

v5 replaces v4.3 as the region fill in RUDRA 1.3 (v4 stays here for RUDRA 1.2.x). It was trained on v4.2's
material plus 803 CC0 panoramas (Poly Haven, ambientCG) and 200 procedural Blender scenes by FXTD Studios:
practical lamps, windows, doors, sun glare, and thin objects (antennas, cables) against a clipped sky.

- **RUDRA 1.3 runs it with a hold for thin lights** (`--rerender-hold-clipped thin`): inside a thin clipped
  shape the source holds still (a strip light, a tube, a small lamp) a sudden change is held back. Without it v5
  redrew a thin LED strip a little differently every frame.
- **Tested** on the analytic BT.1886 route, on four shots and 29 held-out scenes (`registration_v5.json`,
  `report_v5.json`): a thin LED strip's frame-to-frame change 0.080 EV (limit 0.10; v5 alone 0.229), water
  0.079 (limit 0.115; v4.3 0.112), a practical lamp's brightest part within 0.19 stops over the shot (v4.2 0.54),
  its worst window join x1.38 (v4.2 x7.69); PU21 at -3 EV -30.3 against plain BT.1886, better in 21 of 22 and in 7 of 7.
- **Honest limits:** the hold was chosen after v5's first checks, on the same shots (the registration says so);
  a check on a fresh shot with a thin, still, clipped light is still owed. Codes are NOT kept inside the region;
  outside it every pixel is the master's, bit for bit, and every generated pixel is marked in `rudra.generated`.
- Needs RUDRA 1.3.0 or later.

## Evaluation (AI fill v3, pre-registered, 30 Oct 2026; v3 is not used by RUDRA 1.5)

The test used 58 clips. The verdict counts only 25 Poly Haven scenes that were
held out and never seen before (`registration_v3.json`, `report_v3.json`).

| Gate | Result |
|---|---|
| Clipped-highlight log2 error vs the exact inverse | **−0.128 stops** (95 % CI −0.226 … −0.042) |
| Detail (PU21) at −3 / −6 EV | **−7.1 / −6.5** (lower is better) |
| Brightness estimate vs leaving it | **−0.199 stops** (CI −0.339 … −0.076); overshoot > 1 stop in 3.3 % |
| 8-bit codes / shadows / flicker / window seams | kept / unchanged / 0.007 EV / 1.0 |

On footage with small clipped areas it is neutral.

## Training data

All training data is commercial-clean:

- [Poly Haven](https://polyhaven.com/license) HDRIs (CC0);
- FXTD Studios' own footage and renders;
- procedurally generated scenes;
- CC0 plates.

AI fill v4 adds CC0 sources with FXTD-authored geometry (source receipts kept). AI fill v5 adds 803 CC0 panoramas (Poly Haven,
ambientCG) and 200 procedural Blender scenes by FXTD Studios.

The base model, Wan2.1-VACE-1.3B, is Apache 2.0 from Wan-AI.

Not covered here: the older Beta 2 weights (`sdr2hdr_image_v8`,
`sdr2hdr_shadow_v1`) are a separate, non-commercial release.

## Licence

[GNU Affero General Public License, version 3](LICENSE) (AGPL-3.0-only), from
16 December 2026, the same licence as the RUDRA code. Copyright 2026 FXTD Studios.
You may use the models commercially; if you distribute them, changed or not, or let
people use a changed version over a network, offer them under the same licence.
Files downloaded before 16 December 2026 under the Apache License 2.0 keep it.
Wan2.1-VACE-1.3B is © Wan-AI under Apache 2.0 and is not covered by this licence.

[www.fxtdstudios.com](https://www.fxtdstudios.com) · FXTD Studios
