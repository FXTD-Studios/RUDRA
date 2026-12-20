#include <gtest/gtest.h>

#include <cmath>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>

#include <nlohmann/json.hpp>

#include "rudra/core/video_predict.hpp"
#include "rudra/platform/npy.hpp"

// G02 (RC1, 19 Dec 2026): the native ShadowCodeFilter against tools/t3/shadow_fir.py ShadowHistory, the offline filter
// that passed the White Studio pilot, run on the golden tools/emit_shadow_filter_golden.py writes.

using namespace rudra;
namespace fs = std::filesystem;

namespace {
const fs::path kDir = fs::path(RUDRA_GOLDEN_DIR) / "shadow_filter";

// Frame i of an (n, h, w, 3) array as 3 x h x w planes, scaled.
PlanarBuffer planar(const NpyArray& a, std::int64_t i, float scale) {
    const int h = int(a.shape[1]), w = int(a.shape[2]);
    PlanarBuffer out(3, h, w);
    const std::size_t n = std::size_t(h) * std::size_t(w);
    for (std::size_t p = 0; p < n; ++p)
        for (int c = 0; c < 3; ++c) out.plane(c)[p] = a.data[std::size_t(i) * n * 3 + p * 3 + std::size_t(c)] * scale;
    return out;
}
}  // namespace

TEST(ShadowFilter, MatchesThePythonPilotFilter) {
    auto codes = read_npy(kDir / "codes.npy");
    auto rgb = read_npy(kDir / "rgb.npy");
    auto want = read_npy(kDir / "out.npy");
    ASSERT_TRUE(codes && rgb && want);
    std::ifstream in(kDir / "case.json");
    const auto meta = nlohmann::json::parse(in);
    std::set<int> cuts;
    for (int c : meta.at("cuts")) cuts.insert(c);
    ShadowCodeFilter f;
    for (std::int64_t i = 0; i < rgb->shape[0]; ++i) {
        SCOPED_TRACE(i);
        std::size_t changed = 0;
        const PlanarBuffer out = f.apply(planar(*codes, i, 1.0f / 65535.0f), planar(*rgb, i, 1.0f), cuts.count(int(i)) > 0,
                                         &changed);
        EXPECT_EQ(changed, meta.at("changed")[std::size_t(i)].get<std::size_t>());
        const PlanarBuffer expect = planar(*want, i, 1.0f);
        for (int c = 0; c < 3; ++c)
            for (int p = 0; p < out.height() * out.width(); ++p) {
                const float a = out.plane(c)[p], b = expect.plane(c)[p];
                ASSERT_NEAR(a, b, 2e-6f * std::max(1.0f, std::fabs(b))) << "channel " << c << " pixel " << p;
            }
    }
}

TEST(ShadowFilter, ScaleOfTheLightDoesNotMatter) {
    // Network units (1.0 = 10 000 nits) or nits: the same gains, so the same picture up to the scale.
    auto codes = read_npy(kDir / "codes.npy");
    auto rgb = read_npy(kDir / "rgb.npy");
    ASSERT_TRUE(codes && rgb);
    ShadowCodeFilter nits, network;
    for (std::int64_t i = 0; i < 4; ++i) {
        const PlanarBuffer a = nits.apply(planar(*codes, i, 1.0f / 65535.0f), planar(*rgb, i, 1.0f), false);
        const PlanarBuffer b = network.apply(planar(*codes, i, 1.0f / 65535.0f), planar(*rgb, i, 1e-4f), false);
        for (int p = 0; p < a.height() * a.width(); ++p)
            ASSERT_NEAR(a.plane(1)[p] * 1e-4f, b.plane(1)[p], 1e-5f * std::max(1e-6f, std::fabs(b.plane(1)[p])) + 1e-12f);
    }
}

TEST(ShadowFilter, LeavesMovingBrightAndCutFramesAlone) {
    const int h = 2, w = 2;
    auto codes = [&](float v) { PlanarBuffer c(3, h, w); for (int k = 0; k < 3; ++k) for (int p = 0; p < 4; ++p) c.plane(k)[p] = v; return c; };
    auto light = [&](float v) { PlanarBuffer c(3, h, w); for (int k = 0; k < 3; ++k) for (int p = 0; p < 4; ++p) c.plane(k)[p] = v; return c; };
    ShadowCodeFilter f;
    std::size_t changed = 9;
    f.apply(codes(30 / 255.f), light(1.0f), false, &changed);
    EXPECT_EQ(changed, 0u);                                                     // nothing before
    PlanarBuffer o = f.apply(codes(30 / 255.f), light(1.2f), false, &changed);  // still shadow: averaged
    EXPECT_EQ(changed, 4u);
    EXPECT_NEAR(o.plane(0)[0], std::sqrt(1.2f), 1e-5f);                         // geometric mean of 1.0 and 1.2
    f.apply(codes(31 / 255.f), light(1.2f), false, &changed);                   // the source moved
    EXPECT_EQ(changed, 0u);
    f.apply(codes(31 / 255.f), light(1.25f), true, &changed);                   // a cut
    EXPECT_EQ(changed, 0u);
    ShadowCodeFilter bright;
    bright.apply(codes(100 / 255.f), light(5.f), false);
    bright.apply(codes(100 / 255.f), light(6.f), false, &changed);              // above 64/255: not a shadow
    EXPECT_EQ(changed, 0u);
}
