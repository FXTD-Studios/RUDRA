#include "rudra/media/exr_input.hpp"

#include <algorithm>
#include <cmath>

namespace rudra {

const std::vector<ExrInput>& all_exr_inputs() {
    static const std::vector<ExrInput> all{ExrInput::LinearRec709, ExrInput::ACEScg, ExrInput::ACES2065_1, ExrInput::SRGB};
    return all;
}

std::string_view exr_input_id(ExrInput e) noexcept {
    switch (e) {
        case ExrInput::ACEScg: return "acescg";
        case ExrInput::ACES2065_1: return "aces2065_1";
        case ExrInput::SRGB: return "srgb";
        case ExrInput::LinearRec709: break;
    }
    return "linear_rec709";
}

std::string_view exr_input_label(ExrInput e) noexcept {
    switch (e) {
        case ExrInput::ACEScg: return "ACEScg";
        case ExrInput::ACES2065_1: return "ACES2065-1";
        case ExrInput::SRGB: return "sRGB (display-encoded)";
        case ExrInput::LinearRec709: break;
    }
    return "Linear Rec.709";
}

std::optional<ExrInput> exr_input_from_id(std::string_view id) noexcept {
    for (ExrInput e : all_exr_inputs())
        if (exr_input_id(e) == id) return e;
    return std::nullopt;
}

std::optional<ExrInput> exr_input_from_chromaticities(const float xy[8]) noexcept {
    struct Known {
        ExrInput input;
        float xy[8];
    };
    static const Known known[] = {
        {ExrInput::ACEScg, {0.713f, 0.293f, 0.165f, 0.830f, 0.128f, 0.044f, 0.32168f, 0.33767f}},
        {ExrInput::ACES2065_1, {0.7347f, 0.2653f, 0.0f, 1.0f, 0.0001f, -0.077f, 0.32168f, 0.33767f}},
        {ExrInput::LinearRec709, {0.64f, 0.33f, 0.30f, 0.60f, 0.15f, 0.06f, 0.3127f, 0.3290f}},
    };
    for (const Known& k : known) {
        bool same = true;
        for (int i = 0; i < 8 && same; ++i) same = std::isfinite(xy[i]) && std::fabs(xy[i] - k.xy[i]) <= 0.002f;
        if (same) return k.input;
    }
    return std::nullopt;
}

void exr_to_linear_rec709(ExrInput e, float& r, float& g, float& b) noexcept {
    // ACES to Rec.709 with a Bradford adaptation from the ACES white to D65 (each row sums to 1: white stays white).
    static const float ap1[3][3] = {{1.70505099f, -0.62179212f, -0.08325887f},
                                    {-0.13025642f, 1.14080474f, -0.01054832f},
                                    {-0.02400336f, -0.12896898f, 1.15297233f}};
    static const float ap0[3][3] = {{2.52168619f, -1.13413099f, -0.38755520f},
                                    {-0.27647991f, 1.37271909f, -0.09623917f},
                                    {-0.01537806f, -0.15297534f, 1.16835340f}};
    const float (*m)[3] = e == ExrInput::ACEScg ? ap1 : e == ExrInput::ACES2065_1 ? ap0 : nullptr;
    if (!m) return;
    const float R = r, G = g, B = b;
    r = m[0][0] * R + m[0][1] * G + m[0][2] * B;
    g = m[1][0] * R + m[1][1] * G + m[1][2] * B;
    b = m[2][0] * R + m[2][1] * G + m[2][2] * B;
}

float exr_code(ExrInput e, float v) noexcept {
    if (!std::isfinite(v)) return 0.0f;
    const float c = std::clamp(v, 0.0f, 1.0f);
    return e == ExrInput::SRGB ? c : std::pow(c, 1.0f / 2.4f);
}

}  // namespace rudra
