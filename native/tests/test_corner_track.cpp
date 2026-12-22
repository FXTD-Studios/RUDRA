#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <set>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "rudra/core/corner_track.hpp"
#include "rudra/core/reflection.hpp"
#include "rudra/platform/npy.hpp"

// T1's motion module against the OpenCV calls it ports. The golden (tests/golden/corner_track) holds three synthetic
// frames and what OpenCV made of them with H_feat's settings (tools/t1_motion/make_corner_golden.py). The limits are
// the ones registered for the port in reports/t1_motion/RESULTS.md, section 11.

using namespace rudra;
namespace fs = std::filesystem;

TEST(ReflectionTracking, RotatesScalesAndReturnsToTheAnchor) {
    constexpr int width = 352, height = 192;
    constexpr double angle = 0.035, scale = 1.025;
    auto texture = [](int x, int y) {
        unsigned n = unsigned(x + 997*y) * 2654435761u;
        n ^= n >> 16;
        return double(n * 2246822519u >> 24);
    };
    std::vector<std::uint8_t> a(width*height), b(width*height);
    const double c = std::cos(angle), s = std::sin(angle);
    for (int y = 0; y < height; ++y) for (int x = 0; x < width; ++x) {
        a[y*width+x] = std::uint8_t(texture(x,y));
        const double u = 176 + ((x-180)*c + (y-94)*s)/scale;
        const double v = 96 + ((y-94)*c - (x-180)*s)/scale;
        const int i = int(std::floor(u)), j = int(std::floor(v));
        const double fx = u-i, fy = v-j;
        b[y*width+x] = std::uint8_t(std::lround(
            (1-fy)*((1-fx)*texture(i,j) + fx*texture(i+1,j)) +
            fy*((1-fx)*texture(i,j+1) + fx*texture(i+1,j+1))));
    }
    const Grey8 first{a.data(), width, height, width}, second{b.data(), width, height, width};
    for (int shape = 0; shape < 3; ++shape) {
        SCOPED_TRACE(shape);
        ReflectionWindow r;
        r.cx = r.cy = 0.5f;
        r.w = 0.42f;
        r.h = 0.60f;
        r.feather = 0.07f;
        r.ellipse = shape == 0;
        r.free = shape == 2;
        if (r.free) {
            r.smooth = false;
            r.points = {{-0.5f,-0.5f},{0.5f,-0.5f},{0.5f,0.5f},{-0.5f,0.5f}};
        }
        const auto anchor = r;
        ASSERT_TRUE(track_reflection_window(first, second, r));
        EXPECT_NEAR(r.cx*width, 180, 0.5);
        EXPECT_NEAR(r.cy*height, 94, 0.5);
        EXPECT_NEAR(r.angle_deg, 2.005, 0.5);
        EXPECT_NEAR(r.w/anchor.w, scale, 0.01);
        EXPECT_NEAR(r.h/anchor.h, scale, 0.01);
        ASSERT_TRUE(track_reflection_window(second, first, r));
        EXPECT_NEAR(r.cx*width, 176, 0.5);
        EXPECT_NEAR(r.cy*height, 96, 0.5);
        EXPECT_NEAR(r.angle_deg, 0, 0.5);
        EXPECT_EQ(r.feather, anchor.feather);
        for (std::size_t k = 0; k < anchor.points.size(); ++k) {
            auto p = reflection_point_px(anchor, k, width, height);
            auto q = reflection_point_px(r, k, width, height);
            EXPECT_LT(std::hypot(p[0]-q[0], p[1]-q[1]), 1.0);
        }
    }
}

TEST(ReflectionTracking, FollowsLocalPanForOneHundredFramesAndStopsOnLoss) {
    constexpr int w = 352, h = 160;
    auto frame = [](int f) {
        std::vector<std::uint8_t> px(352 * 160);
        for (int y = 0; y < 160; ++y) for (int x = 0; x < 352; ++x) {
            // A textured pane moving right against a stationary textured background.
            const int u = (x >= 24+f && x < 202+f && y >= 8 && y < 152) ? x-f : x+400;
            unsigned n = unsigned(u + 997*y) * 2654435761u;
            n ^= n >> 16;
            px[y*352+x] = std::uint8_t(n * 2246822519u >> 24);
        }
        return px;
    };
    auto grey = [](const auto& pixels) { return Grey8{pixels.data(), 352, 160, 352}; };
    auto a = frame(0);
    ReflectionWindow r;
    r.cx = 112.f / w; r.w = 96.f / w; r.h = 84.f / h;
    double worst = 0;
    for (int f = 1; f <= 100; ++f) {
        auto b = frame(f);
        ASSERT_TRUE(track_reflection_window(grey(a), grey(b), r)) << f;
        worst = std::max(worst, std::hypot(double(r.cx*w - (112+f)), double(r.cy*h - 80)));
        a.swap(b);
    }
    RecordProperty("max_drift_px", std::to_string(worst));
    EXPECT_LE(worst, 1.0);
    const auto original = r;
    std::vector<std::uint8_t> blank(w*h);
    EXPECT_FALSE(track_reflection_window(grey(a), grey(blank), r));
    EXPECT_EQ(r, original);
    EXPECT_FALSE(track_reflection_window(grey(blank), grey(blank), r));
}

namespace {

const fs::path kDir = fs::path(RUDRA_GOLDEN_DIR) / "corner_track";

struct Frame {
    int w = 0, h = 0;
    std::vector<std::uint8_t> px;
    Grey8 view() const { return Grey8{px.data(), w, h, w}; }
};

Frame load(const std::string& file) {
    Frame f;
    auto a = read_npy(kDir / file);
    EXPECT_TRUE(a) << file;
    if (!a || a->shape.size() != 2) return f;
    f.h = int(a->shape[0]), f.w = int(a->shape[1]);
    f.px.resize(a->data.size());
    for (std::size_t i = 0; i < a->data.size(); ++i) f.px[i] = std::uint8_t(a->data[i]);
    return f;
}

const nlohmann::json& golden() {
    static const nlohmann::json j = [] {
        std::ifstream in(kDir / "index.json");
        return nlohmann::json::parse(in);
    }();
    return j;
}

std::vector<Point2f> points(const nlohmann::json& flat) {
    std::vector<Point2f> p(flat.size() / 2);
    for (std::size_t i = 0; i < p.size(); ++i) p[i] = {flat[2 * i].get<float>(), flat[2 * i + 1].get<float>()};
    return p;
}

std::array<double, 9> matrix(const nlohmann::json& flat) {
    std::array<double, 9> m{};
    for (std::size_t i = 0; i < 9; ++i) m[i] = flat[i].get<double>();
    return m;
}

// The largest distance between where two homographies put the four corners of a w x h frame.
double corner_shift(const std::array<double, 9>& a, const std::array<double, 9>& b, int w, int h) {
    double worst = 0;
    const std::array<std::pair<double, double>, 4> frame = {{{0.0, 0.0}, {w - 1.0, 0.0}, {0.0, h - 1.0}, {w - 1.0, h - 1.0}}};
    for (const auto& [x, y] : frame) {
        const double za = a[6] * x + a[7] * y + a[8], zb = b[6] * x + b[7] * y + b[8];
        const double dx = (a[0] * x + a[1] * y + a[2]) / za - (b[0] * x + b[1] * y + b[2]) / zb;
        const double dy = (a[3] * x + a[4] * y + a[5]) / za - (b[3] * x + b[4] * y + b[5]) / zb;
        worst = std::max(worst, std::hypot(dx, dy));
    }
    return worst;
}

double percentile(std::vector<double> v, double q) {
    std::sort(v.begin(), v.end());
    if (v.empty()) return 0;
    const double at = q * double(v.size() - 1);
    const std::size_t lo = std::size_t(at), hi = std::min(lo + 1, v.size() - 1);
    return v[lo] + (v[hi] - v[lo]) * (at - double(lo));
}

}  // namespace

TEST(CornerTrack, CornersAreOpenCvs) {
    const Frame a = load(golden()["frame_a"].get<std::string>());
    const std::vector<Point2f> want = points(golden()["corners"]);
    const std::vector<Point2f> got = good_corners(a.view());
    ASSERT_GT(want.size(), 100u);
    std::set<std::pair<int, int>> mine;
    for (const Point2f& p : got) mine.insert({int(p.x), int(p.y)});
    std::size_t same = 0;
    for (const Point2f& p : want) same += mine.count({int(p.x), int(p.y)});
    EXPECT_GE(double(same) / double(want.size()), 0.95);   // registered: at least 95 % at the same pixel
    EXPECT_LE(std::abs(double(got.size()) - double(want.size())), 0.05 * double(want.size()));
    // Strongest first, as OpenCV orders them: the first corner is the same one.
    ASSERT_FALSE(got.empty());
    EXPECT_EQ(int(got[0].x), int(want[0].x));
    EXPECT_EQ(int(got[0].y), int(want[0].y));
}

TEST(CornerTrack, TracksAreOpenCvs) {
    const Frame a = load(golden()["frame_a"].get<std::string>());
    const std::vector<Point2f> corners = points(golden()["corners"]);
    for (const auto& [name, c] : golden()["cases"].items()) {
        const Frame b = load(c["frame"].get<std::string>());
        const std::vector<Point2f> want = points(c["tracks"]);
        const CornerTrackOptions o;
        std::vector<Point2f> got;
        std::vector<std::uint8_t> ok;
        track_points(LkPyramid(a.view(), o), LkPyramid(b.view(), o), corners, got, ok, o);
        ASSERT_EQ(got.size(), want.size()) << name;
        std::size_t agree = 0;
        std::vector<double> d;
        for (std::size_t i = 0; i < want.size(); ++i) {
            agree += (ok[i] != 0) == (c["status"][i].get<int>() != 0);
            // The tracks H_feat keeps. Where OpenCV has lost a point, both trackers wander on rounding.
            if (c["kept"][i].get<int>() && ok[i]) d.push_back(std::hypot(got[i].x - want[i].x, got[i].y - want[i].y));
        }
        EXPECT_GE(double(agree) / double(want.size()), 0.95) << name;
        ASSERT_GE(d.size(), 30u) << name;
        EXPECT_LE(percentile(d, 0.5), 0.02) << name;    // registered
        EXPECT_LE(percentile(d, 0.95), 0.1) << name;    // registered
    }
}

TEST(CornerTrack, RansacIsOpenCvs) {
    const auto& r = golden()["ransac"];
    std::vector<std::uint8_t> mask;
    const auto H = ransac_homography(points(r["src"]), points(r["dst"]), {}, &mask);
    ASSERT_TRUE(H);
    EXPECT_LE(corner_shift(H->h, matrix(r["h"]), golden()["width"].get<int>(), golden()["height"].get<int>()), 0.05);
    EXPECT_NEAR(H->inliers, r["inliers"].get<int>(), 2);
    EXPECT_EQ(std::size_t(std::count(mask.begin(), mask.end(), std::uint8_t(1))), std::size_t(H->inliers));
    EXPECT_DOUBLE_EQ(H->h[8], 1.0);
}

TEST(CornerTrack, WholeTrackerIsHFeat) {
    const Frame a = load(golden()["frame_a"].get<std::string>());
    for (const auto& [name, c] : golden()["cases"].items()) {
        const Frame b = load(c["frame"].get<std::string>());
        const auto H = corner_homography(a.view(), b.view());
        ASSERT_TRUE(H) << name;
        ASSERT_TRUE(H->support);
        EXPECT_FALSE(H->support->low());
        EXPECT_GT(H->inlier_share, 0.5) << name;
        EXPECT_LE(corner_shift(H->h, matrix(c["h_feat"]), a.w, a.h), 0.05) << name;
        EXPECT_LE(corner_shift(H->h, matrix(c["truth"]), a.w, a.h), 0.25) << name;   // and it finds the move made
    }
}

TEST(CornerTrack, SameResultOnAnyNumberOfThreads) {
    const Frame a = load(golden()["frame_a"].get<std::string>());
    const Frame b = load(golden()["cases"]["pan"]["frame"].get<std::string>());
    CornerTrackOptions one, many;
    one.workers = 1, many.workers = 5;
    const auto H1 = corner_homography(a.view(), b.view(), one);
    const auto H5 = corner_homography(a.view(), b.view(), many);
    ASSERT_TRUE(H1 && H5);
    EXPECT_EQ(H1->h, H5->h);
    EXPECT_EQ(H1->inliers, H5->inliers);
    ASSERT_TRUE(H1->support && H5->support);
    EXPECT_EQ(H1->support->cells, H5->support->cells);
}

TEST(CornerTrack, T1eCountsOnlyOccupiedSourceInlierCells) {
    std::vector<Point2f> points;
    for (int i = 0; i < 40; ++i) points.push_back({float(10*(i%8)), float(10*(i/8))});
    std::vector<std::uint8_t> mask(40, 0);
    for (int n = 0; n <= 40; ++n) {
        if (n) mask[std::size_t(n-1)] = 1;
        const auto s = motion_support(points, mask, 80, 50);
        EXPECT_DOUBLE_EQ(s.share(), n/40.0);
        EXPECT_EQ(s.low(), n < 14);
    }
    EXPECT_EQ(motion_support({{-1,-1}, {0,0}, {9,9}, {80,50}, {20,20}}, {1,1,1,1,0}, 80, 50).cells, 2);
    EXPECT_THROW(motion_support(points, {}, 80, 50), std::invalid_argument);
    EXPECT_THROW(motion_support(points, mask, 0, 50), std::invalid_argument);
}

TEST(CornerTrack, FlatFrameHasNoHomography) {
    Frame f;
    f.w = 64, f.h = 48;
    f.px.assign(std::size_t(f.w) * f.h, 128);
    EXPECT_TRUE(good_corners(f.view()).empty());
    EXPECT_FALSE(corner_homography(f.view(), f.view()));
}

TEST(CornerTrack, TooFewMatchesHaveNoHomography) {
    const std::vector<Point2f> three = {{0, 0}, {10, 0}, {0, 10}};
    EXPECT_FALSE(ransac_homography(three, three));
    const std::vector<Point2f> line = {{0, 0}, {1, 1}, {2, 2}, {3, 3}, {4, 4}, {5, 5}};
    EXPECT_FALSE(ransac_homography(line, line));   // every 4-point set is collinear
}

TEST(CornerTrack, SmallFramesAreSafe) {
    Frame f;
    f.w = 12, f.h = 9;
    f.px.resize(std::size_t(f.w) * f.h);
    for (std::size_t i = 0; i < f.px.size(); ++i) f.px[i] = std::uint8_t((i * 37) % 251);
    const LkPyramid p(f.view());
    EXPECT_EQ(p.levels(), 1);   // the next level would not exceed the window
    std::vector<Point2f> got;
    std::vector<std::uint8_t> ok;
    track_points(p, p, {{5, 4}, {-40, 3}}, got, ok);
    ASSERT_EQ(ok.size(), 2u);
    EXPECT_EQ(ok[1], std::uint8_t(0));   // left the frame by more than the window
    EXPECT_FALSE(corner_homography(f.view(), f.view()));   // too few corners
    EXPECT_FALSE(corner_homography(Grey8{}, Grey8{}));
}
