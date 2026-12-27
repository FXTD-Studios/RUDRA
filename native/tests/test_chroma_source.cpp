// 1.3.1 (25 Nov 2026): the colour carry reads the SDR through the Source curve, as the anchor does.
// Under BT.1886 the anchor set each pixel's level from the curve but carry_source_chroma took its
// colour from the sRGB reading: analytic masters were 16 % less saturated than the SDR in the
// mid-tones and 38 % in the shadows (04.mp4, 24 Nov 2026). Now the carried channel ratios are the
// curve's own; with no knots (unknown, aces) the carry is the sRGB reading, bit for bit.

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <random>

#include "rudra/core/baseline.hpp"
#include "rudra/core/composite.hpp"
#include "rudra/core/fields.hpp"
#include "rudra/core/gamut.hpp"
#include "rudra/core/master.hpp"
#include "rudra/core/source_curve.hpp"
#include "rudra/deliver/master.hpp"

using namespace rudra;

namespace {

// Coloured codes below the chroma knee: skin, foliage, sky, from shadows to bright.
SdrImage colour_patches(int h = 16, int w = 64, unsigned seed = 7) {
    std::mt19937 rng(seed);
    std::uniform_real_distribution<float> u(0.04f, 0.92f);
    PlanarBuffer p(3, h, w);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            for (int c = 0; c < 3; ++c) p.at(c, y, x) = u(rng);
    return SdrImage(std::move(p));
}

NitsFrame flat_nits(int h, int w, double v) {
    NitsFrame n(h, w);
    for (auto& x : n.span()) x = v;
    return n;
}

MasterRequest analytic(const std::string& curve, bool carry) {
    MasterRequest q;
    q.analytic = true;
    q.clip_fill = false;
    q.settle_grain = false;
    q.carry_chroma = carry;
    q.source_curve = curve;
    return q;
}

double saturation(double r, double g, double b) {
    const double mx = std::max({r, g, b}), mn = std::min({r, g, b});
    return mx > 0.0 ? (mx - mn) / mx : 0.0;
}

}  // namespace

TEST(ChromaSource, NoKnotsIsTheSrgbCarryBitForBit) {
    const SdrImage sdr = colour_patches();
    NitsFrame a = flat_nits(sdr.height(), sdr.width(), 50.0), b = a;
    carry_source_chroma(a, sdr);
    carry_source_chroma(b, sdr, kChromaKnee, kChromaSoftness, kChromaMaskSigma, {});
    EXPECT_TRUE(std::equal(a.span().begin(), a.span().end(), b.span().begin()));
}

TEST(ChromaSource, Bt1886KnotsCarryTheCurvesRatios) {
    const SdrImage sdr = colour_patches();
    CompositeParams p;
    p.source = SourceCurve::Bt1886;
    const auto knots = anchor_target_knots(p);
    NitsFrame n = flat_nits(sdr.height(), sdr.width(), 50.0);
    carry_source_chroma(n, sdr, kChromaKnee, kChromaSoftness, kChromaMaskSigma, knots);
    const PlanarBuffer& s = sdr.buffer();
    for (std::size_t i = 0; i < n.plane_size(); ++i) {
        double want[3], sum_w = 0.0, sum_g = 0.0;
        for (int c = 0; c < 3; ++c) {
            want[c] = double(source_curve_inverse(SourceCurve::Bt1886, srgb_to_linear(s.plane(c)[i])));
            sum_w += want[c], sum_g += n.plane(c)[i];
        }
        for (int c = 0; c < 3; ++c) EXPECT_NEAR(n.plane(c)[i] / sum_g, want[c] / sum_w, 1e-3) << i << " " << c;
    }
}

// The analytic master under BT.1886: before the carry its channels are already the curve's inverse,
// so the carry must leave their colour where it is (it took it to the sRGB reading before 1.3.1).
TEST(ChromaSource, TheAnalyticBt1886MasterKeepsTheSdrsSaturation) {
    const SdrImage sdr = colour_patches();
    const Fields f = analytic_fields(sdr.height(), sdr.width());
    auto on = grade_master(sdr, f, FrameScalars{}, kAnalyticConstants, analytic("bt1886", true));
    auto off = grade_master(sdr, f, FrameScalars{}, kAnalyticConstants, analytic("bt1886", false));
    ASSERT_TRUE(on && off);
    double worst = 0.0;
    for (std::size_t i = 0; i < on->nits.plane_size(); ++i) {
        const double a = saturation(on->nits.plane(0)[i], on->nits.plane(1)[i], on->nits.plane(2)[i]);
        const double b = saturation(off->nits.plane(0)[i], off->nits.plane(1)[i], off->nits.plane(2)[i]);
        worst = std::max(worst, std::abs(a - b));
    }
    EXPECT_LT(worst, 0.01);
}

// Unknown (the ACES inverse) has no knots: the carry is the sRGB reading, as in every master before.
TEST(ChromaSource, UnknownStillCarriesTheSrgbReading) {
    const SdrImage sdr = colour_patches();
    const Fields f = analytic_fields(sdr.height(), sdr.width());
    auto m = grade_master(sdr, f, FrameScalars{}, kAnalyticConstants, analytic("unknown", true));
    ASSERT_TRUE(m);
    const PlanarBuffer& s = sdr.buffer();
    for (std::size_t i = 0; i < m->nits.plane_size(); i += 37) {
        double sum_s = 0.0, sum_m = 0.0;
        for (int c = 0; c < 3; ++c) sum_s += srgb_to_linear(s.plane(c)[i]), sum_m += m->nits.plane(c)[i];
        for (int c = 0; c < 3; ++c)
            EXPECT_NEAR(m->nits.plane(c)[i] / sum_m, double(srgb_to_linear(s.plane(c)[i])) / sum_s, 1e-3) << i;
    }
}

TEST(ChromaSource, ShoulderSdrChromaIsExplicitAndRequiresCompatibleSettings) {
    auto q = analytic("bt1886_shoulder", true);
    EXPECT_EQ(master_request_json(q).find("shoulder_sdr_chroma"), std::string::npos);
    q.shoulder_sdr_chroma = true;
    auto back = master_request_from_json(master_request_json(q));
    ASSERT_TRUE(back);
    EXPECT_TRUE(back->shoulder_sdr_chroma);
    const auto sdr = colour_patches();
    const auto f = analytic_fields(sdr.height(), sdr.width());
    q.carry_chroma = false;
    EXPECT_FALSE(grade_master(sdr, f, FrameScalars{}, kAnalyticConstants, q));
    q.carry_chroma = true;
    q.source_curve = "bt1886";
    EXPECT_FALSE(grade_master(sdr, f, FrameScalars{}, kAnalyticConstants, q));
}

TEST(ChromaSource, ShoulderSdrChromaKeepsNeutralAndColouredPatches) {
    const float patches[][3] = {{0.25f, 0.25f, 0.25f}, {0.85f, 0.85f, 0.85f}, {0.89f, 0.73f, 0.68f},
                                {0.88f, 0.25f, 0.15f}, {0.2f, 0.82f, 0.4f}, {0.1f, 0.45f, 0.88f}};
    PlanarBuffer p(3, 16, 96);
    for (int y = 0; y < 16; ++y)
        for (int x = 0; x < 96; ++x)
            for (int c = 0; c < 3; ++c) p.at(c, y, x) = patches[x / 16][c];
    const SdrImage sdr(std::move(p));
    const auto f = analytic_fields(16, 96);
    auto q = analytic("bt1886_shoulder", true);
    q.own_codes = true;
    const auto original = grade_master(sdr, f, FrameScalars{}, kAnalyticConstants, q);
    q.shoulder_sdr_chroma = true;
    const auto result = grade_master(sdr, f, FrameScalars{}, kAnalyticConstants, q);
    ASSERT_TRUE(result && original);
    for (int x = 8; x < 96; x += 16) {
        const int i = 8 * 96 + x;
        double before = 0, after = 0, sum = 0, ref = 0;
        for (int c = 0; c < 3; ++c) {
            const double weight = normalized_primary_matrix(Primaries::Rec709)[1][c];
            before += weight * original->nits.plane(c)[i];
            after += weight * result->nits.plane(c)[i];
            sum += result->nits.plane(c)[i];
            ref += std::pow(patches[x / 16][c], 2.4);
        }
        EXPECT_NEAR(before, after, 0.001);
        for (int c = 0; c < 3; ++c)
            EXPECT_NEAR(result->nits.plane(c)[i] / sum, std::pow(patches[x / 16][c], 2.4) / ref, 0.001);
    }
}

// 1.5.2 (26 Dec 2026): 1.5.0 and 1.5.1 kept the hue in the composite, then the anchor and the carry read the SDR per
// channel and put the shoulder's own hue back into the master. The finished master, every stage on, keeps the SDR's hue
// at the shoulder's brightness, and agrees with the composite the viewer shows.
TEST(ChromaSource, TheFinishedShoulderMasterKeepsTheSdrsHueAndTheShouldersBrightness) {
    const float patches[][3] = {{0.92f, 0.83f, 0.68f}, {0.94f, 0.745f, 0.47f}, {0.90f, 0.68f, 0.40f},   // sky, sand, fire
                                {0.745f, 0.80f, 0.92f}, {0.60f, 0.45f, 0.35f}, {0.85f, 0.85f, 0.85f}};  // blue sky, below the knee, grey
    PlanarBuffer p(3, 16, 192);
    for (int y = 0; y < 16; ++y)
        for (int x = 0; x < 192; ++x)
            for (int c = 0; c < 3; ++c) p.at(c, y, x) = patches[x / 32][c];
    const SdrImage sdr(std::move(p));
    const auto f = analytic_fields(16, 192);
    auto q = analytic("bt1886_shoulder", true);
    q.own_codes = q.settle_grain = true;
    ASSERT_TRUE(q.anchor && q.shoulder_hue_keep);
    const auto kept = grade_master(sdr, f, FrameScalars{}, kAnalyticConstants, q);
    q.shoulder_hue_keep = false;
    const auto shoulder = grade_master(sdr, f, FrameScalars{}, kAnalyticConstants, q);
    ASSERT_TRUE(kept && shoulder);
    const auto weights = normalized_primary_matrix(Primaries::Rec709)[1];
    for (int x = 16; x < 192; x += 32) {
        const std::size_t i = std::size_t(8 * 192 + x);
        const float* sd = patches[x / 32];
        double was = 0, now = 0;
        for (int c = 0; c < 3; ++c) was += weights[c] * shoulder->nits.plane(c)[i], now += weights[c] * kept->nits.plane(c)[i];
        EXPECT_NEAR(now / was, 1.0, 2e-3) << "patch " << x / 32;
        for (int c = 0; c < 3; ++c)   // the viewer's picture and the master are one picture
            EXPECT_NEAR(kept->nits.plane(c)[i] / (kept->network.buffer().plane(c)[i] * 10000.0), 1.0, 3e-3) << "patch " << x / 32;
        if (x / 32 >= 4) {
            for (int c = 0; c < 3; ++c) EXPECT_EQ(kept->nits.plane(c)[i], shoulder->nits.plane(c)[i]) << "patch " << x / 32;
            continue;
        }
        // How far the middle channel sits between the lowest and the highest, against plain BT.1886's.
        const auto place = [](double a, double b, double c) {
            const double hi = std::max({a, b, c}), lo = std::min({a, b, c});
            return (a + b + c - 2 * lo - hi) / (hi - lo);   // 0 to 1
        };
        const double sdr_place = place(std::pow(sd[0], 2.4), std::pow(sd[1], 2.4), std::pow(sd[2], 2.4));
        const auto at = [&](const auto& m) { return place(m->nits.plane(0)[i], m->nits.plane(1)[i], m->nits.plane(2)[i]); };
        EXPECT_LT(std::abs(at(kept) - sdr_place), 0.35 * std::abs(at(shoulder) - sdr_place)) << "patch " << x / 32;
    }
}
