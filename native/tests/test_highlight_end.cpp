// 1.5 checklist row 72 (9 Dec 2026): Auto's Source per shot from how the highlights end (core/highlight_end.hpp).
// The expected numbers are tools/step16_source_curve.frame_features' own on the same pictures (numpy, 9 Dec).

#include <gtest/gtest.h>

#include <algorithm>
#include <vector>

#include "rudra/core/highlight_end.hpp"

namespace rudra {
namespace {

constexpr int W = 960, H = 540;

// R carries the code; G and B stay under it, so max(R, G, B) is R (as the numpy reference builds them).
PlanarBuffer picture(const std::vector<int>& red, int w, int h) {
    PlanarBuffer b(3, h, w);
    for (std::size_t i = 0; i < red.size(); ++i) {
        const int r = red[i];
        b.plane(0)[i] = float(r) / 255.0f;
        b.plane(1)[i] = float((r * 9) / 10) / 255.0f;
        b.plane(2)[i] = float((r * 3) / 4) / 255.0f;
    }
    return b;
}

// A smooth rise to 254 that never reaches 255, but for six isolated white pixels: a soft roll-off.
std::vector<int> soft_red() {
    std::vector<int> r(std::size_t(W) * H);
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            const int t = 959 - x;
            r[std::size_t(y) * W + x] = x < 600 ? (x * 200) / 600 : 254 - (t * t) / 2600;
        }
    for (int y = 0; y < H; y += 100) r[std::size_t(y) * W + 958] = 255;
    return r;
}

// A ramp that clips: every column from 800 on is a flat 255.
std::vector<int> clip_red() {
    std::vector<int> r(std::size_t(W) * H);
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) r[std::size_t(y) * W + x] = std::min(255, (x * 255) / 800);
    return r;
}

TEST(HighlightEnd, TheMeasuresAreStep16sOwn) {
    const HighlightEnd s = highlight_end_frame(picture(soft_red(), W, H));
    EXPECT_NEAR(s.top230, -0.5757147030034616, 1e-9);
    EXPECT_NEAR(s.pile255, -9.612128926452492, 1e-9);
    EXPECT_DOUBLE_EQ(s.flat255, 0.0);   // the six whites each have a darker neighbour
    EXPECT_EQ(s.frames, 1);
    const HighlightEnd c = highlight_end_frame(picture(clip_red(), W, H));
    EXPECT_NEAR(c.top230, -0.6056767585757321, 1e-9);
    EXPECT_NEAR(c.pile255, 5.68528564120332, 1e-9);
    EXPECT_DOUBLE_EQ(c.flat255, 1.0);
}

TEST(HighlightEnd, AWiderFrameIsReadAt960Wide) {
    // The soft picture at twice the size, in 2 x 2 blocks: the area resize gives the 960-wide picture back exactly.
    const auto small = soft_red();
    std::vector<int> big(std::size_t(2 * W) * (2 * H));
    for (int y = 0; y < 2 * H; ++y)
        for (int x = 0; x < 2 * W; ++x) big[std::size_t(y) * (2 * W) + x] = small[std::size_t(y / 2) * W + x / 2];
    const HighlightEnd a = highlight_end_frame(picture(big, 2 * W, 2 * H));
    const HighlightEnd b = highlight_end_frame(picture(small, W, H));
    EXPECT_DOUBLE_EQ(a.top230, b.top230);
    EXPECT_DOUBLE_EQ(a.pile255, b.pile255);
    EXPECT_DOUBLE_EQ(a.flat255, b.flat255);
    // A dark picture never reaches near white: log10(1e-5).
    const HighlightEnd d = highlight_end_frame(picture(std::vector<int>(std::size_t(64) * 32, 90), 64, 32));
    EXPECT_NEAR(d.top230, -5.0, 1e-12);
    EXPECT_DOUBLE_EQ(d.flat255, 0.0);
    EXPECT_EQ(highlight_end_frame(PlanarBuffer{}).frames, 0);
}

TEST(HighlightEnd, TheRuleIsTheRegisteredOne) {
    const PictureSource soft = source_from_highlights(highlight_end_frame(picture(soft_red(), W, H)));
    EXPECT_EQ(soft.curve, SourceCurve::Reinhard);
    EXPECT_TRUE(soft.soft);
    EXPECT_NE(soft.reason.find("roll off softly"), std::string::npos) << soft.reason;
    const PictureSource clipped = source_from_highlights(highlight_end_frame(picture(clip_red(), W, H)));
    EXPECT_EQ(clipped.curve, SourceCurve::Bt1886Shoulder);
    EXPECT_NE(clipped.reason.find("pile up at 255"), std::string::npos) << clipped.reason;
    // Each condition alone keeps the shoulder; each limit itself is not past it.
    auto f = [](double top, double pile, double flat) { return HighlightEnd{top, pile, flat, 1}; };
    EXPECT_EQ(source_from_highlights(f(-1.5, -4.0, 0.0)).curve, SourceCurve::Reinhard);
    EXPECT_EQ(source_from_highlights(f(-2.5, -4.0, 0.0)).reason, "the shot does not reach near white");
    EXPECT_EQ(source_from_highlights(f(-1.5, -2.0, 0.0)).reason, "the highlights pile up at 255 (a hard clip)");
    EXPECT_EQ(source_from_highlights(f(-1.5, -4.0, 0.02)).reason, "flat clipped areas at 255");
}

TEST(HighlightEnd, AShotIsTheMeanOfUpToTwelveFramesSpreadOverIt) {
    const std::vector<HighlightEnd> fr{{-1.0, -6.0, 0.0, 1}, {-2.0, 0.0, 0.1, 1}};
    const HighlightEnd m = highlight_end_mean(fr);
    EXPECT_DOUBLE_EQ(m.top230, -1.5);
    EXPECT_DOUBLE_EQ(m.pile255, -3.0);
    EXPECT_DOUBLE_EQ(m.flat255, 0.05);
    EXPECT_EQ(m.frames, 2);
    EXPECT_EQ(highlight_end_mean({}).frames, 0);
    EXPECT_EQ(highlight_end_picks(5), (std::vector<int>{0, 1, 2, 3, 4}));
    const auto p = highlight_end_picks(100);
    ASSERT_EQ(p.size(), 12u);
    EXPECT_EQ(p.front(), 0);
    EXPECT_EQ(p.back(), 99);
    EXPECT_EQ(p[1], 9);   // round(99 / 11)
    EXPECT_TRUE(highlight_end_picks(0).empty());
}

}  // namespace
}  // namespace rudra
