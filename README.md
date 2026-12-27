<p align="center">
  <img src="ui/assets/brand/png/rudra-icon-512.png" width="96" alt="RUDRA icon">
</p>

<h1 align="center">RUDRA 1.5.2</h1>

<p align="center">
  <b>SDR to HDR for colourists and compositors</b><br>
  Reconstruct highlights, compare the result with your source and deliver an HDR master.
</p>

<p align="center">
  <a href="#download-and-install"><b>Download 1.5.2</b></a> ·
  <a href="#features">Features</a> ·
  <a href="#plug-ins">Plug-ins</a> ·
  <a href="https://www.fxtdstudios.com/rudra-docs/">User guide</a> ·
  <a href="https://www.fxtdstudios.com/rudra">Website</a>
</p>

<p align="center">
  <a href="https://github.com/FXTD-Studios/RUDRA/releases/latest"><img alt="Latest release" src="https://img.shields.io/github/v/release/FXTD-Studios/RUDRA?label=release"></a>
  <a href="https://github.com/FXTD-Studios/RUDRA/releases/latest"><img alt="Downloads" src="https://img.shields.io/github/downloads/FXTD-Studios/RUDRA/total?label=downloads"></a>
  <a href="#licence"><img alt="Licence: AGPL-3.0" src="https://img.shields.io/badge/licence-AGPL--3.0-blue"></a>
  <img alt="Windows, macOS, Linux" src="https://img.shields.io/badge/platforms-Windows%20%C2%B7%20macOS%20%C2%B7%20Linux-555">
</p>

<p align="center">
  <img src="docs/images/rudra-studio-150.png" width="100%" alt="RUDRA Studio showing a night runway in Wipe view, with the media library on the left and Light controls on the right">
  <br><sub>Wipe view · SDR at 203 nits on the left, RUDRA on the right. This screenshot shows an SDR simulation.</sub>
</p>

**New in 1.5.2** · A colour repair. Bright colours keep the hue of your SDR in the viewer and in the exported file, white lights stay white, and Rec.709 and sRGB shots start on the analytic route. Bright areas look different from 1.5.1: finish a shot you already delivered in the version you started it with. After updating, install the plug-ins again from **Help**. [Release notes](https://github.com/FXTD-Studios/RUDRA/releases/tag/v1.5.2)

**New in 1.5.0** · After Effects and Premiere Pro on Windows, a compact Studio timeline, full-screen review, playback caching and batch delivery. [Release notes](https://github.com/FXTD-Studios/RUDRA/releases/tag/v1.5.0)

## Features

| Workflow | What you can do |
| --- | --- |
| **Reconstruct** | Start with the built-in analytic tools. For SDR graded through the ACES 2.0 output transform, try the optional learned model. |
| **Control light** | Adjust exposure and highlight detail, set a peak limit or restrict the adjustment to a luminance range. |
| **Repair footage** | Check compression, reduce banding in skies, correct dead pixels and use tracked masks to dim reflections on glass. |
| **Compare** | Wipe between the source and the reconstruction. Check the scopes and use **Invented pixels** to inspect estimated detail. |
| **Review** | Scrub the compact timeline, replay cached frames or switch to full screen to check motion and highlight stability. |
| **Deliver** | Queue multiple shots for ACES EXR grading masters, HDR10 movies or HLG broadcast delivery. |

## Plug-ins

Use **RUDRA SDR to HDR** inside your editor, grading suite or compositor. Install the desktop app first, close the host applications and choose the matching installer from **Help** in RUDRA.

| Host | Plug-in | Platform | Where to start |
| --- | --- | --- | --- |
| **After Effects** | [Adobe · new in 1.5](docs/ADOBE_PLUGIN.md) | Windows x64; macOS [from source](docs/ADOBE_PLUGIN.md#on-a-mac) | Apply the effect first on the layer. Use **Full** resolution for AI Fill. |
| **Premiere Pro** | [Adobe · new in 1.5](docs/ADOBE_PLUGIN.md) | Windows x64; macOS [from source](docs/ADOBE_PLUGIN.md#on-a-mac) | Apply the effect first on the clip. For AI Fill, choose **Sequence › Render In to Out**. |
| **DaVinci Resolve 20+** | [OFX](docs/OFX_PLUGIN.md) | Windows, macOS, Linux | On the Color page, find **RUDRA** in the OpenFX library. |
| **Nuke 13+** | [OFX](docs/OFX_PLUGIN.md) | Windows, macOS, Linux | Use the Tab menu or RUDRA toolbar. Connect a matte to limit the effect. |

### AI Fill v5 in Adobe apps

Both Windows packages include the Adobe plug-in. **AI Fill is experimental** and requires a separate model and an NVIDIA GPU with 16 GB of VRAM.

1. Install AI Fill v5 from **File › Model packages** and complete **Reconstruct › AI generation › Setup**.
2. Choose **Help › Install the After Effects and Premiere Pro plug-in**. Repeat after moving RUDRA or changing the model setup.
3. In the host, select a short frame range, enter a prompt or use **Suggest from this frame**, then press **Generate**.
4. Render the frames at full size. Follow progress, cancel if needed or reuse the cached fill. Play the result before delivery to check motion and flicker.

[Adobe workflow and troubleshooting](docs/ADOBE_PLUGIN.md) · [OFX installation and colour management](docs/OFX_PLUGIN.md)

## Download and install

RUDRA 1.5.2 is free and open source under [AGPL-3.0](#licence). No account, licence key or model download is required to start.

| Desktop | Download | Installation |
| --- | --- | --- |
| **Windows x64** | [Installer](https://github.com/FXTD-Studios/RUDRA/releases/download/v1.5.2/RUDRA-1.5.2-windows-x64-setup.exe) · [Portable ZIP](https://github.com/FXTD-Studios/RUDRA/releases/download/v1.5.2/RUDRA-1.5.2-windows-x64.zip) | Run the installer or extract the ZIP. Both include Adobe and OFX plug-ins. |
| **macOS · Apple silicon** | [Disk image](https://github.com/FXTD-Studios/RUDRA/releases/download/v1.5.2/RUDRA-1.5.2-macos-arm64.dmg) | Open the DMG and drag RUDRA to Applications. |
| **Linux x86-64** | [Archive](https://github.com/FXTD-Studios/RUDRA/releases/download/v1.5.2/RUDRA-1.5.2-linux-x86_64.tar.gz) | Extract the archive and run `RUDRA` inside the folder. |

The Windows installer is unsigned. Check the [SHA-256 files on GitHub](https://github.com/FXTD-Studios/RUDRA/releases/tag/v1.5.2) before installing. See [system requirements](#system-requirements) and [code signing](#code-signing-policy).

## Your first shot

1. **Open** a still, movie or image sequence. Drop one frame of an EXR, DPX, PNG or TIFF sequence to load the sequence.
2. **Compare** the bright areas in Wipe view. Check skin tones and shadows, then play the shot to look for changes between frames.
3. **Deliver** a short test with the intended preset. Check it on the target display before adding the remaining shots to the queue.

Highlight flicker can remain on some shots. An SDR preview cannot verify physical HDR brightness. [Windows test results and limitations](docs/WINDOWS_1_5_0_VERIFICATION.md)

## Models and AI fill (optional)

Use **File › Model packages** to review model licences and download the packages you need.

- **RUDRA ACES 2** is designed for SDR made with the ACES 2.0 output transform. For a different source curve, start with the analytic route. [Model comparisons](docs/MODELS.md)
- **AI Fill v5** generates plausible detail in bright areas such as windows and skies. It cannot recover the original content of clipped pixels. Allow about 23 GB for setup. For desktop exports, enable **AI fill** in Deliver to include the result.

## Reference

[System requirements](#system-requirements) · [Privacy](#privacy) · [Support](#help-and-support) · [Licence](#licence) · [Credits](#credits) · [Developer guide](#for-developers) · [Code signing](#code-signing-policy)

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
| What's new | [Latest release notes](https://github.com/FXTD-Studios/RUDRA/releases/latest) · [1.5.2](docs/RELEASE_NOTES_1.5.2.md), [1.5.1](docs/RELEASE_NOTES_1.5.1.md) and [1.5.0](docs/RELEASE_NOTES_1.5.0.md) in this repository |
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

The models RUDRA downloads (RUDRA ACES 2, AI fill v5 and the retired AI fill v3 and v4)
are AGPL-3.0-only too, from 16 December 2026. Copies obtained before that under the
Apache License 2.0 keep that licence.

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

The value must match the first word of the `.sha256` file. The macOS and Linux files are built
from the release's tagged commit on GitHub-hosted runners by
[`.github/workflows/release.yml`](.github/workflows/release.yml). In 1.5 the Windows files are
built from the same commit on FXTD Studios' own computer, because they include the After Effects
and Premiere Pro plug-in and Adobe's SDK may not be passed on to GitHub. Each package is checked to
carry no model weights.

**When signing starts:** free code signing provided by [SignPath.io](https://about.signpath.io/),
certificate by SignPath Foundation. What will be signed, who approves each release, and what RUDRA
sends over the network: [docs/CODE_SIGNING_POLICY.md](docs/CODE_SIGNING_POLICY.md) and
[docs/PRIVACY.md](docs/PRIVACY.md). The macOS app is signed separately
([docs/MACOS_SIGNING.md](docs/MACOS_SIGNING.md)); until a Developer ID certificate is set up it is
signed ad hoc only.

---

<p align="center"><a href="https://www.fxtdstudios.com">www.fxtdstudios.com</a> · FXTD Studios</p>
