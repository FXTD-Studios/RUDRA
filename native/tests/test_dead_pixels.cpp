#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <random>

#include "rudra/core/dead_pixels.hpp"
#include "rudra/deliver/master.hpp"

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

// 5 Dec 2026: a scene with texture that moves `seed` x 5 pixels a frame (soft blobs on a level of `base`), grain of
// `grain` codes, 96 x 96.
PlanarBuffer moving(int seed, float base = 0.35f, float grain = 0.01f, int w = 96, int h = 96) {
    PlanarBuffer b(3, h, w);
    std::mt19937 rng(1000 + seed);
    std::normal_distribution<float> noise(0.f, grain);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const float u = float(x + 5 * seed), v = float(y + 2 * seed);
            const float tex = 0.12f * std::sin(u * 0.21f) * std::cos(v * 0.17f) + 0.06f * std::sin((u + v) * 0.09f);
            for (int c = 0; c < 3; ++c) b.at(c, y, x) = std::clamp(base + tex * (1.f - 0.2f * c) + noise(rng), 0.f, 1.f);
        }
    return b;
}

// A photosite as a debayer leaves it: the centre, its 4 direct neighbours at half, the diagonals at a quarter, in one
// channel (a hot red photosite in linear light, shown in display codes).
void hot_photosite(PlanarBuffer& b, int x, int y, int c, float lin) {
    for (int dy = -1; dy <= 1; ++dy)
        for (int dx = -1; dx <= 1; ++dx) {
            const float share = (dx == 0 && dy == 0) ? 1.f : (dx == 0 || dy == 0) ? 0.5f : 0.25f;
            float& v = b.at(c, y + dy, x + dx);
            v = std::min(1.f, std::pow(std::pow(v, 2.4f) + share * lin, 1.f / 2.4f));
        }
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
    for (const auto& d : r) EXPECT_EQ(d.mask, kDeadPixelCentre) << "a pixel-sharp fault is one pixel";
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

TEST(DeadPixels, FindsBorderPixelsAndCorrectsOnlyVisibleProxyResiduals) {
    DeadPixelFinder finder;
    for (int i = 0; i < 12; ++i) {
        PlanarBuffer b(3, 64, 64, 0.15f + 0.01f * i);
        for (int c = 0; c < 3; ++c) {
            b.at(c, 0, 0) = 1.f;
            b.at(c, 63, 42) = 1.f;
            b.at(c, 16, 62) = 1.f;
            b.at(c, 48, 2) = 1.f;
        }
        ASSERT_TRUE(finder.add(b));
    }
    const auto found = finder.result();
    ASSERT_EQ(found.size(), 4u);
    PlanarBuffer tiny(3, 16, 16, 0.2f);
    for (int c = 0; c < 3; ++c) tiny.at(c, 4, 15) = 0.65f;
    EXPECT_EQ(fix_dead_pixels(tiny, found, 64, 64), 1);
    EXPECT_NEAR(tiny.at(0, 4, 15), 0.2f, 1e-6);
    EXPECT_EQ(fix_dead_pixels(tiny, found, 64, 64), 0);
}

TEST(DeadPixels, LockedCameraKeepsStrongestCandidatesForReview) {
    DeadPixelFinder finder;
    PlanarBuffer b(3, 160, 160, 0.18f);
    for (int y = 10; y < 150; y += 15)
        for (int x = 10; x < 150; x += 15) b.at(0, y, x) = 0.55f;
    b.at(0, 145, 145) = 1.f;
    for (int i = 0; i < 12; ++i) ASSERT_TRUE(finder.add(b));
    const auto found = finder.result();
    EXPECT_TRUE(finder.crowded());
    ASSERT_EQ(found.size(), 64u);
    EXPECT_EQ(found.front().x, 145);
    EXPECT_EQ(found.front().y, 145);
    for (const auto& d : found) EXPECT_EQ(d.doubt, DeadPixelDoubt::StillArea);
}

TEST(DeadPixels, IntermittentEvidenceRequiresExplicitReview) {
    DeadPixelFinder finder;
    for (int i = 0; i < 12; ++i) {
        PlanarBuffer b(3, 64, 64, 0.2f + 0.01f * i);
        if (i < 9) b.at(0, 32, 32) = 0.37f + 0.01f * i;
        ASSERT_TRUE(finder.add(b));
    }
    auto found = finder.result();
    ASSERT_EQ(found.size(), 1u);
    EXPECT_EQ(found[0].doubt, DeadPixelDoubt::Review);
    const auto restored = dead_pixels_from_json(dead_pixels_json(found));
    ASSERT_EQ(restored.size(), 1u);
    EXPECT_EQ(restored[0].doubt, DeadPixelDoubt::Review);
}

TEST(DeadPixels, AListRoundTripsThroughJson) {
    std::vector<DeadPixel> a{{3, 4, DeadPixelKind::Stuck, 1.f, 0.f, 0.f, 9}, {10, 2, DeadPixelKind::Dead, 0, 0, 0, 5}};
    a[1].mask = kDeadPixelCentre | (kDeadPixelCentre << 1) | (kDeadPixelCentre >> 7);
    a[1].doubt = DeadPixelDoubt::StillArea;
    const auto b = dead_pixels_from_json(dead_pixels_json(a));
    ASSERT_EQ(b.size(), 2u);
    EXPECT_EQ(b[0].x, 3);
    EXPECT_EQ(b[0].kind, DeadPixelKind::Stuck);
    EXPECT_EQ(b[0].mask, kDeadPixelCentre);
    EXPECT_EQ(b[0].doubt, DeadPixelDoubt::None);
    EXPECT_EQ(b[1].frames, 5);
    EXPECT_EQ(b[1].mask, a[1].mask);
    EXPECT_EQ(b[1].spot_pixels(), 3);
    EXPECT_EQ(b[1].doubt, DeadPixelDoubt::StillArea);
    EXPECT_TRUE(dead_pixels_from_json("not json").empty());
    // A list kept before 5 Dec 2026 (no spot, no doubt) reads as single, sure pixels.
    const auto old = dead_pixels_from_json(R"([{"x":5,"y":6,"k":0,"r":1,"g":1,"b":1,"n":12}])");
    ASSERT_EQ(old.size(), 1u);
    EXPECT_EQ(old[0].mask, kDeadPixelCentre);
    EXPECT_EQ(old[0].doubt, DeadPixelDoubt::None);
}

// 5 Dec 2026 (accuracy review): what the first finder missed.

TEST(DeadPixels, AHotPixelOnBlackIsFound) {
    // The first finder did not count a frame whose surroundings were dark, where a hot pixel shows best.
    DeadPixelFinder f;
    for (int i = 0; i < 12; ++i) {
        PlanarBuffer b = moving(i, 0.02f, 0.004f);
        for (int c = 0; c < 3; ++c) b.at(c, 40, 50) = 0.45f;
        ASSERT_TRUE(f.add(b));
    }
    const auto r = f.result();
    ASSERT_EQ(r.size(), 1u);
    EXPECT_EQ(r[0].x, 50);
    EXPECT_EQ(r[0].y, 40);
    EXPECT_EQ(r[0].kind, DeadPixelKind::Hot);
    EXPECT_EQ(r[0].doubt, DeadPixelDoubt::None);
}

TEST(DeadPixels, AFaultThroughTheDebayerIsFoundAndFixedWhole) {
    // A hot red photosite spreads over 3 x 3 pixels in the debayered frame: found as one spot, and the fix takes the
    // whole spot out (the first finder fixed the centre only and left a red ring, when it found it at all).
    DeadPixelFinder f;
    for (int i = 0; i < 12; ++i) {
        PlanarBuffer b = moving(i, 0.25f);
        hot_photosite(b, 47, 33, 0, 0.6f);
        ASSERT_TRUE(f.add(b));
    }
    const auto r = f.result();
    ASSERT_EQ(r.size(), 1u);
    EXPECT_LE(std::abs(r[0].x - 47), 1);
    EXPECT_LE(std::abs(r[0].y - 33), 1);
    EXPECT_EQ(r[0].kind, DeadPixelKind::Stuck);   // one channel: red
    EXPECT_GE(r[0].spot_pixels(), 5);
    EXPECT_LE(r[0].spot_pixels(), 9);
    PlanarBuffer clean = moving(20, 0.25f), b = clean;
    hot_photosite(b, 47, 33, 0, 0.6f);
    fix_dead_pixels(b, r);
    float worst = 0;
    for (int y = 30; y <= 36; ++y)
        for (int x = 44; x <= 50; ++x) worst = std::max(worst, std::fabs(b.at(0, y, x) - clean.at(0, y, x)));
    EXPECT_LT(worst, 0.06f) << "no red ring left round it";
}

TEST(DeadPixels, TwoBrokenPhotositesSideBySideAreOneSpot) {
    DeadPixelFinder f;
    for (int i = 0; i < 12; ++i) {
        PlanarBuffer b = moving(i, 0.3f);
        b.at(1, 60, 30) = 1.f, b.at(1, 60, 31) = 1.f;   // stuck green, two pixels
        ASSERT_TRUE(f.add(b));
    }
    const auto r = f.result();
    ASSERT_EQ(r.size(), 1u);
    EXPECT_EQ(r[0].y, 60);
    EXPECT_GE(r[0].spot_pixels(), 2);
}

TEST(DeadPixels, GrainInTheShadowsIsNotASensor) {
    // Heavy grain in a dark scene: noise lines up over a few frames somewhere in a frame of a million pixels; the finder
    // asks a fault to stand clear of the frame's own noise at that level in nearly every frame that could show it.
    DeadPixelFinder f;
    for (int i = 0; i < 12; ++i) ASSERT_TRUE(f.add(moving(i, 0.06f, 0.03f, 256, 256)));
    EXPECT_TRUE(f.result().empty());
}

TEST(DeadPixels, ALightThatStaysPutInAStillShotIsKeptButDoubted) {
    // A locked-off shot: nothing moves but the grain, so a small lamp in the scene is in every frame at the same pixel,
    // as a hot pixel is. It is kept (it may be one) with its doubt, for the user to look at.
    DeadPixelFinder f;
    for (int i = 0; i < 12; ++i) {
        PlanarBuffer b = moving(0, 0.3f);   // the same picture each frame
        std::mt19937 rng(i);
        std::normal_distribution<float> grain(0.f, 0.008f);
        for (auto& v : b.span()) v = std::clamp(v + grain(rng), 0.f, 1.f);
        for (int c = 0; c < 3; ++c) b.at(c, 48, 48) = 0.95f;
        ASSERT_TRUE(f.add(b));
    }
    EXPECT_TRUE(f.scene_still());
    const auto r = f.result();
    ASSERT_EQ(r.size(), 1u);
    EXPECT_EQ(r[0].doubt, DeadPixelDoubt::StillArea);
    EXPECT_STRNE(dead_pixel_doubt_text(r[0].doubt), "");
}

TEST(DeadPixels, AGroupOfLightsIsDoubted) {
    DeadPixelFinder f;
    for (int i = 0; i < 12; ++i) {
        PlanarBuffer b = moving(i, 0.2f, 0.01f, 128, 128);
        for (int k = 0; k < 3; ++k)
            for (int c = 0; c < 3; ++c) b.at(c, 60 + 6 * k, 40 + 9 * k) = 0.9f;
        for (int c = 0; c < 3; ++c) b.at(c, 20, 110) = 0.9f;   // and one on its own, far from them
        ASSERT_TRUE(f.add(b));
    }
    const auto r = f.result();
    ASSERT_EQ(r.size(), 4u);
    int group = 0;
    for (const auto& d : r) {
        if (d.x == 110) EXPECT_EQ(d.doubt, DeadPixelDoubt::None);
        else group += d.doubt == DeadPixelDoubt::Group;
    }
    EXPECT_EQ(group, 3);
}

TEST(DeadPixels, AFixedSpotLeavesThePictureAroundIt) {
    PlanarBuffer b = moving(3, 0.4f);
    const PlanarBuffer before = b;
    DeadPixel d;
    d.x = 20, d.y = 20;
    d.mask = kDeadPixelCentre | (kDeadPixelCentre << 1) | (kDeadPixelCentre << 7);   // centre, right, below
    for (int c = 0; c < 3; ++c) b.at(c, 20, 20) = b.at(c, 20, 21) = b.at(c, 21, 20) = 1.f;
    EXPECT_EQ(fix_dead_pixels(b, std::span<const DeadPixel>(&d, 1)), 1);
    int changed = 0;
    for (int c = 0; c < 3; ++c)
        for (int y = 0; y < b.height(); ++y)
            for (int x = 0; x < b.width(); ++x)
                if (b.at(c, y, x) != before.at(c, y, x)) {
                    ++changed;
                    EXPECT_TRUE((y == 20 && (x == 20 || x == 21)) || (y == 21 && x == 20)) << x << "," << y;
                    EXPECT_NEAR(b.at(c, y, x), before.at(c, y, x), 0.08f);
                }
    EXPECT_LE(changed, 9);
}

// 5 Dec 2026: a spot added by hand, and the fix travelling with the render's request.

TEST(DeadPixels, AClickNearAPixelFindsItAndItsSpread) {
    PlanarBuffer b = moving(2, 0.3f);
    hot_photosite(b, 40, 30, 1, 0.7f);   // a hot green photosite, spread by the debayer
    const auto d = dead_pixel_at(b, 42, 31);   // the click lands two pixels off
    ASSERT_TRUE(d.has_value());
    EXPECT_EQ(d->x, 40);
    EXPECT_EQ(d->y, 30);
    EXPECT_TRUE(d->by_hand);
    EXPECT_EQ(d->frames, 0);
    EXPECT_GE(d->spot_pixels(), 3);   // its spread too
    EXPECT_FALSE(dead_pixel_at(moving(2, 0.3f), 42, 31).has_value()) << "nothing stands out on the plain picture";
    const auto back = dead_pixels_from_json(dead_pixels_json(std::vector<DeadPixel>{*d}));
    ASSERT_EQ(back.size(), 1u);
    EXPECT_TRUE(back[0].by_hand);
    EXPECT_EQ(back[0].mask, d->mask);
}

TEST(DeadPixels, TheFixTravelsWithTheRendersRequest) {
    MasterRequest q;
    EXPECT_EQ(master_request_json(q).find("dead_pixels"), std::string::npos);   // none: not written, as before
    DeadPixel d;
    d.x = 12, d.y = 9;
    q.dead_pixels = {d};
    q.dead_pixels_width = 64, q.dead_pixels_height = 64;
    const auto r = master_request_from_json(master_request_json(q));
    ASSERT_TRUE(bool(r));
    ASSERT_EQ(r->dead_pixels.size(), 1u);
    EXPECT_EQ(r->dead_pixels[0].x, 12);
    EXPECT_EQ(r->dead_pixels_width, 64);
    PlanarBuffer b = frame(4);
    ASSERT_GT(b.at(0, 9, 12), 0.95f);
    apply_dead_pixel_fix(b, *r);
    EXPECT_LT(b.at(0, 9, 12), 0.6f);
    PlanarBuffer half(3, 32, 32, 0.3f);   // a frame of another size takes the spots scaled
    half.at(0, 4, 6) = 1.f;
    apply_dead_pixel_fix(half, *r);
    EXPECT_NEAR(half.at(0, 4, 6), 0.3f, 1e-6f);
}

// 10 Dec 2026 (the Dead pixels page, approved design): the Stands out view counts, for each pixel, the frames it stood
// out in; the sensor's faults stood out in all of them, the scene's texture in few.
TEST(DeadPixels, StoodOutCountsShowTheFaultsInEveryFrame) {
    DeadPixelFinder f;
    EXPECT_TRUE(f.stood_out_counts().empty());
    for (int i = 0; i < 6; ++i) ASSERT_TRUE(f.add(frame(i * 7)));
    const auto n = f.stood_out_counts();
    ASSERT_EQ(n.size(), std::size_t(64 * 64));
    EXPECT_EQ(n[9 * 64 + 12], 6) << "hot";
    EXPECT_EQ(n[30 * 64 + 40], 6) << "stuck red";
    EXPECT_EQ(n[50 * 64 + 25], 6) << "dead";
    int many = 0;
    for (std::size_t i = 0; i < n.size(); ++i) many += n[i] >= 5;
    EXPECT_EQ(many, 3) << "only the three faults stood out in (nearly) every frame";
}

// The trace of a spot: its patch, its code against its ring, and whether it stood out, one entry a frame read.
TEST(DeadPixels, TracesFollowEachSpotThroughTheFrames) {
    DeadPixelFinder f;
    std::vector<PlanarBuffer> frames;
    for (int i = 0; i < 5; ++i) frames.push_back(frame(i * 7));
    for (const auto& b : frames) ASSERT_TRUE(f.add(b));
    auto r = f.result();
    ASSERT_EQ(r.size(), 3u);
    std::vector<DeadPixelTrace> t;
    for (const auto& b : frames) add_dead_pixel_traces(b, r, t);
    ASSERT_EQ(t.size(), 3u);
    for (std::size_t s = 0; s < r.size(); ++s) {
        ASSERT_EQ(t[s].patch.size(), 5u);
        ASSERT_EQ(t[s].patch[0].size(), std::size_t(kDeadPixelPatch * kDeadPixelPatch * 3));
        ASSERT_EQ(t[s].code.size(), 5u);
        for (int i = 0; i < 5; ++i) EXPECT_EQ(t[s].stood[std::size_t(i)], 1) << "spot " << s << ", frame " << i;
        const auto& p = t[s].patch[2];
        const std::size_t centre = std::size_t((kDeadPixelPatch / 2) * kDeadPixelPatch + kDeadPixelPatch / 2) * 3;
        if (r[s].kind == DeadPixelKind::Hot) {
            EXPECT_EQ(p[centre], 255);
            EXPECT_GT(t[s].code[2] - t[s].ring[2], 0.4f);
        }
        if (r[s].kind == DeadPixelKind::Stuck) {
            EXPECT_EQ(t[s].channel, 0) << "stuck red is told by red";
            EXPECT_EQ(p[centre], 255);
        }
        if (r[s].kind == DeadPixelKind::Dead) {
            EXPECT_EQ(p[centre + 1], 0);
            EXPECT_GT(t[s].ring[2] - t[s].code[2], 0.4f);
        }
    }
    // A pixel of the scene does not stand out: a trace at a plain spot says so.
    DeadPixel plain;
    plain.x = 5, plain.y = 30, plain.r = plain.g = plain.b = 0.3f;
    std::vector<DeadPixelTrace> q;
    for (const auto& b : frames) add_dead_pixel_traces(b, std::span<const DeadPixel>(&plain, 1), q);
    for (auto s : q[0].stood) EXPECT_EQ(s, 0);
}
