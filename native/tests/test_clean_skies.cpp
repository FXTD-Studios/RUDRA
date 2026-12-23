// Step 15, clean skies (core/clean_skies.hpp): held to tools/step15_clean.py, the reference the gate measured
// (configs/experiments/step15_clean_skies_1_5.json). The expected numbers below are that file's own output.

#include <gtest/gtest.h>

#include <cmath>

#include "rudra/core/clean_skies.hpp"

using namespace rudra;

namespace {

// A 6 x 7 picture in codes: R a ramp of half a code a column, G flat 100 with one 104 spike, B a ramp of a code a row.
PlanarBuffer small_picture() {
    PlanarBuffer p(3, 6, 7);
    for (int y = 0; y < 6; ++y)
        for (int x = 0; x < 7; ++x) {
            p.at(0, y, x) = float((100.0 + 0.5 * x) / 255.0);
            p.at(1, y, x) = float(100.0 / 255.0);
            p.at(2, y, x) = float((50.0 + y) / 255.0);
        }
    p.at(1, 3, 3) = float(104.0 / 255.0);
    return p;
}

}  // namespace

TEST(CleanSkies, TheDebandIsTheStudysFilter) {
    PlanarBuffer p = small_picture();
    deband_sdr(p, 1.5, 2);
    // step15_clean.deband(img, 1.5, 2): a smooth ramp is pulled to its local mean, mirrored at the border.
    EXPECT_NEAR(p.at(0, 0, 0) * 255.0, 100.21511111111111, 1e-4);
    EXPECT_NEAR(p.at(0, 3, 3) * 255.0, 101.5, 1e-4);              // the ramp's middle is its own mean
    EXPECT_NEAR(p.at(1, 3, 3) * 255.0, 104.0, 1e-4);              // a 4-code spike is an edge: kept
    EXPECT_NEAR(p.at(1, 2, 2) * 255.0, 100.12768711111111, 1e-4);   // its flat neighbour takes a little of it
    EXPECT_NEAR(p.at(2, 5, 6) * 255.0, 54.82577777777778, 1e-4);
    EXPECT_NEAR(p.at(2, 0, 3) * 255.0, 50.17422222222222, 1e-4);
}

TEST(CleanSkies, TheRadiusScalesWithTheWidth) {
    EXPECT_EQ(clean_skies_radius(1920), 16);
    EXPECT_EQ(clean_skies_radius(3840), 32);
    EXPECT_EQ(clean_skies_radius(960), 8);
    EXPECT_EQ(clean_skies_radius(100), 2);
}

TEST(CleanSkies, StrengthZeroIsBitIdentical) {
    PlanarBuffer p = small_picture();
    const PlanarBuffer q = p;
    deband_sdr(p, 0.0, 16);
    TemporalClean off(0.0);
    off.apply(p);
    off.apply(p);
    for (std::size_t i = 0; i < p.span().size(); ++i) EXPECT_EQ(p.span()[i], q.span()[i]);
}

TEST(CleanSkies, TheTemporalDenoiseKeepsRealChangesAndAveragesSmallOnes) {
    PlanarBuffer a(3, 1, 2, float(100.0 / 255.0)), b(3, 1, 2);
    b.at(0, 0, 0) = b.at(1, 0, 0) = b.at(2, 0, 0) = float(101.0 / 255.0);   // a one-code wobble
    b.at(0, 0, 1) = b.at(1, 0, 1) = b.at(2, 0, 1) = float(140.0 / 255.0);   // a real change
    TemporalClean t(0.5);
    PlanarBuffer first = a;
    t.apply(first);
    for (std::size_t i = 0; i < a.span().size(); ++i) EXPECT_EQ(first.span()[i], a.span()[i]);   // the first frame passes
    t.apply(b);
    const double keep = 1.0 - 0.5 * std::exp(-(1.0 / 1.5) * (1.0 / 1.5));
    EXPECT_NEAR(b.at(0, 0, 0) * 255.0, 100.0 + keep, 1e-4);
    EXPECT_NEAR(b.at(0, 0, 1) * 255.0, 140.0, 1e-4);
    t.reset();   // a cut: the next frame is its own
    PlanarBuffer c(3, 1, 2, float(101.0 / 255.0)), c0 = c;
    t.apply(c);
    for (std::size_t i = 0; i < c.span().size(); ++i) EXPECT_EQ(c.span()[i], c0.span()[i]);
}

TEST(CleanSkies, TheDitherIsTheStudysHashAndTriangular) {
    EXPECT_DOUBLE_EQ(clean_skies_tpdf(3, 0, 0), 0.15654363785870373);
    EXPECT_DOUBLE_EQ(clean_skies_tpdf(3, 2, 7), -0.009212997276335955);
    EXPECT_DOUBLE_EQ(clean_skies_tpdf(3, 4, 8), -0.01713498937897384);
    EXPECT_DOUBLE_EQ(clean_skies_tpdf(0, 1, 1), -0.36940192547626793);
    double sum = 0.0, sq = 0.0, lo = 1.0, hi = -1.0;
    const int n = 200;
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) {
            const double d = clean_skies_tpdf(5, std::uint32_t(y), std::uint32_t(x));
            sum += d, sq += d * d, lo = std::min(lo, d), hi = std::max(hi, d);
        }
    EXPECT_NEAR(sum / (n * n), 0.0, 0.01);
    EXPECT_NEAR(sq / (n * n), 1.0 / 6.0, 0.01);   // a triangular density on -1..1
    EXPECT_GE(lo, -1.0);
    EXPECT_LE(hi, 1.0);
}

TEST(CleanSkies, TheWritersDitherMovesRGBTogetherAndRepeats) {
    PlanarBuffer p(3, 4, 5);
    for (int c = 0; c < 3; ++c)
        for (std::size_t i = 0; i < p.plane_size(); ++i) p.plane(c)[i] = 0.25f + 0.1f * float(c);
    PlanarBuffer q = p, r = p;
    dither_code_planes(q, 9, kDither10BitLimitedStep);
    dither_code_planes(r, 9, kDither10BitLimitedStep);
    for (std::size_t i = 0; i < p.plane_size(); ++i) {
        const float d0 = q.plane(0)[i] - p.plane(0)[i];
        EXPECT_NEAR(q.plane(1)[i] - p.plane(1)[i], d0, 1e-7);   // the same noise on R, G and B: Y' only
        EXPECT_NEAR(q.plane(2)[i] - p.plane(2)[i], d0, 1e-7);
        EXPECT_LE(std::fabs(d0), kDither10BitLimitedStep + 1e-7);
    }
    for (std::size_t i = 0; i < q.span().size(); ++i) EXPECT_EQ(q.span()[i], r.span()[i]);   // same input, same output
    PlanarBuffer s = p;
    dither_code_planes(s, 9, 0.0);
    for (std::size_t i = 0; i < s.span().size(); ++i) EXPECT_EQ(s.span()[i], p.span()[i]);
}

TEST(CleanSkies, OnlyAnEightBitPixelFormatIsCleaned) {
    for (const char* f : {"yuv420p", "yuvj420p", "yuv422p", "yuv444p", "nv12", "nv21", "rgb24", "bgr24", "gray", "yuva420p"})
        EXPECT_TRUE(eight_bit_pixel_format(f)) << f;
    for (const char* f : {"", "yuv420p10le", "yuv422p10le", "p010le", "yuv444p12le", "gbrp16le", "rgb48be", "gray10le",
                          "gray12be", "gbrpf32le", "yuva444p10le", "x2rgb10le", "v210"})
        EXPECT_FALSE(eight_bit_pixel_format(f)) << f;
}

// ---- the delivery side (deliver/master.hpp, deliver/video_master.hpp)
#include "rudra/deliver/master.hpp"
#include "rudra/deliver/video_master.hpp"

TEST(CleanSkies, TheRequestCarriesItOnByDefaultAndOffOnlyWhenSaid) {
    auto on = master_request_from_json("{}");
    ASSERT_TRUE(on);
    EXPECT_TRUE(on->clean_skies);
    EXPECT_EQ(master_request_json(*on).find("clean_skies"), std::string::npos);   // on: not written
    auto off = master_request_from_json(R"({"clean_skies": false})");
    ASSERT_TRUE(off);
    EXPECT_FALSE(off->clean_skies);
    EXPECT_NE(master_request_json(*off).find("\"clean_skies\":false"), std::string::npos);
}

TEST(CleanSkies, OptionalBlackProtectionKeepsZeroAfterSpatialAndTemporalCleaning) {
    MasterRequest q;
    q.analytic = true;
    EXPECT_EQ(master_request_json(q).find("protect_black"), std::string::npos);
    q.protect_black = true;
    const auto saved = master_request_from_json(master_request_json(q));
    ASSERT_TRUE(saved);
    EXPECT_TRUE(saved->protect_black);

    PlanarBuffer p(3, 8, 16);
    for (int c = 0; c < 3; ++c)
        for (int y = 0; y < 8; ++y)
            for (int x = 0; x < 16; ++x) p.at(c, y, x) = float(x) / 255.0f;
    const SdrImage sdr(p);
    const auto guarded = clean_skies_frame(sdr, q, 8);
    MasterRequest normal = q;
    normal.protect_black = false;
    const auto ordinary = clean_skies_frame(sdr, normal, 8);
    EXPECT_GT(ordinary.buffer().at(0, 0, 0), 0.0f);
    EXPECT_EQ(guarded.buffer().at(0, 0, 0), 0.0f);
    for (int x = 1; x < 16; ++x) {
        EXPECT_GT(guarded.buffer().at(0, 0, x), guarded.buffer().at(0, 0, x - 1));
        EXPECT_EQ(guarded.buffer().at(0, 0, x), ordinary.buffer().at(0, 0, x));
    }
    TemporalClean temporal;
    for (auto& v : p.span()) v = 1.0f / 255.0f;
    temporal.apply(p);
    const auto after = clean_skies_frame(sdr, q, 8, &temporal);
    EXPECT_EQ(after.buffer().at(0, 0, 0), 0.0f);
    EXPECT_EQ(clean_skies_frame(sdr, q, 16).buffer().at(0, 0, 1), 1.0f / 255.0f);
}

TEST(CleanSkies, LineProtectionPreservesBothOrientationsAndLeavesMonotoneStepsAlone) {
    MasterRequest q;
    q.analytic = true;
    EXPECT_EQ(master_request_json(q).find("protect_texture"), std::string::npos);
    q.protect_texture = true;
    const auto saved = master_request_from_json(master_request_json(q));
    ASSERT_TRUE(saved);
    ASSERT_TRUE(saved->protect_texture);
    for (bool vertical : {false, true}) {
        for (int width : {1, 2, 4, 8}) {
            PlanarBuffer p(3, 64, 64);
            for (int c = 0; c < 3; ++c)
                for (int y = 0; y < 64; ++y)
                    for (int x = 0; x < 64; ++x)
                        p.at(c, y, x) = float(96 + ((vertical ? x : y) / width) % 2) / 255.0f;
            const SdrImage sdr(p);
            const auto result = clean_skies_frame(sdr, *saved, 8);
            for (int i = 12; i < 52; ++i)
                EXPECT_NEAR(result.buffer().at(0, i, i), p.at(0, i, i), 1e-6f);
        }
    }
    const SdrImage ramp(small_picture());
    const auto guarded = clean_skies_frame(ramp, q, 8);
    q.protect_texture = false;
    const auto original = clean_skies_frame(ramp, q, 8);
    for (std::size_t i = 0; i < ramp.buffer().span().size(); ++i)
        EXPECT_EQ(guarded.buffer().span()[i], original.buffer().span()[i]);
}

TEST(CleanSkies, ProtectedLinesStillReceiveTemporalCleanup) {
    MasterRequest q;
    q.analytic = q.protect_texture = true;
    PlanarBuffer p(3, 32, 32);
    for (auto& v : p.span()) v = 96.0f / 255.0f;
    TemporalClean temporal;
    temporal.apply(p);
    for (int c = 0; c < 3; ++c)
        for (int y = 0; y < 32; ++y)
            for (int x = 1; x < 32; x += 2) p.at(c, y, x) = 97.0f / 255.0f;
    const SdrImage sdr(p);
    const auto result = clean_skies_frame(sdr, q, 8, &temporal);
    EXPECT_GT(result.buffer().at(0, 16, 15), 96.0f / 255.0f);
    EXPECT_LT(result.buffer().at(0, 16, 15), 97.0f / 255.0f);
    EXPECT_EQ(clean_skies_frame(sdr, q, 16).buffer().at(0, 16, 15), 97.0f / 255.0f);
}

TEST(CleanSkies, OnlyAnAnalyticEightBitFrameIsCleaned) {
    PlanarBuffer b = small_picture();
    const SdrImage sdr(b);
    MasterRequest q;
    q.analytic = true;
    EXPECT_TRUE(clean_skies_applies(q, 8));
    EXPECT_FALSE(clean_skies_applies(q, 16));
    const SdrImage deep = clean_skies_frame(sdr, q, 16);
    for (std::size_t i = 0; i < b.span().size(); ++i) EXPECT_EQ(deep.buffer().span()[i], b.span()[i]);
    const SdrImage cleaned = clean_skies_frame(sdr, q, 8);
    PlanarBuffer want = small_picture();
    deband_sdr(want, kCleanSkiesTau, clean_skies_radius(want.width()));
    for (std::size_t i = 0; i < b.span().size(); ++i) EXPECT_EQ(cleaned.buffer().span()[i], want.span()[i]);
    q.clean_skies = false;
    EXPECT_FALSE(clean_skies_applies(q, 8));
    q.clean_skies = true;
    q.analytic = false;   // the model route: not gated, not cleaned
    EXPECT_FALSE(clean_skies_applies(q, 8));
}

TEST(CleanSkies, TheTenBitMoviesAreDitheredAndTheSixteenBitOnesNot) {
    PlanarBuffer hdr(3, 8, 8);
    for (int c = 0; c < 3; ++c)
        for (std::size_t i = 0; i < hdr.plane_size(); ++i) hdr.plane(c)[i] = 0.002f + 0.0001f * float(i % 8) + 0.0003f * float(c);
    for (const char* fmt : {"hdr10", "prores422hq"}) {
        auto plain = master_video_frame(NetworkLinearImage(hdr), 4, fmt, 1000.0, std::nullopt);
        auto dith = master_video_frame(NetworkLinearImage(hdr), 4, fmt, 1000.0, std::nullopt, {}, false, true);
        ASSERT_TRUE(plain);
        ASSERT_TRUE(dith);
        bool moved = false;
        for (std::size_t i = 0; i < plain->packed.size(); i += 3) {
            const int d0 = int(dith->packed[i]) - int(plain->packed[i]);
            moved |= d0 != 0;
            EXPECT_LE(std::abs(d0), int(65535.0 / 876.0) + 2) << fmt;          // at most one Y' code
            EXPECT_LE(std::abs(int(dith->packed[i + 1]) - int(plain->packed[i + 1]) - d0), 1) << fmt;   // B, G, R move together
            EXPECT_LE(std::abs(int(dith->packed[i + 2]) - int(plain->packed[i + 2]) - d0), 1) << fmt;
        }
        EXPECT_TRUE(moved) << fmt;
        EXPECT_EQ(dith->light.max_cll, plain->light.max_cll);   // the light the metadata reports is the master's
        auto again = master_video_frame(NetworkLinearImage(hdr), 4, fmt, 1000.0, std::nullopt, {}, false, true);
        EXPECT_TRUE(again->packed == dith->packed);
    }
    auto p16 = master_video_frame(NetworkLinearImage(hdr), 4, "ffv1rgb16", 1000.0, std::nullopt);
    auto d16 = master_video_frame(NetworkLinearImage(hdr), 4, "ffv1rgb16", 1000.0, std::nullopt, {}, false, true);
    ASSERT_TRUE(p16);
    ASSERT_TRUE(d16);
    EXPECT_TRUE(p16->packed == d16->packed);
}
