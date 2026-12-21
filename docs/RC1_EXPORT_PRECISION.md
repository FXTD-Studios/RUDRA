# RUDRA 1.5 RC1 export precision

Choose the learned ACES 2.0 source in Deliver. For a still or sequence use Format. For a movie choose the bit depth, then the codec. Internal builds with the experimental helper offer 12-bit XQ, HQX and 444 in Deliver and Batch. The standard release keeps its existing movie choices.

| Output | File | Stored samples | CLI format |
|---|---|---|---|
| DPX | .dpx | RGB 10, 12 or 16 bits per channel | `dpx10`, `dpx12`, `dpx16` |
| TIFF | .tif | RGB or RGBA 16 bits per channel | `tiff16` |
| DNxHR HQX | .mxf OP1a | YCbCr 4:2:2 10-bit | `dnxhr_hqx` |
| DNxHR HQX (internal) | .mxf OP1a | YCbCr 4:2:2 12-bit | `dnxhr_hqx_12` |
| DNxHR 444 (internal) | .mxf OP1a | YCbCr 4:4:4 12-bit | `dnxhr_444_12` |
| ProRes 4444 XQ (internal) | .mov | YCbCr 4:4:4 12-bit with optional straight alpha | `prores4444xq_12` |
| DNxHR 444 | .mxf OP1a | YCbCr 4:4:4 10-bit | `dnxhr_444` |

Use one DPX depth and at most one movie per CLI job. DNxHR is picture-only here. Use even dimensions of at least 256 × 120 and a frame rate supported by the MXF encoder. Assign camera log colour space explicitly on import. The provenance file identifies the transfer and gamut. For scene-linear values outside the encoded range use EXR.

## Verification and limitations

DPX now reserves the film and television headers before writing pixels. The previous FFmpeg header ended at byte 1664, so a timecode stamp at byte 1920 could overwrite picture samples. Every file is checked for depth and length. TIFF is decoded and compared against the submitted samples. ACES movie checks cover profile, decoded pixel format, dimensions and display colour tags before publishing, plus the operational pattern for MXF. Analytic sequence verification also checks decoded pixel format.

The bundled Windows ProRes encoder accepts 10-bit input for 4444 and XQ. A decoder may return a 12-bit surface. DNxHR also accepts at most 10 bits. The separate [experimental helper](../tools/codec12/README.md) accepts planar 12-bit input directly. These profiles use lossy picture compression. A Vulkan trial produced corrupt frames and was excluded. For 12-bit RGB use DPX. For 16-bit RGB movies use uncompressed QuickTime.

## Windows evidence

The packaged native engine and local ONNX model processed a synthetic 512 × 288 source. Seven combinations covered LogC4, ACEScct, PQ, HLG and SDR across both DNxHR profiles, three ProRes profiles, HEVC, RGB MOV, TIFF and all DPX depths. FFmpeg decoded every DPX sample exactly as packed. The 12-bit example contained 1,914 unique channel values. Resolve and After Effects imported the experimental profiles. Broadcast ingest, native Media Composer and Apple reference decoder acceptance remain unverified.

## Straight alpha in the internal XQ build

Supply straight RGBA on the first frame. The writer rounds alpha to 12 bits and expands it into the 16-bit ProRes alpha field. A later RGB frame becomes opaque. If a sequence starts with RGB and introduces alpha later, the writer refuses that export. DNxHR carries no alpha.

The packaged ACES writer preserved all 4,096 alpha codes in a synthetic RGBA sequence. Resolve detected straight alpha and passed a three-frame composite over blue. After Effects returned the expected partial, transparent and opaque alpha samples. The revised build passed [55 native tests](../reports/rc1_app_audit/codec12-alpha-core.log) and [45 application tests](../reports/rc1_app_audit/app-codec12-alpha.log).

Local evidence includes [packaged renders](../reports/rc1_app_audit/priority1/packaged/), [53 native tests](../reports/rc1_app_audit/priority-core-final.log), [43 app tests](../reports/rc1_app_audit/app-priority-final.log) and [46 Python tests](../reports/rc1_app_audit/priority-python-final.log).
