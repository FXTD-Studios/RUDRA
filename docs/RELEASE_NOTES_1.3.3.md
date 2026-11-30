# RUDRA 1.3.3

RUDRA 1.3.3 fixes what users ran into with 1.3.2. AI fill's setup downloads its model again on Windows and macOS.
The OFX plug-in loads in Nuke 13 and in Intel Nuke and Resolve on the Mac. Image sequences open the way they do in
Nuke, from any one frame, with EXR colourspaces, DPX frames and EXR bounding boxes. Check compression now measures
every clip instead of trusting its codec.

## Opening it the first time

- **Windows**: if Windows asks, choose **More info** › **Run anyway**. Signing through SignPath
  Foundation follows once SignPath has approved RUDRA ([code signing policy](CODE_SIGNING_POLICY.md)).
- **macOS**: right-click RUDRA.app › **Open** › **Open** (or System Settings › Privacy & Security ›
  **Open Anyway**).
- **Linux**: unpack `RUDRA-1.3.3-linux-x86_64.tar.gz` and run `RUDRA` inside it.

Download it only from this GitHub page; the checksums are listed with each release.

## Fixed

- **AI fill setup stopped before downloading its model** (Windows and macOS). It said `model_manifest.json does
  not pin Wan-AI/Wan2.1-VACE-1.3B-diffusers`. The installers left out the file that pins the AI fill models
  (Wan2.1-VACE-1.3B and Florence-2) to a known revision and SHA-256, so setup refused to download them unchecked.
  The file ships again, and a build without it now fails, so this can't happen again unnoticed. If the file is ever
  missing, setup says the install is incomplete instead of the old message.
  *On 1.3.2:* copy `rudra/genfill/model_manifest.json` from the repository into
  `<install folder>\python\rudra\genfill\` and run AI fill setup again.
- **Nuke 13 crashed with the OFX plug-in installed** (Windows). RUDRA is built with a newer Visual C++ than the
  runtime Nuke 13 ships. The plug-in, which runs inside Nuke, now builds the way Microsoft documents for older
  runtimes.
- **The OFX plug-in did not load in Nuke 13 and 14 on the Mac, or in Resolve on an Intel Mac.** It was built for
  Apple silicon only, and those Nuke versions are Intel-only (they run through Rosetta). The plug-in is now
  universal (Apple silicon and Intel), for macOS 13.3 and later.
- **Check compression said "OK" on clips with visible blocking.** It went by the clip's codec, so a ProRes, DNx or
  PNG made from H.264 or JPEG was never measured. It now measures every movie and PNG, TIFF, BMP and DPX stills, and
  cleans what it finds. A 16-bit still's cleaned copy stays 16-bit. EXR is not cleaned (it is float).
- **The OFX plug-in with a non-Latin Windows user name or folder** (Arabic, for example). The plug-in runs inside
  Nuke or Resolve, in their code page rather than RUDRA's UTF-8, so it could not find RUDRA's settings (no learned
  route or AI fill) and could fail on such paths. It now reads names as Unicode.
- **A movie that could not be opened did nothing.** The reason was only in the Log panel. RUDRA now says it in a
  message and in the status bar.

## New default Source curve: BT.1886 shoulder

- **A new session starts on BT.1886 shoulder** (Reconstruct › Source), not plain BT.1886. On FXTD's camera footage
  in five everyday looks it missed the true HDR by 0.331 stop on average against plain BT.1886's 0.371, and by
  0.144 against 0.166 on ACES 2.1 renders. Plain BT.1886 is still a click away, and still the better choice for
  hard-clipped video (phone and broadcast clips with a flat top).
- **Saved projects keep their curve.** Only new sessions change; the learned ACES 2.0 route does not use the Source
  curve. The OFX plug-in keeps BT.1886 as its default, so Nuke scripts and Resolve projects that use the default
  look the same as before.
- **Suggested Source.** The Source panel suggests a curve from the file's tags and says why: BT.1886 shoulder for
  video, sRGB for stills tagged sRGB, and nothing for a source that says it is already HDR (PQ or HLG).
- **Keep super-whites** (experimental) works with plain BT.1886 only, as before: the app says so and asks you to
  choose it first.

## Image sequences, the way Nuke opens them

- **One frame opens the sequence.** Drop or open any frame, for example `SH010.1001.exr`, and the whole numbered
  sequence opens as one shot with its frame range. Several frames of the same sequence do the same. Hold **Alt**
  while dropping to add only the files you dropped. **File › Import image sequence** works the same way.
- **A folder with several sequences** asks which one to open. A folder with one complete sequence opens as before.
- **Missing frames** hold the nearest frame, like Nuke's "nearest frame". The status bar and the log list which ones
  are missing, for example `1003-1004, 1007`.
- **EXR colourspace** in the Source panel, like a Read node's colorspace: Linear Rec.709 (the default and the 1.3.2
  behaviour), ACEScg, ACES2065-1 or sRGB (display-encoded). ACES files are converted to Rec.709, not read as if they
  were Rec.709. When an EXR records its primaries, RUDRA picks the matching setting. The choice is saved with the
  project and used by the viewer and every render from the app.
- **DPX** (8, 10, 12 and 16-bit) opens like TIFF, as display values, read through RUDRA's own ffmpeg.
- **EXR bounding boxes and overscan.** RUDRA reads an EXR's full frame (its display window, Nuke's format). A render
  with a bounding box is placed where it belongs, with black around it, and overscan is cropped. Every frame of a
  bounding-box sequence comes out the same size.

## OFX plug-in: supported hosts

| Host | Windows | macOS | Linux |
|---|---|---|---|
| Nuke 13 and later | yes | yes (13.3+, Intel and Apple silicon) | Rocky/Alma 8 and later |
| DaVinci Resolve 20 and later | yes | yes (13.3+, Intel and Apple silicon) | Rocky/Alma 8 and later |

- **Colour-managed projects:** when Resolve or Nuke hands the plug-in sRGB display values (`srgb_display`, now its
  second choice after Rec.709 BT.1886), it converts them to BT.1886 codes first, so the same light reaches RUDRA
  and a clipped white stays clipped. Before, such a project got a warning and the wrong curve.

Install or update it from RUDRA's **Help › Install the OFX plug-in for Resolve and Nuke…** with both hosts closed.

## QC report

- **Stripes in the AI fill.** The report measures horizontal stripes inside the fill (worst sampled frame, in stops)
  and asks for a look above 0.03 stop. More fill steps usually remove them.

## Known limits

- The EXR colourspace applies in the app (viewer, Deliver, AI fill). The batch queue and the command line still
  read every EXR as Linear Rec.709.
- An EXR with values above 1.0 is clipped to 1.0 without a warning (RUDRA reads SDR; such a file is already HDR).
  Float TIFF is read as display values: use EXR for linear renders.
- Only an EXR's main RGB(A) layer is read, and only the first part of a multi-part file. Deep EXR is not supported.
  Log DPX (Cineon, LogC) is camera footage and is read as display values.
- The cleaned copy of a 12-bit 4:4:4 movie may be 10-bit.
- The Linux OFX plug-in needs glibc 2.28 (Rocky/Alma 8 and later): it does not load in Nuke 13 on CentOS 7.
- On an SDR monitor the viewer shows the SDR original with its white at 203 nits, about twice its graded 100 nits,
  so RUDRA's HDR can look darker beside it in the mid-tones and shadows. That is the comparison, not the result:
  judge HDR on an HDR display.
- The limits listed for 1.3.2 still apply.
