#include <gtest/gtest.h>

#include <cmath>
#include <random>
#include <vector>

#include "rudra/core/motion_clean.hpp"

using namespace rudra;

namespace {
// A picture with detail at several scales (8-bit code units): smoothed random texture (as a photograph has; a sum of
// sines repeats, and block matching rightly cannot tell its repeats apart), a soft gradient and a bright patch.
float scene(float x, float y) {
    static const std::vector<float> tex = [] {
        std::mt19937 rng(7);
        std::uniform_real_distribution<float> u(-1.f, 1.f);
        std::vector<float> a(512 * 512), b(512 * 512);
        for (auto& v : a) v = u(rng);
        for (int y = 0; y < 512; ++y)   // a 3 x 3 mean: detail of 2 to 4 pixels
            for (int x = 0; x < 512; ++x) {
                float s = 0;
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx) s += a[std::size_t((y + dy) & 511) * 512 + ((x + dx) & 511)];
                b[std::size_t(y) * 512 + x] = s / 9.f;
            }
        return b;
    }();
    const float fx = x + 128.f, fy = y + 128.f;
    const int x0 = int(std::floor(fx)), y0 = int(std::floor(fy));
    const float ax = fx - float(x0), ay = fy - float(y0);
    auto t = [&](int xx, int yy) { return tex[std::size_t(yy & 511) * 512 + std::size_t(xx & 511)]; };
    const float v = (t(x0, y0) * (1 - ax) + t(x0 + 1, y0) * ax) * (1 - ay) + (t(x0, y0 + 1) * (1 - ax) + t(x0 + 1, y0 + 1) * ax) * ay;
    return 110.f + 60.f * v + 0.2f * x + (x > 60 && x < 90 && y > 40 && y < 70 ? 50.f : 0.f);
}

YuvFrame make(int w, int h, float ox, float oy, float noise, unsigned seed) {
    YuvFrame f;
    f.width = w, f.height = h, f.cw = w / 2, f.ch = h / 2;
    f.y.resize(std::size_t(w) * h), f.u.resize(std::size_t(f.cw) * f.ch), f.v.resize(f.u.size());
    std::mt19937 rng(seed);
    std::normal_distribution<float> n(0.f, noise);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) f.y[std::size_t(y) * w + x] = scene(float(x) - ox, float(y) - oy) + (noise > 0 ? n(rng) : 0.f);
    for (int y = 0; y < f.ch; ++y)
        for (int x = 0; x < f.cw; ++x) {
            const float s = scene(2.f * x - ox, 2.f * y - oy);
            f.u[std::size_t(y) * f.cw + x] = 128.f + 0.2f * (s - 110.f) + (noise > 0 ? 0.5f * n(rng) : 0.f);
            f.v[std::size_t(y) * f.cw + x] = 128.f - 0.15f * (s - 110.f) + (noise > 0 ? 0.5f * n(rng) : 0.f);
        }
    return f;
}

double rms(const std::vector<float>& a, const std::vector<float>& b, int w, int h, int margin) {
    double s = 0;
    std::size_t n = 0;
    for (int y = margin; y < h - margin; ++y)
        for (int x = margin; x < w - margin; ++x) {
            const double d = a[std::size_t(y) * w + x] - b[std::size_t(y) * w + x];
            s += d * d, ++n;
        }
    return std::sqrt(s / double(n));
}
}  // namespace

TEST(MotionClean, BlockMatchingFindsAShift) {
    const YuvFrame cur = make(256, 160, 0, 0, 0, 1), ref = make(256, 160, 5.5f, -3.f, 0, 2);
    const MotionField f = estimate_motion(cur, ref);
    int good = 0, n = 0;
    for (int j = 2; j < f.rows - 2; ++j)
        for (int i = 2; i < f.cols - 2; ++i, ++n) {
            const std::size_t k = std::size_t(j) * f.cols + i;
            good += std::fabs(f.dx[k] - 5.5f) <= 0.5f && std::fabs(f.dy[k] + 3.f) <= 0.5f;
        }
    EXPECT_GT(good, n * 9 / 10);
}

TEST(MotionClean, NoiseThatChangesEveryFrameAveragesOutAndDetailStays) {
    // The codec's damage stands in as noise of 3 codes, different in every frame; the picture moves 3 px a frame.
    const int w = 256, h = 160;
    const YuvFrame truth = make(w, h, 6, 0, 0, 0);
    std::vector<YuvFrame> fr;
    for (int k = 0; k < 5; ++k) fr.push_back(make(w, h, float(3 * k), 0, 3.f, 10 + k));
    const YuvFrame out = motion_clean_frame(fr[2], {&fr[0], &fr[1], &fr[3], &fr[4]});
    const double before = rms(fr[2].y, truth.y, w, h, 12), after = rms(out.y, truth.y, w, h, 12);
    EXPECT_LT(after, 0.6 * before) << before << " -> " << after;
    EXPECT_LT(rms(out.u, truth.u, w / 2, h / 2, 6), rms(fr[2].u, truth.u, w / 2, h / 2, 6));
    // The detail is the scene's, not smoothed away: the cleaned frame is closer to the clean one than a blur would be.
    std::vector<float> blur = fr[2].y;
    for (int y = 1; y < h - 1; ++y)
        for (int x = 1; x < w - 1; ++x) {
            float s = 0;
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx) s += fr[2].y[std::size_t(y + dy) * w + x + dx];
            blur[std::size_t(y) * w + x] = s / 9.f;
        }
    EXPECT_LT(after, rms(blur, truth.y, w, h, 12));
}

TEST(MotionClean, SomethingNewInANeighbourIsNotSmearedIn) {
    const int w = 192, h = 128;
    YuvFrame cur = make(w, h, 0, 0, 0, 1);
    YuvFrame nb = cur;
    for (int y = 50; y < 90; ++y)
        for (int x = 100; x < 150; ++x) nb.y[std::size_t(y) * w + x] = 235.f;   // a white card in the neighbour only
    const YuvFrame out = motion_clean_frame(cur, {&nb, &nb});
    float worst = 0;   // how far any pixel inside it went towards the card
    for (int y = 56; y < 84; ++y)
        for (int x = 106; x < 144; ++x) worst = std::max(worst, out.y[std::size_t(y) * w + x] - cur.y[std::size_t(y) * w + x]);
    EXPECT_LT(worst, 1.0f);
}

TEST(MotionClean, StrengthZeroAndAMissingNeighbourChangeNothing) {
    const YuvFrame a = make(64, 48, 0, 0, 2.f, 1), b = make(64, 48, 1, 0, 2.f, 2);
    MotionCleanOptions o;
    o.strength = 0.f;
    EXPECT_EQ(motion_clean_frame(a, {&b}, o).y, a.y);
    EXPECT_EQ(motion_clean_frame(a, {}).y, a.y);
    const YuvFrame small = make(32, 24, 0, 0, 2.f, 3);
    EXPECT_EQ(motion_clean_frame(a, {&small}).y, a.y);   // another size is not used
}

TEST(MotionClean, AShotComesOutInOrderAndNothingCrossesACut) {
    const int w = 96, h = 64;
    MotionClean mc;
    std::vector<YuvFrame> in;
    for (int k = 0; k < 10; ++k) {
        YuvFrame f = make(w, h, float(k), 0, 2.f, 100 + k);
        if (k >= 5)
            for (auto& v : f.y) v = 255.f - v;   // a cut: another picture from frame 5
        in.push_back(f);
    }
    std::vector<YuvFrame> out;
    for (auto& f : in) {
        mc.push(f);
        while (mc.ready()) out.push_back(mc.pop());
    }
    mc.finish();
    while (mc.ready()) out.push_back(mc.pop());
    ASSERT_EQ(out.size(), in.size());
    // Frame 5, the first after the cut, cleaned with 6 and 7 only.
    EXPECT_EQ(out[5].y, motion_clean_frame(in[5], {&in[6], &in[7]}).y);
    EXPECT_EQ(out[4].y, motion_clean_frame(in[4], {&in[3], &in[2]}).y);
    EXPECT_TRUE(motion_clean_cut(in[4], in[5]));
    EXPECT_FALSE(motion_clean_cut(in[3], in[4]));
}
