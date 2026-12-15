# Opt-in CLI render reports · 15 December 2026

Owner approval covers opt-in native CLI reports. The default remains off.

```powershell
rudra-native master analytic plate.png --out shot.exr --qa-report on
rudra-native deliver frames --output preview --source-space rec2020 --nits-scale 203 --target hdr10 --qa-report on
```

The delivery example assumes linear Rec.2020 frames with 1.0 equal to 203 nits.
Choose a distinct output stem for each render. The first command creates shot_qa.json and
shot_qa.md alongside the master. The second creates preview_qa.json and preview_qa.md.
The same report names apply across formats sharing a stem. Existing QA files block an
opted-in render. The CLI uses exclusive creation again at publication.

## What the results mean

| JSON render.measurement_stage | Measurement |
|---|---|
| saved_exr | Readback of the saved scene-linear EXR, including its storage precision and any associated alpha. The writer uses 203 nits per unit. |
| linear_pre_encode | Display-referred Rec.2020 frame after the delivery shoulder on the encoding pass. Before target-specific transforms, quantization, subsampling and compression. |

The movie report counts output indices from zero. It cannot detect missing source filenames,
upstream negative samples already clamped by delivery, or decoded movie defects.
Both paths omit SDR comparison planes. Check complete and not_measured even when the verdict
is PASS. Use the standalone qa command with matching sources for source-relative tests.

The v2 JSON render.sha256 and Markdown digest identify the finished media. Verify that digest
before using any report after moving or replacing media. An ordinary render with QA off does
not manage old reports. Hashing reads the finished file once. Long-shot memory and speed
have not been benchmarked. Per-frame statistics accumulate with duration.

The opt-in path reports the verdict on stderr and preserves deliver JSON on stdout.
Exit 0 includes REVIEW, exit 1 indicates a QA FAIL after saving, and report I/O errors
return 2. A failed publication can leave a saved render. Wait for the command to exit.
The two files are created separately, so a process crash can leave partial evidence.

## Windows development evidence

[Registered test](../configs/experiments/m3_cli_reports_1_5.json). No frozen clips used.

- 11 render tests and 8 standalone CLI tests passed. Four analytic EXR containers matched
  standalone QA and the corresponding disabled render's pixels. HDR10, HLG, ProRes 422 HQ
  and FFV1 RGB16 each decoded identically with reporting enabled and disabled. The synthetic
  20, 100, 50 nit sequence measured MaxCLL and MaxFALL of 100 nits. Output hashes matched.
- The initial native regression run passed 31/32. The delivery subprocess failed to load
  on Windows with 0xC0000135. Adding the runtime directories to PATH alone did not fix it.
  Staging OpenColorIO and OpenCV DLLs beside the built CLI gave 32/32 on the unchanged tests.
- Model-backed stills share the hook but were not exercised. The video command, GUI,
  Queue, provenance links back to the report, Linux and macOS remain outside this check.

To repeat, set RUDRA_NATIVE_QA to the built CLI, provide ffmpeg and ffprobe on PATH and run
`python -m pytest tests/test_native_render_qa.py tests/test_native_qa_cli.py`.
Run rudra_tests with `--gtest_filter=QaReport.*:QaMetrics.*:SequenceEncode.*`.
