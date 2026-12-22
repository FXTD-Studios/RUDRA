# Studio Preview render checks

The Windows preview exported the silent runway shot `01V.mp4` at 1920 × 1080,
24 fps using learned ACES 2.0 on DirectML. Each render used the original
Rec.709 clip without AI Fill. The full shot contains 97 frames. The short
checks use frames 0–4 inclusive. The native encoder produced the files.
Separate Studio tests exercised the app's format selection and queue.

| Encoding | File | Frames | Verification |
|---|---|---:|---|
| ACEScct / AP1 | ProRes 4444 XQ MOV | 97 | XQ, 4:4:4, 10-bit encoder input, 12-bit decoder output |
| ACEScct / AP1 | DNxHR 444 MXF | 5 | DNxHR 444, 10-bit 4:4:4 |
| ACEScct / AP1 | TIFF RGB | 5 | 16-bit, maximum error 0.504 code values |
| ACEScct / AP1 | DPX RGB | 5 | 12-bit, maximum error 0.551 code values |
| LogC4 / ARRI Wide Gamut 4 | ProRes 422 HQ MOV | 5 | HQ, 10-bit 4:2:2 |
| Linear ACEScg / AP1 | OpenEXR | 5 | 32-bit float RGB reference for log verification |

All three movies decoded fully without errors. Each render passed the
engine's appearance check. The standard XQ file decodes to 12-bit samples,
but its encoder received 10-bit samples. The experimental 12-bit movie
path was outside this test.

## Grading handoff

Assign **ACEScct** as the input colour space for the ACEScct movies.
The BT.709 matrix describes the YCbCr conversion. The log primaries and
transfer fields were unspecified in both movies. Confirm the curve and
gamut in the render folder's **provenance.json**. Keep the file with the
movie. Use **LogC4 / ARRI Wide Gamut 4** for the separate LogC4 comparison.

## How the checks were made

For each RGB component of the float ACEScg frames, the independent check
computed ACEScct with the linear segment up to 0.0078125 and the logarithmic
segment above it. It clipped codes to the unit interval, then compared them
with every decoded TIFF and DPX sample in the matching five frames.

The movie check decoded the first five frames to full-range RGB using the
BT.709 matrix and compared them with the TIFF frames. Differences below
are expressed on a 0–1023 scale.

| Movie | Mean absolute difference | 99th percentile | Maximum |
|---|---:|---:|---:|
| ProRes 4444 XQ | 0.504 | 1.889 | 9.647 |
| DNxHR 444 | 0.683 | 2.482 | 9.413 |

Three app regression tests passed covering export tiles and queue,
analytic movie encodings and learned delivery requests. This check covers
export only. ACEScct ingestion, audio on these log formats, grading app
interoperability and calibrated display approval remain untested.

[Studio user guide](USER_GUIDE.md#export-an-acescct-grading-copy)
