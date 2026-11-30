#pragma once
// An EXR's input colourspace, as a Nuke Read's colorspace knob (29 Nov 2026, user feedback: "make it easier, like
// Nuke"). RUDRA reconstructs display-encoded SDR: an EXR's pixels are brought to linear Rec.709 (D65) here, then
// clipped at 1.0 and encoded as BT.1886 codes, as every EXR was read before (1.3.2). ACES files are converted with
// the ACES-to-Rec.709 matrices (Bradford, D60 to D65) instead of being read as if they were Rec.709; a file that
// already holds display-encoded values (sRGB) is taken as the codes it is.
//
// No Qt and no OpenEXR here, so the app, the CLI and the tests share one set of numbers.

#include <optional>
#include <string_view>
#include <vector>

namespace rudra {

enum class ExrInput {
    LinearRec709,   // linear, Rec.709 / sRGB primaries, D65 (what RUDRA assumed before; the default)
    ACEScg,         // linear AP1, ACES white
    ACES2065_1,     // linear AP0, ACES white
    SRGB,           // display-encoded values already: taken as codes, clipped to 0..1
};

const std::vector<ExrInput>& all_exr_inputs();
std::string_view exr_input_id(ExrInput e) noexcept;      // "linear_rec709", "acescg", "aces2065_1", "srgb"
std::string_view exr_input_label(ExrInput e) noexcept;   // "Linear Rec.709", "ACEScg", ...
std::optional<ExrInput> exr_input_from_id(std::string_view id) noexcept;

// The file's own primaries, when its header has a chromaticities attribute (red, green, blue, white: x then y):
// AP1 is ACEScg, AP0 ACES2065-1, Rec.709 linear Rec.709; anything else (or none) is no suggestion.
std::optional<ExrInput> exr_input_from_chromaticities(const float xy[8]) noexcept;

// One pixel, in place: the file's values to linear Rec.709. SRGB and LinearRec709 leave it as it is.
void exr_to_linear_rec709(ExrInput e, float& r, float& g, float& b) noexcept;
// A linear Rec.709 (or, for SRGB, an already display-encoded) value to the code RUDRA reads: clipped to 0..1, then
// BT.1886's 1/2.4 for the linear inputs; NaN and infinity are 0.
float exr_code(ExrInput e, float v) noexcept;

}  // namespace rudra
