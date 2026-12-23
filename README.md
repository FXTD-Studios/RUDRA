<p align="center">
  <img src="ui/assets/brand/png/rudra-icon-512.png" width="140" alt="RUDRA icon">
</p>

<h1 align="center">RUDRA</h1>

<p align="center">
  <b>SDR in, HDR out.</b><br>
  Turn SDR stills and footage into HDR masters, and see exactly what was added.
</p>

<p align="center">
  <a href="https://github.com/FXTD-Studios/RUDRA/releases/latest"><b>Download</b></a> ·
  <a href="https://www.fxtdstudios.com/rudra-docs/"><b>User guide</b></a> ·
  <a href="https://github.com/FXTD-Studios/RUDRA/releases/latest"><b>What's new</b></a> ·
  <a href="https://github.com/FXTD-Studios/RUDRA/issues"><b>Get help</b></a> ·
  <a href="https://www.fxtdstudios.com/rudra"><b>Website</b></a>
</p>

<p align="center">
  <a href="https://github.com/FXTD-Studios/RUDRA/releases/latest"><img alt="Latest release" src="https://img.shields.io/github/v/release/FXTD-Studios/RUDRA?label=release"></a>
  <a href="https://github.com/FXTD-Studios/RUDRA/releases/latest"><img alt="Downloads" src="https://img.shields.io/github/downloads/FXTD-Studios/RUDRA/total?label=downloads"></a>
  <a href="#licence"><img alt="Licence: AGPL-3.0" src="https://img.shields.io/badge/licence-AGPL--3.0-blue"></a>
  <img alt="Windows, macOS, Linux" src="https://img.shields.io/badge/platforms-Windows%20%C2%B7%20macOS%20%C2%B7%20Linux-555">
</p>

<p align="center">
  <img src="docs/images/rudra_reconstruct.png" width="900" alt="RUDRA, the Reconstruct page: a night shot of an aircraft on a wet runway as a wipe, the SDR original on the left and the learned ACES 2.0 result on the right, with the scopes and the look controls beside it">
  <br><sub>The SDR original and RUDRA's result side by side, with the scopes beside the picture.</sub>
</p>

---

## Contents

- [What RUDRA does](#what-rudra-does)
- [Download and install](#download-and-install)
- [Your first shot](#your-first-shot)
- [Models and AI fill (optional)](#models-and-ai-fill-optional)
- [RUDRA in DaVinci Resolve and Nuke](#rudra-in-davinci-resolve-and-nuke)
- [System requirements](#system-requirements)
- [Privacy](#privacy)
- [Help and support](#help-and-support)
- [Licence](#licence) · [Credits](#credits)
- [For developers](#for-developers) · [Code signing policy](#code-signing-policy)

---

## What RUDRA does

An 8-bit SDR picture throws away everything brighter than its white. RUDRA puts
it back: it reads the SDR through the curve that made it, rebuilds the highlights
the SDR clipped, and writes a master you can grade, deliver or hand to a colourist.

- **See every step.** The viewer opens as a wipe, the original SDR beside RUDRA's
  result, and **Invented pixels** marks every pixel RUDRA had to make up.
- **Open what you have.** Stills, movies (MOV, MP4, MXF, MKV and more) and image
  sequences (EXR, DPX, PNG, TIFF): drop any one frame and the whole sequence
  opens, the way Nuke reads it.
- **Clean up compressed sources.** Clean compression takes codec blocking and
  crawl out of a compressed movie (it averages each frame with its neighbours,
  then cleans the shadows a raised exposure would show), Clean skies takes the
  bands out of 8-bit skies and gradients, and Check compression shows what it
  finds, block by block.
- **Deliver what you need.** ACES EXR, HDR10, HLG, ProRes or DPX, from one-click
  presets.
- **Work where you grade.** The RUDRA OFX plug-in runs the same reconstruction
  inside DaVinci Resolve and Nuke.
- **No account, no licence key.** RUDRA is free and open source, for commercial
  work too.

## Download and install

**[Download the latest release](https://github.com/FXTD-Studios/RUDRA/releases/latest)**,
and download RUDRA only from that page.

| Your computer | Download | First start |
|---|---|---|
| **Windows** 10 or 11 (x64) | `…-windows-x64-setup.exe` (installer) or `…-windows-x64.zip` (portable) | If SmartScreen says "Windows protected your PC", choose **More info › Run anyway**. |
| **macOS** 13 or later, Apple silicon | `…-macos-arm64.dmg` | Drag RUDRA to Applications, then right-click it › **Open** › **Open** (or **System Settings › Privacy & Security › Open Anyway**). |
| **Linux** x86-64 (Rocky, Alma or RHEL 8 and newer) | `…-linux-x86_64.tar.gz` | Unpack it and run `RUDRA` inside the folder. |

The builds are not code-signed yet, which is why Windows and macOS ask once.
Every file has a SHA-256 checksum beside it so you can check your download
([how](#code-signing-policy)).

On first start, **Welcome to RUDRA** checks your display (HDR or SDR, and its real
peak), names your GPU and finds any model you have installed.

## Your first shot

RUDRA works in three steps, and starts in the **Simple** workspace with only what
most shots need. **Full** has every control: masks, per-region exposure, batch
queues, EDL conform and more.

1. **Look.** Open a still, a movie, a folder of frames or one frame of a sequence,
   or drop it on the window. Set the exposure, the strength and the display peak
   (1,000 nits to start). Press **W** to turn the wipe off, or hold **B** to see
   the original SDR.
2. **Check.** Read the peak, the average light, how much is above SDR white and
   how much is outside P3, with the scopes beside the picture. **Invented pixels**
   shows what RUDRA made up.
3. **Deliver.** Pick a preset: **Grading master** (ACES EXR), **HDR10 movie**,
   **Broadcast HDR** (HLG), or **Custom…** for everything else. Files are written
   whole or not at all, and nothing is ever overwritten.

Every control, step by step: the **[user guide](https://www.fxtdstudios.com/rudra-docs/)**.

## Models and AI fill (optional)

RUDRA works out of the box with its analytic reconstruction; you don't need any
model to start. Models are free downloads from inside the app, each showing its
licence first and checked file by file before use.

**The learned model, RUDRA ACES 2.** Get it from **Look › Download the model…** or
**File › Model packages…**. It is the exact inverse of the ACES 2.0 SDR output, so
it is the right tool for SDR that was made through ACES 2.0: its master renders
back to your SDR within one 8-bit code, and it rebuilds clipped highlights and
shadows better than the plain inverse ([the numbers](docs/MODELS.md)). For any
other grade, the analytic route is better, and the app says so.

**AI fill (experimental)** draws light the SDR never held. What it draws is a
plausible guess, not recovered detail, so play every fill before delivery.

**AI fill v5** redraws a whole bright region (codes 240 and up): a window, an open
door, a sky just under white, a practical lamp, a thin cable against the sky.
Describe what is there in a short prompt. It fills highlights only; crushed shadows
are for Reconstruct's Shadows mode and Clean compression. (AI fill v3, which filled
only fully clipped pixels, is retired in 1.5.)

AI fill needs an NVIDIA GPU with 16 GB (Windows) or an Apple silicon Mac with 16 GB
of memory, and about 23 GB of disk for its setup. Set it up from
**Reconstruct › AI generation › Setup…**. It runs only where your computer can run
it, and a render includes it only when Deliver's **AI fill** box is ticked.

## RUDRA in DaVinci Resolve and Nuke

The **RUDRA SDR to HDR** OFX effect runs RUDRA's own reconstruction inside your
grading or compositing app, so a frame from the plug-in matches a RUDRA master.

1. Close Resolve and Nuke.
2. In RUDRA, choose **Help › Install the OFX plug-in for Resolve and Nuke…**.
3. Find the effect under **RUDRA › RUDRA SDR to HDR**: in Resolve's OpenFX library,
   in Nuke from the Tab menu or the RUDRA toolbar.

| Host | Windows | macOS (Intel and Apple silicon, 13.3+) | Linux (Rocky/Alma 8+) |
|---|---|---|---|
| Nuke 13 and later | yes | yes | yes |
| DaVinci Resolve 20 and later | yes | yes | yes |

Run the install again after updating RUDRA or adding a model. Setup details,
colour management and every control: [docs/OFX_PLUGIN.md](docs/OFX_PLUGIN.md).

## System requirements

| | Windows | macOS | Linux |
|---|---|---|---|
| **System** | 10 (22H2) or 11, x64 | 13 or later, Apple silicon (M1 or later) | x86-64, Rocky, Alma or RHEL 8 and newer |
| **Learned model runs on** | any DirectX 12 GPU (DirectML), or the CPU | the GPU and Neural Engine (Core ML), or the CPU | the CPU |
| **AI fill (optional)** | NVIDIA GPU with 16 GB, driver 570 or newer | 16 GB of memory or more | — |
| **Memory** | 8 GB or more | 8 GB or more | 8 GB or more |

An HDR display is recommended for judging the result; RUDRA also simulates HDR on
an SDR screen. Long 4K movies need more memory.

## Privacy

No account and no telemetry. The only automatic connection is a daily update
check, which you can turn off in the installer or in **Help**. Models download
only when you ask. On Windows, Microsoft's DirectML (the GPU library RUDRA uses) writes
diagnostic events that Windows may send to Microsoft under your diagnostic data setting.
Details: [docs/PRIVACY.md](docs/PRIVACY.md).

## Help and support

| | |
|---|---|
| Learn RUDRA | [User guide](https://www.fxtdstudios.com/rudra-docs/) (also as text: [docs/USER_GUIDE.md](docs/USER_GUIDE.md)) |
| What's new | [Latest release notes](https://github.com/FXTD-Studios/RUDRA/releases/latest) · [1.5.0 in this repository](docs/RELEASE_NOTES_1.5.0.md) |
| Something wrong? | [Report a problem](https://github.com/FXTD-Studios/RUDRA/issues): include your RUDRA version, system, GPU, the file type and the exact message |
| Security problem | [Report it privately](SECURITY.md) |
| Models | Every model, its licence and its status: [docs/MODELS.md](docs/MODELS.md) · [Hugging Face](https://huggingface.co/fxtdstudios/rudra-models) |

## Licence

Copyright 2026 FXTD Studios. From 16 December 2026 the code, documentation and
tools are licensed under the [GNU Affero General Public License, version 3](LICENSE)
(AGPL-3.0-only). You may use RUDRA commercially, change it and redistribute it; if you
distribute it, changed or not, or let people use a changed version over a network, you
must offer them its complete source under the same licence. Keep the
[`LICENSE`](LICENSE) and [`NOTICE`](NOTICE) files when you redistribute. Copies
obtained before 16 December 2026 under the Apache License 2.0 keep that licence.
An additional permission in [`NOTICE`](NOTICE) (AGPL section 7) lets RUDRA be
distributed with the non-free libraries its packages use: DirectML, Intel IPP (inside
OpenCV), the Visual C++ runtime and, in LibTorch builds, CUDA.

**Commercial licence.** If the AGPL does not fit your use, for example to build RUDRA's
code into a closed-source product or service, FXTD Studios also offers the code under a
separate commercial licence: contact us at [www.fxtdstudios.com](https://www.fxtdstudios.com).
Before we accept a contribution, we ask its author to agree that FXTD Studios may
license it under both.

The models keep their own licences: RUDRA ACES 2, AI fill v5 and the retired AI fill
v3 and v4 are Apache 2.0.

The packages carry no model weights; each model is a download that shows its
licence first. The older Beta 2 weights (`sdr2hdr_shadow_v1` and its seeds) are
non-commercial ([`checkpoints/LICENSE`](checkpoints/LICENSE)). `sdr2hdr_image_v8`
was withdrawn on 30 November 2026; packages 0.9.0-beta.4 to 1.0.2 bundled it by
mistake, and their downloads were removed the same day: update to the latest
release, or delete `models/sdr2hdr_image_v8` from an older install.

## Credits

RUDRA's research, training and testing use material from
[Netflix Open Content](https://opencontent.netflix.com/), which Netflix makes
available under the
[Creative Commons Attribution 4.0 International Public License](https://creativecommons.org/licenses/by/4.0/legalcode)
(CC BY 4.0): *Sparks*, *Chimera*, *Meridian*, *Nocturne*, *Sol Levante*
(© Netflix, Inc.; *Sol Levante* with Production I.G) and Netflix's HDR re-grade
of *Cosmos Laundromat* (original film © Blender Foundation | gooseberry.blender.org,
[CC BY 3.0](https://creativecommons.org/licenses/by/3.0/legalcode)). RUDRA sampled frames
from these titles, converted them (colour space, resolution, crops) and measured
them, for example for the "BT.1886 shadows" source curve; it does not
redistribute the footage. Netflix provides this material as is, without
warranties of any kind (CC BY 4.0, Section 5). Netflix does not endorse RUDRA,
and no rights in Netflix's names, logos or trademarks are claimed. Full notices:
[`NOTICE`](NOTICE).

Poly Haven HDRIs ([CC0](https://polyhaven.com/license)) are used for training
and testing as well.

---

## For developers

<p>
  <a href="https://github.com/FXTD-Studios/RUDRA/actions/workflows/tests.yml"><img alt="tests" src="https://github.com/FXTD-Studios/RUDRA/actions/workflows/tests.yml/badge.svg"></a>
  <a href="https://github.com/FXTD-Studios/RUDRA/actions/workflows/native.yml"><img alt="native" src="https://github.com/FXTD-Studios/RUDRA/actions/workflows/native.yml/badge.svg"></a>
  <a href="https://github.com/FXTD-Studios/RUDRA/actions/workflows/shipped_model.yml"><img alt="shipped model" src="https://github.com/FXTD-Studios/RUDRA/actions/workflows/shipped_model.yml/badge.svg"></a>
</p>

- [Project overview](docs/PROJECT_OVERVIEW.md) · [Building the app from source](native/README.md) (C++20, Qt 6, CMake) · [Training](docs/TRAINING.md)

The Python package (reference pipeline, training, the browser Studio) and its tests:

```bash
pip install torch --index-url https://download.pytorch.org/whl/cpu   # or your CUDA build
pip install -e ".[test]"
pytest tests/ -q
```

<details>
<summary>Continuous integration</summary>

`native` and `shipped model` run when their files change.

| Workflow | What it checks |
|---|---|
| [`tests`](.github/workflows/tests.yml) | pytest on Python 3.10 and 3.13; the WebGL viewer against the EXR it writes |
| [`native`](.github/workflows/native.yml) | the layer rule; the C++ core against Python goldens on Windows, macOS and Linux; Gate A (LibTorch vs ONNX Runtime); the Qt shell; the Gate B HDR probe |
| [`shipped model`](.github/workflows/shipped_model.yml) | RUDRA ACES 2, as users download it, through the native engine (weekly too) |
| [`release`](.github/workflows/release.yml) | on a `v*` tag: the Windows installer and ZIP, the macOS DMG and the Linux archive, checked for model weights, published as a release; on a pull request labelled `release`, the same packages built and checked |

</details>

## Code signing policy

**Status: unsigned.** Every release so far, up to and including the latest, is published
without a code-signing certificate. RUDRA has applied to [SignPath Foundation](https://signpath.org/)
for free code signing for open-source projects; the application has **not been approved yet**.
The release workflow is ready for it: once it is approved, the Windows programs and installer of
each new release are signed, and this section and the release notes will say from which version.
Releases published before that stay unsigned.

**Until then, check what you download.** Each file on the
[Releases page](https://github.com/FXTD-Studios/RUDRA/releases) has a `.sha256` file beside it.
Compare the two:

```powershell
# Windows (PowerShell)
(Get-FileHash .\RUDRA-<version>-windows-x64-setup.exe -Algorithm SHA256).Hash
```

```sh
# macOS / Linux
shasum -a 256 RUDRA-<version>-macos-arm64.dmg
sha256sum RUDRA-<version>-linux-x86_64.tar.gz
```

The value must match the first word of the `.sha256` file. Every release is built from its
tagged commit on GitHub-hosted runners by
[`.github/workflows/release.yml`](.github/workflows/release.yml), never on a team member's
computer, and each package is checked to carry no model weights.

**When signing starts:** free code signing provided by [SignPath.io](https://about.signpath.io/),
certificate by SignPath Foundation. What will be signed, who approves each release, and what RUDRA
sends over the network: [docs/CODE_SIGNING_POLICY.md](docs/CODE_SIGNING_POLICY.md) and
[docs/PRIVACY.md](docs/PRIVACY.md). The macOS app is signed separately
([docs/MACOS_SIGNING.md](docs/MACOS_SIGNING.md)); until a Developer ID certificate is set up it is
signed ad hoc only.

---

<p align="center"><a href="https://www.fxtdstudios.com">www.fxtdstudios.com</a> · FXTD Studios</p>
