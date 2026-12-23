// Phase 4 step 3, the parts around the network: rudra/video.py Predictor's
// canonicalisation to Rec.2020 code, the cut thumbnail (torch's area resize),
// the tile origins and feathers (torch.linspace), and ShadowSmoother, held to
// tools/emit_video_predict_golden.py. The network run is test_video_predict_real.
#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <limits>
#include <sstream>

#include <nlohmann/json.hpp>

#include "rudra/core/numeric.hpp"
#include "rudra/core/video_predict.hpp"
#include "rudra/media/video_decode.hpp"
#include "rudra/platform/npy.hpp"

using namespace rudra;
using nlohmann::json;
namespace fs = std::filesystem;

namespace {
const fs::path kDir = fs::path(RUDRA_GOLDEN_DIR) / "video_predict";

json index() {
    std::ifstream f(kDir / "index.json");
    std::stringstream ss;
    ss << f.rdbuf();
    return json::parse(ss.str());
}

NpyArray npy(const std::string& name) {
    auto a = read_npy(kDir / "frames" / name);
    EXPECT_TRUE(a.ok()) << name;
    return a.ok() ? std::move(*a) : NpyArray{};
}

PlanarBuffer planar(const NpyArray& a) {   // 3 x H x W
    return PlanarBuffer(int(a.shape[0]), int(a.shape[1]), int(a.shape[2]), a.data);
}

RawFrame16 raw(const NpyArray& a) {        // H x W x C, uint16 widened
    RawFrame16 f;
    f.height = int(a.shape[0]), f.width = int(a.shape[1]), f.channels = int(a.shape[2]);
    f.data.assign(a.data.begin(), a.data.end());
    return f;
}

float ulps(float a, float b) {
    return std::fabs(a - b) / std::max(std::numeric_limits<float>::epsilon() * std::max(std::fabs(a), std::fabs(b)),
                                       std::numeric_limits<float>::denorm_min());
}
}  // namespace

TEST(VideoPredict, LinspaceIsTorchs) {
    const json idx = index();
    for (const auto& [n, values] : idx["linspace_up"].items()) {
        const auto v = torch_linspace(0.001f, 1.0f, std::stoi(n));
        ASSERT_EQ(v.size(), values.size());
        for (std::size_t i = 0; i < v.size(); ++i) EXPECT_EQ(v[i], values[i].get<float>()) << n << " " << i;
    }
    for (const auto& [n, values] : idx["linspace_down"].items()) {
        const auto v = torch_linspace(1.0f, 0.001f, std::stoi(n));
        for (std::size_t i = 0; i < v.size(); ++i) EXPECT_EQ(v[i], values[i].get<float>()) << n << " " << i;
    }
}

TEST(VideoPredict, AreaResizeIsTorchs) {
    const json idx = index();
    ASSERT_EQ(idx["area"].size(), 4u);
    for (const auto& c : idx["area"]) {
        const PlanarBuffer in = planar(npy(c["input"].get<std::string>()));
        const NpyArray want = npy(c["output"].get<std::string>());
        const PlanarBuffer got = area_resize(in, c["size"][0].get<int>(), c["size"][1].get<int>());
        ASSERT_EQ(got.span().size(), want.data.size());
        float worst = 0;
        for (std::size_t i = 0; i < want.data.size(); ++i) worst = std::max(worst, ulps(got.span()[i], want.data[i]));
        EXPECT_LE(worst, 1.0f) << c["input"];
    }
}

TEST(VideoPredict, TileOriginsAndFeathers) {
    EXPECT_EQ(video_tile_starts(64, 32, 8), (std::vector<int>{0, 24, 32}));
    EXPECT_EQ(video_tile_starts(36, 32, 8), (std::vector<int>{0, 4}));
    EXPECT_EQ(video_tile_starts(20, 32, 8), (std::vector<int>{0}));
    EXPECT_EQ(video_tile_starts(64, 24, 4), (std::vector<int>{0, 20, 40}));
    // A corner tile feathers only toward its neighbours.
    const auto b = video_tile_blend(0, 0, 4, 4, 8, 8, 2);
    EXPECT_EQ(b[0], 1.0f);
    EXPECT_FLOAT_EQ(b[3], 0.001f);        // last column ramps down
    EXPECT_FLOAT_EQ(b[15], 0.001f * 0.001f);
    const auto inner = video_tile_blend(2, 2, 4, 4, 8, 8, 2);
    EXPECT_FLOAT_EQ(inner[0], 0.001f * 0.001f);
}

TEST(VideoPredict, CanonicalFrameThumbAndSmootherAreThePythons) {
    const json idx = index();
    for (const auto& s : idx["sequences"]) {
        SCOPED_TRACE(s["name"].get<std::string>());
        ShadowSmoother smoother(s["retention"].get<double>(), s["cut_threshold"].get<double>());
        for (const auto& f : s["frames"]) {
            const auto contract = f["contract"];
            const SdrImage rgb = rgb_from_frame(raw(npy(f["input"].get<std::string>())));
            auto x = canonicalize_sdr(rgb.buffer(), contract["transfer"].get<std::string>(), "full");
            ASSERT_TRUE(x.ok());
            PlanarBuffer code = std::move(*x);
            if (contract["primaries"] != "rec2020") code = srgb_code_to_rec2020(code, Primaries::Rec709);
            const NpyArray want = npy(f["canonical"].get<std::string>());
            ASSERT_EQ(code.span().size(), want.data.size());
            float worst = 0;
            for (std::size_t i = 0; i < want.data.size(); ++i) worst = std::max(worst, std::fabs(code.span()[i] - want.data[i]));
            EXPECT_LE(worst, 2e-6f) << f["canonical"];   // pow and the 3x3 in float32, a few ulp

            // The thumbnail from the Python's own canonical frame, and the smoother on the Python's gate.
            const PlanarBuffer thumb = area_resize(planar(want), kCutThumbHeight, kCutThumbWidth);
            const NpyArray want_thumb = npy(f["thumb"].get<std::string>());
            for (std::size_t i = 0; i < want_thumb.data.size(); ++i)
                ASSERT_LE(ulps(thumb.span()[i], want_thumb.data[i]), 1.0f);
            const double raw_weight = f["raw_weight"].is_null() ? 1.0 : f["raw_weight"].get<double>();
            const auto [weight, cut] = smoother.update(planar(want_thumb), raw_weight);
            EXPECT_EQ(cut, f["cut"].get<bool>()) << f["hdr"];
            EXPECT_DOUBLE_EQ(weight, f["shadow_weight"].get<double>()) << f["hdr"];
        }
    }
}

TEST(VideoPredict, CanonicalisationRefusesUnknownEncodings) {
    PlanarBuffer b(3, 1, 1, 0.5f);
    EXPECT_FALSE(canonicalize_sdr(b, "pq", "full").ok());
    EXPECT_FALSE(canonicalize_sdr(b, "srgb", "studio").ok());
    auto lim = canonicalize_sdr(PlanarBuffer(3, 1, 1, 16.0f / 255.0f), "srgb", "limited");
    ASSERT_TRUE(lim.ok());
    EXPECT_EQ(lim->span()[0], 0.0f);
}

// Step 4: maxrgb.mean() of a float32 frame, numpy's pairwise float32 sum.
TEST(VideoMaster, Float32MeanIsNumpys) {
    std::ifstream f(fs::path(RUDRA_GOLDEN_DIR) / "video_master" / "index.json");
    std::stringstream ss;
    ss << f.rdbuf();
    const json idx = json::parse(ss.str());
    for (const auto& m : idx["means"]) {
        const std::size_t n = m["n"].get<std::size_t>();
        std::vector<float> a(n);
        for (std::size_t i = 0; i < n; ++i)
            a[i] = static_cast<float>(static_cast<double>((std::uint64_t(i) * 2654435761ull) % (1ull << 32)) /
                                      4294967296.0 * 1000.0);
        EXPECT_EQ(static_cast<double>(np_mean(std::span<const float>(a))), m["mean"].get<double>()) << n;
        EXPECT_EQ(static_cast<double>(*std::max_element(a.begin(), a.end())), m["max"].get<double>()) << n;
    }
}

// The static hold (10 Oct 2026): where the source is still the HDR's gain over
// it is held with the shot's retention; where it moved, or at a cut, or off,
// the frame is its own, bit for bit.
TEST(VideoPredict, TheStaticHoldHoldsTheGainWhereTheSourceIsStill) {
    const int h = 16, w = 16;
    const std::vector<double> luma(std::size_t(h) * w, 0.8), linear(std::size_t(h) * w, 0.6), peak(std::size_t(h) * w, 0.85);
    const PlanarBuffer thumb(3, kCutThumbHeight, kCutThumbWidth, 0.5f);
    const PlanarBuffer hdr1(3, h, w, 0.10f), hdr2(3, h, w, 0.20f);
    auto same = [](const PlanarBuffer& a, const PlanarBuffer& b) {
        return std::equal(a.span().begin(), a.span().end(), b.span().begin());
    };
    const double r = 0.5;
    for (auto [retention, on] : {std::pair{r, false}, std::pair{0.0, true}}) {   // off, or retention 0
        ShadowSmoother s(retention, 0.15, on);
        s.update(thumb, 1.0);
        s.hold_pixels(luma, peak, linear, hdr1);
        s.update(thumb, 1.0);
        EXPECT_TRUE(same(s.hold_pixels(luma, peak, linear, hdr2), hdr2));
    }
    ShadowSmoother s(r, 0.15, true);
    s.update(thumb, 1.0);
    EXPECT_TRUE(same(s.hold_pixels(luma, peak, linear, hdr1), hdr1));   // a shot's first frame
    // The next frame: the same source, the HDR twice as bright. Still pixels
    // move half way (r = 0.5) in gain; a block that moved is its own.
    std::vector<double> moved = luma;
    for (int y = 4; y < 12; ++y)
        for (int x = 4; x < 12; ++x) moved[std::size_t(y) * w + x] = 0.6;
    // A pixel clipped in the source is never held, nor one whose HDR is negative.
    std::vector<double> clipped = peak;
    clipped[std::size_t(14) * w + 1] = 1.0;
    PlanarBuffer hdr2n = hdr2;
    for (int c = 0; c < 3; ++c) hdr2n.plane(c)[std::size_t(1) * w + 14] = -0.01f;
    s.update(thumb, 1.0);
    const PlanarBuffer o = s.hold_pixels(moved, clipped, linear, hdr2n);
    EXPECT_NEAR(o.plane(0)[0], 0.15f, 1e-6f);
    EXPECT_EQ(o.plane(1)[8 * w + 8], 0.20f);
    EXPECT_EQ(o.plane(2)[14 * w + 1], 0.20f);
    EXPECT_EQ(o.plane(0)[1 * w + 14], -0.01f);
    s.update(PlanarBuffer(3, kCutThumbHeight, kCutThumbWidth, 0.9f), 1.0);   // a cut: its own again
    EXPECT_TRUE(same(s.hold_pixels(moved, peak, linear, hdr1), hdr1));
}

// Inside clipped highlights the HDR's own change decides (11 Oct 2026): a few
// hundredths of an EV of model jitter is held, a stop of change is its own.
TEST(VideoPredict, InsideClippedHighlightsTheHdrsOwnChangeDecides) {
    const int h = 16, w = 16;
    const std::size_t n = std::size_t(h) * w;
    const std::vector<double> luma(n, 0.99), linear(n, 0.9), peak(n, 1.0);
    const PlanarBuffer thumb(3, kCutThumbHeight, kCutThumbWidth, 0.0f);
    const PlanarBuffer base(3, h, w, 0.2f);
    ShadowSmoother s(0.5, 0.15, true);
    s.update(thumb, 1.0);
    s.hold_pixels(luma, peak, linear, base);
    s.update(thumb, 1.0);
    const PlanarBuffer jitter(3, h, w, static_cast<float>(0.2f * std::exp2(0.02)));
    EXPECT_NEAR(s.hold_pixels(luma, peak, linear, jitter).plane(0)[8 * w + 8], 0.2 * (1.0 + std::exp2(0.02)) / 2.0, 1e-6);
    s.update(thumb, 1.0);
    const PlanarBuffer moved(3, h, w, 0.4f);
    EXPECT_EQ(s.hold_pixels(luma, peak, linear, moved).plane(0)[8 * w + 8], 0.4f);
}

// 1.5 row 20 (configs/experiments/row20_bright_still_hold_1_5.json): with bright_still_hold, a pixel bright in either
// frame whose largest code moved by at most 2 codes is held as a still pixel, even across the clip threshold, until its
// HDR's own change reaches 0.25 EV (released fully at 0.50); one that moved more is held as before, here not at all.
TEST(VideoPredict, AdaptiveChromaIsLimitedToStationaryClippedWhites) {
    const int h = 8, w = 8;
    const std::vector<double> luma(h*w, 0.9), peak(h*w, 1.0), light(h*w, 0.8);
    PlanarBuffer thumb(3, kCutThumbHeight, kCutThumbWidth, 0.0f);
    PlanarBuffer rgb(3, h, w, 1.0f);
    rgb.at(1, 2, 2) = 0.5f;
    const PlanarBuffer grey(3, h, w, 0.1f);
    PlanarBuffer tinted = grey;
    for (int j = 0; j < h*w; ++j) {
        tinted.plane(0)[j] += 0.05f;
        tinted.plane(1)[j] -= 0.05f * 0.2627f / 0.6780f;
    }
    ShadowSmoother sm(0.75, 0.15, true);
    sm.update(thumb, 1.0);
    sm.hold_pixels(luma, peak, light, grey, &rgb);
    sm.update(thumb, 1.0);
    const auto out = sm.hold_pixels(luma, peak, light, tinted, &rgb);
    EXPECT_NEAR(out.at(0, 3, 3), 0.1125, 1e-5);
    EXPECT_NEAR(out.at(0, 2, 2), 0.15, 1e-5);
    for (auto& v : thumb.span()) v = 1.0f;
    sm.update(thumb, 1.0);
    EXPECT_FLOAT_EQ(sm.hold_pixels(luma, peak, light, tinted, &rgb).at(0, 3, 3), tinted.at(0, 3, 3));
}

TEST(VideoPredict, AdaptiveNearWhiteToleratesNoiseButReleasesOnMotion) {
    constexpr int h = 8, w = 8;
    const std::vector<double> luma(h*w, 0.98), peak(h*w, 252.0/255), light(h*w, 0.8);
    const PlanarBuffer thumb(3, kCutThumbHeight, kCutThumbWidth, 0.0f);
    PlanarBuffer rgb(3, h, w, 252.0f/255);
    const PlanarBuffer a(3, h, w, 0.1f), b(3, h, w, 0.2f);
    ShadowSmoother sm(0.75, 0.15, true);
    rgb.at(1, 3, 5) = 0.6f;
    sm.update(thumb, 1.0);
    sm.hold_pixels(luma, peak, light, a, &rgb);
    rgb.at(2, 3, 3) = 248.0f/255;
    rgb.at(2, 3, 4) = 244.0f/255;
    rgb.at(2, 3, 5) = 248.0f/255;
    sm.update(thumb, 1.0);
    const auto out = sm.hold_pixels(luma, peak, light, b, &rgb);
    EXPECT_NEAR(out.at(0, 3, 3), 0.1 * std::exp2(0.06), 1e-6);
    EXPECT_FLOAT_EQ(out.at(0, 3, 4), 0.2f);
    EXPECT_GT(out.at(0, 3, 5), out.at(0, 3, 3));
}

TEST(VideoPredict, AdaptiveHoldReleasesCoherentWhiteFlashButKeepsIsolatedNoise) {
    constexpr int h = 8, w = 8;
    const PlanarBuffer thumb(3, kCutThumbHeight, kCutThumbWidth, 0.0f);
    const PlanarBuffer a(3, h, w, 0.1f), b(3, h, w, 0.2f);
    const std::vector<double> light(h*w, 0.8);
    ShadowSmoother sm(0.75, 0.15, true);
    auto step = [&](bool flash) {
        PlanarBuffer rgb(3, h, w, 251.0f/255);
        std::vector<double> codes(h*w, 251.0/255);
        if (flash) {
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x) {
                    if (x >= 4 && !(x == 6 && y == 6)) continue;
                    codes[y*w + x] = 1.0;
                    for (int c = 0; c < 3; ++c) rgb.at(c, y, x) = 1.0f;
                }
        }
        sm.update(thumb, 1.0);
        return sm.hold_pixels(codes, codes, light, flash ? b : a, &rgb);
    };
    step(false);
    const auto on = step(true);
    EXPECT_FLOAT_EQ(on.at(0, 2, 2), 0.2f);
    EXPECT_FLOAT_EQ(on.at(0, 0, 0), 0.2f);
    EXPECT_NEAR(on.at(0, 6, 6), 0.1 * std::exp2(0.06), 1e-6);
    EXPECT_FLOAT_EQ(step(false).at(0, 2, 2), 0.1f);
}

TEST(VideoPredict, AdaptiveHoldChecksEveryChannelAndResetsOnCuts) {
    const int h = 8, w = 8;
    const std::vector<double> luma(h*w, 0.9), peak(h*w, 1.0), light(h*w, 0.8);
    PlanarBuffer thumb(3, kCutThumbHeight, kCutThumbWidth, 0.0f);
    PlanarBuffer rgb(3, h, w, 1.0f);
    const PlanarBuffer a(3, h, w, 0.1f), b(3, h, w, 0.2f);
    ShadowSmoother sm(0.75, 0.15, true);
    sm.update(thumb, 1.0);
    sm.hold_pixels(luma, peak, light, a, &rgb);
    rgb.at(2, 3, 3) = 0.8f;
    sm.update(thumb, 1.0);
    const auto held = sm.hold_pixels(luma, peak, light, b, &rgb);
    EXPECT_FLOAT_EQ(held.at(0, 3, 3), 0.2f);
    EXPECT_NEAR(held.at(0, 3, 4), 0.1 * std::exp2(0.06), 1e-6);
    for (auto& v : thumb.span()) v = 1.0f;
    ASSERT_TRUE(sm.update(thumb, 1.0).second);
    EXPECT_FLOAT_EQ(sm.hold_pixels(luma, peak, light, b, &rgb).at(0, 3, 4), 0.2f);
    sm.update(thumb, 1.0);
    const PlanarBuffer flash(3, h, w, 0.01f);
    EXPECT_FLOAT_EQ(sm.hold_pixels(luma, peak, light, flash, &rgb).at(0, 3, 4), 0.01f);
}

TEST(VideoPredict, BrightStillPixelsAreHeldWhenAskedFor) {
    const int h = 16, w = 16;
    const std::size_t n = std::size_t(h) * w;
    const std::vector<double> luma(n, 0.97), linear(n, 0.9), peak1(n, 249.0 / 255.0);
    std::vector<double> peak2(n, 251.0 / 255.0);   // 2 codes up, across 0.98
    for (int y = 4; y < 12; ++y)
        for (int x = 4; x < 12; ++x) peak2[std::size_t(y) * w + x] = 1.0;   // 6 codes up: moved
    const PlanarBuffer thumb(3, kCutThumbHeight, kCutThumbWidth, 0.0f);
    const PlanarBuffer base(3, h, w, 0.2f);
    const float wobble = static_cast<float>(0.2 * std::exp2(0.15));   // the shoulder's 2-code wobble, 0.15 EV
    const PlanarBuffer wobbled(3, h, w, wobble);
    for (const bool on : {false, true}) {
        ShadowSmoother s(0.5, 0.15, true, on);
        EXPECT_EQ(s.bright_still_hold(), on);
        s.update(thumb, 1.0);
        s.hold_pixels(luma, peak1, linear, base);
        s.update(thumb, 1.0);
        const PlanarBuffer o = s.hold_pixels(luma, peak2, linear, wobbled);
        if (on)
            EXPECT_NEAR(o.plane(0)[1 * w + 1], 0.2 * (1.0 + std::exp2(0.15)) / 2.0, 1e-6);   // held half way (r = 0.5)
        else
            EXPECT_EQ(o.plane(0)[1 * w + 1], wobble);   // clipped in one frame only: never held, as shipped
        EXPECT_EQ(o.plane(1)[8 * w + 8], wobble);       // moved 6 codes: its own either way
        // A real change, 0.6 EV over the frame before: released however still the source is.
        s.update(thumb, 1.0);
        const PlanarBuffer jump(3, h, w, static_cast<float>(wobble * std::exp2(0.6)));
        EXPECT_EQ(s.hold_pixels(luma, peak2, linear, jump).plane(2)[1 * w + 1], jump.plane(2)[1 * w + 1]);
    }
}

// The reach is only that (1.5 row 20): with bright_still_hold on, a pixel dark in both frames, or bright and moved by
// more than 2 codes, is held exactly as with it off, bit for bit.
TEST(VideoPredict, BrightStillHoldLeavesEveryOtherPixelAsShipped) {
    const int h = 24, w = 32;
    const std::size_t n = std::size_t(h) * w;
    unsigned v = 7u;
    auto next = [&] { v = v * 1664525u + 1013904223u; return double(v >> 8) / double(1u << 24); };
    // Frame 1: largest codes from 200 to 255 (dark, near and over the clip threshold); frame 2 the same codes moved by
    // -3 to +3 and its HDR by under 0.05 EV, so some pixels are in the reach and some just outside it.
    std::vector<double> l1(n), p1(n), s1(n), l2(n), p2(n), s2(n);
    PlanarBuffer h1(3, h, w), h2(3, h, w);
    for (std::size_t i = 0; i < n; ++i) {
        const int code1 = 200 + int(next() * 56.0), code2 = std::clamp(code1 + int(next() * 7.0) - 3, 0, 255);
        const double k = 0.9 + 0.05 * next();
        p1[i] = code1 / 255.0, p2[i] = code2 / 255.0;
        l1[i] = p1[i] * k, l2[i] = p2[i] * k;
        s1[i] = std::pow(l1[i], 2.4), s2[i] = std::pow(l2[i], 2.4);
        const double lift = 1.0 + 2.0 * next(), wobble = std::exp2(0.05 * (next() - 0.5));
        for (int c = 0; c < 3; ++c) {
            h1.plane(c)[i] = static_cast<float>(s1[i] * lift);
            h2.plane(c)[i] = static_cast<float>(s2[i] * lift * wobble);
        }
    }
    const PlanarBuffer thumb(3, kCutThumbHeight, kCutThumbWidth, 0.0f);
    PlanarBuffer out[2];
    for (const bool on : {false, true}) {
        ShadowSmoother s(0.85, 0.15, true, on);
        s.update(thumb, 1.0);
        s.hold_pixels(l1, p1, s1, h1);
        s.update(thumb, 1.0);
        out[on ? 1 : 0] = s.hold_pixels(l2, p2, s2, h2);
    }
    int outside = 0, inside = 0, changed_inside = 0;
    for (std::size_t i = 0; i < n; ++i) {
        const bool reach = std::max(p1[i], p2[i]) >= kStaticClipped && std::fabs(p1[i] - p2[i]) <= kStaticBrightStill;
        for (int c = 0; c < 3; ++c) {
            if (!reach) EXPECT_EQ(out[1].plane(c)[i], out[0].plane(c)[i]) << i;
            else if (c == 0 && out[1].plane(c)[i] != out[0].plane(c)[i]) ++changed_inside;
        }
        (reach ? inside : outside) += 1;
    }
    EXPECT_GT(outside, 100);
    EXPECT_GT(inside, 10);
    EXPECT_GT(changed_inside, 0);   // and the rule does reach some
}

TEST(VideoPredict, ExposureCellsAverageToTheExposure) {
    std::vector<double> lum(72 * 128);
    for (std::size_t i = 0; i < lum.size(); ++i) lum[i] = 0.01 + double(i % 97) / 50.0;
    const auto cells = exposure_cells(lum, 72, 128);
    ASSERT_EQ(cells.size(), std::size_t(kExposureThumbHeight * kExposureThumbWidth));
    double sum = 0.0;
    for (double v : cells) sum += v;
    EXPECT_EQ(exposure_ev(lum, 72, 128), sum / double(cells.size()));
    std::vector<double> twice(lum);
    for (double& v : twice) v *= 2.0;
    EXPECT_NEAR(exposure_ev(twice, 72, 128) - exposure_ev(lum, 72, 128), 1.0, 1e-2);
}
