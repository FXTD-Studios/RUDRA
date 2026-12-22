// Reflection (Specular / Veil) layer, region-first (4 Dec 2026): reflection.hpp.
#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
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

TEST(Reflection, SoftSubtractionPreservesDarkTextureAndMaskBoundary) {
    auto scene = make_scene(320, 180, 0.35f);
    ReflectionSettings settings;
    settings.denoise = 0;
    ReflectionSource source{scene.top.data()};
    auto old = separate_reflection(scene.master, source, scene.region, settings, 0);
    settings.protect_shadows = true;
    auto layers = separate_reflection(scene.master, source, scene.region, settings, 0);
    ASSERT_FALSE(layers.empty());
    EXPECT_TRUE(same_bytes(apply_reflection(scene.master, layers, 1), scene.master));
    const auto dimmed = apply_reflection(scene.master, layers, 0);
    int preserved = 0;
    for (std::size_t i = 0; i < scene.region.size(); ++i) {
        const auto m = scene.master.buffer().plane(0)[i];
        const auto b = dimmed.buffer().plane(0)[i];
        if (scene.region[i] == 0) EXPECT_EQ(m, b);
        EXPECT_TRUE(std::isfinite(b));
        EXPECT_LE(b, m + 1e-6f);
        if (b > old.base.plane(0)[i] + 1e-4f && b < 0.5f * m) ++preserved;
    }
    EXPECT_GT(preserved, 50);
}

TEST(Reflection, FullRemovalBorrowsOnlyFromAlignedAdjacentFrames) {
    auto clean = make_scene(320, 180, 0.0f);
    auto glare = make_scene(320, 180, 3.0f, 8, 0.045f);
    ReflectionSettings opt;
    opt.full_removal = true;
    opt.protect_shadows = true;
    ReflectionHistory history;
    opt.history = &history;
    auto run = [&](const Scene& f, int frame) {
        opt.frame = frame;
        return separate_reflection(f.master, ReflectionSource{f.top.data()}, glare.region, opt, 0);
    };
    const auto first = run(clean, 0);
    EXPECT_EQ(first.readout.borrowed_pct, 0);
    auto recovered = run(glare, 1);
    EXPECT_GT(recovered.readout.borrowed_pct, 0);
    const auto center = 72 * 320 + 144;
    EXPECT_NEAR(recovered.base.plane(0)[center], clean.master.buffer().plane(0)[center], 1e-5);
    EXPECT_LT(recovered.generated[center], 0.01f);
    EXPECT_TRUE(same_bytes(apply_reflection(glare.master, recovered, 1), glare.master));
    for (std::size_t i = 0; i < glare.region.size(); ++i)
        if (!glare.region[i]) EXPECT_EQ(recovered.base.plane(0)[i], glare.master.buffer().plane(0)[i]);
    run(clean, 2);
    auto seek = run(glare, 5);
    EXPECT_EQ(seek.readout.borrowed_pct, 0);
    EXPECT_GT(seek.generated[center], 0.9f);
    run(clean, 6);
    for (std::size_t i = 0; i < glare.top.size(); ++i)
        if (!glare.region[i]) glare.top[i] = 1.0f;
    EXPECT_EQ(run(glare, 7).readout.borrowed_pct, 0);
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

// 1.5 row 59: a master holding NaN, infinity or a level below 0 (a colour outside Rec.709) inside the window. A level
// below 0 gave log2 of a negative, NaN, which the blurs spread; now every result is finite wherever the master is, and
// a pixel the master holds as not finite keeps the master's value.
TEST(Reflection, AValueThatIsNotFiniteKeepsTheMasters) {
    Scene s = make_scene(320, 180, 1.0f);
    const std::size_t centre = std::size_t(0.4f * 180) * 320 + std::size_t(0.45f * 320);
    s.master.buffer().plane(0)[centre] = std::numeric_limits<float>::quiet_NaN();
    s.master.buffer().plane(2)[centre + 20] = std::numeric_limits<float>::infinity();
    for (std::size_t i = centre + 640; i < centre + 680; ++i) s.master.buffer().plane(1)[i] = -0.05f;
    ASSERT_GT(s.region[centre], 0.0f);
    const ReflectionLayers L = split(s);
    const SceneImage709 k = apply_reflection(s.master, L, 0.25f);
    const SceneImage709 g = apply_glass(s.master, L, -2.0f, ReflectionSettings{});
    std::size_t changed = 0;
    for (int c = 0; c < 3; ++c)
        for (std::size_t i = 0; i < s.region.size(); ++i) {
            const float m = s.master.buffer().plane(c)[i];
            const float kv = k.buffer().plane(c)[i], gv = g.buffer().plane(c)[i];
            if (std::isfinite(m)) {
                ASSERT_TRUE(std::isfinite(L.base.plane(c)[i]) && std::isfinite(kv) && std::isfinite(gv)) << c << " " << i;
                changed += kv != m;
            } else {
                EXPECT_TRUE(std::isnan(m) ? std::isnan(kv) && std::isnan(gv) : kv == m && gv == m * 0.25f) << c << " " << i;
            }
        }
    EXPECT_GT(changed, 1000u);   // the split still works around them
    EXPECT_EQ(L.region[centre], 0.0f);   // left out of the window
    EXPECT_EQ(L.region[centre + 20], 0.0f);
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

// ---- 1.5 (5 Dec 2026): Reflection in a drawn window (core reflection_window_weights, deliver ReflectionRequest) ------

#include "rudra/core/fields.hpp"
#include "rudra/deliver/master.hpp"

TEST(ReflectionWindow, AnEllipseIsOneInsideZeroOutsideAndTheSameAtAnySize) {
    ReflectionWindow win;
    win.cx = 0.5f, win.cy = 0.5f, win.w = 0.5f, win.h = 0.5f, win.feather = 0.05f;
    for (int scale : {1, 2}) {
        const int w = 160 * scale, h = 90 * scale;
        const auto m = reflection_window_weights(win, w, h);
        ASSERT_EQ(m.size(), std::size_t(w) * std::size_t(h));
        EXPECT_FLOAT_EQ(m[std::size_t(h / 2) * w + w / 2], 1.0f);
        EXPECT_FLOAT_EQ(m[0], 0.0f);
        // Just past the right edge (by half the feather): partly in, the same share at both sizes.
        const int x = int(std::lround((0.75 + 0.5 * 0.05 * 90.0 / 160.0) * w));
        const float mid = m[std::size_t(h / 2) * w + std::size_t(x)];
        EXPECT_GT(mid, 0.2f);
        EXPECT_LT(mid, 0.8f);
    }
    ReflectionWindow rect = win;
    rect.ellipse = false, rect.feather = 0.0f;
    const auto r = reflection_window_weights(rect, 160, 90);
    EXPECT_FLOAT_EQ(r[std::size_t(23) * 160 + 41], 1.0f);   // a corner of the rectangle, inside
    ReflectionWindow bad = win;
    bad.w = 0.0f;
    EXPECT_FALSE(reflection_window_error(bad).empty());
}

namespace {

// A dial (fine texture) under a smooth bright veil in the middle, and a plain frame around it.
SdrImage veiled_dial(int w, int h) {
    PlanarBuffer p(3, h, w);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const float dial = 0.35f + 0.08f * float(((x / 2) + (y / 2)) % 2);
            const float dx = (x - w / 2) / float(w), dy = (y - h / 2) / float(h);
            const float veil = 0.45f * std::exp(-(dx * dx + dy * dy) / 0.02f);
            for (int c = 0; c < 3; ++c) p.at(c, y, x) = std::min(dial + veil, 1.0f);
        }
    return SdrImage(std::move(p));
}

MasterRequest analytic_bt1886() {
    MasterRequest q;
    q.analytic = true;
    q.clip_fill = false;
    q.settle_grain = false;
    q.source_curve = "bt1886";
    q.own_codes = true;
    return q;
}

}  // namespace

TEST(ReflectionRequest, OffOrAtOneTheMasterIsBitForBit) {
    const SdrImage sdr = veiled_dial(96, 64);
    const Fields f = analytic_fields(sdr.height(), sdr.width());
    const MasterRequest plain = analytic_bt1886();
    MasterRequest at_one = plain;
    at_one.reflection.enabled = true;   // a window, but Reflection at 1, no Glass, the picture
    EXPECT_FALSE(reflection_acts(at_one.reflection));
    auto a = grade_master(sdr, f, FrameScalars{}, kAnalyticConstants, plain);
    auto b = grade_master(sdr, f, FrameScalars{}, kAnalyticConstants, at_one);
    ASSERT_TRUE(a && b);
    const auto sa = a->nits.span(), sb = b->nits.span();
    ASSERT_EQ(sa.size(), sb.size());
    for (std::size_t i = 0; i < sa.size(); ++i) ASSERT_EQ(sa[i], sb[i]) << i;
}

// 1.5 row 59: Glass dims the reflection only below 0 EV. At 0 EV or above with Reflection at 100 % the split ran and
// changed nothing; now it does not run, and the master is the plain master's to the bit.
TEST(ReflectionRequest, GlassAtExposureZeroOrAboveAndOneDoesNotRun) {
    const SdrImage sdr = veiled_dial(96, 64);
    const Fields f = analytic_fields(sdr.height(), sdr.width());
    MasterRequest plain = analytic_bt1886();
    MasterRequest glass = plain;
    glass.reflection.enabled = true;
    glass.reflection.glass = true;
    glass.reflection.window.w = 0.5f, glass.reflection.window.h = 0.5f;
    EXPECT_FALSE(reflection_acts(glass.reflection, 0.0));
    EXPECT_FALSE(reflection_acts(glass.reflection, 1.5));
    EXPECT_TRUE(reflection_acts(glass.reflection, -0.5));
    glass.reflection.amount = 0.9;
    EXPECT_TRUE(reflection_acts(glass.reflection, 1.5));   // the slider below 100 % still acts
    glass.reflection.amount = 1.0;
    for (double ev : {0.0, 1.0}) {
        plain.exposure_ev = glass.exposure_ev = ev;
        auto a = grade_master(sdr, f, FrameScalars{}, kAnalyticConstants, plain);
        auto b = grade_master(sdr, f, FrameScalars{}, kAnalyticConstants, glass);
        ASSERT_TRUE(a && b);
        const auto sa = a->nits.span(), sb = b->nits.span();
        ASSERT_EQ(sa.size(), sb.size());
        for (std::size_t i = 0; i < sa.size(); ++i) ASSERT_EQ(sa[i], sb[i]) << ev << " " << i;
    }
}

TEST(ReflectionRequest, AtZeroTheVeilInsideTheWindowFallsAndOutsideNothingMoves) {
    const SdrImage sdr = veiled_dial(96, 64);
    const Fields f = analytic_fields(sdr.height(), sdr.width());
    const MasterRequest plain = analytic_bt1886();
    MasterRequest q = plain;
    q.reflection.enabled = true;
    q.reflection.amount = 0.0;
    q.reflection.window.w = 0.5f, q.reflection.window.h = 0.5f, q.reflection.window.feather = 0.0f;
    ASSERT_TRUE(reflection_acts(q.reflection));
    auto a = grade_master(sdr, f, FrameScalars{}, kAnalyticConstants, plain);
    auto b = grade_master(sdr, f, FrameScalars{}, kAnalyticConstants, q);
    ASSERT_TRUE(a && b);
    const int w = sdr.width(), h = sdr.height();
    EXPECT_LT(b->nits.at(1, h / 2, w / 2), a->nits.at(1, h / 2, w / 2) * 0.95);   // the veil's centre came down
    for (int c = 0; c < 3; ++c) {
        EXPECT_EQ(b->nits.at(c, 2, 2), a->nits.at(c, 2, 2));                       // outside: the master's own value
        EXPECT_EQ(b->nits.at(c, h - 3, w - 3), a->nits.at(c, h - 3, w - 3));
    }
}

TEST(ReflectionRequest, TheJsonCarriesItOnlyWhenOnAndReadsItBack) {
    MasterRequest q = analytic_bt1886();
    EXPECT_EQ(master_request_json(q).find("reflection"), std::string::npos);
    q.reflection.enabled = true;
    q.reflection.amount = 0.25;
    q.reflection.glass = true;
    q.reflection.view = "base";
    q.reflection.source_bits = 10;
    q.reflection.window.ellipse = false;
    q.reflection.window.cx = 0.3f, q.reflection.window.angle_deg = 12.0f;
    auto back = master_request_from_json(master_request_json(q));
    ASSERT_TRUE(back) << back.error().message;
    q.reflection.seed = back->reflection.seed;   // runtime only
    EXPECT_EQ(back->reflection, q.reflection);
    auto bad = master_request_from_json(R"({"reflection": {"amount": 2}})");
    EXPECT_FALSE(bad);
}

#include <filesystem>
#include <future>

#include "rudra/deliver/exr.hpp"
#include "rudra/engine/master_job.hpp"

// 7 Dec 2026 (the review of 1.5, row 55): Reflection's grain is seeded by the frame number. An EXR sequence or a Queue
// render kept one seed for every frame, so its grain stood still where a movie's moves. Frame N of a sequence is now
// the still of frame N, and two frames' grain differs.
TEST(ReflectionRequest, EachFrameOfASequenceHasItsOwnGrain) {
    namespace fs = std::filesystem;
    const SdrImage sdr = veiled_dial(96, 64);
    const Fields f = analytic_fields(sdr.height(), sdr.width());
    MasterRequest q = analytic_bt1886();
    q.reflection.enabled = true;
    q.reflection.amount = 0.0;
    q.reflection.window.w = 0.5f, q.reflection.window.h = 0.5f;
    ASSERT_TRUE(reflection_acts(q.reflection));
    {   // the frame has grain where Reflection works: two seeds, two pictures
        MasterRequest a = q, b = q;
        a.reflection.seed = 5;
        b.reflection.seed = 6;
        auto ga = grade_master(sdr, f, FrameScalars{}, kAnalyticConstants, a);
        auto gb = grade_master(sdr, f, FrameScalars{}, kAnalyticConstants, b);
        ASSERT_TRUE(ga && gb);
        const auto sa = ga->nits.span(), sb = gb->nits.span();
        ASSERT_FALSE(std::equal(sa.begin(), sa.end(), sb.begin(), sb.end()));
    }
    auto run = [&](const char* name, int count, std::uint32_t first) {
        const fs::path root = fs::temp_directory_path() / (std::string("rudra-reflection-seed-") + name);
        fs::remove_all(root);
        RenderPlan p;
        p.render_dir = (root / "out").string();
        p.render_name = "shot";
        p.render_count = count;
        p.sequence = count > 1;
        auto targets = master_targets(p);
        EXPECT_TRUE(targets) << (targets ? "" : targets.error().message);
        std::vector<PlanarBuffer> px;
        if (!targets) return px;
        MasterJob job(kAnalyticConstants, q, *targets, [&](std::size_t) -> Result<MasterFrame> {
            MasterFrame m;
            m.sdr = sdr;
            m.fields = f;
            return m;
        });
        job.set_reflection_seed_from(first);
        std::promise<MasterOutcome> done;
        job.start(nullptr, nullptr, [&](const MasterOutcome& o) { done.set_value(o); });
        const MasterOutcome o = done.get_future().get();
        EXPECT_EQ(o.completed, std::size_t(count));
        for (const auto& t : *targets) {
            auto e = read_exr(t);
            EXPECT_TRUE(e) << t;
            if (e) px.push_back(std::move(e->pixels));
        }
        fs::remove_all(root);
        return px;
    };
    const auto seq = run("sequence", 2, 5);   // frames 5 and 6 of a shot
    const auto still = run("still", 1, 6);    // frame 6 alone
    ASSERT_EQ(seq.size(), 2u);
    ASSERT_EQ(still.size(), 1u);
    const auto s0 = seq[0].span(), s1 = seq[1].span(), st = still[0].span();
    EXPECT_TRUE(std::equal(s1.begin(), s1.end(), st.begin(), st.end()));    // frame 6 of the sequence is the still
    EXPECT_FALSE(std::equal(s0.begin(), s0.end(), s1.begin(), s1.end()));   // and its grain is not frame 5's
}

#include "rudra/engine/project.hpp"
#include "rudra/engine/session.hpp"

TEST(ReflectionState, ASessionChangeIsOneUndoStepAndBadValuesAreClamped) {
    Session s;
    EXPECT_FALSE(s.grade.reflection.enabled);
    ReflectionState r;
    r.enabled = true;
    r.amount = 3.0;               // clamped to 1
    r.view = "nonsense";          // back to the picture
    r.window.feather = 9.0f;      // clamped to 0.5
    s.set_reflection(r);
    EXPECT_TRUE(s.grade.reflection.enabled);
    EXPECT_EQ(s.grade.reflection.amount, 1.0);
    EXPECT_EQ(s.grade.reflection.view, "picture");
    EXPECT_FLOAT_EQ(s.grade.reflection.window.feather, 0.5f);
    s.undo();
    EXPECT_FALSE(s.grade.reflection.enabled);
}

TEST(ReflectionState, AProjectKeepsItOnlyWhenOn) {
    Project p;
    EXPECT_EQ(project_json(p, "/tmp/x.rudra").find("\"reflection\""), std::string::npos);
    p.grade.reflection.enabled = true;
    p.grade.reflection.full_removal = true;
    p.grade.reflection.amount = 0.3;
    p.grade.reflection.view = "specular";
    p.grade.reflection.window.ellipse = false;
    p.grade.reflection.window.cx = 0.25f;
    auto back = parse_project(project_json(p, "/tmp/x.rudra"), "/tmp/x.rudra");
    ASSERT_TRUE(back) << back.error().message;
    EXPECT_EQ(back->grade.reflection, p.grade.reflection);
}

// ---- 1.5 (10 Dec 2026, Ahmed): Reflection keys -----------------------------------------------------------------------
// On a moving shot the glass leaves a window drawn once. Keys hold the window and Reflection at frames of the shot;
// between two keys each value moves in a straight line, outside them the nearest key holds.
TEST(ReflectionKeys, BetweenKeysTheWindowMovesInAStraightLineAndHoldsOutside) {
    ReflectionWindow shot;
    shot.ellipse = false;
    std::vector<ReflectionKey> keys(2);
    keys[0].frame = 30, keys[0].window.cx = 0.8f, keys[0].window.w = 0.2f, keys[0].window.angle_deg = 20.0f, keys[0].amount = 0.0;
    keys[1].frame = 10, keys[1].window.cx = 0.2f, keys[1].window.w = 0.4f, keys[1].window.angle_deg = 0.0f, keys[1].amount = 1.0;
    sort_reflection_keys(keys);
    ASSERT_EQ(keys.front().frame, 10);
    const ReflectionWindow mid = reflection_window_at(keys, 20, shot);
    EXPECT_FLOAT_EQ(mid.cx, 0.5f);
    EXPECT_FLOAT_EQ(mid.w, 0.3f);
    EXPECT_FLOAT_EQ(mid.angle_deg, 10.0f);
    EXPECT_FALSE(mid.ellipse);   // the shot's shape, not a key's
    EXPECT_DOUBLE_EQ(reflection_amount_at(keys, 20, 1.0), 0.5);
    EXPECT_DOUBLE_EQ(reflection_amount_at(keys, 25, 1.0), 0.25);
    EXPECT_FLOAT_EQ(reflection_window_at(keys, 0, shot).cx, 0.2f);    // before the first key: the first
    EXPECT_FLOAT_EQ(reflection_window_at(keys, 99, shot).cx, 0.8f);   // after the last: the last
    EXPECT_DOUBLE_EQ(reflection_amount_at(keys, 99, 1.0), 0.0);
    EXPECT_FLOAT_EQ(reflection_window_at({}, 20, shot).cx, shot.cx);   // no keys: the one window
    EXPECT_DOUBLE_EQ(reflection_amount_at({}, 20, 0.7), 0.7);
    // one key a frame: the later replaces the earlier
    std::vector<ReflectionKey> twice(2);
    twice[0].frame = twice[1].frame = 4;
    twice[1].amount = 0.25;
    sort_reflection_keys(twice);
    ASSERT_EQ(twice.size(), 1u);
    EXPECT_DOUBLE_EQ(twice[0].amount, 0.25);
}

TEST(ReflectionKeys, TheRequestActsOnlyWhereItsKeysDimAndTheyRoundTripThroughJson) {
    MasterRequest q = analytic_bt1886();
    q.reflection.enabled = true;
    q.reflection.keys = {{0, ReflectionWindow{}, 1.0}, {10, ReflectionWindow{}, 0.0}};
    q.reflection.keys[1].window.cx = 0.75f;
    q.reflection.frame = 0;
    EXPECT_FALSE(reflection_acts(q.reflection));   // at 100 % on frame 0
    q.reflection.frame = 5;
    EXPECT_TRUE(reflection_acts(q.reflection));
    const ReflectionRequest at5 = reflection_at_frame(q.reflection);
    EXPECT_DOUBLE_EQ(at5.amount, 0.5);
    EXPECT_FLOAT_EQ(at5.window.cx, 0.625f);
    EXPECT_EQ(master_request_json(q).find("protect_shadows"), std::string::npos);
    q.reflection.full_removal = true;
    q.reflection.fill_mask = true;
    q.reflection.protect_shadows = true;
    const auto protected_request = master_request_from_json(master_request_json(q));
    ASSERT_TRUE(protected_request);
    EXPECT_TRUE(reflection_at_frame(protected_request->reflection).protect_shadows);
    EXPECT_TRUE(protected_request->reflection.full_removal);
    EXPECT_TRUE(protected_request->reflection.fill_mask);
    q.reflection.full_removal = false;
    q.reflection.fill_mask = false;
    q.reflection.protect_shadows = false;
    auto back = master_request_from_json(master_request_json(q));
    ASSERT_TRUE(back) << back.error().message;
    ASSERT_EQ(back->reflection.keys.size(), 2u);
    EXPECT_EQ(back->reflection.keys[1].frame, 10);
    EXPECT_FLOAT_EQ(back->reflection.keys[1].window.cx, 0.75f);
    EXPECT_DOUBLE_EQ(back->reflection.keys[1].amount, 0.0);
    // without keys the JSON reads as before (no "keys")
    MasterRequest plain = analytic_bt1886();
    plain.reflection.enabled = true;
    EXPECT_EQ(master_request_json(plain).find("\"keys\""), std::string::npos);
    // a bad key is refused
    std::string bad = master_request_json(q);
    const auto at = bad.find("\"amount\":0.0");
    ASSERT_NE(at, std::string::npos);
    bad.replace(at, 12, "\"amount\":2.0");
    EXPECT_FALSE(master_request_from_json(bad));
}

// The masters of a sequence read the keys at their own frame: frame 0 with Reflection at 100 % is the plain master to
// the bit, frame 10 with the key at 0 % is not.
TEST(ReflectionKeys, EachMasterOfASequenceTakesTheKeysAtItsFrame) {
    namespace fs = std::filesystem;
    const SdrImage sdr = veiled_dial(96, 64);
    const Fields f = analytic_fields(sdr.height(), sdr.width());
    const MasterRequest plain = analytic_bt1886();
    MasterRequest q = plain;
    q.reflection.enabled = true;
    ReflectionWindow win;
    win.w = 0.5f, win.h = 0.5f;
    q.reflection.keys = {{0, win, 1.0}, {1, win, 0.0}};
    const fs::path root = fs::temp_directory_path() / "rudra-reflection-keys";
    fs::remove_all(root);
    RenderPlan p;
    p.render_dir = (root / "out").string();
    p.render_name = "shot";
    p.render_count = 2;
    p.sequence = true;
    auto targets = master_targets(p);
    ASSERT_TRUE(targets);
    MasterJob job(kAnalyticConstants, q, *targets, [&](std::size_t) -> Result<MasterFrame> {
        MasterFrame m;
        m.sdr = sdr;
        m.fields = f;
        return m;
    });
    job.set_reflection_seed_from(0);
    std::promise<MasterOutcome> done;
    job.start(nullptr, nullptr, [&](const MasterOutcome& o) { done.set_value(o); });
    ASSERT_EQ(done.get_future().get().completed, 2u);
    auto e0 = read_exr((*targets)[0]), e1 = read_exr((*targets)[1]);
    ASSERT_TRUE(e0 && e1);
    // the plain master, written the same way
    const fs::path ref = root / "plain.exr";
    MasterJob pj(kAnalyticConstants, plain, {ref}, [&](std::size_t) -> Result<MasterFrame> {
        MasterFrame m;
        m.sdr = sdr;
        m.fields = f;
        return m;
    });
    std::promise<MasterOutcome> pd;
    pj.start(nullptr, nullptr, [&](const MasterOutcome& o) { pd.set_value(o); });
    ASSERT_EQ(pd.get_future().get().completed, 1u);
    auto er = read_exr(ref);
    ASSERT_TRUE(er);
    const auto s0 = e0->pixels.span(), s1 = e1->pixels.span(), sr = er->pixels.span();
    EXPECT_TRUE(std::equal(s0.begin(), s0.end(), sr.begin(), sr.end()));    // frame 0: at 100 %, unchanged
    EXPECT_FALSE(std::equal(s1.begin(), s1.end(), sr.begin(), sr.end()));   // frame 1: the key at 0 % dims it
    fs::remove_all(root);
}

TEST(ReflectionKeys, AProjectKeepsTheKeysAndTheSessionSortsAndClampsThem) {
    Project p;
    p.grade.reflection.enabled = true;
    p.grade.reflection.keys = {{12, ReflectionWindow{}, 0.25}, {3, ReflectionWindow{}, 0.5}};
    p.grade.reflection.keys[0].window.cx = 0.9f;
    sort_reflection_keys(p.grade.reflection.keys);
    auto back = parse_project(project_json(p, "/tmp/x.rudra"), "/tmp/x.rudra");
    ASSERT_TRUE(back) << back.error().message;
    EXPECT_EQ(back->grade.reflection, p.grade.reflection);
    Session s;
    ReflectionState r;
    r.enabled = true;
    r.window.ellipse = false;
    r.keys = {{9, ReflectionWindow{}, 4.0}, {2, ReflectionWindow{}, 0.5}};
    r.keys[0].window.feather = 9.0f;
    s.set_reflection(r);
    ASSERT_EQ(s.grade.reflection.keys.size(), 2u);
    EXPECT_EQ(s.grade.reflection.keys[0].frame, 2);
    EXPECT_DOUBLE_EQ(s.grade.reflection.keys[1].amount, 1.0);          // clamped
    EXPECT_FLOAT_EQ(s.grade.reflection.keys[1].window.feather, 0.5f);   // clamped
    EXPECT_FALSE(s.grade.reflection.keys[0].window.ellipse);            // the shot's shape
    s.undo();
    EXPECT_TRUE(s.grade.reflection.keys.empty());
}

// ---- 10 Dec 2026 (Ahmed): a free shape, its points keyed, and a soft edge both ways -------------------------------
// A free shape drawn in frame pixels fills what it outlines; the same shape at another frame size gives the same region;
// its points move point by point between keys; feather > 0 softens outward and < 0 inward.
TEST(ReflectionFree, ATriangleFillsItsAreaAndKeepsItsPointsAtAnySize) {
    const std::vector<std::array<double, 2>> tri = {{50, 40}, {250, 60}, {120, 160}};
    ReflectionWindow like;
    like.feather = 0.0f;
    ReflectionWindow t = reflection_free_window(tri, 320, 180, like);
    t.smooth = false;
    ASSERT_TRUE(t.free);
    ASSERT_EQ(t.points.size(), 3u);
    EXPECT_TRUE(reflection_window_error(t).empty());
    for (std::size_t i = 0; i < 3; ++i) {
        const auto p = reflection_point_px(t, i, 320, 180);
        EXPECT_NEAR(p[0], tri[i][0], 1e-3);
        EXPECT_NEAR(p[1], tri[i][1], 1e-3);
    }
    const auto w = reflection_window_weights(t, 320, 180);
    double area = 0.0;
    for (float v : w) area += v;
    EXPECT_NEAR(area, 0.5 * std::abs((250 - 50) * (160 - 40) - (120 - 50) * (60 - 40)), 60.0);
    // twice the size: the same share of the frame
    const auto w2 = reflection_window_weights(t, 640, 360);
    double area2 = 0.0;
    for (float v : w2) area2 += v;
    EXPECT_NEAR(area2 / 4.0, area, 80.0);
    // rotated, a point put back where it is asked
    ReflectionWindow r = t;
    r.angle_deg = 30.0f;
    reflection_set_point_px(r, 0, 60.0, 50.0, 320, 180);
    const auto q = reflection_point_px(r, 0, 320, 180);
    EXPECT_NEAR(q[0], 60.0, 1e-3);
    EXPECT_NEAR(q[1], 50.0, 1e-3);
}

TEST(ReflectionFree, FromAnEllipseTheSmoothCurveIsCloseToIt) {
    ReflectionWindow e;
    e.w = e.h = 0.5f;
    e.feather = 0.0f;
    ReflectionWindow f = e;
    f.free = true;
    f.points = reflection_points_like(e);
    ASSERT_EQ(f.points.size(), 8u);
    const auto a = reflection_window_weights(e, 320, 180), b = reflection_window_weights(f, 320, 180);
    int differ = 0;
    for (std::size_t i = 0; i < a.size(); ++i) differ += (a[i] > 0.5f) != (b[i] > 0.5f);
    EXPECT_LT(differ, int(a.size() / 200));   // under 0.5 % of the frame
    ReflectionWindow rect = e;
    rect.ellipse = false;
    EXPECT_EQ(reflection_points_like(rect).size(), 4u);
}

TEST(ReflectionFree, FeatherOutwardAndInward) {
    ReflectionWindow e;
    e.w = e.h = 0.5f;
    for (bool free : {false, true}) {
        ReflectionWindow w = e;
        if (free) {
            ReflectionWindow rect = e;
            rect.ellipse = false;
            w.free = true, w.smooth = false, w.points = reflection_points_like(rect);
        }
        w.feather = 0.0f;
        const auto hard = reflection_window_weights(w, 320, 180);
        w.feather = 0.05f;
        const auto out = reflection_window_weights(w, 320, 180);
        w.feather = -0.05f;
        const auto in = reflection_window_weights(w, 320, 180);
        double sh = 0, so = 0, si = 0;
        for (std::size_t i = 0; i < hard.size(); ++i) sh += hard[i], so += out[i], si += in[i];
        EXPECT_GT(so, sh) << free;   // outward: more than the hard shape
        EXPECT_LT(si, sh) << free;   // inward: less
        EXPECT_FLOAT_EQ(in[std::size_t(90) * 320 + 160], 1.0f) << free;   // the centre stays whole
        EXPECT_TRUE(reflection_window_error(w).empty());
    }
    ReflectionWindow bad = e;
    bad.feather = -0.6f;
    EXPECT_FALSE(reflection_window_error(bad).empty());
}

TEST(ReflectionFree, KeysMoveThePointsPointByPoint) {
    ReflectionWindow shot = reflection_free_window({{10, 10}, {100, 10}, {100, 80}, {10, 80}}, 200, 100, ReflectionWindow{});
    shot.smooth = false;
    std::vector<ReflectionKey> keys(2);
    keys[0].frame = 0, keys[0].window = shot;
    keys[1].frame = 10, keys[1].window = shot;
    keys[1].window.points[2] = {0.0f, 0.0f};
    const ReflectionWindow mid = reflection_window_at(keys, 5, shot);
    ASSERT_TRUE(mid.free);
    ASSERT_EQ(mid.points.size(), 4u);
    EXPECT_FLOAT_EQ(mid.points[2][0], shot.points[2][0] * 0.5f);
    EXPECT_FLOAT_EQ(mid.points[2][1], shot.points[2][1] * 0.5f);
    EXPECT_FLOAT_EQ(mid.points[0][0], shot.points[0][0]);
    // a different count: the earlier key's points hold
    keys[1].window.points.push_back({0.1f, 0.1f});
    EXPECT_EQ(reflection_window_at(keys, 5, shot).points.size(), 4u);
}

TEST(ReflectionFree, AFreeShapeRoundTripsThroughTheRequestAndTheProject) {
    MasterRequest q = analytic_bt1886();
    q.reflection.enabled = true;
    q.reflection.window = reflection_free_window({{10, 10}, {100, 20}, {60, 90}}, 200, 100, ReflectionWindow{});
    q.reflection.window.smooth = false;
    q.reflection.window.feather = -0.02f;
    q.reflection.keys = {{0, q.reflection.window, 1.0}, {8, q.reflection.window, 0.5}};
    q.reflection.keys[1].window.points[1] = {0.25f, -0.25f};
    auto back = master_request_from_json(master_request_json(q));
    ASSERT_TRUE(back) << back.error().message;
    EXPECT_TRUE(back->reflection.window.free);
    EXPECT_FALSE(back->reflection.window.smooth);
    EXPECT_FLOAT_EQ(back->reflection.window.feather, -0.02f);
    ASSERT_EQ(back->reflection.window.points.size(), 3u);
    ASSERT_EQ(back->reflection.keys.size(), 2u);
    EXPECT_FLOAT_EQ(back->reflection.keys[1].window.points[1][0], 0.25f);
    // a free shape with too few points is refused
    MasterRequest bad = q;
    bad.reflection.window.points.resize(2);
    bad.reflection.keys.clear();
    EXPECT_FALSE(master_request_from_json(master_request_json(bad)));

    Project p;
    p.grade.reflection.enabled = true;
    p.grade.reflection.window = q.reflection.window;
    p.grade.reflection.keys = q.reflection.keys;
    auto pb = parse_project(project_json(p, "/tmp/x.rudra"), "/tmp/x.rudra");
    ASSERT_TRUE(pb) << pb.error().message;
    EXPECT_EQ(pb->grade.reflection, p.grade.reflection);
    // an older shape reads as before: no "points" or "smooth" written
    Project old;
    old.grade.reflection.enabled = true;
    const std::string oj = project_json(old, "/tmp/y.rudra");
    EXPECT_EQ(oj.find("\"points\""), std::string::npos);
}

TEST(ReflectionFree, TheSessionKeepsAFreeShapeWhole) {
    Session s;
    ReflectionState r;
    r.enabled = true;
    r.window.free = true;   // no points: the session gives it some
    r.window.feather = -0.9f;
    r.keys = {{3, ReflectionWindow{}, 0.5}};
    s.set_reflection(r);
    EXPECT_GE(s.grade.reflection.window.points.size(), 3u);
    EXPECT_FLOAT_EQ(s.grade.reflection.window.feather, -0.5f);
    ASSERT_EQ(s.grade.reflection.keys.size(), 1u);
    EXPECT_TRUE(s.grade.reflection.keys[0].window.free);
    EXPECT_EQ(s.grade.reflection.keys[0].window.points, s.grade.reflection.window.points);   // a key without points: the shot's
}
