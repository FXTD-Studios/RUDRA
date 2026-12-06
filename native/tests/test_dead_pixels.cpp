#include <gtest/gtest.h>

#include <random>

#include "rudra/core/dead_pixels.hpp"

using namespace rudra;

namespace {
// A frame of soft gradient and mild noise that changes with `seed` (the scene moves), with the sensor's three
// faults at the same place in each: hot (12, 9), stuck red (40, 30), dead (25, 50) on a bright patch.
PlanarBuffer frame(int seed, bool faults = true, int w = 64, int h = 64) {
    PlanarBuffer b(3, h, w);
    std::mt19937 rng(seed);
    std::normal_distribution<float> noise(0.f, 0.01f);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            for (int c = 0; c < 3; ++c)
                b.at(c, y, x) = std::clamp(0.15f + 0.3f * float(x + seed) / w + noise(rng), 0.f, 1.f);
    for (int y = 44; y < std::min(58, h); ++y)   // the bright patch, clipped to a smaller frame (no write outside it)
        for (int x = 18; x < std::min(32, w); ++x)
            for (int c = 0; c < 3; ++c) b.at(c, y, x) = 0.7f + noise(rng);
    if (faults && w >= 64 && h >= 64) {   // the planted faults sit up to row 50: only in a frame that holds them
        for (int c = 0; c < 3; ++c) b.at(c, 9, 12) = 1.f;
        b.at(0, 30, 40) = 1.f;
        for (int c = 0; c < 3; ++c) b.at(c, 50, 25) = 0.f;
    }
    return b;
}
}  // namespace

TEST(DeadPixels, FindsHotStuckAndDeadPixelsThatStayInEveryFrame) {
    DeadPixelFinder f;
    for (int i = 0; i < 6; ++i) ASSERT_TRUE(f.add(frame(i * 7)));
    auto r = f.result();
    ASSERT_EQ(r.size(), 3u);
    std::sort(r.begin(), r.end(), [](const DeadPixel& a, const DeadPixel& b) { return a.y < b.y; });
    EXPECT_EQ(r[0].x, 12);
    EXPECT_EQ(r[0].y, 9);
    EXPECT_EQ(r[0].kind, DeadPixelKind::Hot);
    EXPECT_EQ(r[1].x, 40);
    EXPECT_EQ(r[1].kind, DeadPixelKind::Stuck);
    EXPECT_EQ(r[2].x, 25);
    EXPECT_EQ(r[2].y, 50);
    EXPECT_EQ(r[2].kind, DeadPixelKind::Dead);
    EXPECT_EQ(r[0].frames, 6);
}

TEST(DeadPixels, AGlintInOneFrameIsNotASensorFault) {
    DeadPixelFinder f;
    for (int i = 0; i < 6; ++i) {
        PlanarBuffer b = frame(i * 3, false);
        for (int c = 0; c < 3; ++c) b.at(c, 20 + i, 20) = 1.f;   // a moving glint
        if (i == 2)
            for (int c = 0; c < 3; ++c) b.at(c, 5, 5) = 1.f;     // a star for one frame
        f.add(b);
    }
    EXPECT_TRUE(f.result().empty());
}

TEST(DeadPixels, OneOrTwoFramesCannotTell) {
    DeadPixelFinder f;
    f.add(frame(1));
    f.add(frame(2));
    EXPECT_TRUE(f.result().empty());
    EXPECT_FALSE(f.add(frame(3, true, 32, 32)));   // another size is not counted
    EXPECT_EQ(f.frames(), 2);
}

TEST(DeadPixels, TheFixTakesThePixelFromItsNeighboursAndNothingElse) {
    PlanarBuffer b = frame(4);
    const PlanarBuffer before = b;
    DeadPixelFinder f;
    for (int i = 0; i < 4; ++i) f.add(frame(i));
    const auto r = f.result();
    ASSERT_EQ(r.size(), 3u);
    EXPECT_EQ(fix_dead_pixels(b, r), 3);
    EXPECT_NEAR(b.at(0, 9, 12), before.at(0, 9, 13), 0.05f);
    EXPECT_NEAR(b.at(0, 30, 40), before.at(0, 30, 41), 0.05f);
    EXPECT_NEAR(b.at(1, 50, 25), 0.7f, 0.05f);
    int changed = 0;
    for (int c = 0; c < 3; ++c)
        for (int y = 0; y < b.height(); ++y)
            for (int x = 0; x < b.width(); ++x) changed += b.at(c, y, x) != before.at(c, y, x);
    EXPECT_LE(changed, 9);   // 3 pixels x 3 channels at most
}

TEST(DeadPixels, AFittedPreviewIsFixedWhereThePixelLands) {
    DeadPixelFinder f;
    for (int i = 0; i < 4; ++i) f.add(frame(i));
    const auto r = f.result();
    PlanarBuffer small(3, 48, 48, 0.3f);
    small.at(0, 7, 9) = 1.f;   // the hot pixel at (12, 9) of 64 lands on (9, 7) of 48
    EXPECT_EQ(fix_dead_pixels(small, r, 64, 64), 3);
    EXPECT_NEAR(small.at(0, 7, 9), 0.3f, 1e-6f);
    PlanarBuffer tiny(3, 16, 16, 0.3f);
    EXPECT_EQ(fix_dead_pixels(tiny, r, 64, 64), 0);   // a quarter: averaged away already
}

TEST(DeadPixels, AListRoundTripsThroughJson) {
    std::vector<DeadPixel> a{{3, 4, DeadPixelKind::Stuck, 1.f, 0.f, 0.f, 9}, {10, 2, DeadPixelKind::Dead, 0, 0, 0, 5}};
    const auto b = dead_pixels_from_json(dead_pixels_json(a));
    ASSERT_EQ(b.size(), 2u);
    EXPECT_EQ(b[0].x, 3);
    EXPECT_EQ(b[0].kind, DeadPixelKind::Stuck);
    EXPECT_EQ(b[1].frames, 5);
    EXPECT_TRUE(dead_pixels_from_json("not json").empty());
}
