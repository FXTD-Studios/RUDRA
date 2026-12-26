#pragma once
// The source curve (roadmap 3.1): the tone curve the artist says made the SDR.
// The baseline becomes the analytic inverse of that curve instead of the ACES
// inverse every checkpoint assumed. Expressed as the CurveHead's own output, a
// per-code log2 correction over the ACES inverse (baseline.hpp
// curve_correction_log2), one knot per 8-bit code, so the composite, the
// shader, master, measure and the parity probes carry it without a new path.
// Unknown is the ACES inverse unchanged: bit-identical to every master so far.
//
// BT.1886 (13 Oct 2026) is not a render curve: it is how a display shows SDR
// video, code^2.4 with 100 % at diffuse white (ITU-R BT.1886 at zero black,
// placed per BT.2408), the code being the BT.709 video's: RUDRA reads video
// through the inverse BT.709 OETF, which this undoes. On real SDR (Meridian,
// HDRTV1K) it measured far above the ACES inverse (release row R3,
// docs/RESULTS.md), and the app's sessions start on it. The app holds a shot's
// own codes (a still; a movie's frame through PNG): source_curve_params' own_codes
// reads them as video codes, code^2.4 (24 Nov 2026; before, they came out 0.36
// stop dark at code 128 and 2.7 at code 26).
//
// The forward curves are pipeline/sdr_render.py's, the ones the corpus was
// rendered with (tests/test_core.cpp pins the port); the inverses are numeric
// on a dense table in log2 exposure, built once per process.

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace rudra {

// BT.1886 shadows (14 Oct 2026, opt-in) is BT.1886 from SDR code 40 up and,
// below it, the median HDR the real Netflix Open Content trims hold per code
// (docs/ai/SHADOW_CORRECTION_RESULT.md): real masters keep blacks well above
// code^2.4. Appended last so every stored id and index keeps its meaning.
//
// BT.1886 shoulder (1.3.1, 25 Nov 2026, opt-in) is BT.1886 up to SDR code 165 and, above it, the highlight
// shoulder an ACES-style render put on the video rolled back out: log2 scene gains kShoulderStops x t^3,
// t = (code - 165) / 90, +2 stops at white. Fitted to what the learned ACES 2.0 master adds over the analytic
// BT.1886 one on two shots (04 welder: +0.23 stop at code 200, +1.72 at 242; 02 sunrise: +0.11, +0.48): the
// model scales it to the content, this is one curve between them. Appended last, as BT.1886 shadows.
//
// Reinhard (1.5, 2 Dec 2026): the training pairs' Reinhard, x (1 + x / W^2) / (1 + x) with W = 11.2 (the white the Step 16
// study chose on the training pairs, configs/experiments/step16_source_curve_1_5.json), inverted exactly (a quadratic).
// Appended last, as the others.
//
// ACES 2 (1.5, 5 Dec 2026, configs/experiments/source_menu_curves_1_5.json): the ACES 2.0 SDR 100-nit (Rec.709) view, a
// table of 256 values, one per 8-bit video code: the neutral axis of OpenColorIO's own inverse of the view
// (tools/source_menu_tables_1_5.py, source_curve_tables_1_5.inc), applied per channel like every entry. Its SDR is
// BT.1886 video, so it reads own codes as video codes. Appended last; Aces (the Narkowicz fit) stays as it was. ACES 1
// and BT.2390 were built the same way and failed the registration's Meridian gate (result_2026_12_05): not added.
enum class SourceCurve : std::uint8_t { Unknown, Aces, Hable, Agx, CameraLog, Clip, Bt1886, Bt1886Shadows, Bt1886Shoulder, Reinhard,
                                        Aces2Sdr };
inline constexpr float kReinhardWhite = 11.2f;
inline constexpr float kShoulderKneeCode = 165.0f / 255.0f, kShoulderStops = 2.0f;

inline constexpr int kSourceCurveKnots = 256;   // one knot per 8-bit code

// The id in params(), the sidecar and the CLI: unknown, aces, hable, agx,
// camera_log, clip, bt1886, bt1886_shadows, bt1886_shoulder, reinhard, aces2_sdr.
// Round-trips through parse_source_curve.
std::string_view source_curve_id(SourceCurve c) noexcept;
std::optional<SourceCurve> parse_source_curve(std::string_view id) noexcept;
// Every curve, in the order the picker shows them.
std::span<const SourceCurve> all_source_curves() noexcept;
// The picker's label and sub-label.
std::string_view source_curve_label(SourceCurve c) noexcept;
std::string_view source_curve_detail(SourceCurve c) noexcept;

// pipeline/sdr_render.py curve_<name>: scene-linear (diffuse white 1.0) ->
// display-linear [0, 1]. Unknown is ACES. BT.1886 is the display's decode
// run backwards: display-linear = inverse BT.709 OETF of scene^(1/2.4), so
// that its inverse of a video's code is code^2.4.
float source_curve_forward(SourceCurve c, float scene_linear) noexcept;

// Its inverse: display-linear (clamped to 0.995, as inverse_aces_approx) ->
// scene-linear. Unknown and Aces are inverse_aces_approx exactly; BT.1886 is
// bt709_oetf(display)^2.4 exactly (no table). BT.1886 shadows is BT.1886 at
// and above code 40 and its measured table below (log2-linear between codes).
float source_curve_inverse(SourceCurve c, float display_linear) noexcept;

// The correction over the ACES inverse: [exposure 0, then kSourceCurveKnots
// values of log2(inverse_c / inverse_aces) at codes 0..255]. Empty for
// Unknown and Aces. Built once, then a view into a static table.
//
// 24 Nov 2026: `own_codes` is true when the SDR holds the source's own code values: a still (PNG, TIFF, JPEG,
// DPX...), and a movie as the app reads it (a frame through ffmpeg to PNG, then decoded as a still). Only the
// command-line video path re-encodes a movie's BT.709 light as sRGB codes (canonicalize_sdr "rec709"). BT.1886 and
// BT.1886 shadows say the SDR is video on a BT.1886 display, so own codes are video codes: with `own_codes` they
// read each code as the BT.709 code it is, and BT.1886 gives code^2.4 as on the video path. Before, own codes went
// through the sRGB decode and then the BT.709 OETF: 0.36 stop dark at code 128, 1.3 at 51, 2.8 at 26 (09V's frames:
// 1.95 stops at the median, 3.6 in the darkest 5 %). The other curves are unchanged by it.
std::span<const float> source_curve_params(SourceCurve c, bool own_codes = false);
// BT.1886, BT.1886 shadows, BT.1886 shoulder and ACES 2: the curves that read own codes as video codes.
bool reads_video_codes(SourceCurve c) noexcept;

// 1.5 rows 21b and 21c: the BT.1886 shoulder with its hue kept. shoulder_video_code: the BT.709 video code a BT.1886
// entry reads an SDR value as (the shoulder's own reading: own codes as video codes, else the BT.709 OETF of the sRGB
// light, display clamped to 0.995). shoulder_hue_keep: one pixel's three baseline values (any linear light, in the SDR's
// own primaries) from its three video codes.
// 1.5.2, row 21c (configs/experiments/row21c_hue_full_1_5_2.json, passed 26 Dec 2026; tools/row21c_hue_full.py rule):
// the pixel takes the OKLab hue of plain BT.1886 (the SDR's own) and its colour strength plus kShoulderExtraChroma of
// what the shoulder adds, at the shoulder's own Rec.709 luminance. No change at or below the knee, or on a grey.
// Row 21b (1.5.0 and 1.5.1) went half of the way and left hue 0-50 degrees alone as skin, which also left sunsets, sand
// and fire turning pink.
inline constexpr float kShoulderExtraChroma = 0.25f;
// What baseline.hpp corrected_baseline needs to apply it to a whole frame.
struct ShoulderHueKeep {
    bool on = false;
    bool own_codes = false;   // the SDR holds video codes (source_curve_params' own_codes), else sRGB codes of BT.709 light
};
float shoulder_video_code(float sdr_value, bool own_codes) noexcept;
void shoulder_hue_keep(const float video_code[3], float value[3]) noexcept;
// The same on the SDR's light as the master's anchor and colour carry, and the viewer's anchor, read it (three SDR values,
// each one's light through the curve). Until 1.5.2 they read each channel on its own, so the carry put the shoulder's hue
// back into every master after the baseline had kept the SDR's. No change when `keep.on` is false.
void shoulder_hue_keep_light(const float sdr[3], ShoulderHueKeep keep, double light[3]) noexcept;

// What the composite feeds corrected_baseline: the model's own curve params
// (FrameScalars.curve_params, the CurveHead if it has one) plus the source's,
// summed in log2 after resampling the model's knots to the source's. Returns
// the model's params unchanged when the source adds nothing, so a frame with
// Unknown is the same bytes as before 3.1.
std::vector<float> effective_curve_params(std::span<const float> model_params, SourceCurve source, bool own_codes = false);

// 1.5 Step 5 (28 Nov 2026): the Source curve a file's own tags point to, and why, for the Source panel to suggest.
// Tags cannot tell how a grade was made (an ACES 2.0 render and a camera LUT both come out as BT.709 video), so
// this reads only what they can say: the transfer a movie reports, and a still's colour tag. Video, tagged or not,
// gets kSuggestedVideoCurve: on FXTD's camera frames graded in five everyday looks (tools/shoulder_rule_study.py,
// reports/shoulder_rule_1_5_camera.md) BT.1886 shoulder beat plain BT.1886 on four of them (mean 0.331 against
// 0.371 stop on 79 held-out shot-looks), and a rule reading the SDR's codes to choose per shot did not beat it.
// A still that says sRGB gets Clip (sRGB, plain clip); PQ and HLG are flagged as HDR, not SDR.
inline constexpr SourceCurve kSuggestedVideoCurve = SourceCurve::Bt1886Shoulder;
struct SourceCurveSuggestion {
    SourceCurve curve = kSuggestedVideoCurve;
    bool hdr = false;     // the source says it is already HDR (PQ or HLG): not an SDR source
    std::string reason;   // one sentence for the Source panel
};
// movie: a video file (transfer = its color_transfer tag, "" when not reported); otherwise a still or a frame
// sequence (still_tag = StillColour::tag: "icc", "cicp", "srgb", "chrm" or ""; still_profile = the ICC description).
SourceCurveSuggestion suggest_source_curve(bool movie, std::string_view transfer, std::string_view still_tag = {},
                                           std::string_view still_profile = {}, std::optional<int> cicp_transfer = {});

}  // namespace rudra
