# RUDRA 1.5 | Session handoff after H54

19 December 2026 · **Release on hold** · **G01-D decided (option 1). Next: G02** · Windows workspace `D:\A.I\Devlopments\rudra`

Supersedes [HANDOFF_1_5_H52.md](HANDOFF_1_5_H52.md) for current status. Its rules, panel table and PowerShell baseline remain valid.

## State

- Git HEAD 5bca17fd. Nothing committed this session. New, untracked: `tools/h0/h53_audit.py`, `tools/h0/h54_diagnose.py`, `tools/h0/h54_bound.py`, `tools/h0/h54_screen.py`, `tests/test_h53_quiet.py`, `tests/test_h54_motion.py`, `configs/experiments/h54_motion_1_5.json`, two reports in `docs/`. Earlier untracked H53 files and the `h52_adaptive.py` `step_guard` hook are unchanged.
- New evidence: `reports/h0/h53_quiet/audit.json`, `reports/h0/h54_motion/` (diagnosis, bound, three screens, test XML). Nothing earlier was overwritten. `tmp/h54_work/` holds scratch files and a project-local pytest/scipy install for Linux only.
- Production defaults, saved shots, frozen and reserved material untouched.

## Results

[H53](G01_H53_QUIET_2026-12-19.md): 118/118 absolute and relative clipped passes. Studio Kontrast 0.025 against 0.031. Shanghai Bund 0.094 at 33 frames in both looks. Moving error above shipped and H52 on 12/12. Gain and coverage fail on 12/12.

[H54](G01_H54_MOTION_2026-12-19.md): HDR truth fails the screen-space clipped gate on 109/118 views. 69% of the strong changes H53 removed were genuine. A perfect selection of shipped changes still misses shipped moving accuracy on three panels, so the H51/H52 restoration family is closed. SDR optical-flow direction reaches shipped moving accuracy on 10/12 but worsens stable error on 12/12 (up to 45%). No candidate rendered or promoted.

## Decision needed (G01-D)

Option 2 was chosen, registered (`configs/experiments/h54_gate_1_5.json`) and tested with `tools/h0/h54_gate.py`. HDR truth failed it on 81/116 views, so it was not adopted. Options 1 and 3 remain.


1. Keep the gate and record the clipped moving-accuracy limit for 1.5 (recommended).
2. Add a motion-aware companion diagnostic beside the unchanged 0.10-stop gate. Check that truth passes it first.
3. Defer clipped-interior motion to learned-model work after 1.5.

## Environment notes

- The agent shell is a Linux mount with system Python 3.10, numpy 2.2 and OpenCV 5.1, no GPU and 3 GB RAM. Every call ends after 3 minutes and background processes do not survive between calls, so long jobs are resumable in chunks. Scoring reproduces the Windows OCIO 2.6 results to within 2e-16. Cache creation, ACES 2.1 OCIO, GPU, 4K and 75-frame tests still need `tmp/venv_ocio26` on Windows.
- Tests on Linux: `PYTHONPATH=tmp/h54_work/pylib python3 -m pytest -q -p no:cacheprovider <files>`, 230 passed. Repeat on Windows with the baseline in the H52 handoff before any commit.

## G02

See [G02_STATUS_2026-12-19.md](G02_STATUS_2026-12-19.md). Clipped part documented. Shadow filter qualification needs Windows.

## Still blocked here

The 75-frame 4K test with RAM, VRAM and timing, G02 master reruns, G03 delivery, G11–G14 GPU work and G16 hosts all need the Windows workstation, GPU, licensed hosts or new footage. The order of the roadmap is unchanged: G01 decision, then G02, G04, G09, G03, G08, G15, G11, G12, G13, G14, G16, G07, V08–V10, P01–P05.

## Owner decision (19 December 2026)

**Option 1 adopted.** Keep the registered 0.10-stop clipped gate and its relative limit. H53 is the stability reference. For RUDRA 1.5, record the limit: in fully clipped areas, highlights are prioritised for stability, so motion inside them may be slightly smoothed. On development pans, H53's clipped moving error is 0.6–7.6% above shipped. Option 3, learning clipped-interior motion in the model, is logged for after 1.5. H53 is still not promoted: picture gain and coverage fail on 12/12 and need real-footage confirmation under G04.
