#pragma once
// Still SDR frames at full precision. Port of rudra/decode.py decode_sdr: the
// same decoder (OpenCV imgcodecs, IMREAD_UNCHANGED, so no silent 8-bit
// conversion), the same normalisation by the container's maximum, the same
// refusal of scene-linear float, the same honest bit depth. Since 16 Oct 2026
// (roadmap 1.1) the file's own colour tag and EXIF orientation are read too
// (still_metadata.hpp): the orientation is applied, the primaries reported.

#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "rudra/core/image.hpp"
#include "rudra/media/exr_input.hpp"
#include "rudra/media/still_metadata.hpp"
#include "rudra/platform/result.hpp"

namespace rudra {

// Stored 8-bit RGB for paired QA. No orientation, rescaling or colour transform.
Result<std::vector<std::uint8_t>> read_qa_codes(const std::filesystem::path& source, int width, int height);

struct DecodedStill {
    SdrImage rgb;              // display-encoded code values in [0, 1]
    int bits = 8;              // effective bits: an 8-bit frame padded into 16 reports 8
    int distinct_codes = 0;    // distinct values in the green channel as stored
    std::string source;        // which decoder read it
    StillColour colour;        // its ICC / cICP / sRGB tag and EXIF orientation (applied)
    // RGBA files (1 Nov 2026): the alpha plane in [0, 1], as stored (straight in
    // PNG and TIFF). Absent for grey and RGB. The masters carry it (deliver/exr.hpp).
    std::optional<PlanarBuffer> alpha;
    bool truncated_to_8bit() const noexcept { return bits <= 8; }
};

// PNG (8/16-bit, grey, alpha, palette), JPEG, TIFF (8/16-bit, float), BMP,
// WebP; whatever this build's imgcodecs reads. Alpha is dropped, grey is
// replicated. Float input above 1 is refused: it is scene-linear HDR.
// An EXR is brought from `exr_input` (exr_input.hpp; a Read's colorspace) to linear Rec.709, clipped at 1.0 and
// encoded as BT.1886 codes; other formats ignore it.
Result<DecodedStill> decode_sdr(std::span<const std::uint8_t> bytes, ExrInput exr_input = ExrInput::LinearRec709);
Result<DecodedStill> decode_sdr_file(const std::filesystem::path& path, ExrInput exr_input = ExrInput::LinearRec709);
// What an EXR's own chromaticities attribute says it is (ACEScg, ACES2065-1, Rec.709); none for another file, an
// EXR without the attribute, or a build without OpenEXR.
std::optional<ExrInput> exr_suggested_input(const std::filesystem::path& path);

// The Studio's preview size (ui/server.py _fit): a frame larger than
// `max_side` on its long side is scaled down to it with OpenCV's INTER_AREA in
// float, so no depth is lost; smaller frames and max_side <= 0 are returned
// as they are. The Studio previews at 1600 and masters at full size.
inline constexpr int kPreviewMaxSide = 1600;
SdrImage fit_max_side(const SdrImage& rgb, int max_side);

}  // namespace rudra
