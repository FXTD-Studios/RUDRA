// Reflection (Specular / Veil) layer, region-first (4 Dec 2026): reflection.hpp.
#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

#include "rudra/core/reflection.hpp"
#include "rudra/core/source_curve.hpp"

using namespace rudra;

namespace {

constexpr SourceCurve kCurve = SourceCurve::Bt1886Shoulder;

// A dark dial (0.01) with bright index bars (0.2) and fine texture, under a smooth softbox reflection
// (Gaussian, `amp` at its centre). The master is what the analytic route reads back from the quantised
// codes, as in the app: scene -> display (forward curve) -> sRGB code at `bits` -> inverse.
struct Scene {
    int w, h, bits;
    SceneImage709 master, dial;
    std::vector<float> top, region, veil;
};

float to_code(float display) {   // sRGB encode of display-linear
    display = std::clamp(display, 0.0f, 1.0f);
    return display <= 0.0031308f ? display * 12.92f : 1.055f * std::pow(display, 1.0f / 2.4f) - 0.055f;
}
float from_code(float code) {
    return code <= 0.04045f ? code / 12.92f : std::pow((code + 0.055f) / 1.055f, 2.4f);
}

Scene make_scene(int w, int h, float amp, int bits = 8, float sigma_rel = 0.08f, float dial_dx = 0.0f, float veil_dx = 0.0f) {
    // the region reaches where the veil is down to 1 % of the dial's index level
    const float region_r = std::sqrt(2.0f * std::log(std::max(amp, 0.0021f) / 0.002f)) + 0.4f;
    Scene s{w, h, bits, SceneImage709(h, w), SceneImage709(h, w), {}, {}, {}};
    const std::size_t N = std::size_t(w) * std::size_t(h);
    s.top.assign(N, 0.0f); s.region.assign(N, 0.0f); s.veil.assign(N, 0.0f);
    const float cx = 0.45f * float(w) + veil_dx, cy = 0.4f * float(h), sg = sigma_rel * float(h);
    const float q = float((1u << bits) - 1u);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const std::size_t i = std::size_t(y) * std::size_t(w) + std::size_t(x);
            const float u = (float(x) - dial_dx) / float(h), v = float(y) / float(h);   // resolution-free coordinates; the dial slides by dial_dx
            float d = 0.01f * (1.0f + 0.3f * std::sin(u * 90.0f) * std::sin(v * 70.0f));
            if (std::fmod(v * 6.0f, 1.0f) < 0.5f) {   // index bars with optically soft edges (a 3 px box), so sub-pixel shifts are real
                float cover = 0.0f;
                for (int k = 0; k < 32; ++k)
                    cover += std::fmod((float(x) - 1.5f + 3.0f * (float(k) + 0.5f) / 32.0f - dial_dx) / float(h) * 12.0f + 64.0f, 1.0f) < 0.25f ? 1.0f / 32.0f : 0.0f;
                d = d * (1.0f - cover) + 0.2f * cover;
            }
            const float r2 = ((float(x) - cx) * (float(x) - cx) + (float(y) - cy) * (float(y) - cy)) / (sg * sg);
            const float ve = amp * std::exp(-0.5f * r2);
            s.veil[i] = ve;
            float topc = 0.0f;
            for (int c = 0; c < 3; ++c) {
                const float scene = d * (c == 2 ? 1.1f : 1.0f) + ve;
                const float code = std::round(to_code(source_curve_forward(kCurve, scene)) * q) / q;
                s.master.buffer().plane(c)[i] = source_curve_inverse(kCurve, from_code(code));
                s.dial.buffer().plane(c)[i] = d * (c == 2 ? 1.1f : 1.0f);
                topc = std::max(topc, code);
            }
            s.top[i] = topc;
            const float rr = std::sqrt(r2);
            s.region[i] = std::clamp((region_r - rr) / 0.4f, 0.0f, 1.0f);   // a soft disc, as a window with softness
        }
    return s;
}

ReflectionLayers split(const Scene& s, std::uint32_t seed = 7) {
    ReflectionSource src;
    src.top = s.top.data(); src.bits = s.bits; src.curve = kCurve;
    return separate_reflection(s.master, src, s.region, ReflectionSettings{}, seed);
}

bool same_bytes(const SceneImage709& a, const SceneImage709& b) {
    return a.width() == b.width() && a.height() == b.height() &&
           std::memcmp(a.buffer().span().data(), b.buffer().span().data(), a.buffer().span().size_bytes()) == 0;
}

}  // namespace

TEST(Reflection, CodeStepFollowsBitDepthAndCurve) {
    const float s8 = source_code_step(kCurve, 0.5f, 8), s10 = source_code_step(kCurve, 0.5f, 10);
    EXPECT_GT(s8, 0.0f);
    EXPECT_NEAR(s10 / s8, 255.0f / 1023.0f, 0.02f);
    // the shoulder makes the top codes coarse
    EXPECT_GT(source_code_step(kCurve, 0.98f, 8), 10.0f * source_code_step(kCurve, 0.5f, 8));
    EXPECT_GT(source_code_step(SourceCurve::Bt1886, 0.5f, 8), 0.0f);
}

TEST(Reflection, NoRegionMeansNothingChanges) {
    Scene s = make_scene(320, 180, 1.0f);
    std::fill(s.region.begin(), s.region.end(), 0.0f);
    const ReflectionLayers L = split(s);
    EXPECT_DOUBLE_EQ(L.readout.region_pct, 0.0);
    EXPECT_TRUE(std::memcmp(L.base.span().data(), s.master.buffer().span().data(), L.base.span().size_bytes()) == 0);
    EXPECT_TRUE(same_bytes(apply_reflection(s.master, L, 0.25f), s.master));
    SceneImage709 exposed = s.master;
    for (float& v : exposed.buffer().span()) v *= 0.25f;
    EXPECT_TRUE(same_bytes(apply_glass(s.master, L, -2.0f, ReflectionSettings{}), exposed));
}

TEST(Reflection, DefaultsAreTheMasterBitForBit) {
    const Scene s = make_scene(320, 180, 1.0f);
    const ReflectionLayers L = split(s);
    EXPECT_TRUE(same_bytes(apply_reflection(s.master, L, 1.0f), s.master));
    EXPECT_TRUE(same_bytes(apply_glass(s.master, L, 0.0f, ReflectionSettings{}), s.master));
}

TEST(Reflection, GlassAtZeroEvIsTheSlider) {
    const Scene s = make_scene(320, 180, 1.0f);
    const ReflectionLayers L = split(s);
    EXPECT_TRUE(same_bytes(apply_glass(s.master, L, 0.0f, ReflectionSettings{}, 0.5f), apply_reflection(s.master, L, 0.5f)));
    // the slider and Glass combine: less reflection with both than with Glass alone
    const SceneImage709 a = apply_glass(s.master, L, -1.0f, ReflectionSettings{}, 1.0f);
    const SceneImage709 b = apply_glass(s.master, L, -1.0f, ReflectionSettings{}, 0.5f);
    const std::size_t centre = std::size_t(0.4f * 180) * 320 + std::size_t(0.45f * 320);
    EXPECT_LT(b.buffer().plane(1)[centre], a.buffer().plane(1)[centre]);
}

TEST(Reflection, OutsideTheRegionIsUntouched) {
    const Scene s = make_scene(320, 180, 1.0f);
    const ReflectionLayers L = split(s);
    const SceneImage709 k = apply_reflection(s.master, L, 0.25f);
    const SceneImage709 g = apply_glass(s.master, L, -2.0f, ReflectionSettings{});
    std::size_t outside = 0;
    for (std::size_t i = 0; i < s.region.size(); ++i) {
        if (s.region[i] > 0.0f) continue;
        ++outside;
        for (int c = 0; c < 3; ++c) {
            ASSERT_EQ(L.base.plane(c)[i], s.master.buffer().plane(c)[i]);
            ASSERT_EQ(k.buffer().plane(c)[i], s.master.buffer().plane(c)[i]);
            ASSERT_EQ(g.buffer().plane(c)[i], s.master.buffer().plane(c)[i] * 0.25f);
        }
        ASSERT_EQ(L.generated[i], 0.0f);
    }
    EXPECT_GT(outside, 1000u);
}

TEST(Reflection, BaseIsBetweenZeroAndTheMaster) {
    const Scene s = make_scene(320, 180, 3.0f);
    const ReflectionLayers L = split(s);
    for (int c = 0; c < 3; ++c)
        for (std::size_t i = 0; i < s.region.size(); ++i) {
            ASSERT_GE(L.base.plane(c)[i], 0.0f);
            ASSERT_LE(L.base.plane(c)[i], s.master.buffer().plane(c)[i]);
        }
}

TEST(Reflection, RecoversTheDialUnderASoftVeil) {
    // amp 0.6: partly lit everywhere (nothing clipped); the indices come back with their own contrast.
    const Scene s = make_scene(640, 360, 0.6f);
    const ReflectionLayers L = split(s);
    EXPECT_LT(L.readout.generated_pct, 1.0);
    double err_base = 0.0, err_master = 0.0, idx_b = 0.0, dark_b = 0.0, idx_d = 0.0, dark_d = 0.0;
    std::size_t n = 0, ni = 0, nd = 0;
    for (std::size_t i = 0; i < s.region.size(); ++i) {
        if (s.region[i] < 1.0f || s.veil[i] < 0.2f) continue;   // under the veil
        const float b = L.base.plane(1)[i], d = s.dial.buffer().plane(1)[i], m = s.master.buffer().plane(1)[i];
        err_base += std::fabs(b - d); err_master += std::fabs(m - d); ++n;
        if (d > 0.19f) { idx_b += b; idx_d += d; ++ni; } else if (d < 0.02f) { dark_b += b; dark_d += d; ++nd; }
    }
    ASSERT_GT(n, 1000u); ASSERT_GT(ni, 100u); ASSERT_GT(nd, 100u);
    EXPECT_LT(err_base, 0.15 * err_master);                       // Base is the dial, not the dial plus the veil
    const double contrast = idx_b / double(ni) - dark_b / double(nd), truth = idx_d / double(ni) - dark_d / double(nd);
    EXPECT_NEAR(contrast, truth, 0.3 * truth);                    // the indices' own contrast (about 0.2 - 0.01)
}

TEST(Reflection, ClippedCoreIsMarkedGenerated) {
    const Scene s = make_scene(640, 360, 40.0f);                  // far past the top code at the centre
    const ReflectionLayers L = split(s);
    EXPECT_GT(L.readout.generated_pct, 1.0);
    const std::size_t centre = std::size_t(0.4f * 360) * 640 + std::size_t(0.45f * 640);
    EXPECT_GT(L.generated[centre], 0.9f);
    EXPECT_LT(L.base.plane(1)[centre], 0.3f);                    // the dial's level, not the plateau
    // Glass at -3 EV: the core is no longer a flat patch at the master's level
    const SceneImage709 g = apply_glass(s.master, L, -3.0f, ReflectionSettings{});
    EXPECT_LT(g.buffer().plane(1)[centre], 0.125f * s.master.buffer().plane(1)[centre]);
}

TEST(Reflection, NothingToFindChangesLittle) {
    Scene s = make_scene(640, 360, 0.0f);                         // no veil, the region over plain dial
    const ReflectionLayers L = split(s);
    double d = 0.0, m = 0.0;
    for (std::size_t i = 0; i < s.region.size(); ++i)
        if (s.region[i] > 0.5f) { d += std::fabs(L.base.plane(1)[i] - s.master.buffer().plane(1)[i]); m += s.master.buffer().plane(1)[i]; }
    EXPECT_LT(d / m, 0.08);
    EXPECT_LT(L.readout.reflection_pct, 5.0);
    EXPECT_DOUBLE_EQ(L.readout.generated_pct, 0.0);
}

TEST(Reflection, SameResultAtAnyResolution) {
    const ReflectionLayers a = split(make_scene(640, 360, 40.0f));
    const ReflectionLayers b = split(make_scene(1280, 720, 40.0f));
    EXPECT_NEAR(a.readout.region_pct, b.readout.region_pct, 0.5);
    EXPECT_NEAR(a.readout.generated_pct, b.readout.generated_pct, 0.25 * a.readout.generated_pct + 0.5);
    EXPECT_NEAR(a.readout.reflection_pct, b.readout.reflection_pct, 0.15 * a.readout.reflection_pct + 1.0);
}

TEST(Reflection, TenBitLosesLessThanEightBit) {
    const ReflectionLayers a = split(make_scene(640, 360, 6.0f, 8));
    const ReflectionLayers b = split(make_scene(640, 360, 6.0f, 10));
    EXPECT_GT(a.readout.generated_pct, 0.0);
    EXPECT_LT(b.readout.generated_pct, a.readout.generated_pct);
}

TEST(Reflection, Deterministic) {
    const Scene s = make_scene(320, 180, 40.0f);
    const ReflectionLayers a = split(s, 11), b = split(s, 11);
    EXPECT_TRUE(std::memcmp(a.base.span().data(), b.base.span().data(), a.base.span().size_bytes()) == 0);
    EXPECT_EQ(a.generated, b.generated);
}

// ---- Shot mode ---------------------------------------------------------------------------------------------------

TEST(Reflection, DialMotionIsRecovered) {
    const Scene a = make_scene(480, 270, 6.0f, 8, 0.08f, 0.0f, 0.0f);
    const Scene b = make_scene(480, 270, 6.0f, 8, 0.08f, -1.7f, 3.0f);   // dial 1.7 px left, the reflection 3 px right
    const DialMotion m = estimate_dial_motion(a.master, b.master, a.region);
    EXPECT_NEAR(m[2], -1.7, 0.15);
    EXPECT_NEAR(m[5], 0.0, 0.15);
    EXPECT_NEAR(m[0], 1.0, 0.002);
    EXPECT_NEAR(m[1], 0.0, 0.002);
}

namespace {
constexpr int kFrames = 9;
constexpr float kDialStep = -4.0f, kVeilStep = 4.0f;   // px a frame: the softbox slides over the dial (8 px relative)
Scene shot_scene(int t) { return make_scene(480, 270, 40.0f, 8, 0.05f, kDialStep * float(t), kVeilStep * float(t)); }
struct ShotRun {
    std::vector<ReflectionLayers> layers;
    ReflectionShotReport report;
};
ShotRun compute_shot() {
    ShotRun r;
    r.layers.resize(kFrames);
    ReflectionSource codes; codes.bits = 8; codes.curve = kCurve;
    r.report = separate_reflection_shot(kFrames, [](int t) {
        Scene s = shot_scene(t);
        return ReflectionShotFrame{s.master, s.top, s.region};
    }, codes, ReflectionSettings{}, 5u, [&](int t, ReflectionLayers&& L) { r.layers[std::size_t(t)] = std::move(L); });
    return r;
}
const ShotRun& run_shot() {   // computed once for the tests that only read it
    static const ShotRun r = compute_shot();
    return r;
}
}  // namespace

TEST(Reflection, ShotBorrowsWhatOtherFramesSaw) {
    const ShotRun& r = run_shot();
    ASSERT_EQ(r.report.dial_steps.size(), std::size_t(kFrames));
    for (int t = 1; t < kFrames; ++t) EXPECT_NEAR(r.report.dial_steps[std::size_t(t)][2], kDialStep, 0.2);
    EXPECT_GT(r.report.borrowed_pct, 0.5);
    const int t = kFrames / 2;
    const Scene s = shot_scene(t);
    const ReflectionLayers F = split(s);                       // Frame mode on the same frame
    EXPECT_LT(r.layers[std::size_t(t)].readout.generated_pct, F.readout.generated_pct);
    // where Shot mode borrowed and Frame mode generated, Shot mode is much closer to the true dial
    double e_shot = 0.0, e_frame = 0.0;
    std::size_t n = 0;
    const auto& L = r.layers[std::size_t(t)];
    for (std::size_t i = 0; i < s.region.size(); ++i) {
        if (F.generated[i] < 0.9f || L.generated[i] > 0.5f || s.region[i] < 1.0f) continue;   // Frame generated, Shot borrowed
        const float d = s.dial.buffer().plane(1)[i];
        e_shot += std::fabs(L.base.plane(1)[i] - d); e_frame += std::fabs(F.base.plane(1)[i] - d); ++n;
    }
    ASSERT_GT(n, 100u);
    std::printf("    borrowed px %zu, mean error shot %.4f frame %.4f; generated %% shot %.2f frame %.2f; borrowed %% %.2f\n", n, e_shot / double(n),
                e_frame / double(n), L.readout.generated_pct, F.readout.generated_pct, L.readout.borrowed_pct);
    EXPECT_LT(e_shot, 0.5 * e_frame);
}

TEST(Reflection, ShotLeavesOutsideTheRegionAlone) {
    const ShotRun& r = run_shot();
    for (int t = 0; t < kFrames; t += 4) {
        const Scene s = shot_scene(t);
        const auto& L = r.layers[std::size_t(t)];
        for (std::size_t i = 0; i < s.region.size(); ++i) {
            if (s.region[i] > 0.0f) continue;
            for (int c = 0; c < 3; ++c) ASSERT_EQ(L.base.plane(c)[i], s.master.buffer().plane(c)[i]);
            ASSERT_EQ(L.generated[i], 0.0f);
        }
        for (int c = 0; c < 3; ++c)
            for (std::size_t i = 0; i < s.region.size(); ++i) {
                ASSERT_GE(L.base.plane(c)[i], 0.0f);
                ASSERT_LE(L.base.plane(c)[i], s.master.buffer().plane(c)[i]);
            }
    }
}

TEST(Reflection, ShotIsSteadierThanFrameMode) {
    // Frame-to-frame change of Base inside the region, on the dial's own grid (the true motion is 4 px a frame):
    // Shot mode's temporal filter and fixed fill change less than Frame mode's per-frame fill.
    const ShotRun& r = run_shot();
    auto change = [&](auto&& base_of) {
        double d = 0.0; std::size_t n = 0;
        for (int t = 2; t < kFrames - 2; ++t) {
            const Scene s = shot_scene(t);
            const std::vector<float> a = base_of(t), b = base_of(t + 1);
            for (int y = 0; y < 270; ++y)
                for (int x = 8; x < 472; ++x) {
                    const std::size_t i = std::size_t(y) * 480 + std::size_t(x), j = std::size_t(y) * 480 + std::size_t(x - 4);
                    if (s.region[i] < 1.0f) continue;
                    d += std::fabs(a[i] - b[j]); ++n;
                }
        }
        return d / double(n);
    };
    const double shot = change([&](int t) {
        const auto& L = r.layers[std::size_t(t)];
        return std::vector<float>(L.base.plane(1), L.base.plane(1) + 480 * 270);
    });
    const double frame = change([&](int t) {
        const ReflectionLayers F = split(shot_scene(t), 5u + std::uint32_t(t));
        return std::vector<float>(F.base.plane(1), F.base.plane(1) + 480 * 270);
    });
    EXPECT_LT(shot, 0.8 * frame);
}

TEST(Reflection, ShotIsDeterministic) {
    const ShotRun& a = run_shot();
    const ShotRun b = compute_shot();
    for (int t = 0; t < kFrames; ++t)
        EXPECT_TRUE(std::memcmp(a.layers[std::size_t(t)].base.span().data(), b.layers[std::size_t(t)].base.span().data(),
                                a.layers[std::size_t(t)].base.span().size_bytes()) == 0);
}
