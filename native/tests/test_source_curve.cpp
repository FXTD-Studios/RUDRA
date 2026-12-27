// Roadmap 3.1: the source curve. The forward curves are pipeline/sdr_render.py's
// (values pinned here were printed by that module), the inverses round-trip,
// and the per-code correction reproduces each inverse through the CurveHead
// path so the composite, the shader and the masters carry it unchanged.

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

#include "rudra/core/baseline.hpp"
#include "rudra/core/composite.hpp"
#include "rudra/core/curve_strip.hpp"
#include "rudra/core/source_curve.hpp"
#include "rudra/engine/session.hpp"

using namespace rudra;

namespace {

// pipeline/sdr_render.py, float32: curve_<name>(x) at x = 0.18, 1.0, 4.0.
struct Pin {
    SourceCurve curve;
    float x, y;
};
constexpr Pin kPins[] = {
    {SourceCurve::Aces, 0.18f, 0.26689893f},   {SourceCurve::Aces, 1.0f, 0.80379742f},  {SourceCurve::Aces, 4.0f, 0.97341704f},
    {SourceCurve::Hable, 0.18f, 0.12833844f},  {SourceCurve::Hable, 1.0f, 0.49291864f}, {SourceCurve::Hable, 4.0f, 0.91803002f},
    {SourceCurve::Agx, 0.18f, 0.24004444f},    {SourceCurve::Agx, 1.0f, 0.68272805f},   {SourceCurve::Agx, 4.0f, 0.91022730f},
    {SourceCurve::CameraLog, 0.18f, 0.18946457f}, {SourceCurve::CameraLog, 1.0f, 0.57168305f}, {SourceCurve::CameraLog, 4.0f, 0.83722943f},
    {SourceCurve::Clip, 0.18f, 0.18f},         {SourceCurve::Clip, 1.0f, 1.0f},         {SourceCurve::Clip, 4.0f, 1.0f},
    // Not the pipeline's: BT.1886 is the display decode run backwards, the
    // inverse BT.709 OETF of x^(1/2.4) (13 Oct 2026).
    {SourceCurve::Bt1886, 0.18f, 0.24952626f}, {SourceCurve::Bt1886, 1.0f, 1.0f},       {SourceCurve::Bt1886, 4.0f, 1.0f},
};

}  // namespace

TEST(SourceCurve, IdsRoundTrip) {
    for (SourceCurve c : all_source_curves()) EXPECT_EQ(parse_source_curve(source_curve_id(c)), c);
    EXPECT_FALSE(parse_source_curve("narkowicz"));
    EXPECT_EQ(all_source_curves().size(), 11u);   // 1.5: Reinhard; ACES 2 (5 Dec 2026)
    EXPECT_EQ(source_curve_id(SourceCurve::Bt1886), "bt1886");
    EXPECT_EQ(source_curve_id(SourceCurve::Bt1886Shadows), "bt1886_shadows");
    // Appended last: every stored enum value keeps its meaning.
    EXPECT_EQ(int(SourceCurve::Bt1886), 6);
    EXPECT_EQ(int(SourceCurve::Bt1886Shadows), 7);
    EXPECT_EQ(int(SourceCurve::Bt1886Shoulder), 8);   // appended: stored indices keep their meaning
    EXPECT_EQ(source_curve_id(SourceCurve::Bt1886Shoulder), "bt1886_shoulder");
}

// 14 Oct 2026: BT.1886 shadows is BT.1886 from code 40 up, brighter below it,
// rising at every code, and the measured table at the codes it was fitted at.
TEST(SourceCurve, Bt1886ShadowsIsBt1886AboveTheKneeAndLiftedBelow) {
    const auto at = [](SourceCurve c, int code) { return source_curve_inverse(c, srgb_to_linear(float(code) / 255.0f)); };
    for (int code = 40; code < 256; ++code)
        EXPECT_EQ(at(SourceCurve::Bt1886Shadows, code), at(SourceCurve::Bt1886, code)) << code;
    for (int code = 1; code < 40; ++code) {
        EXPECT_GT(at(SourceCurve::Bt1886Shadows, code), at(SourceCurve::Bt1886, code)) << code;
        EXPECT_GT(at(SourceCurve::Bt1886Shadows, code + 1), at(SourceCurve::Bt1886Shadows, code)) << code;
    }
    EXPECT_EQ(at(SourceCurve::Bt1886Shadows, 0), 0.0f);
    // Pinned from tools/shadow_correction_eval.py (fit_v3.json): code 1, 20, 39 in log2 scene.
    EXPECT_NEAR(std::log2(at(SourceCurve::Bt1886Shadows, 1)), -14.685428f, 2e-3f);
    EXPECT_NEAR(std::log2(at(SourceCurve::Bt1886Shadows, 20)), -10.013963f, 2e-3f);
    EXPECT_NEAR(std::log2(at(SourceCurve::Bt1886Shadows, 39)), -8.253048f, 2e-3f);
    // About 0.2 nits at code 20 against BT.1886's 0.05.
    EXPECT_NEAR(at(SourceCurve::Bt1886Shadows, 20) * 203.0f, 0.1964f, 2e-3f);
}

TEST(SourceCurve, ForwardMatchesThePipeline) {
    for (const Pin& p : kPins) EXPECT_NEAR(source_curve_forward(p.curve, p.x), p.y, 2e-5f) << source_curve_id(p.curve) << " " << p.x;
}

TEST(SourceCurve, InversesRoundTrip) {
    for (SourceCurve c : all_source_curves()) {
        for (int code = 1; code < 255; ++code) {
            const float display = srgb_to_linear(float(code) / 255.0f);
            const float scene = source_curve_inverse(c, display);
            // Within one 8-bit code of the display value that made it.
            EXPECT_NEAR(source_curve_forward(c, scene), std::min(display, 0.995f), 1.0f / 255.0f) << source_curve_id(c) << " code " << code;
        }
        EXPECT_GT(source_curve_inverse(c, 0.995f), source_curve_inverse(c, 0.5f));
    }
    // Unknown and ACES are inverse_aces_approx itself.
    for (float y : {0.0f, 0.1f, 0.5f, 0.9f, 1.0f}) {
        EXPECT_EQ(source_curve_inverse(SourceCurve::Unknown, y), inverse_aces_approx(y));
        EXPECT_EQ(source_curve_inverse(SourceCurve::Aces, y), inverse_aces_approx(y));
    }
}

TEST(SourceCurve, CorrectionReproducesTheInverseAtEveryCode) {
    for (SourceCurve c : all_source_curves()) {
        const auto params = source_curve_params(c);
        if (c == SourceCurve::Unknown || c == SourceCurve::Aces) {
            EXPECT_TRUE(params.empty());
            continue;
        }
        ASSERT_EQ(params.size(), 1u + kSourceCurveKnots);
        EXPECT_EQ(params[0], 0.0f);
        for (int code = 2; code < 256; ++code) {
            const float sdr = float(code) / 255.0f;
            const float want = source_curve_inverse(c, srgb_to_linear(sdr));
            const float got = inverse_aces_approx(srgb_to_linear(sdr)) * std::exp2(curve_correction_log2(sdr, params));
            EXPECT_NEAR(got, want, std::max(want * 2e-4f, 1e-6f)) << source_curve_id(c) << " code " << code;
        }
    }
}

TEST(SourceCurve, EffectiveParamsMergeWithTheCurveHead) {
    const std::vector<float> none{0.0f};
    EXPECT_EQ(effective_curve_params(none, SourceCurve::Unknown), none);
    EXPECT_EQ(effective_curve_params(none, SourceCurve::Aces), none);
    const std::vector<float> head{0.25f, 0.0f, 0.5f, 1.0f};   // exposure + 3 knots, a ramp
    EXPECT_EQ(effective_curve_params(head, SourceCurve::Unknown), head);
    const auto merged = effective_curve_params(head, SourceCurve::Hable);
    const auto hable = source_curve_params(SourceCurve::Hable);
    ASSERT_EQ(merged.size(), hable.size());
    EXPECT_FLOAT_EQ(merged[0], 0.25f);
    // The head's ramp reads 0 -> 1 over the codes; it adds to the source's knots.
    for (int code = 0; code < 256; ++code) {
        const float sdr = float(code) / 255.0f;
        EXPECT_NEAR(merged[1 + code], hable[1 + code] + sdr, 1e-5f) << code;
    }
    // Both directions of the merge agree with corrected_baseline's reading of the sum.
    const float sdr = 0.6f;
    const float sum = curve_correction_log2(sdr, merged);
    EXPECT_NEAR(sum, curve_correction_log2(sdr, hable) + curve_correction_log2(sdr, head), 2e-3f);
}

TEST(SourceCurve, CompositeUnknownIsBitIdentical) {
    FrameScalars scalars;
    CompositeParams a, b;
    b.source = SourceCurve::Unknown;
    EXPECT_EQ(baseline_curve_params(scalars, a, -1.0f), scalars.curve_params);
    EXPECT_EQ(baseline_curve_params(scalars, b, -1.0f), scalars.curve_params);
    CompositeParams h;
    h.source = SourceCurve::Hable;
    EXPECT_EQ(baseline_curve_params(scalars, h, -1.0f).size(), 1u + kSourceCurveKnots);
}

TEST(SourceCurve, SessionOwnsTheChoice) {
    Session s;
    const std::string before = s.params_json();
    // A session starts on BT.1886 shoulder (1.3.3; BT.1886 from 13 Oct 2026), and says so in params().
    EXPECT_EQ(s.grade.source, "bt1886_shoulder");
    EXPECT_NE(before.find("\"source_curve\":\"bt1886_shoulder\""), std::string::npos);
    EXPECT_EQ(s.composite_params().source, SourceCurve::Bt1886Shoulder);
    EXPECT_TRUE(Session::owns("source-hable"));
    EXPECT_FALSE(Session::owns("source-narkowicz"));
    EXPECT_TRUE(s.run("source-hable"));
    EXPECT_EQ(s.grade.source, "hable");
    EXPECT_EQ(s.composite_params().source, SourceCurve::Hable);
    EXPECT_NE(s.params_json().find("\"source_curve\":\"hable\""), std::string::npos);
    EXPECT_EQ(s.undo_depth(), 1u);
    s.set_source("hable");   // unchanged: no undo entry
    EXPECT_EQ(s.undo_depth(), 1u);
    s.set_source("not-a-curve");
    EXPECT_EQ(s.grade.source, "hable");
    s.undo();
    EXPECT_EQ(s.grade.source, "bt1886_shoulder");
    EXPECT_EQ(s.params_json(), before);
    s.redo();
    EXPECT_EQ(s.grade.source, "hable");
    // "unknown" is still the ACES inverse, left out of params() as before 3.1.
    s.set_source("unknown");
    EXPECT_EQ(s.composite_params().source, SourceCurve::Unknown);
    EXPECT_EQ(s.params_json().find("source_curve"), std::string::npos);
}

// ---- Roadmap 3.2: three-click calibration --------------------------------

TEST(Calibration, ExactAtTheAnchorsFlatOutsideLinearBetween) {
    const float ev = -1.0f;
    const std::vector<CalibrationPoint> pts = {{8, 0.3}, {118, 18.0}, {235, 400.0}};
    for (SourceCurve s : {SourceCurve::Unknown, SourceCurve::Hable}) {
        const auto p = calibration_params(pts, s, ev);
        ASSERT_EQ(p.size(), 1u + kSourceCurveKnots);
        EXPECT_EQ(p[0], 0.0f);
        for (const auto& a : pts)
            EXPECT_NEAR(source_code_nits(s, a.code, ev) * std::exp2(double(p[1 + a.code])), a.nits, a.nits * 1e-5)
                << source_curve_id(s) << " code " << a.code;
        // Flat outside the outer anchors, linear in log2 between.
        EXPECT_FLOAT_EQ(p[1 + 0], p[1 + 8]);
        EXPECT_FLOAT_EQ(p[1 + 255], p[1 + 235]);
        const float mid = (p[1 + 8] + p[1 + 118]) * 0.5f;
        EXPECT_NEAR(p[1 + 63], mid, 1e-5f);
        EXPECT_TRUE(calibration_is_monotone(pts, s, ev));
    }
}

TEST(Calibration, OneAnchorIsAnExposureShift) {
    const auto p = calibration_params(std::vector<CalibrationPoint>{{118, 36.0}}, SourceCurve::Aces, -1.0f);
    ASSERT_EQ(p.size(), 1u + kSourceCurveKnots);
    const float want = float(std::log2(36.0 / source_code_nits(SourceCurve::Aces, 118, -1.0f)));
    for (int code = 0; code < 256; ++code) EXPECT_NEAR(p[1 + code], want, 1e-6f) << code;
    EXPECT_NE(calibration_summary(std::vector<CalibrationPoint>{{118, 36.0}}, SourceCurve::Aces, -1.0f).find("1 anchor"),
              std::string::npos);
}

TEST(Calibration, UnusablePointsAreSkippedAndNonMonotoneRefused) {
    EXPECT_TRUE(calibration_params(std::vector<CalibrationPoint>{{118, 0.0}, {-1, 5.0}, {300, 5.0}}, SourceCurve::Aces, -1.0f).empty());
    EXPECT_EQ(calibration_summary(std::vector<CalibrationPoint>{{118, 0.0}}, SourceCurve::Aces, -1.0f), "");
    // A highlight darker than the grey: the curve would go down.
    const std::vector<CalibrationPoint> bad = {{118, 100.0}, {235, 10.0}};
    EXPECT_FALSE(calibration_is_monotone(bad, SourceCurve::Aces, -1.0f));
    EXPECT_EQ(calibration_summary(bad, SourceCurve::Aces, -1.0f).rfind("These anchors", 0), 0u);
    // The composite ignores a refused set and keeps the picker's curve.
    FrameScalars scalars;
    CompositeParams p;
    p.source = SourceCurve::Hable;
    p.calibration = bad;
    const auto hable = source_curve_params(SourceCurve::Hable);
    const auto got = baseline_curve_params(scalars, p, -1.0f);
    ASSERT_EQ(got.size(), hable.size());
    for (std::size_t i = 0; i < got.size(); ++i) EXPECT_EQ(got[i], hable[i]);
}

TEST(Calibration, SumsWithTheSourceAndTheHead) {
    const float ev = -1.0f;
    const std::vector<CalibrationPoint> pts = {{118, 60.0}};
    FrameScalars scalars;
    CompositeParams p;
    p.source = SourceCurve::Hable;
    p.calibration = pts;
    const auto got = baseline_curve_params(scalars, p, ev);
    const auto hable = source_curve_params(SourceCurve::Hable);
    const auto cal = calibration_params(pts, SourceCurve::Hable, ev);
    ASSERT_EQ(got.size(), hable.size());
    for (std::size_t i = 1; i < got.size(); ++i) EXPECT_NEAR(got[i], hable[i] + cal[i], 1e-6f) << i;
    // Through corrected_baseline the anchor lands on its nits.
    const float sdr = 118.0f / 255.0f;
    const double nits = inverse_aces_approx(srgb_to_linear(sdr)) * std::exp2(-double(ev)) * 203.0 *
                        std::exp2(double(curve_correction_log2(sdr, got)));
    EXPECT_NEAR(nits, 60.0, 60.0 * 1e-4);
    // No source, a CurveHead of 3 knots, one anchor: the head is resampled and the anchor still lands.
    scalars.curve_params = {0.1f, 0.0f, 0.2f, 0.4f};
    CompositeParams q;
    q.calibration = pts;
    const auto merged = baseline_curve_params(scalars, q, ev);
    ASSERT_EQ(merged.size(), 1u + kSourceCurveKnots);
    const double head_at = curve_correction_log2(sdr, scalars.curve_params);
    const double cal_at = calibration_params(pts, SourceCurve::Unknown, ev)[1 + 118];
    EXPECT_NEAR(curve_correction_log2(sdr, merged), head_at + cal_at, 2e-3);
}

TEST(Calibration, SessionOwnsTheAnchors) {
    Session s;
    const std::string before = s.params_json();
    s.set_calibration(1, 118, 18.0);
    EXPECT_EQ(s.undo_depth(), 1u);
    EXPECT_EQ(s.calibration_points().size(), 1u);
    EXPECT_NE(s.params_json().find("\"calibration\":[{\"code\":118,\"nits\":18}]"), std::string::npos);
    EXPECT_EQ(s.composite_params().calibration.size(), 1u);
    s.set_calibration(1, -1, 18.0);   // nothing changed: no undo entry
    EXPECT_EQ(s.undo_depth(), 1u);
    s.set_calibration(1, -1, 20.0);   // keeps the code
    EXPECT_EQ(s.calibration_points()[0].code, 118);
    EXPECT_EQ(s.calibration_points()[0].nits, 20.0);
    s.set_calibration(0, 8, 0.0);     // a code without nits: a slot, not a point
    EXPECT_EQ(s.calibration_points().size(), 1u);
    s.set_calibration(2, -1, 400.0);  // nits before any click: kept, but no point until a code lands
    EXPECT_EQ(s.calibration_points().size(), 1u);
    s.set_calibration(2, 235, 400.0);
    EXPECT_EQ(s.calibration_points().size(), 2u);
    s.clear_calibration();
    EXPECT_TRUE(s.calibration_points().empty());
    EXPECT_EQ(s.params_json(), before);
    s.undo();                         // back to the two points the clear took
    EXPECT_EQ(s.calibration_points().size(), 2u);
    s.clear_calibration();
    s.clear_calibration();            // already clear: no undo entry
    EXPECT_EQ(s.undo_depth(), 6u);
}

// 13 Oct 2026: BT.1886 is the display's decode of a BT.709 video -- a code's
// scene light is code^2.4, 100 % at diffuse white -- of the light RUDRA reads
// from that code (the inverse BT.709 OETF, canonicalize_sdr "rec709"), and its
// knots carry it through the composite's per-code correction over the ACES inverse.
TEST(SourceCurve, Bt1886IsTheDisplayDecode) {
    const auto inverse_oetf = [](float v) { return v < 0.081f ? v / 4.5f : std::pow((v + 0.099f) / 1.099f, 1.0f / 0.45f); };
    for (int code = 1; code < 254; ++code) {
        const float c = float(code) / 255.0f;
        EXPECT_NEAR(source_curve_inverse(SourceCurve::Bt1886, inverse_oetf(c)), std::pow(c, 2.4f),
                    std::max(std::pow(c, 2.4f) * 2e-5f, 1e-7f)) << code;
    }
    const auto p = source_curve_params(SourceCurve::Bt1886);
    ASSERT_EQ(p.size(), std::size_t(1 + kSourceCurveKnots));
    const float d = srgb_to_linear(118.0f / 255.0f);   // the knots are at sRGB codes of that light
    EXPECT_NEAR(inverse_aces_approx(d) * std::exp2(p[1 + 118]), source_curve_inverse(SourceCurve::Bt1886, d), 2e-4f);
}

// 24 Nov 2026: a still, and a movie as the app reads it (each frame through ffmpeg to PNG), hold the source's own
// codes, not the video path's canonical ones. BT.1886 then reads each code as the video code it is: code^2.4. Before,
// the own code went through the sRGB decode and then the BT.709 OETF: 2.7 stops dark at code 26, 1.3 at 51, 0.36 at
// 128 (09V's frames: 1.95 stops at the median). The other curves read own codes as before.
TEST(SourceCurve, Bt1886ReadsOwnCodesAsTheVideoCodesTheyAre) {
    const auto own = source_curve_params(SourceCurve::Bt1886, true);
    ASSERT_EQ(own.size(), std::size_t(1 + kSourceCurveKnots));
    for (int code = 2; code < 255; ++code) {   // code 1 is code 2's ratio by convention; 255 meets the 0.995 clamp
        const double got = double(inverse_aces_approx(srgb_to_linear(float(code) / 255.0f))) * std::exp2(double(own[1 + std::size_t(code)]));
        EXPECT_NEAR(std::log2(got / std::pow(code / 255.0, 2.4)), 0.0, 0.01) << code;
    }
    const auto canonical = source_curve_params(SourceCurve::Bt1886, false);   // the video path: unchanged
    const double before = double(inverse_aces_approx(srgb_to_linear(26.0f / 255.0f))) * std::exp2(double(canonical[1 + 26]));
    EXPECT_LT(std::log2(before / std::pow(26.0 / 255.0, 2.4)), -2.5);   // what an own code got before
    // BT.1886 shadows: BT.1886 from where the video light's code reaches 40, its measured table below.
    const auto shadows = source_curve_params(SourceCurve::Bt1886Shadows, true);
    const double at51 = double(inverse_aces_approx(srgb_to_linear(51.0f / 255.0f))) * std::exp2(double(shadows[1 + 51]));
    EXPECT_NEAR(std::log2(at51 / std::pow(51.0 / 255.0, 2.4)), 0.0, 0.01);
    for (SourceCurve c : {SourceCurve::Unknown, SourceCurve::Aces, SourceCurve::Hable, SourceCurve::Agx, SourceCurve::CameraLog,
                          SourceCurve::Clip}) {
        const auto a = source_curve_params(c, true), b = source_curve_params(c, false);
        ASSERT_EQ(a.size(), b.size());
        for (std::size_t i = 0; i < a.size(); ++i) EXPECT_EQ(a[i], b[i]) << source_curve_id(c) << " " << i;
    }
    EXPECT_TRUE(reads_video_codes(SourceCurve::Bt1886));
    EXPECT_TRUE(reads_video_codes(SourceCurve::Bt1886Shadows));
    EXPECT_FALSE(reads_video_codes(SourceCurve::Clip));
    // Through the composite: the anchor's target and the session's params carry it.
    CompositeParams cp;
    cp.source = SourceCurve::Bt1886;
    cp.own_codes = true;
    const auto t = anchor_target_knots(cp);
    ASSERT_EQ(t.size(), std::size_t(kSourceCurveKnots));
    for (int code : {26, 51, 128})
        EXPECT_NEAR(t[std::size_t(code)], std::log2(std::pow(code / 255.0, 2.4) / double(srgb_to_linear(float(code) / 255.0f))), 0.01) << code;
    Session s;
    EXPECT_FALSE(s.composite_params().own_codes);
    s.set_own_codes(true);
    EXPECT_TRUE(s.own_codes());
    EXPECT_TRUE(s.composite_params().own_codes);
}

// 1.3.1 (25 Nov 2026): BT.1886 shoulder is BT.1886 up to code 165, then rises by 2 t^3 stops, +2 at white;
// smooth at the knee, rising at every code, and read as video codes like BT.1886.
TEST(SourceCurve, Bt1886ShoulderRollsTheHighlightsBackOut) {
    const auto at = [](SourceCurve c, int code) { return source_curve_inverse(c, srgb_to_linear(float(code) / 255.0f)); };
    const auto own = source_curve_params(SourceCurve::Bt1886Shoulder, true);
    const auto plain = source_curve_params(SourceCurve::Bt1886, true);
    for (int code = 2; code <= 165; ++code) EXPECT_NEAR(own[1 + std::size_t(code)], plain[1 + std::size_t(code)], 1e-5f) << code;
    for (int code = 166; code < 255; ++code) {
        const float t = (float(code) / 255.0f - 165.0f / 255.0f) / (90.0f / 255.0f);
        EXPECT_NEAR(own[1 + std::size_t(code)] - plain[1 + std::size_t(code)], 2.0f * t * t * t, 2e-3f) << code;
        EXPECT_GT(own[1 + std::size_t(code)] + std::log2(inverse_aces_approx(srgb_to_linear(float(code) / 255.0f))),
                  own[std::size_t(code)] + std::log2(inverse_aces_approx(srgb_to_linear(float(code - 1) / 255.0f))))
            << code;
    }
    EXPECT_GT(at(SourceCurve::Bt1886Shoulder, 230), at(SourceCurve::Bt1886, 230));
    EXPECT_TRUE(reads_video_codes(SourceCurve::Bt1886Shoulder));
    EXPECT_EQ(parse_source_curve("bt1886_shoulder"), SourceCurve::Bt1886Shoulder);
}

// 1.5 (2 Dec 2026): Reinhard, the training pairs' curve at the white Step 16 chose (11.2), inverted exactly.
TEST(SourceCurve, ReinhardIsTheRenderersCurveInvertedExactly) {
    EXPECT_EQ(int(SourceCurve::Reinhard), 9);   // appended: stored indices keep their meaning
    EXPECT_EQ(source_curve_id(SourceCurve::Reinhard), "reinhard");
    EXPECT_EQ(parse_source_curve("reinhard"), SourceCurve::Reinhard);
    EXPECT_FALSE(reads_video_codes(SourceCurve::Reinhard));
    // pipeline/sdr_render.py curve_reinhard(x, 11.2) at a few points
    for (const float x : {0.01f, 0.18f, 1.0f, 4.0f, 9.0f}) {
        const float want = x * (1.0f + x / (11.2f * 11.2f)) / (1.0f + x);
        EXPECT_NEAR(source_curve_forward(SourceCurve::Reinhard, x), want, 1e-6f) << x;
        EXPECT_NEAR(std::log2(source_curve_inverse(SourceCurve::Reinhard, want)), std::log2(x), 1e-4f) << x;   // exact
    }
    EXPECT_NEAR(source_curve_inverse(SourceCurve::Reinhard, 1.0f), source_curve_inverse(SourceCurve::Reinhard, 0.995f), 0.0f);
    // its knots rise with the code and lift the top far over the ACES inverse
    const auto p = source_curve_params(SourceCurve::Reinhard);
    ASSERT_EQ(p.size(), std::size_t(1 + kSourceCurveKnots));
    for (int code = 2; code < 255; ++code)
        EXPECT_GT(p[1 + std::size_t(code)] + std::log2(inverse_aces_approx(srgb_to_linear(float(code) / 255.0f))),
                  p[std::size_t(code)] + std::log2(inverse_aces_approx(srgb_to_linear(float(code - 1) / 255.0f))))
            << code;
    EXPECT_EQ(source_curve_label(SourceCurve::Reinhard), "Reinhard");
}

// 1.5 Step 5 (28 Nov 2026): the Source panel's suggestion reads only what tags can say.
TEST(SourceCurve, SuggestionFromTags) {
    for (const char* t : {"bt709", "smpte170m", "bt470bg", "bt2020-10", "", "unknown", "gamma22", "log100"}) {
        const auto s = suggest_source_curve(true, t);
        EXPECT_EQ(s.curve, kSuggestedVideoCurve) << t;
        EXPECT_FALSE(s.hdr) << t;
        EXPECT_NE(s.reason.find("ACES"), std::string::npos) << t;   // says what tags cannot tell
    }
    EXPECT_EQ(kSuggestedVideoCurve, SourceCurve::Bt1886Shoulder);
    EXPECT_TRUE(suggest_source_curve(true, "smpte2084").hdr);
    EXPECT_TRUE(suggest_source_curve(true, "arib-std-b67").hdr);
    EXPECT_TRUE(suggest_source_curve(true, "SMPTE2084").hdr);
    EXPECT_EQ(suggest_source_curve(true, "iec61966-2-1").curve, SourceCurve::Clip);
    EXPECT_EQ(suggest_source_curve(false, {}, "srgb").curve, SourceCurve::Clip);
    EXPECT_EQ(suggest_source_curve(false, {}, "icc", "sRGB IEC61966-2.1").curve, SourceCurve::Clip);
    // Display P3 uses the sRGB transfer (PR #109 review); a PNG's cICP transfer is read (16 PQ, 18 HLG, 13 sRGB).
    EXPECT_EQ(suggest_source_curve(false, {}, "icc", "Display P3").curve, SourceCurve::Clip);
    EXPECT_EQ(suggest_source_curve(false, {}, "icc", "DCI-P3 D65 video").curve, kSuggestedVideoCurve);
    EXPECT_TRUE(suggest_source_curve(false, {}, "cicp", "cICP colour primaries 9, transfer 16").hdr);
    EXPECT_TRUE(suggest_source_curve(false, {}, "cicp", "cICP colour primaries 9, transfer 18").hdr);
    EXPECT_EQ(suggest_source_curve(false, {}, "cicp", "cICP colour primaries 1, transfer 13").curve, SourceCurve::Clip);
    EXPECT_EQ(suggest_source_curve(false, {}, "cicp", "cICP colour primaries 1, transfer 1").curve, kSuggestedVideoCurve);
    EXPECT_FALSE(suggest_source_curve(false, {}, "cicp", "cICP colour primaries 1, transfer 1").hdr);
    EXPECT_EQ(suggest_source_curve(false, {}, "").curve, kSuggestedVideoCurve);
    EXPECT_FALSE(suggest_source_curve(false, {}, "").hdr);
}

// 1.5 (5 Dec 2026, configs/experiments/source_menu_curves_1_5.json): ACES 2, a table at the 256 video codes
// (tools/source_menu_tables_1_5.py), read as video codes like BT.1886. ACES 1 and BT.2390 failed the gate: not entries.
TEST(SourceCurve, Aces2IsTheBakedNeutralAxisAtEachVideoCode) {
    EXPECT_EQ(int(SourceCurve::Aces2Sdr), 10);   // appended: stored indices keep their meaning
    EXPECT_EQ(source_curve_id(SourceCurve::Aces2Sdr), "aces2_sdr");
    EXPECT_EQ(parse_source_curve("aces2_sdr"), SourceCurve::Aces2Sdr);
    EXPECT_FALSE(parse_source_curve("aces1_sdr"));
    EXPECT_FALSE(parse_source_curve("bt2390_1000"));
    EXPECT_TRUE(reads_video_codes(SourceCurve::Aces2Sdr));
    const auto read_of = [](int code) {   // the BT.709 light of a video code, as BT.1886 reads it
        const float v = float(code) / 255.0f;
        return v < 0.081f ? v / 4.5f : std::pow((v + 0.099f) / 1.099f, 1.0f / 0.45f);
    };
    // configs/source_menu_tables_1_5.json at codes 64, 128, 200 (OpenColorIO 2.6.0). Gate part (1): within 0.01 stop.
    const std::pair<int, float> pins[] = {{64, -3.576009f}, {128, -1.608401f}, {200, 0.538777f}};
    for (const auto& [code, want] : pins) {
        const float y = source_curve_inverse(SourceCurve::Aces2Sdr, read_of(code));
        EXPECT_NEAR(std::log2(y), want, 2e-3f) << code;
        EXPECT_NEAR(source_curve_forward(SourceCurve::Aces2Sdr, y), read_of(code), 2e-4f) << code;   // forward undoes it
    }
    float last = 0.0f;
    for (int code = 1; code < 255; ++code) {
        const float y = source_curve_inverse(SourceCurve::Aces2Sdr, read_of(code));
        EXPECT_GT(y, last) << code;
        last = y;
    }
    EXPECT_EQ(source_curve_params(SourceCurve::Aces2Sdr).size(), std::size_t(1 + kSourceCurveKnots));
    EXPECT_EQ(source_curve_params(SourceCurve::Aces2Sdr, true).size(), std::size_t(1 + kSourceCurveKnots));
    // The old entries are untouched: ACES is still the Narkowicz fit, the suggestion still BT.1886 shoulder.
    EXPECT_TRUE(source_curve_params(SourceCurve::Aces).empty());
    EXPECT_EQ(kSuggestedVideoCurve, SourceCurve::Bt1886Shoulder);
}

// 1.5.2 row 21c (configs/experiments/row21c_hue_full_1_5_2.json, passed 26 Dec 2026): the BT.1886 shoulder with the SDR's
// own hue. The pinned values are tools/row21c_hue_full.py rule (the rule the gate scored), in BT.2020 nits.
namespace {

// One pixel per row of codes 0..255, own codes (video codes, as the app reads a movie), corpus EV 0: x 10000 = nits.
NetworkLinearImage shoulder_base(const std::vector<std::array<int, 3>>& px, bool keep, bool own_codes = true) {
    PlanarBuffer b(3, int(px.size()), 1);
    for (std::size_t i = 0; i < px.size(); ++i)
        for (int c = 0; c < 3; ++c) b.at(c, int(i), 0) = float(px[i][std::size_t(c)]) / 255.0f;
    return corrected_baseline(SdrImage(std::move(b)), 0.0f, source_curve_params(SourceCurve::Bt1886Shoulder, own_codes),
                              ShoulderHueKeep{keep, own_codes});
}

std::array<double, 3> nits2020(const NetworkLinearImage& img, int row) {
    static constexpr double M[3][3] = {{0.6273999810218811, 0.3292999863624573, 0.043299999088048935},
                                       {0.06909999996423721, 0.9194999933242798, 0.01140000019222498},
                                       {0.01640000008046627, 0.08799999952316284, 0.8956000208854675}};
    std::array<double, 3> out{};
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c) out[std::size_t(r)] += M[r][c] * double(img.buffer().at(c, row, 0)) * 10000.0;
    return out;
}

double luma709(const NetworkLinearImage& img, int row) {
    const auto& b = img.buffer();
    return 0.2126 * b.at(0, row, 0) + 0.7152 * b.at(1, row, 0) + 0.0722 * b.at(2, row, 0);
}

}  // namespace

TEST(ShoulderHueKeep, MatchesTheRuleItsGateScored) {
    // tools/row21c_hue_full.py rule (BT.2020 nits). Codes below 254 so the shoulder's 0.995 read clamp is not met.
    const std::vector<std::array<int, 3>> px = {{250, 235, 150}, {250, 240, 150}, {240, 175, 85}, {240, 170, 80},
                                                {60, 120, 250},  {250, 60, 200},  {230, 90, 20},  {250, 170, 150}};
    const double want[][3] = {{400.91969, 371.991606, 135.128904},  {445.913398, 428.145079, 151.616468},
                              {210.407144, 127.503761, 25.3177808}, {210.69533, 121.435599, 22.70088},
                              {39.7784709, 55.5633597, 370.012187}, {347.543288, 55.3688768, 284.704778},
                              {161.221257, 38.420054, 6.07168075},  {315.624545, 151.413292, 96.8653063}};
    const auto got = shoulder_base(px, true);
    for (std::size_t i = 0; i < px.size(); ++i) {
        const auto n = nits2020(got, int(i));
        for (int c = 0; c < 3; ++c)
            EXPECT_NEAR(n[std::size_t(c)] / want[i][c], 1.0, 3e-4) << "pixel " << i << " channel " << c;
    }
}

TEST(ShoulderHueKeep, BrightnessIsTheShouldersAndTheHueMovesBackTowardTheSdr) {
    const std::vector<std::array<int, 3>> px = {{255, 150, 40}, {60, 120, 250}, {250, 60, 200}, {230, 90, 20}};
    const auto off = shoulder_base(px, false), on = shoulder_base(px, true);
    for (int i = 0; i < int(px.size()); ++i) {
        EXPECT_NEAR(luma709(on, i) / luma709(off, i), 1.0, 1e-5) << "pixel " << i;   // (2) luminance unchanged
        // The two brightest channels' ratio: the shoulder alone stretches it far past the SDR's; kept, it is nearer.
        const auto& p = px[std::size_t(i)];
        int hi = 0;
        for (int c = 1; c < 3; ++c) if (p[std::size_t(c)] > p[std::size_t(hi)]) hi = c;
        const int lo = (hi + 1) % 3 == 0 ? 0 : ((p[std::size_t((hi + 1) % 3)] > p[std::size_t((hi + 2) % 3)]) ? (hi + 1) % 3 : (hi + 2) % 3);
        const double sdr = std::log2(std::pow(p[std::size_t(hi)] / 255.0, 2.4) / std::pow(p[std::size_t(lo)] / 255.0, 2.4));
        const double was = std::log2(off.buffer().at(hi, i, 0) / off.buffer().at(lo, i, 0));
        const double now = std::log2(on.buffer().at(hi, i, 0) / on.buffer().at(lo, i, 0));
        EXPECT_LT(std::abs(now - sdr), std::abs(was - sdr)) << "pixel " << i;
    }
}

TEST(ShoulderHueKeep, WarmLightAndPaleBlueKeepTheSdrsHue) {
    // What 1.5.0 and 1.5.1 got wrong: a sunset sky, sand in the sun, a flame (all in the skin range they left alone) and a
    // pale blue sky. The hue is plain BT.1886's to a tenth of a degree, where the shoulder alone is degrees away.
    const std::vector<std::array<int, 3>> px = {{250, 225, 190}, {240, 190, 120}, {255, 200, 110}, {190, 205, 235}};
    const auto hue = [](const NetworkLinearImage& img, int row) {
        const auto n = nits2020(img, row);
        const double r = 1.6605 * n[0] - 0.5876 * n[1] - 0.0728 * n[2], g = -0.1246 * n[0] + 1.1329 * n[1] - 0.0083 * n[2],
                     b = -0.0182 * n[0] - 0.1006 * n[1] + 1.1187 * n[2];   // back to Rec.709, then OKLab
        const double l = std::cbrt(0.4122214708 * r + 0.5363325363 * g + 0.0514459929 * b);
        const double m = std::cbrt(0.2119034982 * r + 0.6806995451 * g + 0.1073969566 * b);
        const double s = std::cbrt(0.0883024619 * r + 0.2817188376 * g + 0.6299787005 * b);
        return std::atan2(0.0259040371 * l + 0.7827717662 * m - 0.8086757660 * s,
                          1.9779984951 * l - 2.4285922050 * m + 0.4505937099 * s) * 57.29577951308232;
    };
    PlanarBuffer b(3, int(px.size()), 1);
    for (std::size_t i = 0; i < px.size(); ++i)
        for (int c = 0; c < 3; ++c) b.at(c, int(i), 0) = float(px[i][std::size_t(c)]) / 255.0f;
    const auto plain = corrected_baseline(SdrImage(std::move(b)), 0.0f, source_curve_params(SourceCurve::Bt1886, true));
    const auto off = shoulder_base(px, false), on = shoulder_base(px, true);
    for (int i = 0; i < int(px.size()); ++i) {
        EXPECT_NEAR(hue(on, i), hue(plain, i), 0.1) << "pixel " << i;
        EXPECT_GT(std::abs(hue(off, i) - hue(plain, i)), 3.0) << "pixel " << i;
        EXPECT_NEAR(luma709(on, i) / luma709(off, i), 1.0, 1e-5) << "pixel " << i;
    }
}

TEST(ShoulderHueKeep, BelowTheKneeAndGreysAreUntouched) {
    // At or below the knee (code 165), and greys: the shoulder's own values, to the bit, read both ways.
    const std::vector<std::array<int, 3>> px = {{165, 120, 40}, {150, 150, 150}, {255, 255, 255}, {200, 200, 200},
                                                {0, 0, 0}, {165, 165, 0}};
    for (bool own : {true, false}) {
        const auto off = shoulder_base(px, false, own), on = shoulder_base(px, true, own);
        for (int i = 0; i < int(px.size()); ++i)
            for (int c = 0; c < 3; ++c)
                EXPECT_EQ(on.buffer().at(c, i, 0), off.buffer().at(c, i, 0)) << "pixel " << i << " own " << own;
    }
}

TEST(ShoulderHueKeep, NoStepAtTheKneeOrBesideGreyAndNoBadValues) {
    // Codes across the knee and one code off grey: the picture must stay continuous, finite and never negative.
    for (int g = 160; g <= 255; ++g) {
        const std::vector<std::array<int, 3>> px = {{g, g, g}, {g, g, g - 1}, {g, g - 1, g}, {g, 0, 0}, {0, 0, g}, {g, g / 2, 0}};
        const auto off = shoulder_base(px, false), on = shoulder_base(px, true);
        for (int i = 0; i < int(px.size()); ++i)
            for (int c = 0; c < 3; ++c) {
                const float v = on.buffer().at(c, i, 0);
                ASSERT_TRUE(std::isfinite(v) && v >= 0.0f) << g << " pixel " << i;
                if (i < 3) EXPECT_NEAR(v / off.buffer().at(c, i, 0), 1.0f, 0.05f) << g << " pixel " << i;
                if (g <= 168) EXPECT_NEAR(v, off.buffer().at(c, i, 0), 1e-3f * off.buffer().at(0, 0, 0)) << g << " pixel " << i;
            }
    }
}

TEST(ShoulderHueKeep, OnByDefaultForTheShoulderOnly) {
    CompositeParams p;
    EXPECT_TRUE(p.shoulder_hue_keep);
    p.source = SourceCurve::Bt1886Shoulder;
    EXPECT_TRUE(shoulder_hue_keep_of(p).on);
    p.own_codes = true;
    EXPECT_TRUE(shoulder_hue_keep_of(p).own_codes);
    for (SourceCurve s : all_source_curves()) {
        p.source = s;
        EXPECT_EQ(shoulder_hue_keep_of(p).on, s == SourceCurve::Bt1886Shoulder) << source_curve_id(s);
    }
    p.source = SourceCurve::Bt1886Shoulder;
    p.shoulder_hue_keep = false;   // the gate's "before"
    EXPECT_FALSE(shoulder_hue_keep_of(p).on);
}

TEST(ShoulderHueKeep, TheCompositeCarriesIt) {
    // A bright orange through the analytic composite on the shoulder: on and off differ in colour, not in luminance.
    PlanarBuffer b(3, 1, 1);
    b.at(0, 0, 0) = 250 / 255.0f, b.at(1, 0, 0) = 140 / 255.0f, b.at(2, 0, 0) = 30 / 255.0f;
    const SdrImage sdr(std::move(b));
    const Fields f = analytic_fields(1, 1);
    CompositeParams on;
    on.source = SourceCurve::Bt1886Shoulder;
    on.own_codes = true;
    CompositeParams off = on;
    off.shoulder_hue_keep = false;
    const auto a = composite(sdr, f, FrameScalars{}, kAnalyticConstants, on);
    const auto z = composite(sdr, f, FrameScalars{}, kAnalyticConstants, off);
    EXPECT_NEAR(luma709(a, 0) / luma709(z, 0), 1.0, 1e-4);
    EXPECT_GT(a.buffer().at(1, 0, 0), z.buffer().at(1, 0, 0) * 1.05f);   // green lifted toward red's gain
}


// ---- 1.5 row 45 (8 Dec 2026): the Source card's "Try curves" strip (core/curve_strip.hpp) ----

namespace {
// A frame whose codes run from black to white across it, the same on every row and channel but blue a little lower.
SdrImage curve_strip_ramp(int h, int w) {
    SdrImage s(h, w);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const float v = float(x) / float(w - 1);
            s.buffer().at(0, y, x) = v;
            s.buffer().at(1, y, x) = v;
            s.buffer().at(2, y, x) = v * 0.8f;
        }
    return s;
}
}  // namespace

TEST(CurveStrip, TheThumbnailFitsTheSideAndAveragesBlocks) {
    const SdrImage big = curve_strip_ramp(1080, 1920);
    const SdrImage t = curve_strip_thumbnail(big, kCurveStripSide);
    EXPECT_LE(std::max(t.height(), t.width()), kCurveStripSide);
    EXPECT_EQ(t.width(), 1920 / 10);
    EXPECT_EQ(t.height(), 1080 / 10);
    // the first block's average: the mean of the first ten columns' values
    float sum = 0.0f;
    for (int x = 0; x < 10; ++x) sum += float(x) / 1919.0f;
    EXPECT_NEAR(t.buffer().at(0, 0, 0), sum / 10.0f, 1e-6f);
    const SdrImage small = curve_strip_ramp(90, 160);
    const SdrImage same = curve_strip_thumbnail(small, kCurveStripSide);
    EXPECT_EQ(same.width(), 160);
    EXPECT_TRUE(std::ranges::equal(same.buffer().span(), small.buffer().span()));
    EXPECT_TRUE(curve_strip_thumbnail(SdrImage{}, kCurveStripSide).buffer().empty());
}

TEST(CurveStrip, OneTilePerMenuCurveEachTheAppsOwnBaseline) {
    const SdrImage small = curve_strip_ramp(9, 64);
    const FrameScalars scalars;
    const float ev0 = kAnalyticConstants.corpus_ev;
    CompositeParams params;
    params.source = SourceCurve::Bt1886Shoulder;
    params.own_codes = true;
    std::vector<SourceCurve> curves(all_source_curves().begin(), all_source_curves().end());
    const auto tiles = curve_strip(small, scalars, ev0, params, curves, -2.0);
    const auto menu = std::count_if(curves.begin(), curves.end(), [](SourceCurve c) { return c != SourceCurve::Unknown; });
    ASSERT_EQ(std::ptrdiff_t(tiles.size()), menu);
    for (const auto& t : tiles) {
        EXPECT_NE(t.curve, SourceCurve::Unknown);
        EXPECT_EQ(t.picture.width, 64);
        EXPECT_EQ(t.picture.height, 9);
        EXPECT_EQ(t.picture.rgb.size(), std::size_t(64 * 9 * 3));
    }
    // each tile is what the app builds for that Source (main_window present_frame), through exposure_bracket
    for (const auto& t : tiles) {
        CompositeParams cp = params;
        cp.source = t.curve;
        const NetworkLinearImage base =
            corrected_baseline(small, ev0, baseline_curve_params(scalars, cp, ev0), shoulder_hue_keep_of(cp));
        const Rgb8Image want = exposure_bracket(base, -2.0);
        EXPECT_EQ(t.picture.rgb, want.rgb) << source_curve_id(t.curve);
    }
    // the curves read the same frame differently: the strip is worth looking at
    const auto find = [&](SourceCurve c) {
        return std::find_if(tiles.begin(), tiles.end(), [c](const CurveStripTile& t) { return t.curve == c; });
    };
    ASSERT_NE(find(SourceCurve::Hable), tiles.end());
    ASSERT_NE(find(SourceCurve::Bt1886), tiles.end());
    EXPECT_NE(find(SourceCurve::Hable)->picture.rgb, find(SourceCurve::Bt1886)->picture.rgb);
}

TEST(CurveStrip, TheCalibrationAndReferenceDoNotReachTheTiles) {
    const SdrImage small = curve_strip_ramp(9, 64);
    const FrameScalars scalars;
    const float ev0 = kAnalyticConstants.corpus_ev;
    CompositeParams plain;
    plain.source = SourceCurve::Bt1886;
    CompositeParams calibrated = plain;
    calibrated.calibration = {CalibrationPoint{128, 60.0}, CalibrationPoint{230, 900.0}};
    const std::array<SourceCurve, 2> curves{SourceCurve::Bt1886, SourceCurve::Agx};
    const auto a = curve_strip(small, scalars, ev0, plain, curves, 0.0);
    const auto b = curve_strip(small, scalars, ev0, calibrated, curves, 0.0);
    ASSERT_EQ(a.size(), 2u);
    ASSERT_EQ(b.size(), 2u);
    for (std::size_t i = 0; i < a.size(); ++i) EXPECT_EQ(a[i].picture.rgb, b[i].picture.rgb);
    // and Unknown, which the menu does not offer, gives no tile
    const std::array<SourceCurve, 1> unknown{SourceCurve::Unknown};
    EXPECT_TRUE(curve_strip(small, scalars, ev0, plain, unknown, 0.0).empty());
}
