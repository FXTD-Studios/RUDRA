#include "rudra/core/source_curve.hpp"

#include <cctype>
#include <cstdlib>

#include <algorithm>
#include <array>
#include <cmath>

#include "rudra/core/baseline.hpp"

namespace rudra {
namespace {

// The picker's order: BT.1886, the app's default from 13 Oct 2026 (BT.1886 shoulder since 1.3.3), beside
// Unknown; its measured-shadows variant (opt-in) right after it.
// 5 Dec 2026: ACES 2 beside ACES. The plug-in keeps its own append-only order (ofx_process.cpp source_ids), since a
// host stores the choice's index.
constexpr std::array<SourceCurve, 11> kAll = {SourceCurve::Unknown,   SourceCurve::Bt1886, SourceCurve::Bt1886Shadows,
                                              SourceCurve::Bt1886Shoulder, SourceCurve::Aces, SourceCurve::Aces2Sdr,
                                              SourceCurve::Hable,  SourceCurve::Reinhard, SourceCurve::Agx,
                                              SourceCurve::CameraLog, SourceCurve::Clip};

#include "source_curve_tables_1_5.inc"

// pipeline/sdr_render.py, float32 as numpy runs it; the constants are its.
float forward_aces(float x) noexcept {
    return std::clamp((x * (2.51f * x + 0.03f)) / (x * (2.43f * x + 0.59f) + 0.14f), 0.0f, 1.0f);
}

float forward_hable(float x) noexcept {
    constexpr float a = 0.15f, b = 0.50f, c = 0.10f, d = 0.20f, e = 0.02f, f = 0.30f;
    const auto h = [](float v) { return (v * (a * v + c * b) + d * e) / (v * (a * v + b) + d * f) - e / f; };
    return std::clamp(h(x * 2.0f) / h(11.2f), 0.0f, 1.0f);
}

float forward_agx(float x) noexcept {
    constexpr float lo = -12.47f, hi = 4.03f, contrast = 1.0f;
    float t = (std::log2(std::max(x, std::exp2(lo))) - lo) / (hi - lo);
    t = std::clamp(t, 0.0f, 1.0f);
    const float s = 1.0f / (1.0f + std::exp(-(t - 0.6f) * 10.0f * contrast));
    const float s0 = 1.0f / (1.0f + std::exp(0.6f * 10.0f * contrast));
    const float s1 = 1.0f / (1.0f + std::exp(-0.4f * 10.0f * contrast));
    return std::pow(std::clamp((s - s0) / (s1 - s0), 0.0f, 1.0f), 2.2f);
}

float forward_camera_log(float x) noexcept {
    constexpr float contrast = 1.0f;
    float lg = std::log2(std::max(x, 1e-6f) / 0.18f) / 14.0f + 0.5f;
    lg = std::clamp(lg, 0.0f, 1.0f);
    const float k = 7.0f * contrast;
    const float s = 1.0f / (1.0f + std::exp(-(lg - 0.5f) * k));
    const float s0 = 1.0f / (1.0f + std::exp(0.5f * k));
    const float s1 = 1.0f / (1.0f + std::exp(-0.5f * k));
    return std::pow(std::clamp((s - s0) / (s1 - s0), 0.0f, 1.0f), 2.4f);
}

float forward_clip(float x) noexcept { return std::clamp(x, 0.0f, 1.0f); }

// 1.5: pipeline/sdr_render.py curve_reinhard at the white kReinhardWhite.
float forward_reinhard(float x) noexcept {
    x = std::max(x, 0.0f);
    return std::clamp(x * (1.0f + x / (kReinhardWhite * kReinhardWhite)) / (1.0f + x), 0.0f, 1.0f);
}

// Its exact inverse: x^2 / W^2 + (1 - d) x - d = 0, the root >= 0 (display clamped to 0.995, as the tables).
float inverse_reinhard(float display) noexcept {
    const double d = std::clamp(double(display), 0.0, 0.995);
    const double a = 1.0 / (double(kReinhardWhite) * double(kReinhardWhite)), b = 1.0 - d;
    return float((-b + std::sqrt(b * b + 4.0 * a * d)) / (2.0 * a));
}

// BT.1886 at zero black, 100 % = diffuse white: scene = code^2.4, `code` the
// BT.709 code of the video. RUDRA reads BT.709 video through the inverse of
// the BT.709 OETF (canonicalize_sdr "rec709"), so the light it holds is
// that inverse; the BT.709 OETF of it is the code again.
float bt709_oetf(float x) noexcept { return x < 0.018f ? 4.5f * x : 1.099f * std::pow(x, 0.45f) - 0.099f; }
float bt709_inverse_oetf(float v) noexcept { return v < 0.081f ? v / 4.5f : std::pow((v + 0.099f) / 1.099f, 1.0f / 0.45f); }
float forward_bt1886(float x) noexcept { return bt709_inverse_oetf(std::pow(std::clamp(x, 0.0f, 1.0f), 1.0f / 2.4f)); }

// 1.5 (5 Dec 2026): ACES 2. `read` is the BT.709 light of the video code (as BT.1886 reads it), so the
// code is bt709_oetf(read); the table is log2 scene-linear at codes 0..255, log2-linear between them.
const std::array<float, 256>* video_table(SourceCurve c) noexcept {
    switch (c) {
        case SourceCurve::Aces2Sdr: return &kAces2SdrLog2;
        default: return nullptr;
    }
}

float inverse_video_table(const std::array<float, 256>& t, float read) noexcept {
    const float pos = std::clamp(bt709_oetf(std::clamp(read, 0.0f, 1.0f)), 0.0f, 1.0f) * 255.0f;
    const int i = std::min(int(pos), 254);
    const float f = pos - float(i);
    return std::exp2(t[std::size_t(i)] + (t[std::size_t(i + 1)] - t[std::size_t(i)]) * f);
}

float forward_video_table(const std::array<float, 256>& t, float scene) noexcept {
    const float lg = std::log2(std::max(scene, 1e-30f));
    if (lg <= t[0]) return 0.0f;
    if (lg >= t[255]) return 1.0f;
    const auto it = std::upper_bound(t.begin(), t.end(), lg);   // the table is increasing (the tool checks it)
    const int i = int(it - t.begin()) - 1;
    const float f = (lg - t[std::size_t(i)]) / std::max(t[std::size_t(i + 1)] - t[std::size_t(i)], 1e-12f);
    return bt709_inverse_oetf((float(i) + f) / 255.0f);
}
float inverse_bt1886(float display) noexcept { return std::pow(bt709_oetf(std::clamp(display, 0.0f, 0.995f)), 2.4f); }

// BT.1886 shoulder (1.3.1, source_curve.hpp): BT.1886 times 2^(kShoulderStops t^3) above the knee code, the
// code being the video's (bt709_oetf of the display light, as inverse_bt1886 reads it).
float shoulder_log2(float code) noexcept {
    const float t = std::clamp((code - kShoulderKneeCode) / (1.0f - kShoulderKneeCode), 0.0f, 1.0f);
    return kShoulderStops * t * t * t;
}
float inverse_bt1886_shoulder(float display) noexcept {
    const float code = bt709_oetf(std::clamp(display, 0.0f, 0.995f));
    return std::pow(code, 2.4f) * std::exp2(shoulder_log2(code));
}
float forward_bt1886_shoulder(float x) noexcept {
    // code^2.4 x 2^shoulder(code) rises with the code: bisect for the code, then the display light it decodes to.
    if (x <= 0.0f) return 0.0f;
    if (x >= std::exp2(kShoulderStops)) return 1.0f;
    float lo = 0.0f, hi = 1.0f;
    for (int k = 0; k < 40; ++k) {
        const float mid = 0.5f * (lo + hi);
        (std::pow(mid, 2.4f) * std::exp2(shoulder_log2(mid)) < x ? lo : hi) = mid;
    }
    return bt709_inverse_oetf(0.5f * (lo + hi));
}

// BT.1886 shadows (14 Oct 2026). log2 scene-linear (diffuse white 1.0 = 203
// nits) at SDR codes 1..39: the median target of the training titles (Cosmos
// Laundromat, Nocturne, Sol Levante; 60 frames each, equal title weight),
// blended back to BT.1886 over codes 20..39, monotone, rising at least 0.02
// stop per code. tools/shadow_correction_eval.py fit + relut (fit_v3.json,
// SHA256 183d772e...); scored through this exact knot path on held-out Sparks
// and Meridian (docs/ai/SHADOW_CORRECTION_RESULT.md). rudra/source_baseline.py
// holds the same numbers. Code 0 stays 0, as every curve here.
constexpr int kShadowKnee = 40;
constexpr std::array<float, kShadowKnee> kShadowLog2Scene = {
    0.0f,   // code 0: unused, the inverse is 0 there
    -14.685428f, -14.249545f, -14.009058f, -13.741516f, -13.537101f, -13.242504f,
    -13.008029f, -12.860731f, -12.457915f, -12.053934f, -12.033934f, -12.013934f,
    -11.993934f, -11.973934f, -11.252472f, -10.590089f, -10.570089f, -10.389724f,
    -10.164267f, -10.013963f, -9.968597f, -9.929899f, -9.870572f, -9.778883f,
    -9.693991f, -9.599686f, -9.497595f, -9.392905f, -9.292866f, -9.197775f,
    -9.111351f, -9.028863f, -8.925111f, -8.815446f, -8.703925f, -8.587965f,
    -8.450235f, -8.357113f, -8.253048f,
};

float linear_to_srgb_code(float lin) noexcept {   // display-linear -> 8-bit code, continuous
    const float x = std::clamp(lin, 0.0f, 1.0f);
    const float v = x <= 0.0031308f ? x * 12.92f : 1.055f * std::pow(x, 1.0f / 2.4f) - 0.055f;
    return v * 255.0f;
}

float shadow_scene_at(float code) noexcept {      // code in [0, kShadowKnee]
    if (code <= 0.0f) return 0.0f;
    if (code < 1.0f) return code * std::exp2(kShadowLog2Scene[1]);
    const float knee = std::log2(inverse_bt1886(srgb_to_linear(float(kShadowKnee) / 255.0f)));
    const int i = std::min(int(code), kShadowKnee - 1);
    const float t = code - float(i);
    const float a = kShadowLog2Scene[std::size_t(i)];
    const float b = i + 1 < kShadowKnee ? kShadowLog2Scene[std::size_t(i + 1)] : knee;
    return std::exp2(a + (b - a) * t);
}

float inverse_bt1886_shadows(float display) noexcept {
    // Branch on the display value of the knee code, not a re-encoded code, so
    // code 40 and above are BT.1886 bit for bit.
    static const float knee_display = srgb_to_linear(float(kShadowKnee) / 255.0f);
    if (display >= knee_display) return inverse_bt1886(display);
    return shadow_scene_at(std::min(linear_to_srgb_code(display), float(kShadowKnee)));
}

float forward_bt1886_shadows(float x) noexcept {
    const float knee_scene = shadow_scene_at(float(kShadowKnee));
    if (x >= knee_scene) return forward_bt1886(x);
    float lo = 0.0f, hi = float(kShadowKnee);   // shadow_scene_at is increasing in the code
    for (int k = 0; k < 40; ++k) {
        const float mid = 0.5f * (lo + hi);
        (shadow_scene_at(mid) < x ? lo : hi) = mid;
    }
    return srgb_to_linear(0.5f * (lo + hi) / 255.0f);
}

// A dense monotone table of (display, scene) over 22 stops of exposure, read
// by bisection and linear interpolation. Every curve above is non-decreasing.
struct InverseTable {
    static constexpr int kN = 8001;
    static constexpr double kLo = -16.0, kHi = 6.0;
    std::array<float, kN> x{}, y{};

    explicit InverseTable(SourceCurve c) {
        for (int i = 0; i < kN; ++i) {
            x[i] = static_cast<float>(std::exp2(kLo + (kHi - kLo) * i / (kN - 1)));
            y[i] = source_curve_forward(c, x[i]);
        }
        for (int i = 1; i < kN; ++i) y[i] = std::max(y[i], y[i - 1]);   // float noise never breaks the order
    }

    float at(float display) const noexcept {
        const float v = std::clamp(display, 0.0f, 0.995f);
        const auto it = std::lower_bound(y.begin(), y.end(), v);
        if (it == y.begin()) return 0.0f;
        const auto i = static_cast<int>(it - y.begin());
        if (it == y.end()) return x[kN - 1];
        const float y0 = y[i - 1], y1 = y[i];
        const float t = y1 > y0 ? (v - y0) / (y1 - y0) : 0.0f;
        return x[i - 1] + (x[i] - x[i - 1]) * t;
    }
};

const InverseTable& table(SourceCurve c) {
    static const InverseTable hable(SourceCurve::Hable), agx(SourceCurve::Agx), camera(SourceCurve::CameraLog),
        clip(SourceCurve::Clip);
    switch (c) {
        case SourceCurve::Hable: return hable;
        case SourceCurve::Agx: return agx;
        case SourceCurve::CameraLog: return camera;
        default: return clip;
    }
}

std::vector<float> build_params(SourceCurve c, bool own_codes = false) {
    std::vector<float> p(1 + kSourceCurveKnots, 0.0f);
    const bool video_codes = own_codes && reads_video_codes(c);
    for (int code = 0; code < kSourceCurveKnots; ++code) {
        const float display = srgb_to_linear(static_cast<float>(code) / 255.0f);
        // 24 Nov 2026: an own code read as the BT.709 video code it is (the light the video path's canonicalize_sdr
        // "rec709" gives it); the baseline it corrects is still the ACES inverse of the sRGB reading.
        const float read = video_codes ? bt709_inverse_oetf(static_cast<float>(code) / 255.0f) : display;
        const float want = source_curve_inverse(c, read);
        const float have = inverse_aces_approx(display);
        // Both inverses are 0 at code 0; the ratio there is a convention, and
        // the one that keeps the knot line flat into black is the code-1 value.
        p[1 + code] = (want > 0.0f && have > 0.0f) ? std::log2(want / have) : 0.0f;
    }
    p[1] = p[2];
    return p;
}

}  // namespace

// The shoulder's hue (source_curve.hpp): rows 21b and 21c.
float shoulder_video_code(float sdr_value, bool own_codes) noexcept {
    const float v = std::clamp(sdr_value, 0.0f, 1.0f);
    const float read = own_codes ? bt709_inverse_oetf(v) : srgb_to_linear(v);
    return bt709_oetf(std::clamp(read, 0.0f, 0.995f));
}

namespace {
// OKLab from and to linear Rec.709 (tools/row21c_hue_full.py has the same numbers).
void oklab_from_rec709(const float v[3], float q[3]) noexcept {
    const float l = std::cbrt(0.4122214708f * v[0] + 0.5363325363f * v[1] + 0.0514459929f * v[2]);
    const float m = std::cbrt(0.2119034982f * v[0] + 0.6806995451f * v[1] + 0.1073969566f * v[2]);
    const float s = std::cbrt(0.0883024619f * v[0] + 0.2817188376f * v[1] + 0.6299787005f * v[2]);
    q[0] = 0.2104542553f * l + 0.7936177850f * m - 0.0040720468f * s;
    q[1] = 1.9779984951f * l - 2.4285922050f * m + 0.4505937099f * s;
    q[2] = 0.0259040371f * l + 0.7827717662f * m - 0.8086757660f * s;
}

void rec709_from_oklab(const float q[3], float v[3]) noexcept {
    float l = q[0] + 0.3963377774f * q[1] + 0.2158037573f * q[2];
    float m = q[0] - 0.1055613458f * q[1] - 0.0638541728f * q[2];
    float s = q[0] - 0.0894841775f * q[1] - 1.2914855480f * q[2];
    l = l * l * l, m = m * m * m, s = s * s * s;
    v[0] = 4.0767416621f * l - 3.3077115913f * m + 0.2309699292f * s;
    v[1] = -1.2684380046f * l + 2.6097574011f * m - 0.3413193965f * s;
    v[2] = -0.0041960863f * l - 0.7034186147f * m + 1.7076147010f * s;
}

float rec709_luminance(const float v[3]) noexcept { return 0.2126f * v[0] + 0.7152f * v[1] + 0.0722f * v[2]; }
}  // namespace

void shoulder_hue_keep(const float code[3], float v[3]) noexcept {
    const float top = std::max({code[0], code[1], code[2]});
    if (!(top > kShoulderKneeCode)) return;                 // at or below the knee: unchanged to the bit
    if (code[0] == code[1] && code[1] == code[2]) return;   // a grey has no hue to keep: unchanged to the bit
    const float y = rec709_luminance(v);
    if (!(y > 0.0f)) return;
    float plain[3];   // without the shoulder's lift: plain BT.1886, the SDR's own colour
    for (int c = 0; c < 3; ++c) plain[c] = v[c] * std::exp2(-shoulder_log2(code[c]));
    const float y_plain = rec709_luminance(plain);
    if (!(y_plain > 0.0f)) return;
    float lifted[3];  // both at luminance 1, so only their colour differs
    for (int c = 0; c < 3; ++c) plain[c] /= y_plain, lifted[c] = v[c] / y;
    float p[3], q[3];
    oklab_from_rec709(plain, p);
    oklab_from_rec709(lifted, q);
    const float chroma = std::hypot(p[1], p[2]);
    const float extra = std::max(std::hypot(q[1], q[2]) - chroma, 0.0f);
    const float gain = 1.0f + kShoulderExtraChroma * extra / std::max(chroma, 1e-6f);
    p[1] *= gain, p[2] *= gain;
    float w[3];
    rec709_from_oklab(p, w);
    for (float& c : w) c = std::max(c, 0.0f);   // the added strength can leave Rec.709
    const float y_rule = rec709_luminance(w);
    if (!(y_rule > 0.0f)) return;
    for (int c = 0; c < 3; ++c) v[c] = w[c] * (y / y_rule);
}

void shoulder_hue_keep_light(const float sdr[3], ShoulderHueKeep keep, double light[3]) noexcept {
    if (!keep.on) return;
    const float code[3] = {shoulder_video_code(sdr[0], keep.own_codes), shoulder_video_code(sdr[1], keep.own_codes),
                           shoulder_video_code(sdr[2], keep.own_codes)};
    // At or below the knee, and on a grey: the light as it is, to the bit.
    if (!(std::max({code[0], code[1], code[2]}) > kShoulderKneeCode)) return;
    if (code[0] == code[1] && code[1] == code[2]) return;
    float v[3] = {float(light[0]), float(light[1]), float(light[2])};
    shoulder_hue_keep(code, v);
    for (int c = 0; c < 3; ++c) light[c] = double(v[c]);
}

std::string_view source_curve_id(SourceCurve c) noexcept {
    switch (c) {
        case SourceCurve::Aces: return "aces";
        case SourceCurve::Hable: return "hable";
        case SourceCurve::Agx: return "agx";
        case SourceCurve::CameraLog: return "camera_log";
        case SourceCurve::Clip: return "clip";
        case SourceCurve::Bt1886: return "bt1886";
        case SourceCurve::Bt1886Shadows: return "bt1886_shadows";
        case SourceCurve::Bt1886Shoulder: return "bt1886_shoulder";
        case SourceCurve::Reinhard: return "reinhard";
        case SourceCurve::Aces2Sdr: return "aces2_sdr";
        default: return "unknown";
    }
}

std::optional<SourceCurve> parse_source_curve(std::string_view id) noexcept {
    for (SourceCurve c : kAll)
        if (source_curve_id(c) == id) return c;
    return std::nullopt;
}

std::span<const SourceCurve> all_source_curves() noexcept { return kAll; }

std::string_view source_curve_label(SourceCurve c) noexcept {
    switch (c) {
        case SourceCurve::Aces: return "ACES";
        case SourceCurve::Hable: return "Filmic";
        case SourceCurve::Agx: return "AgX";
        case SourceCurve::CameraLog: return "Camera log";
        // 1.3.1 (25 Nov 2026): "sRGB", was "Rec.709". Its inverse is the display light itself, so on a shot's own
        // codes it is the sRGB reading exactly (and its anchor target too): the Source to choose when the SDR is
        // read as sRGB, as Nuke's sRGB Encoded Rec.709 reads it. The id stays "clip" for saved projects.
        case SourceCurve::Clip: return "sRGB";
        case SourceCurve::Bt1886: return "BT.1886";
        case SourceCurve::Bt1886Shadows: return "BT.1886 shadows";
        case SourceCurve::Bt1886Shoulder: return "BT.1886 shoulder";
        case SourceCurve::Reinhard: return "Reinhard";
        case SourceCurve::Aces2Sdr: return "ACES 2 (SDR 100 nits, Experimental)";   // audit M5, 11 Dec 2026
        default: return "Unknown";
    }
}

std::string_view source_curve_detail(SourceCurve c) noexcept {
    switch (c) {
        case SourceCurve::Aces: return "Narkowicz";
        case SourceCurve::Hable: return "Hable";
        case SourceCurve::Agx: return "sigmoid";
        case SourceCurve::CameraLog: return "log to 709";
        case SourceCurve::Clip: return "plain clip; lines up with an SDR read as sRGB";
        case SourceCurve::Bt1886: return "display 2.4";
        case SourceCurve::Bt1886Shadows: return "BT.1886, measured real-SDR blacks below code 40";
        case SourceCurve::Bt1886Shoulder: return "BT.1886, an ACES-style highlight shoulder rolled out above code 165 (+2 stops at white)";
        case SourceCurve::Reinhard: return "x (1 + x / 11.2\u00b2) / (1 + x), inverted exactly";
        case SourceCurve::Aces2Sdr: return "the ACES 2.0 SDR 100-nit view (Rec.709), its neutral axis inverted with OpenColorIO and applied to each channel (Experimental: saturated highlights come out far brighter, and shifted in hue, than OpenColorIO's full inverse gives)";
        default: return "ACES, as before";
    }
}

float source_curve_forward(SourceCurve c, float x) noexcept {
    switch (c) {
        case SourceCurve::Hable: return forward_hable(x);
        case SourceCurve::Agx: return forward_agx(x);
        case SourceCurve::CameraLog: return forward_camera_log(x);
        case SourceCurve::Clip: return forward_clip(x);
        case SourceCurve::Bt1886: return forward_bt1886(x);
        case SourceCurve::Bt1886Shadows: return forward_bt1886_shadows(x);
        case SourceCurve::Bt1886Shoulder: return forward_bt1886_shoulder(x);
        case SourceCurve::Reinhard: return forward_reinhard(x);
        case SourceCurve::Aces2Sdr: return forward_video_table(*video_table(c), x);
        default: return forward_aces(x);
    }
}

float source_curve_inverse(SourceCurve c, float display) noexcept {
    switch (c) {
        case SourceCurve::Unknown:
        case SourceCurve::Aces: return inverse_aces_approx(display);
        case SourceCurve::Bt1886: return inverse_bt1886(display);
        case SourceCurve::Bt1886Shadows: return inverse_bt1886_shadows(display);
        case SourceCurve::Bt1886Shoulder: return inverse_bt1886_shoulder(display);
        case SourceCurve::Reinhard: return inverse_reinhard(display);
        case SourceCurve::Aces2Sdr: return inverse_video_table(*video_table(c), display);
        default: return table(c).at(display);
    }
}

bool reads_video_codes(SourceCurve c) noexcept {
    return c == SourceCurve::Bt1886 || c == SourceCurve::Bt1886Shadows || c == SourceCurve::Bt1886Shoulder ||
           c == SourceCurve::Aces2Sdr;
}

std::span<const float> source_curve_params(SourceCurve c, bool own_codes) {
    if (own_codes && reads_video_codes(c)) {   // 24 Nov 2026: own codes as video codes (source_curve.hpp)
        static const std::vector<float> bt1886_own = build_params(SourceCurve::Bt1886, true),
                                        bt1886_shadows_own = build_params(SourceCurve::Bt1886Shadows, true),
                                        bt1886_shoulder_own = build_params(SourceCurve::Bt1886Shoulder, true),
                                        aces2_own = build_params(SourceCurve::Aces2Sdr, true);
        switch (c) {
            case SourceCurve::Bt1886: return bt1886_own;
            case SourceCurve::Bt1886Shadows: return bt1886_shadows_own;
            case SourceCurve::Aces2Sdr: return aces2_own;
            default: return bt1886_shoulder_own;
        }
    }
    static const std::vector<float> none;
    static const std::vector<float> hable = build_params(SourceCurve::Hable), agx = build_params(SourceCurve::Agx),
                                    camera = build_params(SourceCurve::CameraLog), clip = build_params(SourceCurve::Clip),
                                    bt1886 = build_params(SourceCurve::Bt1886),
                                    bt1886_shadows = build_params(SourceCurve::Bt1886Shadows),
                                    bt1886_shoulder = build_params(SourceCurve::Bt1886Shoulder),
                                    reinhard = build_params(SourceCurve::Reinhard),
                                    aces2 = build_params(SourceCurve::Aces2Sdr);
    switch (c) {
        case SourceCurve::Hable: return hable;
        case SourceCurve::Agx: return agx;
        case SourceCurve::CameraLog: return camera;
        case SourceCurve::Clip: return clip;
        case SourceCurve::Bt1886: return bt1886;
        case SourceCurve::Bt1886Shadows: return bt1886_shadows;
        case SourceCurve::Bt1886Shoulder: return bt1886_shoulder;
        case SourceCurve::Reinhard: return reinhard;
        case SourceCurve::Aces2Sdr: return aces2;
        default: return none;
    }
}

std::vector<float> effective_curve_params(std::span<const float> model_params, SourceCurve source, bool own_codes) {
    const std::span<const float> src = source_curve_params(source, own_codes);
    if (src.empty()) return std::vector<float>(model_params.begin(), model_params.end());
    std::vector<float> out(src.begin(), src.end());
    if (model_params.size() < 3) return out;   // no CurveHead: the source alone
    // The model's knots, resampled at the source's codes, add in log2.
    out[0] += model_params[0];
    const int knots = kSourceCurveKnots;
    for (int i = 0; i < knots; ++i)
        out[1 + i] += curve_correction_log2(static_cast<float>(i) / (knots - 1), model_params) - model_params[0];
    return out;
}

SourceCurveSuggestion suggest_source_curve(bool movie, std::string_view transfer, std::string_view still_tag,
                                           std::string_view still_profile, std::optional<int> cicp_transfer) {
    SourceCurveSuggestion s;
    const auto lower = [](std::string_view v) {
        std::string out(v);
        for (char& ch : out) ch = char(std::tolower(static_cast<unsigned char>(ch)));
        return out;
    };
    const std::string video_why =
        " BT.1886 shoulder reads it as a BT.1886 display shows video and rolls out the highlight compression most "
        "video looks apply. If the SDR was an ACES 2.0 render, choose ACES; tags cannot tell.";
    if (movie) {
        const std::string t = lower(transfer);
        if (t == "smpte2084" || t == "arib-std-b67") {
            s.hdr = true;
            s.reason = t == "smpte2084" ? "The movie is tagged PQ (SMPTE ST 2084): it is already HDR, not an SDR source."
                                        : "The movie is tagged HLG (ARIB STD-B67): it is already HDR, not an SDR source.";
            return s;
        }
        if (t == "iec61966-2-1") {
            s.curve = SourceCurve::Clip;
            s.reason = "The movie is tagged sRGB (IEC 61966-2-1): sRGB, plain clip reads it as sRGB.";
            return s;
        }
        if (t == "bt709" || t == "smpte170m" || t == "bt470bg" || t == "smpte240m" || t == "bt2020-10" || t == "bt2020-12") {
            s.reason = "The movie is tagged " + std::string(transfer) + " video." + video_why;
            return s;
        }
        if (t == "gamma22" || t == "gamma28") {
            s.reason = "The movie is tagged " + std::string(transfer) + " (a display gamma); BT.1886 is the nearest video "
                       "decode." + video_why;
            return s;
        }
        s.reason = t.empty() || t == "unknown" ? "The movie reports no transfer: read as video." + video_why
                                               : "The movie's transfer (" + std::string(transfer) + ") is not one RUDRA "
                                                 "knows: read as video." + video_why;
        return s;
    }
    const std::string tag = lower(still_tag), profile = lower(still_profile);
    // 1.5 (PR #109 review): a PNG's cICP says its transfer (H.273): 16 PQ and 18 HLG are HDR, 13 is sRGB.
    if (tag == "cicp") {
        // Older callers supplied the code in the description. Prefer the parsed metadata.
        if (!cicp_transfer) {
            const auto at = profile.find("transfer ");
            if (at != std::string::npos) cicp_transfer = std::atoi(profile.c_str() + at + 9);
        }
        const int tc = cicp_transfer.value_or(-1);
        if (tc == 16 || tc == 18) {
            s.hdr = true;
            s.reason = tc == 16 ? "The still's cICP says PQ (SMPTE ST 2084): it is already HDR, not an SDR source."
                                : "The still's cICP says HLG (ARIB STD-B67): it is already HDR, not an SDR source.";
            return s;
        }
        if (tc == 13) {
            s.curve = SourceCurve::Clip;
            s.reason = "The still's cICP says sRGB (IEC 61966-2-1): sRGB, plain clip reads it as sRGB.";
            return s;
        }
        if (tc == 1 || tc == 6 || tc == 7 || tc == 14 || tc == 15) {
            s.reason = "The still's cICP says SDR video transfer." + video_why;
            return s;
        }
    }
    // Display P3 (Apple's profile) uses the sRGB transfer with P3 primaries (PR #109 review); DCI-P3 and P3-D65
    // video stay video.
    if (tag == "srgb" || profile.find("srgb") != std::string::npos || profile.find("display p3") != std::string::npos) {
        s.curve = SourceCurve::Clip;
        s.reason = "The still says sRGB" + std::string(still_profile.empty() ? "" : " (" + std::string(still_profile) + ")") +
                   ": sRGB, plain clip reads it as sRGB. Frames exported from a video grade are video: then choose "
                   "BT.1886 shoulder.";
        return s;
    }
    s.reason = tag.empty() ? "The frames carry no colour tag: read as video frames, the usual source of a sequence." + video_why
                           : "The frames' colour tag (" + std::string(still_tag) + ") says nothing about the transfer: read "
                             "as video frames." + video_why;
    return s;
}

}  // namespace rudra
