// 1.5 Step 18 (2 Dec 2026): the viewer's "SDR as graded (100 nits)" side (core/view.hpp sdr_graded_light_rgba,
// configs/experiments/step18_show_at_best_1_5.json): BT.1886 (gamma 2.4, black 0) with its white at 100 nits.
#include <gtest/gtest.h>

#include <cmath>
#include <memory>

#include "rudra/core/compare.hpp"
#include "rudra/core/view.hpp"
#include "rudra/core/view_ocio.hpp"

using namespace rudra;

namespace {

SdrImage three_pixels() {
    SdrImage sdr(1, 3);
    const float codes[3][3] = {{1.0f, 1.0f, 1.0f}, {0.5f, 0.25f, 0.0f}, {0.0f, 0.0f, 0.002f}};
    for (int x = 0; x < 3; ++x)
        for (int k = 0; k < 3; ++k) sdr.buffer().at(k, 0, x) = codes[x][k];
    return sdr;
}

}  // namespace

TEST(ViewGraded, MixedWipeMatchesEachStandaloneReadingIncludingClampFlags) {
    const auto sdr = three_pixels();
    const std::array refs{sdr_light_rgba(&sdr), sdr_graded_light_rgba(&sdr, 100), sdr_graded_light_rgba(&sdr, 203)};
    const std::array readings{SdrReading::Curve, SdrReading::Graded100, SdrReading::Placed203};
    ViewParams p;
    p.sdr_as_graded = true;
    p.sdr_graded_nits = 203;
    p.wipe_left = p.wipe_right = ViewSource::Sdr;
    for (int a = 0; a < 3; ++a) {
        for (int b = 0; b < 3; ++b) {
            if (a == b) continue;
            p.sdr_readings = {readings[a], readings[b]};
            for (double pos : {0.0, 0.25, 0.5, 0.75, 1.0}) {
                p.wipe = pos;
                const auto actual = view_sdr_light(&sdr, p);
                ASSERT_EQ(actual.size(), 12u);
                for (int x = 0; x < 3; ++x)
                    for (int k = 0; k < 4; ++k) {
                        const int i = x * 4 + k;
                        EXPECT_EQ(actual[i], refs[x + 0.5 < pos * 3 ? a : b][i]);
                    }
            }
        }
    }
    p.wipe = -1;
    EXPECT_EQ(view_sdr_light(&sdr, p), refs[2]);
    p.wipe = 0.5;
    p.wipe_right = ViewSource::Model;
    EXPECT_EQ(view_sdr_light(&sdr, p), refs[2]);
}

TEST(ViewGraded, TheSdrAsGradedIsBt1886WithItsWhiteAt100Nits) {
    const SdrImage sdr = three_pixels();
    const std::vector<float> l = sdr_graded_light_rgba(&sdr);
    ASSERT_EQ(l.size(), 12u);
    for (int x = 0; x < 3; ++x)
        for (int k = 0; k < 3; ++k) {
            const double c = sdr.buffer().at(k, 0, x);
            EXPECT_NEAR(l[std::size_t(x) * 4 + std::size_t(k)], std::pow(c, 2.4) * 100.0 / 10000.0, 1e-7);
        }
    EXPECT_NEAR(l[0] * 10000.0f, 100.0f, 1e-3f);           // the code's white: 100 nits
    EXPECT_EQ(l[4 + 2], 0.0f);                              // black: 0
    // The clamp and crush flags are the plate's, as the original reading's.
    const std::vector<float> o = sdr_light_rgba(&sdr);
    for (int x = 0; x < 3; ++x) EXPECT_EQ(l[std::size_t(x) * 4 + 3], o[std::size_t(x) * 4 + 3]);
}

TEST(ViewGraded, AsGradedWinsOverTheInputTransformAndOffChangesNothing) {
    const SdrImage sdr = three_pixels();
    ViewParams p = view_params(ViewMode::Image, 203.0, ViewSource::Sdr);
    const std::vector<float> before = view_sdr_light(&sdr, p);
    EXPECT_EQ(before, sdr_light_rgba(&sdr));                // off: the plate as light, as before
    OcioInputTransform t;
    t.id = "codes as ACEScg";
    t.cpu = [](float*, std::size_t) {};
    p.original = std::make_shared<OcioInputTransform>(t);
    p.sdr_as_graded = true;
    EXPECT_EQ(view_sdr_light(&sdr, p), sdr_graded_light_rgba(&sdr));
    p.sdr_as_graded = false;
    p.original.reset();
    EXPECT_EQ(view_sdr_light(&sdr, p), before);
}

TEST(ViewGraded, TheGradedSideIsDimmerThanTheMatchedOneByTheWhitesRatioAtWhite) {
    const SdrImage sdr = three_pixels();
    const std::vector<float> g = sdr_graded_light_rgba(&sdr), o = sdr_light_rgba(&sdr);
    EXPECT_NEAR(g[0] / o[0], 100.0f / 203.0f, 1e-5f);      // code 1.0: 100 against 203 nits
}

// 1.5 (10 Dec 2026): "SDR at 203 nits": the same plain reading (BT.1886, nothing lifted) with the white at 203 nits, so
// its white meets the SDR through the curve's white and RUDRA's diffuse white; above white nothing is added.
TEST(ViewGraded, AtTwoHundredThreeNitsThePlainSdrMeetsTheMatchedWhite) {
    const SdrImage sdr = three_pixels();
    const std::vector<float> g = sdr_graded_light_rgba(&sdr), p203 = sdr_graded_light_rgba(&sdr, kSdrPlacedNits);
    const std::vector<float> o = sdr_light_rgba(&sdr);
    ASSERT_EQ(g.size(), p203.size());
    for (std::size_t i = 0; i < g.size(); i += 4)
        for (std::size_t k = 0; k < 3; ++k) EXPECT_NEAR(p203[i + k], g[i + k] * 2.03f, 1e-6f) << i;
    EXPECT_NEAR(p203[0] / o[0], 1.0f, 1e-5f);                // code 1.0: 203 nits, as the matched reading's white
    for (std::size_t i = 3; i < g.size(); i += 4) EXPECT_EQ(p203[i], g[i]);   // the same clamp flags
    ViewParams v = view_params(ViewMode::Image, 203.0, ViewSource::Sdr);
    v.sdr_as_graded = true;
    v.sdr_graded_nits = kSdrPlacedNits;
    EXPECT_EQ(view_sdr_light(&sdr, v), p203);
}
