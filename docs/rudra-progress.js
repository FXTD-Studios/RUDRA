window.rudraProgress = {
  "updated": "20 Dec 2026",
  "release": "On hold",
  "latest": "RC1",
  "next": "Verify RC1 on clean systems and in licensed hosts",
  "title": "RC1 Windows application audit",
  "detail": "Reopened queues match direct delivery. The Windows viewer, learned preview restart and Undo were exercised with real inputs. Windows setup was rehearsed without changing system integration. Clean machines, licensed hosts and release CI remain open. Picture work remains paused.",
  "source": "RC1_APP_AUDIT_2026-12-20.md",
  "metrics": [
    [
      "736 + 105",
      "Native and conform tests passed"
    ],
    [
      "332 + 1",
      "Windows app tests passed, including the separate clip test"
    ],
    [
      "16 / 16",
      "Partial colour checks passed"
    ]
  ],
  "sections": {
    "Current work": [
      [
        "RC1",
        "Build, CI and packaging",
        "Testing",
        "Windows application checks cover Queue, Check, cancellation, Fit, playback, full screen, restart, Undo and delivery. Retest the release revision on all three systems.",
        "RC1_APP_AUDIT_2026-12-20.md"
      ],
      [
        "G02",
        "Master stability",
        "Next",
        "Clipped 38: development evidence complete (truth fails the gate on 109/118 dev views); kept as a documented limit under option 1. Shadow 9: qualify the three-frame filter on independent scenes on Windows. 17 unmeasured need G04 footage.",
        "G02_STATUS_2026-12-19.md"
      ],
      [
        "G01-D",
        "Clipped motion gate",
        "Complete",
        "Option 1 chosen 19 Dec: keep the registered 0.10-stop gate. H53 is the stability reference. Clipped moving error 0.6–7.6% above shipped is a recorded 1.5 limit. Option 3 deferred to after 1.5.",
        "G01_H54_MOTION_2026-12-19.md"
      ],
      [
        "H54",
        "Motion fidelity diagnosis",
        "Complete",
        "Truth fails the gate on 109/118 views. 69% of suppressed strong changes were genuine. A perfect selector still misses shipped on 3 panels. SDR flow direction raises stable error. No candidate promoted.",
        "G01_H54_MOTION_2026-12-19.md"
      ],
      [
        "H53",
        "Quiet highlights",
        "Complete",
        "118/118 absolute and relative passes. Studio Kontrast 0.025 against 0.031. Moving error above shipped and H52 on 12/12. Stability reference only.",
        "G01_H53_QUIET_2026-12-19.md"
      ],
      [
        "H52",
        "Adaptive motion limit",
        "Complete",
        "Shanghai Bund passed. Studio Kontrast failed the relative check. Moving accuracy remains below shipped.",
        "G01_H52_ADAPTIVE_2026-12-19.md"
      ],
      [
        "H51",
        "Moving highlight detail",
        "Complete",
        "Both variants improved motion over H50 on all eight comparisons. The 1% limit still failed on Shanghai Bund at both lengths.",
        "G01_H51_MOTION_2026-12-19.md"
      ],
      [
        "H50",
        "Stable highlights",
        "Complete",
        "Both versions passed all 56 measured clipped checks. Suppression of genuine changes increased moving error on every panel and look.",
        "G01_H50_SHOT_2026-12-19.md"
      ],
      [
        "H49",
        "Moving highlights",
        "Complete",
        "Both variants failed relative stability on the same ACES 1.3 sky shot. Edge contrast alone did not separate motion from flicker.",
        "G01_H49_EDGES_2026-12-19.md"
      ],
      [
        "V08",
        "Delivery endurance",
        "Pending",
        "Extend QP4 to longer material, check size, memory and cancellation."
      ],
      [
        "V09",
        "Grade defaults",
        "Pending",
        "Resolve omitted lossy_source behaviour with owner approval."
      ],
      [
        "V10",
        "Independent edit validation",
        "Pending",
        "Check weak cuts, one-frame inserts and lighting changes on another production."
      ],
      [
        "V07",
        "Missed camera cuts",
        "Complete",
        "Local review found 36/38 new edits with zero false cuts. Shipped found 19. Edit lists recovered all 40 new shot ranges.",
        "G09_V07_2026-12-17.md"
      ],
      [
        "V03",
        "Delivery inspection",
        "Complete",
        "18 exports verified. Default failed 4/4 and QP4 passed 4/4 on one short pan. QA overhead 4.3% HD and 3.5% UHD.",
        "VALIDATION_1_5_2026-12-17.md"
      ],
      [
        "V04",
        "Camera cuts",
        "Complete",
        "Automatic detection found 1/15 joins with no extras. EDL import recovered all 16 shot ranges.",
        "VALIDATION_1_5_2026-12-17.md"
      ],
      [
        "V05",
        "Export consistency",
        "Complete",
        "Both explicit settings matched. Omission reproduced the discrepancy. The production decision remains open.",
        "VALIDATION_1_5_2026-12-17.md"
      ]
    ],
    "Release checks": [
      [
        "G01",
        "Highlight reconstruction",
        "Paused",
        "Clipped gate kept (owner decision 19 Dec). H53 passes all 118 clipped checks. Clipped-motion limit recorded for 1.5. Gain and coverage still fail 12/12 and H53 is not promoted. Real-footage confirmation under G04. Picture paused by the owner on 19 Dec; fixed after the release-engineering work.",
        "G01_H54_MOTION_2026-12-19.md"
      ],
      [
        "G02",
        "Master stability",
        "Failed",
        "Clipped 38: development evidence complete (truth fails the gate on 109/118 dev views); kept as a documented limit under option 1. Shadow 9: qualify the three-frame filter on independent scenes on Windows. 17 unmeasured need G04 footage. Picture paused by the owner on 19 Dec; fixed after the release-engineering work.",
        "G02_STATUS_2026-12-19.md"
      ],
      [
        "G04",
        "Real light stability",
        "Footage",
        "Capture locked shots of clipped lights, windows and reflections with moving controls. Picture paused by the owner on 19 Dec; fixed after the release-engineering work."
      ],
      [
        "G09",
        "Cut detection",
        "Failed",
        "Offline review missed two of 38 new edits. Production still misses 19. Use a verified edit list. Picture paused by the owner on 19 Dec; fixed after the release-engineering work.",
        "G09_V07_2026-12-17.md"
      ],
      [
        "G10",
        "Motion support",
        "Complete",
        "Native support flags matched 1,440 stored pairs. Errors 0.49% and 2.43% passed.",
        "../reports/h0/validation_1217/support.json"
      ],
      [
        "G03",
        "HDR10 and HLG exports",
        "Complete",
        "Windows standard HEVC passed all 12 corrected 300-frame development cases, including paired motion and plane errors. Longer and unseen material remain outside this panel.",
        "WINDOWS_1_5_0_VERIFICATION.md"
      ],
      [
        "G08",
        "Check and Queue",
        "Testing",
        "Windows viewer controls and cache restart passed. Real-time analytic preview sustained 720p24 and 1080p30 on the review clips. Pausing restored the original preview dimensions. Verify the release revision in CI.",
        "RC1_PLAYBACK_2026-12-20.md"
      ],
      [
        "G15",
        "Colour metadata",
        "Testing",
        "All three lossy_source settings now match on partially tagged H.264. Both routes passed the 16 colour checks. Missing values need explicit consent in the desktop app.",
        "RC1_APP_AUDIT_2026-12-20.md"
      ],
      [
        "G11",
        "AI fill precision",
        "Paused",
        "Inspect changed pixels, motion, peak accuracy, memory and speed before adoption. Picture paused by the owner on 19 Dec; fixed after the release-engineering work."
      ],
      [
        "G12",
        "QA overhead",
        "Testing",
        "Repeated 48-frame exports with QA off, on, on, off. Measured overhead was 2.31% HD and 9.53% UHD. Longer shots on a quiet workstation remain open.",
        "RC1_APP_AUDIT_2026-12-20.md"
      ],
      [
        "G13",
        "Render speed",
        "Testing",
        "All four exports per size matched file hashes, decoded samples and light levels at HD and UHD. Sustained profiling remains open.",
        "RC1_APP_AUDIT_2026-12-20.md"
      ],
      [
        "G14",
        "HDR scopes",
        "After 1.5",
        "CPU scope and offscreen checks passed. GPU and calibrated display checks remain. Moved to after 1.5 by the owner on 19 Dec; not verified in 1.5, no claims."
      ],
      [
        "G16",
        "Reports and OFX",
        "Host access",
        "All six contracts passed locally on 41 samples. OFX test host passed 10/10. Remote CI, Resolve and Nuke remain.",
        "VALIDATION_1_5_2026-12-17.md"
      ],
      [
        "G07",
        "Final comparison",
        "After 1.5",
        "Keep 20 clips reserved for four tools. Obtain access and permission before uploads. Moved to after 1.5 by the owner on 19 Dec; not verified in 1.5, no claims."
      ],
      [
        "G05",
        "Static scene detection",
        "Parked",
        "Owner parked this work. Excluded from the active count."
      ],
      [
        "G06",
        "Exact ACES 2 inverse",
        "Deferred",
        "Experimental until after 1.5. Excluded from the active count."
      ]
    ],
    "Experiments": [
      [
        "H54",
        "Motion fidelity diagnosis",
        "Complete",
        "Truth fails the gate on 109/118 views. 69% of suppressed strong changes were genuine. A perfect selector still misses shipped on 3 panels. SDR flow direction raises stable error. No candidate promoted.",
        "G01_H54_MOTION_2026-12-19.md"
      ],
      [
        "H53",
        "Quiet highlights",
        "Complete",
        "118/118 absolute and relative passes. Studio Kontrast 0.025 against 0.031. Moving error above shipped and H52 on 12/12. Stability reference only.",
        "G01_H53_QUIET_2026-12-19.md"
      ],
      [
        "H52",
        "Adaptive motion limit",
        "Complete",
        "Shanghai Bund passed. Studio Kontrast failed the relative check. Moving accuracy remains below shipped.",
        "G01_H52_ADAPTIVE_2026-12-19.md"
      ],
      [
        "H51",
        "Moving highlight detail",
        "Complete",
        "Both variants improved motion over H50 on all eight comparisons. The 1% limit still failed on Shanghai Bund at both lengths.",
        "G01_H51_MOTION_2026-12-19.md"
      ],
      [
        "H50",
        "Stable highlights",
        "Complete",
        "Both versions passed all 56 measured clipped checks. Suppression of genuine changes increased moving error on every panel and look.",
        "G01_H50_SHOT_2026-12-19.md"
      ],
      [
        "H49",
        "Moving highlights",
        "Complete",
        "Both variants failed relative stability on the same ACES 1.3 sky shot. Edge contrast alone did not separate motion from flicker.",
        "G01_H49_EDGES_2026-12-19.md"
      ],
      [
        "V07",
        "Missed camera cuts",
        "Complete",
        "Local review found 36/38 new edits with zero false cuts. Shipped found 19. Edit lists recovered all 40 new shot ranges.",
        "G09_V07_2026-12-17.md"
      ],
      [
        "V06",
        "Automation reports",
        "Complete",
        "41/41 schema samples and 10/10 OFX test-host checks passed. Resolve and Nuke still need verification.",
        "VALIDATION_1_5_2026-12-17.md"
      ],
      [
        "V05",
        "Export consistency",
        "Complete",
        "Both explicit settings matched. Omission reproduced the discrepancy. The production decision remains open.",
        "VALIDATION_1_5_2026-12-17.md"
      ],
      [
        "V04",
        "Camera cuts",
        "Complete",
        "Automatic detection found 1/15 joins with no extras. EDL import recovered all 16 shot ranges.",
        "VALIDATION_1_5_2026-12-17.md"
      ],
      [
        "V03",
        "Delivery inspection",
        "Complete",
        "18 exports verified. Default failed 4/4 and QP4 passed 4/4 on one short pan. QA overhead 4.3% HD and 3.5% UHD.",
        "VALIDATION_1_5_2026-12-17.md"
      ],
      [
        "V02",
        "Windows integration",
        "Complete",
        "120 native, 41 conform, 28 app and 74 Python checks passed. Five app tests skipped. Explicit colour passed 16/16. Omitted lossy_source differs.",
        "VALIDATION_1_5_2026-12-17.md"
      ],
      [
        "V01",
        "Motion support",
        "Complete",
        "G10 verified against 1,440 stored pairs. All native flags matched. Both registered error limits passed.",
        "VALIDATION_1_5_2026-12-17.md"
      ],
      [
        "H48",
        "Movement across frames",
        "Complete",
        "Lower pooled motion error. Both variants failed the relative stability limit on 05. Keep H47 as control.",
        "VALIDATION_1_5_2026-12-17.md"
      ],
      [
        "H47",
        "Medium movement",
        "Complete",
        "Ratio passed all measured temporal checks with 635 fewer large moving errors than H45. Mean error still exceeds shipped.",
        "VALIDATION_1_5_2026-12-17.md"
      ],
      [
        "H46",
        "Paired motion costs",
        "Complete",
        "Medium steps explain most of the lost accuracy.",
        "../reports/h0/h46_cost/result.json"
      ],
      [
        "H45",
        "Pixel-level limits",
        "Complete",
        "All measured temporal checks passed. 334 fewer large moving errors than H41.",
        "G01_H45_MOTION_2026-12-17.md"
      ],
      [
        "H44",
        "Local limits",
        "Complete",
        "Both variants failed the relative limit on 05.",
        "G01_H45_MOTION_2026-12-17.md"
      ],
      [
        "H43",
        "Direction assistance",
        "Complete",
        "Lower pooled motion error. Relative regression on 05.",
        "G01_H45_MOTION_2026-12-17.md"
      ],
      [
        "H42",
        "Trace moving error",
        "Complete",
        "Undershoot dominates. Both extended views passed clipped stability.",
        "G01_H45_MOTION_2026-12-17.md"
      ],
      [
        "H41",
        "Temporal peaks",
        "Complete",
        "All measured temporal checks passed. Mean moving error remains above shipped.",
        "G01_H40_MOTION_2026-12-17.md"
      ],
      [
        "H40",
        "Isolated strong motion",
        "Complete",
        "All relative limits passed. Two absolute failures on wide.",
        "G01_H40_MOTION_2026-12-17.md"
      ],
      [
        "H39",
        "Strong transition diagnosis",
        "Complete",
        "Agreement helps both looks but restoring all supported pairs fails 11 views.",
        "G01_H40_MOTION_2026-12-17.md"
      ],
      [
        "H38",
        "Separate step limits",
        "Complete",
        "One relative regression on soft. Strong motion still suppressed.",
        "G01_H37_FIDELITY_2026-12-17.md"
      ],
      [
        "H37",
        "Motion agreement",
        "Complete",
        "One relative regression and limited movement recovery.",
        "G01_H37_FIDELITY_2026-12-17.md"
      ],
      [
        "H36",
        "Motion evidence",
        "Complete",
        "Fewer moving errors, relative stability regressions.",
        "G01_H37_FIDELITY_2026-12-17.md"
      ],
      [
        "H35",
        "Rounded peak correction",
        "Complete",
        "23/23 clipped passes. HDR motion fidelity regressed.",
        "G01_H35_CLIPPED_2026-12-17.md"
      ],
      [
        "H34",
        "Decoded SDR stabilization",
        "Complete",
        "21/23 clipped, 36/36 motion with strict selection.",
        "../reports/h0/h34_stabilize/result.json"
      ],
      [
        "H33",
        "Protected motion",
        "Complete",
        "15,066 of 17,835 high changes coincide with HDR motion.",
        "../reports/h0/h33_motion/result.json"
      ],
      [
        "H32",
        "Protected clipped pairs",
        "Complete",
        "14 failures unavoidable under current run protection.",
        "G01_H31_MOTION_2026-12-17.md"
      ],
      [
        "H31",
        "Brightness limit",
        "Complete",
        "36 motion passes. Clipped error count tied decoded luma.",
        "G01_H31_MOTION_2026-12-17.md"
      ],
      [
        "H30",
        "Bounded motion correction",
        "Complete",
        "36 motion passes, contrast regressed.",
        "../reports/h0/h30_temporal/result.json"
      ],
      [
        "H29",
        "Motion and contrast trace",
        "Complete",
        "1,872 of 1,874 new errors between enabled runs.",
        "../reports/h0/h29_trace/result.json"
      ],
      [
        "H28",
        "Selective contrast recovery",
        "Complete",
        "Edge cleared ACES 2.1 contrast but failed motion twice. All blends rejected.",
        "G01_H28_SPATIAL_2026-12-17.md"
      ],
      [
        "H27",
        "Contrast and motion overlap",
        "Complete",
        "11,353 new errors and 1,725 recoveries. Retire the fixed fade.",
        "G01_H27_TRADEOFF_2026-12-17.md"
      ],
      [
        "H26",
        "Shorter gain propagation",
        "Complete",
        "Fade kept 36 motion passes but missed contrast, hue and bright-pixel targets.",
        "G01_H26_RANGE_2026-12-17.md"
      ],
      [
        "H25",
        "Coordinated gain",
        "Complete",
        "Motion passed on 36 views. Hue and contrast still failed.",
        "G01_H25_COORDINATE_2026-12-16.md"
      ],
      [
        "H24",
        "Adjacent gain feasibility",
        "Complete",
        "Reference-assisted calculation cleared all three limits.",
        "G01_H24_INTERVALS_2026-12-16.md"
      ],
      [
        "H23",
        "Direction limits",
        "Complete",
        "Three motion failures remained.",
        "G01_H23_DIRECTION_2026-12-16.md"
      ],
      [
        "H22",
        "Switch reversals",
        "Complete",
        "Half gain introduced 22 motion failures.",
        "G01_H22_GAIN_2026-12-16.md"
      ],
      [
        "H21",
        "Neighbour test",
        "Complete",
        "Rejected. Wider bright-pixel errors increased.",
        "G01_H21_SWITCH_2026-12-16.md"
      ],
      [
        "H20",
        "Decoded links",
        "Complete",
        "Luma reduced relative clipped regressions from 11 to 5.",
        "G01_H20_LINKS_2026-12-16.md"
      ],
      [
        "H19",
        "Consistent gain",
        "Complete",
        "Original links cleared measured temporal regressions.",
        "G01_H19_RUNS_2026-12-16.md"
      ],
      [
        "H18",
        "Identical input replay",
        "Complete",
        "504 of 504 checks matched on cached inputs.",
        "G01_H18_PAIRED_2026-12-16.md"
      ],
      [
        "H17",
        "Reference comparison",
        "Complete",
        "Three midtone counts differed by one pair each.",
        "G01_H17_STILL_2026-12-16.md"
      ],
      [
        "H16",
        "Cutoff crossings",
        "Complete",
        "Diagnostic cleared six motion failures. Stillness failed.",
        "G01_H16_BOUNDARY_2026-12-16.md"
      ],
      [
        "H15",
        "Residual analysis",
        "Complete",
        "Decoded cutoff contributed to six motion failures.",
        "G01_H15_RESIDUAL_2026-12-16.md"
      ],
      [
        "H14",
        "Highlight feasibility",
        "Complete",
        "Neither truth-assisted correction passed.",
        "G01_H14_FEASIBILITY_2026-12-16.md"
      ],
      [
        "H13",
        "Highlight limits",
        "Complete",
        "Brightness improved 10% against a 20% target.",
        "G01_H13_BOUNDED_2026-12-16.md"
      ],
      [
        "H12",
        "Motion error analysis",
        "Complete",
        "Spatial variation in correction strength dominated.",
        "G01_H12_MOTION_2026-12-16.md"
      ],
      [
        "H11",
        "Per-shot exposure",
        "Complete",
        "Motion error increased.",
        "G01_H11_SHOT_2026-12-16.md"
      ],
      [
        "H10",
        "Exposure and grading",
        "Complete",
        "Three variants failed.",
        "G01_H10_ACES_2026-12-16.md"
      ],
      [
        "H9",
        "ACES inverse controls",
        "Complete",
        "Both corrections failed.",
        "G01_H9_ACES_2026-12-16.md"
      ]
    ],
    "Publication": [
      [
        "P01",
        "Final picture audit",
        "Pending",
        "Check Auto routes, saturated colours, residual specks and AI fill."
      ],
      [
        "P02",
        "Frozen evaluation",
        "Pending",
        "Freeze settings and criteria before the single approved scoring run. Waits for the picture fix."
      ],
      [
        "P03",
        "Clean installations",
        "Testing",
        "Rehearsed a Windows file upgrade from 1.3.2 and rollback in isolation. Verify 1.3.3 project migration, system integration and clean installations on all three systems.",
        "RC1_APP_AUDIT_2026-12-20.md"
      ],
      [
        "P04",
        "Release materials",
        "Pending",
        "Verify credits, model cards, guide, release notes, website and showcase."
      ],
      [
        "P05",
        "Owner sign-off",
        "Approval",
        "Owner controls publication, push, merge and tag."
      ]
    ]
  }
};
