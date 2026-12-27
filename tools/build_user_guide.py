"""Build the RUDRA user guide (website\\rudra-docs\\index.html) for a release (29 Oct 2026).

    python tools/build_user_guide.py --version 1.0.0-rc.2 --label "1.0.0 RC 2" --out ../website/rudra-docs
    python tools/build_user_guide.py --version 1.0.0 --label 1.0.0 --tag v1.0.0 --release --out ../website/rudra-docs

It keeps the Train page and the Help answers from the page already in --out
(--source to read another) and writes every other page from here. --tag points
the download buttons at that release's installer and ZIP; without it they go
to the releases page. --release drops the release-candidate note.
"""
import argparse
import datetime
import pathlib
import re

_ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
_ap.add_argument("--version", required=True, help="the app's version, as in its file names (1.0.0, 1.0.0-rc.2)")
_ap.add_argument("--label", help="how the guide writes it (default: --version)")
_ap.add_argument("--tag", default="", help="the GitHub release tag the downloads point at (v1.0.0)")
_ap.add_argument("--release", action="store_true", help="a release, not a candidate")
_today = datetime.date.today()
_ap.add_argument("--updated", default=f"{_today.day} {_today:%B %Y}", help="the date the guide says it was updated")
_ap.add_argument("--out", required=True, type=pathlib.Path, help="the rudra-docs folder")
_ap.add_argument("--source", type=pathlib.Path, help="the page to keep Train and Help from (default: <out>/index.html)")
ARGS = _ap.parse_args()
ARGS.label = ARGS.label or ARGS.version
# Since 27 December 2026 the website keeps its own guide: index.html is the short guide and full.html is this one,
# with later corrections. Building here would lose them, so leave that folder alone.
if (ARGS.out / "full.html").exists():
    print(f"The website keeps its own guide now, so {ARGS.out} was not changed.")
    print(f"When {ARGS.version} is public on GitHub, run in the website folder: node scripts/rudra-release.mjs {ARGS.version}")
    raise SystemExit(0)
SRC_TAG = ARGS.tag or 'main'   # the source the training page clones and links to
src = (ARGS.source or ARGS.out / "index.html").read_text(encoding="utf-8")
_t = src.index('<section class="page" id="training"')
training = src[_t:src.index('<section class="page"', _t + 10)]   # up to the next page, whichever it is
# The training page keeps its content; its eyebrow number moves with the new order.
training = training.replace('04 / Optional advanced workflow', '07 / Optional advanced workflow')
training = re.sub(r'git clone --branch v[0-9][^ ]* ', f'git clone --branch {SRC_TAG} ', training)
training = re.sub(r'/blob/v[0-9][^/"]*/', f'/blob/{SRC_TAG}/', training)
training = training.replace('The desktop download already includes a model.', 'The app works without a model, and the learned ACES 2.0 model is a free download inside it.')
training = training.replace('Keep the included model until the candidate proves useful.', 'Keep the learned ACES 2.0 model until the candidate proves useful.')
training = training.replace('Compare against both the analytic baseline and the shipped model.', 'Compare against both the analytic baseline and the learned ACES 2.0 model.')
training = training.replace('Keep the included model available for comparison', 'Keep the learned ACES 2.0 model available for comparison')

VER = ARGS.label
UPDATED = ARGS.updated
REL = (f'https://github.com/FXTD-Studios/RUDRA/releases/tag/{ARGS.tag}' if ARGS.tag
       else 'https://github.com/FXTD-Studios/RUDRA/releases')
SETUP = (f'https://github.com/FXTD-Studios/RUDRA/releases/download/{ARGS.tag}/RUDRA-{ARGS.version}-windows-x64-setup.exe'
         if ARGS.tag else REL)
ZIP = (f'https://github.com/FXTD-Studios/RUDRA/releases/download/{ARGS.tag}/RUDRA-{ARGS.version}-windows-x64.zip'
       if ARGS.tag else REL)
DMG = (f'https://github.com/FXTD-Studios/RUDRA/releases/download/{ARGS.tag}/RUDRA-{ARGS.version}-macos-arm64.dmg'
       if ARGS.tag else REL)
# 1.5: the Linux package (scripts/package_linux.sh), released from 1.5
TGZ = (f'https://github.com/FXTD-Studios/RUDRA/releases/download/{ARGS.tag}/RUDRA-{ARGS.version}-linux-x86_64.tar.gz'
       if ARGS.tag else REL)

head = f'''<!doctype html><html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1"><meta name="description" content="Learn to install RUDRA {VER}, turn SDR shots into HDR with the Look, Check, Deliver workflow, download models, and deliver ACES masters, HDR10 and HLG."><link rel="canonical" href="https://www.fxtdstudios.com/rudra-docs/"><title>RUDRA | User guide | FXTD Studios</title><link rel="stylesheet" href="style.css"><script src="guide.js" defer></script></head><body>
<header><a class="logo" href="https://www.fxtdstudios.com" aria-label="FXTD Studios">FXTD<sup>®</sup></a><div class="headlinks"><a href="https://www.fxtdstudios.com">FXTDSTUDIOS.COM</a><a href="https://www.fxtdstudios.com/research-lab">TOOLS</a><a href="https://www.fxtdstudios.com/rudra">RUDRA</a><a class="button" href="{REL}">Download {VER} ↗</a></div></header>
<div class="layout"><aside><div class="eyebrow">Artist documentation</div><div class="sidebar-title">RUDRA / GUIDE</div><input id="search" type="search" aria-label="Find a topic" placeholder="Find a topic…">
<nav aria-label="Documentation">
<div class="navgroup">GET STARTED</div>
<a href="#introduction" data-keywords="about hdr sdr overview what's new"><span>01</span>Introduction</a>
<a href="#installation" data-keywords="windows mac linux download setup install"><span>02</span>Installation</a>
<a href="#models" data-keywords="model download package hugging face learned aces"><span>03</span>Models</a>
<a href="#workspace" data-keywords="simple full tips look check deliver view menu b key"><span>04</span>The workspace</a>
<a href="#first-render" data-keywords="open image look trims strength peak exposure contrast"><span>05</span>Your first HDR</a>
<a href="#export" data-keywords="deliver render aces exr hdr10 hlg prores batch queue file path"><span>06</span>Deliver &amp; colour</a>
<div class="navgroup">GO FURTHER</div>
<a href="#training" data-keywords="train dataset model gpu resume checkpoint"><span>07</span>Train your model</a>
<a href="#whats-new" data-keywords="changes release notes version"><span>08</span>What’s new</a>
<a href="#help" data-keywords="faq troubleshooting licence license support about"><span>09</span>Help &amp; answers</a>
<a href="#privacy" data-keywords="privacy telemetry network update check code signing certificate signpath smartscreen security"><span>10</span>Privacy &amp; signing</a>
</nav><p id="empty" hidden>No matching topic.</p>
<div class="sidebar-foot"><span class="dot"></span>Desktop {VER}<br>Windows x64 · macOS · Linux<br><br>GNU AGPL-3.0 licence<br>Updated {UPDATED}<br><br><a class="textlink" href="https://www.fxtdstudios.com">www.fxtdstudios.com</a></div></aside>
<main><div class="breadcrumb">FXTD TOOLS &nbsp;/&nbsp; RUDRA &nbsp;/&nbsp; <b id="crumb">INTRODUCTION</b></div>
'''

RC_NOTE = ('' if ARGS.release else f'<div class="callout"><strong>About this release</strong>{VER} is a release candidate. Check the release notes and your organisation’s security policy.</div>')
intro = f'''<section class="page active" id="introduction" data-title="Introduction">
<div class="hero"><div class="eyebrow">A practical guide for artists</div><h1>SDR in.<br>HDR out.</h1>
<p class="lede">RUDRA turns SDR images and footage into HDR in three steps: <strong>Look</strong>, <strong>Check</strong>, <strong>Deliver</strong>. It works out of the box with its analytic reconstruction; the optional learned ACES 2.0 model rebuilds more of the light the SDR clipped. Every master says exactly what is in it.</p>
<div class="actions"><a href="#installation" class="button">Install RUDRA <span>↗</span></a><a href="#first-render" class="button outline">Make your first HDR →</a></div>
<div class="meta"><span>DESKTOP {VER.upper()}</span><span>NO MODEL NEEDED TO START</span><span>ACES EXR · HDR10 · HLG</span></div></div>
<h2>What is RUDRA?</h2>
<p>SDR stores a limited brightness range: bright skies, lamps and reflections clip to white. RUDRA reads the SDR through the curve it was made with and inverts it, filling the clipped highlights; the learned ACES 2.0 model, a free download, rebuilds what the inverse alone cannot. Everything the SDR already holds is kept.</p>
<div class="flow" aria-label="Workflow: Look, Check, Deliver"><div class="flow-box"><b>1 / Look</b><small>Open a shot, shape its HDR</small></div><div class="flow-arrow">→</div><div class="flow-box"><b>2 / Check</b><small>Read it on the scopes</small></div><div class="flow-arrow">→</div><div class="flow-box"><b>3 / Deliver</b><small>ACES master, HDR10 or HLG</small></div></div>
<div class="callout"><strong>Estimation, not a perfect restoration.</strong>Once detail is clipped away there is no unique original to recover. RUDRA marks the pixels it invented, so you can see where it estimated and where it kept your source. Always compare.</div>
<h2>Choose where to start.</h2>
<div class="grid">
<a class="card" href="#first-render"><span class="number">FOR ARTISTS <span class="arrow">↗</span></span><h3>Open a shot</h3><p>Install, download the model, and follow the four first-run tips. No training needed.</p></a>
<a class="card" href="#export"><span class="number">FOR DELIVERY <span class="arrow">↗</span></span><h3>Deliver a master</h3><p>A grading master for your colourist, an HDR10 movie, or broadcast HLG — one click each.</p></a>
<a class="card" href="#training"><span class="number">FOR CUSTOM WORK <span class="arrow">↗</span></span><h3>Train on your footage</h3><p>Prepare HDR reference data, train a candidate, and measure whether it improves your shots.</p></a>
</div>
<p class="small">This guide covers the native desktop app, {VER}. See <a class="textlink" href="#whats-new">What’s new</a> for the changes since Beta 2.</p>
</section>
'''

install = f'''<section class="page" id="installation" data-title="Installation">
<div class="eyebrow">02 / Set up your workspace</div><h1>Install. Open.<br>Start creating.</h1>
<p class="lede">Install the app, then download a model from inside it if you want one. Still images need nothing else; movies need FFmpeg, which the Windows and macOS packages include (on Linux, install it and put it on the PATH).</p>
<div class="actions"><a class="button" href="{SETUP}">Windows installer ↓</a><a class="button outline" href="{DMG}">macOS (Apple silicon) ↓</a><a class="button outline" href="{TGZ}">Linux (x86-64) ↓</a></div>
<p class="section-label">Windows 10 / 11 · x64</p>
<div class="steps">
<div class="step"><div><h3>Download the installer</h3><p>Get the {VER} setup file from the official release. A SHA-256 file sits beside each download.</p><a class="button" href="{SETUP}">Windows installer ↓</a></div></div>
<div class="step"><div><h3>Install, then open RUDRA</h3><p>Follow the installer and launch RUDRA from the Start menu. RUDRA {VER} is not code-signed, so SmartScreen may appear once: choose <strong>More info → Run anyway</strong>. RUDRA has applied for SignPath Foundation’s free code signing (see <a class="textlink" href="#privacy">Privacy &amp; signing</a>); {VER} is released unsigned while the approval is awaited. The installer shows what RUDRA sends over the network and asks whether to check for updates automatically. The welcome looks at your display and GPU, then <strong>Check this computer</strong> says whether RUDRA runs here and installs the learned model in one click.</p></div></div>
<div class="step"><div><h3>Add the learned model (optional)</h3><p>RUDRA works without it. For more of the clipped highlights, choose <strong>Download the model…</strong> on the Look tab, or <strong>File → Model packages… → Download</strong>. See <a class="textlink" href="#models">Models</a>.</p></div></div>
<div class="step"><div><h3>Follow the tips</h3><p>A welcome card explains the three steps; the first time you open a shot, four short tips point at each part. <strong>Help → Show tips</strong> brings them back.</p></div></div>
</div>
<h2>What your computer needs</h2>
<table><thead><tr><th>Part</th><th>For</th><th>Notes</th></tr></thead><tbody>
<tr><td>Any DirectX 12 GPU (DirectML) on Windows; Apple silicon on a Mac</td><td>The learned ACES 2.0 model</td><td>On Windows it runs on the GPU, else the CPU. On a Mac it runs on the CPU, or on the GPU / Neural Engine through Core ML. The GPU also draws the HDR viewer.</td></tr>
<tr><td>16 GB NVIDIA GPU (Windows, Linux), or a Mac with 16 GB of memory or more</td><td>AI fill (experimental)</td><td>Only for the optional generative pass; everything else runs without it. On a Mac it runs on the GPU through Metal.</td></tr>
<tr><td>HDR display (optional)</td><td>Seeing HDR 1000 as it is</td><td>On an SDR screen, choose the <strong>SDR 100</strong> monitor; the master is unchanged.</td></tr>
<tr><td>FFmpeg / FFprobe</td><td>Movies in and out</td><td>Included in the Windows and macOS packages. On Linux, install one with libx265, prores_ks and zscale and put it on the PATH.</td></tr>
</tbody></table>
{RC_NOTE}
<p class="section-label">macOS · Apple silicon</p>
<div class="steps">
<div class="step"><div><h3>Download the DMG</h3><p>Get the {VER} DMG from the release, open it and drag <strong>RUDRA</strong> to Applications.</p><a class="button" href="{DMG}">macOS DMG ↓</a></div></div>
<div class="step"><div><h3>Open it the first time</h3><p>The build is not notarised yet. If macOS blocks it, open <strong>System Settings → Privacy &amp; Security</strong> and click <strong>Open Anyway</strong>.</p></div></div>
</div>
<p class="small">On a Mac the learned ACES 2.0 model runs as on Windows: download it in the app. For AI fill, tick it in <strong>Check this computer</strong>: RUDRA sets up its own Python and the Wan2.1 base model.</p>
<p class="section-label">Linux · x86-64</p>
<div class="steps">
<div class="step"><div><h3>Download the archive</h3><p>Get the {VER} <strong>.tar.gz</strong> from the release. It runs on glibc 2.28 and later: Rocky, Alma or RHEL 8 and newer.</p><a class="button" href="{TGZ}">Linux archive ↓</a></div></div>
<div class="step"><div><h3>Unpack and run</h3><p>Unpack it anywhere and run <strong>RUDRA</strong> inside the folder. <strong>install-desktop-entry.sh</strong> beside it adds RUDRA to your desktop’s menu. The learned model runs on the CPU; AI fill needs a 16 GB NVIDIA GPU.</p></div></div>
</div>
<p>Prefer a portable app? Download the <a class="textlink" href="{ZIP}">Windows ZIP</a>, extract the whole folder, and open <strong>RUDRA.exe</strong>.</p>
<a class="button" href="#models">Next: models →</a>
</section>
'''

models = '''<section class="page" id="models" data-title="Models">
<div class="eyebrow">03 / Optional</div><h1>Add<br>a model.</h1>
<p class="lede">RUDRA starts on its analytic reconstruction, which needs no model. The learned models download separately, so a new model never needs a new install: RUDRA lists them, downloads one, checks it, and keeps it ready.</p>
<div class="steps">
<div class="step"><div><h3>Open Model packages</h3><p>Choose <strong>File → Model packages…</strong>. The <strong>Installed</strong> list shows the models on this computer; <strong>Available</strong> lists the ones you can download, with their size and what they are for.</p></div></div>
<div class="step"><div><h3>Download</h3><p>Click <strong>Download</strong> beside a model. RUDRA shows the progress, checks every file against its SHA-256, and only then adds it. A failed or cancelled download leaves nothing half-installed; you can resume it.</p></div></div>
<div class="step"><div><h3>Use it</h3><p>Click <strong>Use</strong>. The model loads once and stays loaded; the status bar says when it is ready and on which device (for example “learned ACES 2.0 (cuda)”).</p></div></div>
</div>
<table><thead><tr><th>Model</th><th>What it does</th><th>Use it for</th></tr></thead><tbody>
<tr><td>Learned ACES 2.0</td><td>Inverts the ACES 2.0 SDR view exactly and rebuilds clipped highlights; the master renders back to your SDR to the code</td><td>SDR that was made through ACES 2.0 (set the Source curve to ACES). On a grade made another way, bright areas parked just under white (an open door, a window, a sky) come back far brighter and more saturated than they were; the app says so and points at Analytic. About 2 MB, Apache 2.0.</td></tr>
<tr><td>Analytic (built in)</td><td>The inverse of the curve that made the SDR, with the clipped highlights filled</td><td>Every shot, out of the box, and the route for grades not made through ACES 2.0. The default until a learned model is installed.</td></tr>
<tr><td>AI fill v5, the region fill (experimental)</td><td>The one AI fill from 1.5: the RUDRA LoRA on Wan2.1-VACE-1.3B draws a whole bright region again (a window, an open door, a lamp, a sky parked just under white), its colour and level led by the source; outside the region every pixel is the master’s. Highlights only</td><td>Hero shots on the analytic route, reviewed frame by frame. Needs the Wan2.1-VACE-1.3B base (from Wan-AI, Apache 2.0, downloaded by the setup) and a 16 GB GPU. 20 steps by default. On fast-moving water it can flicker slightly; in a smooth glare it sets the brightness and draws no texture. Apache 2.0. AI fill v3 and v4 are retired: RUDRA 1.5 no longer offers them.</td></tr>
</tbody></table>
<details><summary>Where are the models kept?</summary><p>In your user folder (on Windows, <strong>%LOCALAPPDATA%\\FXTD Studios\\RUDRA\\models</strong>). <strong>Show in folder</strong> opens it. To move them, choose another folder in Model packages; RUDRA searches every folder listed there.</p></details>
<details><summary>Can I use a model I trained?</summary><p>Yes. Export it as a package (a folder with <strong>manifest.json</strong>) and choose <strong>Add folder…</strong> in Model packages. See <a class="textlink" href="#training">Train your model</a>.</p></details>
<details><summary>No internet on this computer?</summary><p>Download the package on another computer from the model page, copy the folder across, and use <strong>Add folder…</strong>.</p></details>
<div class="callout"><strong>Model terms.</strong>The app is AGPL-3.0 and the 1.0 models are Apache 2.0 (<a class="textlink" href="https://huggingface.co/fxtdstudios/rudra-models">fxtdstudios/rudra-models</a>); each model shows its licence before you download it. Each one shows its licence in Model packages before you download it.</div>
</section>
'''

workspace = '''<section class="page" id="workspace" data-title="The workspace">
<div class="eyebrow">04 / Find your way</div><h1>Three steps.<br>Nothing else.</h1>
<p class="lede">RUDRA opens in <strong>Simple</strong>: the three steps and the controls most shots need. <strong>Full</strong> shows every control. Switch with the Simple / Full buttons in the toolbar, or <strong>Advanced →</strong> on the Look tab.</p>
<table><thead><tr><th>Tab</th><th>What is on it</th></tr></thead><tbody>
<tr><td>1 Look</td><td>The monitor (SDR 100 or HDR 1000) and four trims: Strength, Peak, Exposure, Contrast. Copy look, Paste, Reset.</td></tr>
<tr><td>2 Check</td><td>The frame in four numbers — Peak, Average, Brighter than SDR white, Outside P3-D65 — and the scopes beside the picture. Grab a still to compare.</td></tr>
<tr><td>3 Deliver</td><td>Grading master, HDR10 movie, Broadcast HDR or Custom…, the file, and Render.</td></tr>
</tbody></table>
<h2>The viewer bar</h2>
<table><thead><tr><th>Control</th><th>What it does</th></tr></thead><tbody>
<tr><td>Hold <strong>B</strong></td><td>Shows the original SDR while you hold the key; let go for the HDR.</td></tr>
<tr><td>View ▾</td><td>HDR, Original SDR, Wipe, What changed, Invented pixels, False colour.</td></tr>
<tr><td>Wipe (<strong>W</strong>)</td><td>The original SDR on the left, RUDRA on the right; the bar says which side is which. Drag the seam, or move it with ← → (Shift for fine steps). It stays where you leave it while you change the peak or the exposure. <strong>W</strong> or <strong>Esc</strong> closes it.</td></tr>
<tr><td>Fit / 100%</td><td>Fit the frame to the window, or see every pixel. Scroll to zoom, middle-drag to pan.</td></tr>
<tr><td>Scopes</td><td>Show or hide the waveform, histogram, vectorscope and RGB parade beside the picture.</td></tr>
</tbody></table>
<h2>What Full adds</h2>
<p>The analytic route and its Source curves and calibration, region exposure (the Grade tab), the probe, collections, the colour pipeline strip, and every delivery option: format, colour, bit depth, codec, start frame, timecode and reel.</p>
<h2>Useful keys</h2>
<table><thead><tr><th>Key</th><th>Does</th></tr></thead><tbody>
<tr><td>Space</td><td>Play / pause</td></tr><tr><td>, &nbsp; .</td><td>Previous / next frame</td></tr>
<tr><td>B (hold)</td><td>Original SDR</td></tr><tr><td>W</td><td>Wipe</td></tr><tr><td>F</td><td>Fit</td></tr>
<tr><td>Ctrl+B</td><td>Add the shot to the Queue</td></tr><tr><td>Tab</td><td>Picture only</td></tr><tr><td>?</td><td>Every shortcut</td></tr>
</tbody></table>
</section>
'''

first = '''<section class="page" id="first-render" data-title="Your first HDR">
<div class="eyebrow">05 / Learn by doing</div><h1>Your first<br>HDR shot.</h1>
<p class="lede">Start with one still or a short clip. Look, check, deliver — then do the rest of the sequence.</p>
<div class="steps">
<div class="step"><div><h3>Open a shot</h3><p>Drop a frame, a folder of frames or a movie on the window, or click <strong>Choose…</strong>. Stills: PNG, JPEG, TIFF, WebP, BMP. Movies: anything FFmpeg reads. Start from the original file; messaging apps recompress.</p></div></div>
<div class="step"><div><h3>Pick the monitor</h3><p>On <strong>1 Look</strong>, choose <strong>HDR 1000</strong> on an HDR display, or <strong>SDR 100</strong> to judge the shot on an ordinary screen. The monitor changes what you see, never the master.</p></div></div>
<div class="step"><div><h3>Compare with the SDR</h3><p>Hold <strong>B</strong> to see the original SDR; let go for the HDR. <strong>W</strong> (or <strong>View ▾ → Wipe</strong>) puts them side by side, SDR left and RUDRA right, with a seam you can drag; and <strong>Invented pixels</strong> shows where RUDRA estimated what the SDR had lost.</p></div></div>
<div class="step"><div><h3>Trim only what the shot needs</h3><p><strong>Strength</strong> — how far from the plain inverse (0 %) to the model (100 %). <strong>Peak</strong> — a soft limit on the rebuilt highlights. <strong>Exposure</strong> and <strong>Contrast</strong> — the whole master. The trims are remembered per shot; <strong>Copy look</strong> and <strong>Paste</strong> carry them to the next one.</p></div></div>
<div class="step"><div><h3>Check it</h3><p>On <strong>2 Check</strong>, read the four numbers and the scopes. A peak far above your target, or a large share outside P3-D65, deserves a closer look. <strong>Grab still</strong> keeps a reference to compare shots.</p></div></div>
<div class="step"><div><h3>Deliver</h3><p>On <strong>3 Deliver</strong>, pick what you need and click <strong>Render</strong>. <a class="textlink" href="#export">Choose the right delivery →</a></p></div></div>
</div>
<h2>Read the Check tab in plain language.</h2>
<table><thead><tr><th>Reading</th><th>What it tells you</th></tr></thead><tbody>
<tr><td>Peak</td><td>The brightest pixel, in nits. An HDR10 1000-nit master should not need much more.</td></tr>
<tr><td>Average</td><td>The frame’s average light (what MaxFALL counts). A big jump between shots is visible to viewers.</td></tr>
<tr><td>Brighter than SDR white</td><td>The share of the frame above diffuse white (203 nits) — the light the SDR could not hold.</td></tr>
<tr><td>Outside P3-D65</td><td>Colours beyond the gamut HDR10 and Dolby Vision masters are graded in.</td></tr>
<tr><td>Waveform · Histogram · Vectorscope · RGB parade</td><td>Where the light sits across the frame, how much of it sits at each level, colour direction and saturation, and each channel on the PQ scale.</td></tr>
</tbody></table>
<div class="callout"><strong>Your screen and your file are different things.</strong>An SDR monitor cannot show HDR brightness, and a screenshot is not proof the master is right. Review the file in a colour-managed HDR workflow.</div>
</section>
'''

export = '''<section class="page" id="export" data-title="Deliver & colour">
<div class="eyebrow">06 / Deliver your work</div><h1>A master.<br>In your folder.</h1>
<p class="lede">On <strong>3 Deliver</strong>, pick one of four choices, check the file path, and Render. Nothing is ever overwritten.</p>
<table><thead><tr><th>Choose</th><th>You get</th><th>For</th></tr></thead><tbody>
<tr><td>Grading master</td><td>ACES 2065-1 EXR (ST 2065-4: AP0, half float), one per frame</td><td>Your colourist, compositing, an ACES pipeline</td></tr>
<tr><td>HDR10 movie</td><td>HEVC 10-bit MP4, PQ 1000 nits P3-D65, with MaxCLL / MaxFALL and mastering-display metadata (with the learned model; without it, Custom… has the analytic PQ movie)</td><td>Streaming, review on HDR TVs</td></tr>
<tr><td>Broadcast HDR</td><td>HLG ProRes 422 HQ</td><td>Broadcast and live-to-air</td></tr>
<tr><td>Custom…</td><td>Every option: EXR 16/32-bit, ACEScg, DPX 10-bit, PQ 2000/4000, ARRI LogC4, ACEScct, ProRes 4444 / 4444 XQ, SDR 709, Dolby Vision XML</td><td>Anything else</td></tr>
</tbody></table>
<div class="steps">
<div class="step"><div><h3>Name the file</h3><p>One path, as Nuke’s Write takes it: folder, name, <strong>####</strong> for the frame number, extension — for example <strong>D:\\Renders\\SH010\\SH010_hdr.####.exr</strong>. <strong>Browse…</strong> picks it; <strong>Create directories</strong> makes a missing folder.</p></div></div>
<div class="step"><div><h3>Render, or queue</h3><p><strong>Render</strong> writes this shot now. <strong>Add to Queue</strong> (Ctrl+B) keeps the shot with its look and settings, to render many shots in one go from the <strong>Queue</strong> tab (<strong>Deliver → Queue…</strong>).</p></div></div>
<div class="step"><div><h3>Open it where it goes next</h3><p>Every render writes its provenance beside it: the model, the trims, the source, the timecode. Read the EXR as ACES 2065-1 in the receiving app.</p></div></div>
</div>
<details><summary>Start frame, timecode and reel</summary><p>In Full, the Render card sets the first frame number, the start timecode and the reel name. A movie keeps its own timecode and reel unless you type others. They are written into the EXR header, the DPX header and the MOV.</p></details>
<details><summary>AI fill (optional)</summary><p>In Custom…, an EXR still or sequence can get a second, generative pass for large blown regions. It writes a copy beside the master and a review folder; <strong>Review fill…</strong> pages through master, fill and mask, and flags frames that flicker. Review every frame before it reaches a client.</p></details>
<details><summary>Conforming from an EDL</summary><p><strong>Import EDL…</strong> in the Queue (<strong>Deliver → Queue…</strong>) takes the edit’s ranges and record timecode into the Queue, with handles. Retimes (M2) are honoured; short handles are warned about.</p></details>
<div class="callout"><strong>For moving shots</strong>Play the whole result, not a few frames. Watch for flicker, unstable grain and changes around bright edges.</div>
</section>
'''

news = f'''<section class="page" id="whats-new" data-title="What’s new">
<div class="eyebrow">08 / Release notes</div><h1>What’s new<br>in {VER}.</h1>
<h2>In 1.5</h2>
<p>RUDRA 1.5 is the final free release.</p>
<ul>
<li><strong>Auto</strong> (Deliver): the source curve, the route, AI fill and an ACES master for the shot in one click, with the reason in one line.</li>
<li><strong>Queue</strong> (the Batch tab, renamed): seven presets and your own, a check of time and disk before it starts, and the GPU shared politely with other programs.</li>
<li><strong>Deliver › For</strong>: one choice for an HDR TV (HDR10), a phone or YouTube (HLG), or a colourist (ACES 2065-1 EXR). The viewer can show the SDR <strong>as graded at 100 nits</strong> beside the HDR.</li>
<li><strong>The window</strong>: a Log panel, a Media panel with a column table, hover scrubbing and relinking, a timeline with in and out points, markers and J K L, a playback cache on disk, and <strong>Picture only</strong> (Tab) with floating widgets.</li>
<li><strong>Source</strong>: a Source card with the suggested curve, <strong>Curve details</strong> and <strong>File report</strong>; <strong>ACES 2 (SDR 100 nits, Experimental)</strong> and <strong>Reinhard</strong> in the menu; bright colours keep their hue on the default BT.1886 shoulder.</li>
<li><strong>Video restoration</strong>: Clean skies takes bands out of 8-bit skies, Clean compression cleans in time and in the shadows with a pixel check to see what it finds, and Dead pixels finds hot, stuck and dead pixels across the shot.</li>
<li><strong>AI fill v5</strong> is the one AI fill: v3 is retired. 20 steps by default, steadier on slow pumping highlights, and a stripe check in the QC report.</li>
<li><strong>Keep super-whites</strong> is no longer experimental and reads 4:2:0 and 4:2:2 movies.</li>
<li><strong>Reflection</strong> (Experimental): dims a reflection on glass inside a window you draw, or inside the plug-in’s Mask.</li>
<li><strong>Resolve</strong>: a second effect, <strong>RUDRA SDR to HDR (Mask)</strong>, takes its mask from a second input.</li>
<li><strong>Linux</strong>: a released package for x86-64 (glibc 2.28 and later).</li>
</ul>
<p>1.2.6 to 1.3.3: see their notes on the <a class="textlink" href="{REL}">release page</a>.</p>
<h2>In 1.2.5</h2>
<ul>
<li><strong>Check this computer</strong>: after the welcome, after each update, and from the shield button in the toolbar. It says whether this computer can run RUDRA, and installs what is missing in one place: the learned ACES 2.0 model is ticked, and AI fill is offered where the GPU can run it (16 GB).</li>
<li><strong>No more old Beta 2 model by surprise</strong>: one left by RUDRA 1.0.0 to 1.0.2 is never opened again, and can be moved aside.</li>
<li><strong>Window buttons</strong>: the menu, minimise, maximise and close buttons are drawn, so they no longer come up blank on some Windows machines.</li>
<li><strong>Shots open again after an update</strong>: if an older version had <strong>Reconstruct › Use the model</strong> on, 1.2.4 refused every shot. RUDRA now turns that setting off when no reconstruction model is installed, says so, and opens the shot.</li>
<li><strong>Drag and drop says what it cannot open</strong>: a file that is not a still or a movie is named in the status bar, and a drop of a folder, a movie or a project says what else it left out. A dropped RUDRA ACES 2 folder is used as the learned model.</li>
<li><strong>File › Model packages</strong> says the list at the top is optional, and <strong>Use</strong> on RUDRA ACES 2 shows the model’s real state.</li>
<li><strong>A colour-managed viewer, as in Nuke</strong>: the viewer toolbar shows the picture through an OpenColorIO display and view (SDR sRGB, Rec.709, HDR Rec.2100 PQ 1000, P3-D65, Raw; the built-in ACES 2.0 config, <code>$OCIO</code> or your own), in ACEScg or ACES2065-1, with the original beside RUDRA’s result through an input transform, and checks for out-of-gamut and invalid values and what the view clips. <strong>RUDRA view</strong> stays the default.</li>
<li><strong>Code signing on the way</strong>: RUDRA has applied for SignPath Foundation's free certificate for open source. 1.2.5 is not signed yet; the first release after the approval will be.</li>
<li><strong>Privacy</strong>: no telemetry. The one automatic connection, the daily update check, is now chosen in the installer and in <strong>Help › Check for updates automatically</strong>. See <a class="textlink" href="#privacy">Privacy &amp; signing</a>.</li>
</ul>
<h2>In 1.2.4</h2>
<ul>
<li><strong>AI fill v4: region re-render</strong> (experimental, off by default). It draws a whole bright region again, not only the fully clipped pixels. Turn it on in <strong>Deliver › AI fill › Region re-render (v4)</strong>, download its model in <strong>File › Model packages</strong>, and type what is in the bright area in <strong>Prompt</strong>. <strong>Preview AI fill</strong> fills 17 frames round the playhead. What it draws is a plausible guess: check every frame.</li>
<li><strong>One dark title bar on Windows</strong>: the toolbar is the top of the window, the menus are behind the button at its left. Set <code>RUDRA_NATIVE_TITLE_BAR=1</code> to get the system’s title bar back.</li>
<li><strong>A calmer screen</strong>: a shorter Delivery column (presets in one button, tuning behind <strong>Advanced</strong>), and the technical readouts only with <strong>Help › Technical details</strong>.</li>
<li><strong>If RUDRA ACES 2 says “its files do not check”</strong>: open <strong>File › Model packages</strong> and press <strong>Resume</strong>. A file now counts as installed only when its checksum matches.</li>
<li><strong>Security</strong>: a crafted EXR can no longer write outside RUDRA’s memory; AI fill’s setup installs fixed, checked versions; RUDRA downloads only the models it knows; OpenCV 4.14.0, ffmpeg 8.1.2 and ONNX Runtime 1.24.4.</li>
<li><strong>Fixed</strong>: clicking another movie in the Shots list opens it.</li>
</ul>
<h2>In 1.2.1 to 1.2.3</h2>
<ul>
<li><strong>The viewer opens as a comparison</strong>: SDR original on the left, RUDRA on the right, at a 1,000-nit peak; the learned ACES 2.0 route opens on the HDR 1000 monitor.</li>
<li><strong>The Welcome</strong> names your GPU straight away, recognises an installed RUDRA ACES 2, and says “Installed and checked” only after checking its files.</li>
<li>The learned ACES 2.0 route points you to <strong>Analytic</strong> when the source’s curve is not ACES.</li>
</ul>
<h2>In 1.2.0</h2>
<ul>
<li><strong>RUDRA ACES 2 (2.0)</strong>: a new learned ACES 2.0 model with the lock, which ties every frame back to the SDR codes you delivered. A download in <strong>File › Model packages</strong>.</li>
<li><strong>Real-time playback</strong> on the learned route.</li>
<li><strong>AI fill preview</strong> on the frame at the playhead before filling the shot, with a box per clipped area.</li>
<li><strong>macOS</strong>: the learned model through Core ML and AI fill on Apple silicon.</li>
</ul>
<h2>In 1.1.0</h2>
<ul>
<li><strong>The viewer bar</strong>: f/stop, γ, an SDR | RUDRA wipe, clamp and clip zebras and the <strong>Range</strong> layer (below), and <strong>AI fill</strong>: every frame that has a fill shown filled, stepping and playing; with <strong>Changes</strong> on, what it invented.</li>
<li><strong>Clean shadows</strong> (Deliver › Learned ACES 2.0, off by default): an edge-preserving denoise of the deep shadows, so a push of a few stops is not all grain; the SDR still shows the original within one code.</li>
<li><strong>AI fill fixes the master in place</strong>: when a fill finishes, the originals move to <code>&lt;master&gt;_before_aifill</code>. Setup… checks the LoRA is the published AI fill v3.</li>
<li><strong>An ACES Metadata File</strong> beside every EXR master, and <strong>alpha</strong> passed through (EXR, 16-bit TIFF, ProRes 4444).</li>
<li><strong>Playback</strong> is prepared in the background ("Preparing playback: N of M"), then Play is real time.</li>
<li><strong>The master stays at the source's native resolution.</strong> To deliver UHD from HD, resize once at the end in your finishing tool (Resolve's Deliver page, Nuke's Reformat) and label it up-converted.</li>
</ul>
<h2>In 1.0.3</h2>
<ul>
<li><strong>No model inside the package</strong>: every model is a download in <strong>File › Model packages</strong> that shows its licence first. Packages up to 1.0.1 carried the Beta 2 model <strong>sdr2hdr_image_v8</strong>, which is non-commercial; if you installed one of them, update or delete <strong>models/sdr2hdr_image_v8</strong> from the install before commercial work.</li>
<li><strong>The learned ACES 2.0 model is a preview</strong>: in the last published test it graded better at −3 and +3 EV, but at the delivered exposure its highlights sat further from the reference than the analytic result. Compare the two before delivery.</li>
</ul>
<h2>Compare SDR and HDR like in Nuke</h2>
<p>The bar under the viewer is the viewer's own: none of it changes the master, a render or a saved project. An amber <strong>VIEW</strong> badge shows whenever the view is gained, so a screenshot never passes for the grade.</p>
<ul>
<li><strong>f/stop and γ</strong>: stop the view down or up as in Nuke (Alt+[ and Alt+] half a stop, Alt+E toggles 0 and the last value, Alt+0 resets). The buttons <strong>−6 −4 −2 0 +2</strong> jump straight there (Alt+B steps through them).</li>
<li><strong>A | B</strong>: pick <strong>SDR (original)</strong>, Baseline or RUDRA for each side of the wipe; <strong>A ⇄ B</strong> swaps them (Alt+X). Wipe SDR | RUDRA and stop down to −3 EV: where the original clipped it goes flat grey, RUDRA keeps a gradient.</li>
<li><strong>Clamped</strong> (Alt+K): stripes where the original is clamped: red all channels at code 254 or above, thin orange only some (a sky clipping in blue first), blue crushed at code 1 or below. They mark the same pixels on both sides at any exposure.</li>
<li><strong>Clipping</strong> (Alt+L): yellow stripes where the picture clips on the screen at this exposure and peak.</li>
<li><strong>Range</strong> (Alt+R): every pixel coloured by stops above the SDR white (203 nits): grey is the SDR's own range, then blue, green, yellow, orange and red for each stop up to +4 and over. White hatching marks what the original clamped.</li>
<li>The line under the bar reads the frame in nits: how much of the original is clamped (per channel) and crushed, RUDRA's peak and how much goes over the SDR white and 1,000 nits, and, inside the clamped area, how far RUDRA took it and how much it left as the plain inverse. Hover a pixel for its original codes, which channels are clamped, and its stops over the SDR white.</li>
</ul>
<h2>Rebuild only highlights and shadows</h2>
<p>In <strong>Deliver › Learned ACES 2.0</strong>, <strong>Rebuild only highlights and shadows</strong> keeps the model's result only where the brightest channel of the original is at or above <strong>τ high</strong> or at or below <strong>τ low</strong> (8-bit codes; 254 and 5 are the model's own bands). Everything between is the plain ACES inverse, which gives the original back pixel for pixel. 256 turns highlights off, −1 shadows. The viewer follows the setting; turn on <strong>Changes</strong> to see what was rebuilt. Off, the model's own result is used everywhere, as before.</p>
<h2>In 1.0.2</h2>
<ul>
<li><strong>The learned ACES 2.0 model on every platform</strong>: its engine is now in the Windows and macOS packages, so the model you download runs straight away (DirectML or the CPU on Windows; the CPU or Core ML on a Mac).</li>
<li><strong>AI fill on a Mac</strong>, on the GPU through Metal. Experimental, as on Windows.</li>
</ul>
<h2>In 1.0.1</h2>
<ul>
<li><strong>The first published 1.0 build</strong>, for Windows and, again, macOS (Apple silicon).</li>
<li><strong>Wipe</strong>: the seam stays where you leave it when you change the peak or the exposure, and the bar says which side is which: SDR left, RUDRA right.</li>
<li><strong>Clipped highlights</strong>: a large blown area, like a sun in a hazy sky, now runs toward white at its centre instead of carrying the sky’s colour all the way in. Measured against HDR references, the colour is closer and the brightness unchanged.</li>
<li>The model card, README and installers’ “Read me first” are rewritten for artists.</li>
</ul>
<h2>Since Beta 2</h2>
<ul>
<li><strong>Learned ACES 2.0 model</strong>, a free download inside the app: kept loaded on the GPU, in the viewer and every render. The analytic reconstruction needs no model.</li>
<li><strong>Simple workspace</strong>: Look, Check, Deliver, a first-run welcome and four tips. Full keeps every control.</li>
<li><strong>Model downloads</strong> from inside the app, checked before they are used.</li>
<li><strong>Delivery presets</strong>: Grading master, HDR10 movie, Broadcast HDR; Custom… for everything else.</li>
<li><strong>HDR10 metadata</strong>: MaxCLL / MaxFALL on the PQ output, mastering display, Dolby Vision XML.</li>
<li><strong>PQ 1000 / 2000 / 4000, HLG and SDR 709</strong> outputs; ARRI LogC4 and ACEScct copies; DPX with full headers; ProRes 4444 XQ.</li>
<li><strong>Per-shot looks</strong> with Copy / Paste, and a <strong>batch queue</strong>.</li>
<li><strong>Check tab</strong> and scopes beside the picture, with RGB parade and gamut.</li>
<li><strong>Reference stills</strong>, <strong>EDL conform</strong>, timecode and reel in every render.</li>
<li><strong>Safer renders</strong>: files are written as .part then renamed; quitting asks while a render runs.</li>
<li><strong>Open…</strong> takes movies (MOV, MP4, MXF and more) as well as stills.</li>
<li><strong>Apache 2.0</strong>: the code is now free for commercial use; each model states its own licence.</li>
</ul>
<p class="small">Full notes on the <a class="textlink" href="{REL}">release page</a>.</p>
</section>
'''

hlp = src[src.index('<section class="page" id="help"'):src.index('<footer>')]
hlp = hlp.replace('05 / Keep moving', '09 / Keep moving')
# Replace Beta-2-specific answers with current ones.
hlp = re.sub(r'<details open><summary>The result looks almost unchanged.*?</details>',
 '<details open><summary>The result looks almost unchanged. Is it working?</summary><p>Some shots have little clipping, and RUDRA keeps everything the SDR already holds. Choose <strong>View ▾ → Invented pixels</strong> to see where it rebuilt light, check the status bar says the model is ready, and try <strong>Strength</strong> above 100 %.</p></details>', hlp, flags=re.S)
hlp = re.sub(r'<details><summary>Does Beta 2 contain a new model\?.*?</details>',
 '<details><summary>Where did Reconstruct, Grade and the probe go?</summary><p>They are in <strong>Full</strong>. Click Full in the toolbar, or <strong>Advanced →</strong> on the Look tab. Simple keeps only what most shots need.</p></details>'
 '<details><summary>How do I see the tips again?</summary><p><strong>Help → Show tips</strong>. <strong>Help → Getting started</strong> still has the longer five-page guide.</p></details>'
 '<details><summary>A model download failed.</summary><p>Click <strong>Download</strong> again: it resumes. A file that fails its checksum is deleted and fetched again. Behind a proxy, download on another computer and use <strong>Add folder…</strong>.</p></details>', hlp, flags=re.S)
hlp = re.sub(r'<details><summary>The command-line version says 0.1.0.*?</details>', '', hlp, flags=re.S)
hlp = hlp.replace('Can I use Beta 2 commercially?', 'Can I use RUDRA commercially?')
hlp = re.sub(r'<p>The native code uses PolyForm Noncommercial 1.0.0.*?</p>', '<p>Yes. From 16 December 2026 the RUDRA code is licensed under the GNU Affero General Public License v3 (AGPL-3.0), which allows commercial use; if you distribute RUDRA, or a changed version, you must offer its source under the same licence. Each model has its own licence, shown in Model packages before you download it; the Beta 2 weights stay non-commercial because of their training data. Questions: <a class="textlink" href="https://www.fxtdstudios.com">www.fxtdstudios.com</a>.</p>', hlp, flags=re.S)
hlp = hlp.replace(f'<a class="button outline" href="https://github.com/FXTD-Studios/RUDRA/releases/tag/v0.9.0-beta.2">Release notes ↗</a>',
                  f'<a class="button outline" href="{REL}">Release notes ↗</a><a class="button outline" href="https://www.fxtdstudios.com">www.fxtdstudios.com ↗</a>')
# The help page's release notes button follows the release (it was left on an old tag).
hlp = re.sub(r'<a class="button outline" href="https://github\.com/FXTD-Studios/RUDRA/releases/tag/v[^"]*">Release notes ↗</a>', f'<a class="button outline" href="{REL}">Release notes ↗</a>', hlp)
hlp = re.sub(r'/blob/v[0-9][^/"]*/STATUS\.md', f'/blob/{SRC_TAG}/docs/STATUS.md', hlp)
hlp = re.sub(r'/blob/v[0-9][^/"]*/', f'/blob/{SRC_TAG}/', hlp)
hlp = hlp.replace('https://huggingface.co/fxtdstudios/RUDRA"', 'https://huggingface.co/fxtdstudios/rudra-models"')
hlp = re.sub(r'(?:\s*&nbsp;\s*/\s*&nbsp;\s*)?<a[^>]*paper/main\.pdf[^>]*>[^<]*</a>', '', hlp)
hlp = hlp.replace(' The desktop app’s Core ML inference is a separate capability.', '')
hlp = hlp.replace('<a class="button outline" href="https://github.com/FXTD-Studios/RUDRA/releases">Release notes ↗</a>', f'<a class="button outline" href="{REL}">Release notes ↗</a>')
hlp = re.sub(r'<p[^>]*>The paper predates[^<]*</p>', '<p class="small">This guide does not claim independent HDR-display or clean-machine certification.</p>', hlp)
hlp = re.sub(r'(<summary>Can I use RUDRA on a Mac\?</summary><p>)Yes: the 1\.0\.1 DMG runs[^<]*(</p>)', r'\1Yes: the DMG runs on Apple silicon with every Look, Check and Deliver tool, the learned ACES 2.0 model (on the CPU or Core ML) and AI fill on the GPU, set up from Check this computer.\2', hlp)
if 'Can I use RUDRA on a Mac?' not in hlp:
    hlp = hlp.replace('<details><summary>Can I train on a Mac?', '<details><summary>Can I use RUDRA on a Mac?</summary><p>Yes: the DMG runs on Apple silicon with every Look, Check and Deliver tool, the learned ACES 2.0 model (on the CPU or Core ML) and AI fill on the GPU, set up from Check this computer.</p></details><details><summary>Can I train on a Mac?', 1)
# 1.2.5: Privacy & code signing, written from docs/CODE_SIGNING_POLICY.md and docs/PRIVACY.md, so the
# website says what the repository says (SignPath asks for the policy on the project's home page).
_REPO = pathlib.Path(__file__).resolve().parent.parent
_GH = f'https://github.com/FXTD-Studios/RUDRA/blob/{SRC_TAG}/'


def _inline(s):
    s = s.replace('&', '&amp;').replace('<', '&lt;').replace('>', '&gt;')
    s = re.sub(r'\*\*(.+?)\*\*', r'<strong>\1</strong>', s)
    s = re.sub(r'`([^`]+)`', r'<code>\1</code>', s)
    s = re.sub(r'(?<![\w*])_(.+?)_(?![\w*])', r'<em>\1</em>', s)

    def link(m):
        text, url = m.group(1), m.group(2)
        if url in ('PRIVACY.md', 'docs/PRIVACY.md'):
            url = '#privacy-policy'
        elif url in ('CODE_SIGNING_POLICY.md', 'docs/CODE_SIGNING_POLICY.md'):
            url = '#privacy'
        elif not re.match(r'https?://', url):
            url = _GH + str(pathlib.PurePosixPath('docs', url)).replace('docs/../', '')
        return f'<a class="textlink" href="{url}">{text}</a>'
    return re.sub(r'\[([^\]]+)\]\(([^)]+)\)', link, s)


def md_page(path, shift=1, first_id=None):
    """The small Markdown of docs/*.md as the guide's HTML: headings (one level down by `shift`),
    paragraphs, lists and tables. The document's own title is left out."""
    text = re.sub(r'<!--.*?-->', '', (_REPO / path).read_text(encoding='utf-8'), flags=re.S)
    html, para, items, rows = [], [], [], []

    def flush():
        if para:
            html.append('<p>' + _inline(' '.join(para)) + '</p>'); para.clear()
        if items:
            html.append('<ul>' + ''.join(f'<li>{_inline(i)}</li>' for i in items) + '</ul>'); items.clear()
        if rows:
            cells = [[c.strip() for c in r.strip('|').split('|')] for r in rows if not re.match(r'^\|[\s|:-]+\|$', r)]
            head_, body = cells[0], cells[1:]
            html.append('<table><thead><tr>' + ''.join(f'<th>{_inline(c)}</th>' for c in head_) + '</tr></thead><tbody>' +
                        ''.join('<tr>' + ''.join(f'<td>{_inline(c)}</td>' for c in r) + '</tr>' for r in body) + '</tbody></table>')
            rows.clear()
    for line in text.splitlines():
        s = line.rstrip()
        h = re.match(r'^(#+)\s+(.*)', s)
        if h:
            flush()
            level = len(h.group(1))
            if level == 1:
                if first_id:
                    html.append(f'<h2 id="{first_id}">{_inline(h.group(2))}</h2>')
                continue
            html.append(f'<h{level + shift}>{_inline(h.group(2))}</h{level + shift}>')
        elif s.startswith('|'):
            if para or items: flush()
            rows.append(s)
        elif re.match(r'^\s*[-*] ', s):
            if para or rows: flush()
            items.append(re.sub(r'^\s*[-*] ', '', s))
        elif s.startswith('  ') and items:
            items[-1] += ' ' + s.strip()
        elif not s.strip():
            flush()
        else:
            if items or rows: flush()
            para.append(s.strip())
    flush()
    return '\n'.join(html)


if ARGS.release and 'to fill in' in (_REPO / 'docs/CODE_SIGNING_POLICY.md').read_text(encoding='utf-8'):
    raise SystemExit('docs/CODE_SIGNING_POLICY.md: fill in the team roles before a release guide publishes it')
privacy = (f'''<section class="page" id="privacy" data-title="Privacy & signing">
<div class="eyebrow">10 / Trust</div><h1>Privacy &amp;<br>code signing.</h1>
<p class="lede">RUDRA has no account and no telemetry. Its Windows builds will be signed through SignPath Foundation from the first release after the approval. Here is what will be signed, who approves it, and everything RUDRA connects to.</p>
<h2>Code signing policy</h2>
{md_page('docs/CODE_SIGNING_POLICY.md', shift=1)}
{md_page('docs/PRIVACY.md', shift=1, first_id='privacy-policy')}
<p class="small">The same pages in the repository: <a class="textlink" href="{_GH}docs/CODE_SIGNING_POLICY.md">CODE_SIGNING_POLICY.md</a> · <a class="textlink" href="{_GH}docs/PRIVACY.md">PRIVACY.md</a></p>
</section>
''')
foot = f'<footer><span>FXTD STUDIOS / RUDRA DOCUMENTATION · <a href="https://www.fxtdstudios.com">WWW.FXTDSTUDIOS.COM</a></span><span>{VER.upper()} · USER GUIDE</span></footer></main></div></body></html>'
out = head + intro + install + models + workspace + first + export + training + news + hlp + privacy + foot
(ARGS.out / 'index.html').write_text(out, encoding='utf-8')
print(f"wrote {ARGS.out / 'index.html'} ({len(out)} bytes) for {VER}")
print(len(out))
