// The clip fill (core/clip_fill.hpp): what the analytic reconstruction puts
// where the SDR clipped. Synthetic scenes rendered through the corpus's own
// forward curve (exposure, ACES Narkowicz, sRGB), so the truth is known.

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>

#include "rudra/core/baseline.hpp"
#include "rudra/core/clip_fill.hpp"
#include "rudra/core/composite.hpp"

using namespace rudra;

namespace {

constexpr float kEv = kAnalyticConstants.corpus_ev;

float scale() { return float(std::exp2(-double(kEv)) * (203.0 / 10000.0)); }

// The forward render baseline_value inverts: network linear -> SDR code.
float forward_code(float network) {
    const float x = std::max(network / scale(), 0.0f);
    const float a = (x * (2.51f * x + 0.03f)) / (x * (2.43f * x + 0.59f) + 0.14f);
    const float y = std::clamp(a, 0.0f, 1.0f);
    const float c = y <= 0.0031308f ? y * 12.92f : 1.055f * std::pow(y, 1.0f / 2.4f) - 0.055f;
    return std::round(std::clamp(c, 0.0f, 1.0f) * 255.0f) / 255.0f;   // 8-bit, as delivered
}

SdrImage render(const PlanarBuffer& truth) {
    PlanarBuffer s(3, truth.height(), truth.width());
    for (std::size_t i = 0; i < truth.span().size(); ++i) s.span()[i] = forward_code(truth.span()[i]);
    return SdrImage(std::move(s));
}

float nits(float network) { return network * 10000.0f; }
float luma(const PlanarBuffer& b, std::size_t i) {
    return 0.2126f * b.plane(0)[i] + 0.7152f * b.plane(1)[i] + 0.0722f * b.plane(2)[i];
}

// Applies a fill to the analytic baseline.
PlanarBuffer filled(const SdrImage& sdr, const ClipFill& f) {
    PlanarBuffer out = analytic_baseline(sdr, kEv).buffer();
    if (f.gain_log2.empty()) return out;
    for (std::size_t i = 0; i < out.span().size(); ++i) out.span()[i] *= std::exp2(f.gain_log2.span()[i]);
    return out;
}

// A sky: a vertical gradient, blue over the top where only blue clips, and a
// sun disc in it that clips every channel.
PlanarBuffer sky(int h, int w, bool sun) {
    PlanarBuffer t(3, h, w);
    const float white = 203.0f / 10000.0f;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const float k = 1.0f - float(y) / float(h - 1);          // 1 at the top
            const float lum = white * (1.0f + 3.0f * k);              // 203 .. 812 nits
            t.at(0, y, x) = lum * 0.55f;
            t.at(1, y, x) = lum * 0.85f;
            t.at(2, y, x) = lum * 2.4f;
            if (sun) {
                const float d = std::hypot(float(x) - float(w) * 0.5f, float(y) - float(h) * 0.3f);
                const float glow = 60.0f * white * std::exp(-d * d / 60.0f);   // a peak of ~12 000 nits
                for (int c = 0; c < 3; ++c) t.at(c, y, x) += glow;
            }
        }
    return t;
}

}  // namespace

TEST(ClipFill, NothingClippedIsTheAnalyticReconstruction) {
    PlanarBuffer s(3, 16, 16);
    for (std::size_t i = 0; i < s.span().size(); ++i) s.span()[i] = 0.9f * float(i % 97) / 96.0f;
    const SdrImage sdr(std::move(s));
    ClipFill detail;
    const Fields f = clip_fill_fields(sdr, kAnalyticConstants, {}, &detail);
    EXPECT_TRUE(detail.gain_log2.empty());
    for (float v : f.residual.span()) ASSERT_EQ(v, 0.0f);
    for (float v : f.highlight.span()) ASSERT_EQ(v, 0.0f);
}

TEST(ClipFill, DisabledIsTheAnalyticReconstruction) {
    const SdrImage sdr = render(sky(48, 64, true));
    ClipFillOptions off;
    off.enabled = false;
    const Fields f = clip_fill_fields(sdr, kAnalyticConstants, off);
    for (float v : f.residual.span()) ASSERT_EQ(v, 0.0f);
}

TEST(ClipFill, FillMissingIsExactOnAPlane) {
    const int h = 40, w = 50;
    std::vector<std::vector<float>> p(1, std::vector<float>(std::size_t(h * w)));
    std::vector<float> wt(p[0].size(), 1.0f);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const std::size_t i = std::size_t(y * w + x);
            p[0][i] = 0.3f * float(x) - 0.2f * float(y) + 1.0f;
            if (std::hypot(x - 25.0, y - 20.0) < 12.0) wt[i] = 0.0f, p[0][i] = 99.0f;
        }
    fill_missing(p, wt, h, w, 400);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            ASSERT_NEAR(p[0][std::size_t(y * w + x)], 0.3f * float(x) - 0.2f * float(y) + 1.0f, 0.05f) << x << "," << y;
}

// Stage 1: blue clipped, red and green kept. The fill puts blue back near the
// truth (the sky's ratio, carried from below), never under the ceiling.
TEST(ClipFill, APartlyClippedSkyGetsItsBlueBack) {
    const int h = 64, w = 48;
    const PlanarBuffer truth = sky(h, w, false);
    const SdrImage sdr = render(truth);
    const ClipFill f = reconstruct_clipped(sdr, kEv);
    ASSERT_GT(f.partial_pct, 10.0);
    EXPECT_EQ(f.full_pct, 0.0);
    const PlanarBuffer base = analytic_baseline(sdr, kEv).buffer();
    const PlanarBuffer out = filled(sdr, f);
    double err_flat = 0.0, err_fill = 0.0;
    int count = 0;
    for (std::size_t i = 0; i < base.plane_size(); ++i) {
        if (sdr.buffer().plane(2)[i] < 0.999f || sdr.buffer().plane(1)[i] > 0.99f) continue;   // blue alone clipped
        ASSERT_GE(out.plane(2)[i], base.plane(2)[i]);
        err_flat += std::abs(std::log2(base.plane(2)[i] / truth.plane(2)[i]));
        err_fill += std::abs(std::log2(out.plane(2)[i] / truth.plane(2)[i]));
        ++count;
    }
    ASSERT_GT(count, 100);
    err_flat /= count;
    err_fill /= count;
    std::cout << "[ partial ] mean |EV error| in blue: flat " << err_flat << ", filled " << err_fill << "\n";
    EXPECT_LT(err_fill, err_flat * 0.35);
    EXPECT_LT(err_fill, 0.3);
}

// Stage 3: the sun clips every channel. The disc gets a peak over its edge,
// at least source_min_ev, at most source_max_nits, and the falloff is smooth.
TEST(ClipFill, ASunGetsAPeakAndAFalloff) {
    const int h = 96, w = 128;
    const SdrImage sdr = render(sky(h, w, true));
    ClipFillOptions o;
    o.large_fraction = 0.1;   // a 128 x 96 frame: the disc is a few percent of it
    o.source_min_ev = 1.0;    // the floor the test holds the peak to
    const ClipFill f = reconstruct_clipped(sdr, kEv, o);
    ASSERT_GT(f.full_pct, 0.0);
    const auto sun = std::max_element(f.regions.begin(), f.regions.end(),
                                      [](const ClipRegion& a, const ClipRegion& b) { return a.pixels < b.pixels; });
    ASSERT_NE(sun, f.regions.end());
    EXPECT_FALSE(sun->large);
    EXPECT_GE(sun->peak_nits, 1276.0 * std::exp2(o.source_min_ev) * 0.95);   // over the ceiling
    EXPECT_LE(sun->peak_nits, o.source_max_nits * 1.05);
    EXPECT_GT(sun->glow_ev_per_px, 0.0);
    std::cout << "[ sun ] " << sun->pixels << " px, radius " << sun->radius_px << ", edge " << sun->edge_nits
              << " nits, peak " << sun->peak_nits << " nits, glow " << sun->glow_ev_per_px << " EV/px\n";
    // The peak sits at the disc's centre and falls off toward the edge.
    const PlanarBuffer out = filled(sdr, f);
    const std::size_t centre = std::size_t(sun->y) * std::size_t(w) + std::size_t(sun->x);
    EXPECT_NEAR(sun->x, w / 2, 2);
    EXPECT_NEAR(sun->y, int(h * 0.3f), 2);
    float prev = nits(luma(out, centre));
    for (int dx = 1; dx < 6; ++dx) {
        const float v = nits(luma(out, centre + std::size_t(dx)));
        EXPECT_LE(v, prev * 1.001f) << dx;
        prev = v;
    }
}

// 31 Oct 2026: a blown sun counted as a large region (a wide, low-contrast
// shot) carried the blue sky's hue all the way in and came out cyan. Its core
// now runs toward white like a source's: less colourful than its edge.
TEST(ClipFill, ALargeRegionsCoreRunsTowardWhite) {
    const int h = 96, w = 128;
    const SdrImage sdr = render(sky(h, w, true));
    ClipFillOptions o;
    o.large_fraction = 0.001;   // the sun is a large region here
    const ClipFill f = reconstruct_clipped(sdr, kEv, o);
    const auto sun = std::max_element(f.regions.begin(), f.regions.end(),
                                      [](const ClipRegion& a, const ClipRegion& b) { return a.pixels < b.pixels; });
    ASSERT_NE(sun, f.regions.end());
    ASSERT_TRUE(sun->large);
    const PlanarBuffer out = filled(sdr, f);
    auto spread = [&](int x, int y) {   // log2 of the brightest channel over the dimmest
        const std::size_t i = std::size_t(y) * std::size_t(w) + std::size_t(x);
        const float r = out.plane(0)[i], g = out.plane(1)[i], b = out.plane(2)[i];
        return std::log2(std::max({r, g, b}) / std::min({r, g, b}));
    };
    int edge = sun->x;   // the last fully clipped pixel to the right of the deepest point
    while (edge + 1 < w && sdr.buffer().plane(0)[std::size_t(sun->y) * std::size_t(w) + std::size_t(edge + 1)] >= 0.995f)
        ++edge;
    ASSERT_GT(edge, sun->x);
    EXPECT_LT(spread(sun->x, sun->y), 0.75f * spread(edge, sun->y));
}

// Stage 2: a blown band across the top of the frame is a large region: its
// dome is gentle and capped at large_max_ev.
TEST(ClipFill, ALargeBlownSkyIsCappedAndSmooth) {
    const int h = 80, w = 80;
    PlanarBuffer truth(3, h, w);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            for (int c = 0; c < 3; ++c) {
                const float k = 1.0f - float(y) / float(h - 1);   // a sky brightening to the top
                truth.at(c, y, x) = (1.0f + 14.0f * k * k) * (c == 2 ? 1.1f : 1.0f) * 203.0f / 10000.0f;
            }
    const SdrImage sdr = render(truth);
    ClipFillOptions o;
    const ClipFill f = reconstruct_clipped(sdr, kEv, o);
    ASSERT_EQ(f.regions.size(), 1u);
    const ClipRegion& r = f.regions[0];
    EXPECT_TRUE(r.large);
    EXPECT_LE(std::log2(r.peak_nits / r.edge_nits), o.large_max_ev + 1e-6);
    // Never below what clipped, everywhere.
    const PlanarBuffer base = analytic_baseline(sdr, kEv).buffer();
    const PlanarBuffer out = filled(sdr, f);
    for (std::size_t i = 0; i < out.span().size(); ++i) ASSERT_GE(out.span()[i], base.span()[i]);
    // Smooth: no step between neighbours more than a tenth of a stop beyond
    // the one the baseline itself takes there (8-bit codes near white are
    // far apart after the inverse; that step is the SDR's, not the fill's).
    for (int y = 1; y < h; ++y)
        for (int x = 1; x < w; ++x) {
            const std::size_t i = std::size_t(y * w + x);
            for (const std::size_t j : {i - std::size_t(w), i - 1}) {
                const float step = std::abs(std::log2(luma(out, i) / luma(out, j)));
                const float own = std::abs(std::log2(luma(base, i) / luma(base, j)));
                ASSERT_LT(step, own + 0.1f) << x << "," << y;
            }
        }
}

// Step 4: a click on a region sets its peak in nits.
TEST(ClipFill, AnOverrideSetsTheRegionsPeak) {
    const int h = 96, w = 128;
    const SdrImage sdr = render(sky(h, w, true));
    ClipFillOptions o;
    o.overrides.push_back({0.5, 0.3, 2500.0});
    const ClipFill f = reconstruct_clipped(sdr, kEv, o);
    const auto sun = std::find_if(f.regions.begin(), f.regions.end(), [](const ClipRegion& r) { return r.overridden; });
    ASSERT_NE(sun, f.regions.end());
    EXPECT_NEAR(sun->peak_nits, 2500.0, 2500.0 * 0.08);
    // A click on nothing clipped changes nothing.
    ClipFillOptions miss;
    miss.overrides.push_back({0.02, 0.98, 9000.0});
    const ClipFill g = reconstruct_clipped(sdr, kEv, miss);
    for (const auto& r : g.regions) EXPECT_FALSE(r.overridden);
}

// The fields carry the fill through composite() exactly (to fp32) under the
// defaults; Off is the baseline, and Strength scales it in log.
TEST(ClipFill, TheCompositeAppliesTheFill) {
    const int h = 96, w = 128;
    const SdrImage sdr = render(sky(h, w, true));
    ClipFill detail;
    const Fields fields = clip_fill_fields(sdr, kAnalyticConstants, {}, &detail);
    const PlanarBuffer want = filled(sdr, detail);
    const PlanarBuffer base = analytic_baseline(sdr, kEv).buffer();
    CompositeParams p;
    const PlanarBuffer got = composite(sdr, fields, FrameScalars{}, kAnalyticConstants, p).buffer();
    for (std::size_t i = 0; i < got.span().size(); ++i)
        ASSERT_NEAR(got.span()[i], want.span()[i], 1e-4f * std::max(1.0f, want.span()[i])) << i;
    p.mode = RecoveryMode::Off;
    const PlanarBuffer off = composite(sdr, fields, FrameScalars{}, kAnalyticConstants, p).buffer();
    for (std::size_t i = 0; i < off.span().size(); ++i) ASSERT_NEAR(off.span()[i], base.span()[i], 1e-6f * std::max(1.0f, base.span()[i])) << i;
    p.mode = RecoveryMode::All;
    p.strength = 0.5f;
    const PlanarBuffer half = composite(sdr, fields, FrameScalars{}, kAnalyticConstants, p).buffer();
    for (std::size_t i = 0; i < half.span().size(); ++i) {
        ASSERT_GE(half.span()[i], base.span()[i] * 0.9999f);
        ASSERT_LE(half.span()[i], want.span()[i] * 1.0001f);
    }
}

// ---- stage 4 (9 Nov 2026): the near-clip detail -----------------------------

namespace {
// A bright sky with a faint structure parked just under white: a 203..450-nit
// gradient (codes about 225..248 through the corpus curve) with a 10 % sinusoidal
// ripple, which the shoulder flattens to two or three codes.
PlanarBuffer shoulder_sky(int h, int w) {
    PlanarBuffer t(3, h, w);
    const float white = 203.0f / 10000.0f;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const float k = 1.0f - float(y) / float(h - 1);
            const float ripple = 1.0f + 0.10f * std::sin(float(x) * 0.5f);
            const float lum = white * (1.0f + 1.2f * k) * ripple;
            t.at(0, y, x) = lum * 0.9f;
            t.at(1, y, x) = lum;
            t.at(2, y, x) = lum * 1.1f;
        }
    return t;
}
}  // namespace

TEST(ClipFillDetail, OffIsBitIdenticalAndOnAmplifiesTheStructureHueHeld) {
    const int h = 64, w = 160;
    const SdrImage sdr = render(shoulder_sky(h, w));
    ClipFillOptions off;   // detail_gain 1
    EXPECT_TRUE(near_clip_detail(sdr, off).empty());
    ClipFill d_off, d_on;
    const Fields f_off = clip_fill_fields(sdr, kAnalyticConstants, off, &d_off);
    ClipFillOptions on;
    on.detail_gain = 2.0;
    const Fields f_on = clip_fill_fields(sdr, kAnalyticConstants, on, &d_on);
    EXPECT_EQ(d_off.detail_pct, 0.0);
    EXPECT_GT(d_on.detail_pct, 5.0);   // the bright band moved
    const PlanarBuffer g = near_clip_detail(sdr, on);
    ASSERT_EQ(g.channels(), 1);
    // Signed, within the cap, and only where the codes are bright.
    float lo = 0.0f, hi = 0.0f;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const float v = g.at(0, y, x);
            lo = std::min(lo, v);
            hi = std::max(hi, v);
            const float yl = luma(sdr.buffer(), std::size_t(y * w + x));
            if (yl < float(on.detail_from)) ASSERT_EQ(v, 0.0f) << x << "," << y;
            ASSERT_LE(std::abs(v), float(on.detail_max_stops));
        }
    EXPECT_LT(lo, -0.01f);
    EXPECT_GT(hi, 0.01f);
    // Through the composite: every pixel moves by the stage's gain exactly (to fp32), the
    // channel ratios stay the baseline's (hue held), and the ripple's contrast grows.
    CompositeParams p;
    const PlanarBuffer a = composite(sdr, f_off, FrameScalars{}, kAnalyticConstants, p).buffer();
    const PlanarBuffer b = composite(sdr, f_on, FrameScalars{}, kAnalyticConstants, p).buffer();
    for (std::size_t i = 0; i < a.plane_size(); ++i) {
        const float ya = luma(a, i), yb = luma(b, i);
        ASSERT_GT(ya, 0.0f);
        ASSERT_NEAR(std::log2(yb / ya), g.span()[i], 2e-3f) << i;
        for (int c = 0; c < 3; ++c)
            ASSERT_NEAR(b.plane(c)[i] / yb, a.plane(c)[i] / ya, 2e-3f) << i << " channel " << c;
    }
    // The gain follows the ripple (brighter where the scene was), not the gradient or noise.
    double sxy = 0.0, sxx = 0.0, syy = 0.0;
    for (int y = 0; y < h; ++y)
        for (int x = 20; x < w - 20; ++x) {
            const float v = g.at(0, y, x);
            if (v == 0.0f) continue;
            const double r = std::sin(double(x) * 0.5);
            sxy += v * r;
            sxx += double(v) * v;
            syy += r * r;
        }
    ASSERT_GT(sxx, 0.0);
    EXPECT_GT(sxy / std::sqrt(sxx * syy), 0.7);
}

TEST(ClipFillDetail, TheNoiseFloorLeavesOneCodeOfDitherAlone) {
    // A flat bright field with one code of dither: nothing to amplify.
    const int h = 32, w = 64;
    PlanarBuffer s(3, h, w);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            for (int c = 0; c < 3; ++c) s.at(c, y, x) = ((x + y) & 1 ? 249.0f : 250.0f) / 255.0f;
    const SdrImage sdr(std::move(s));
    ClipFillOptions on;
    on.detail_gain = 2.0;
    const PlanarBuffer g = near_clip_detail(sdr, on);
    ASSERT_FALSE(g.empty());
    for (float v : g.span()) ASSERT_EQ(v, 0.0f);
}

// ---- the settings (12 Oct 2026): request JSON, session, project ------------

// 18 Nov 2026 (1.2.6): a lossy source (a fire JPEG, user report). A frame
// drawn in codes: a clean orange border, a flame core with R at 255, G
// around 250 with a JPEG-like +-4 codes of block noise, B lower.
namespace {

// A fixed, repeatable noise of +-amp codes in 4x4 blocks and per pixel.
float jpeg_noise(int y, int x, int amp) {
    const unsigned block = unsigned((y / 4) * 131 + (x / 4) * 71) * 2654435761u;
    const unsigned pix = unsigned(y * 977 + x * 389) * 2246822519u;
    const int v = int((block >> 13) % unsigned(amp + 1)) + int((pix >> 17) % 3u) - 1 - amp / 2;
    return float(v);
}

SdrImage flame(int h, int w, int noise, int g_code, int b_code) {
    PlanarBuffer s(3, h, w);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const bool border = x < 10 || x >= w - 10 || y < 10 || y >= h - 10;
            float r = 255.0f, g = float(g_code), b = float(b_code);
            if (border) { r = 225.0f; g = 140.0f; b = 50.0f; }
            else if (noise > 0) {
                g = std::clamp(g + jpeg_noise(y, x, noise), 0.0f, 255.0f);
                b = std::clamp(b + 2.0f * jpeg_noise(y + 7, x + 3, noise), 0.0f, 255.0f);
            }
            s.at(0, y, x) = r / 255.0f;
            s.at(1, y, x) = g / 255.0f;
            s.at(2, y, x) = b / 255.0f;
        }
    return SdrImage(std::move(s));
}

// Mean |step| of log2 luma between horizontal neighbours inside the core.
double roughness(const PlanarBuffer& b, int margin) {
    double sum = 0.0;
    int n = 0;
    const int h = b.height(), w = b.width();
    for (int y = margin; y < h - margin; ++y)
        for (int x = margin; x + 1 < w - margin; ++x) {
            const std::size_t i = std::size_t(y) * std::size_t(w) + std::size_t(x);
            sum += std::abs(std::log2(luma(b, i + 1)) - std::log2(luma(b, i)));
            ++n;
        }
    return sum / std::max(n, 1);
}

}  // namespace

TEST(ClipFillLossy, TheDefaultsAreOffAndTheLossyOptionsKeepTheArtistsOwn) {
    const ClipFillOptions d;
    EXPECT_EQ(d.smooth_px, 0.0);
    EXPECT_FALSE(d.hue_order);
    ClipFillOptions mine;
    mine.enabled = false;
    mine.detail_gain = 1.6;
    mine.overrides.push_back({0.5, 0.5, 2000.0});
    const ClipFillOptions l = lossy_source_clip_options(mine);
    EXPECT_GT(l.smooth_px, 0.0);
    EXPECT_TRUE(l.hue_order);
    EXPECT_LT(l.max_partial_ev, d.max_partial_ev);
    EXPECT_LT(l.soft_code, d.soft_code);
    EXPECT_FALSE(l.enabled);
    EXPECT_EQ(l.detail_gain, 1.6);
    ASSERT_EQ(l.overrides.size(), 1u);
    EXPECT_EQ(l.overrides[0].nits, 2000.0);
}

TEST(ClipFillLossy, OffIsBitIdentical) {
    // smooth_px 0 and hue_order off are the fill before 1.2.6, bit for bit.
    const SdrImage sdr = flame(48, 64, 4, 250, 120);
    ClipFillOptions o;
    o.smooth_px = 0.0;
    o.hue_order = false;
    const ClipFill a = reconstruct_clipped(sdr, kEv), b = reconstruct_clipped(sdr, kEv, o);
    ASSERT_EQ(a.gain_log2.span().size(), b.gain_log2.span().size());
    for (std::size_t i = 0; i < a.gain_log2.span().size(); ++i) ASSERT_EQ(a.gain_log2.span()[i], b.gain_log2.span()[i]) << i;
}

TEST(ClipFillLossy, CompressionNoiseNearWhiteIsSmoothedNotAmplified) {
    const SdrImage sdr = flame(64, 96, 6, 249, 150);
    const PlanarBuffer before = filled(sdr, reconstruct_clipped(sdr, kEv));
    const PlanarBuffer after = filled(sdr, reconstruct_clipped(sdr, kEv, lossy_source_clip_options({})));
    const double rough_before = roughness(before, 16), rough_after = roughness(after, 16);
    EXPECT_LT(rough_after, 0.5 * rough_before) << rough_before << " -> " << rough_after;
    for (float v : after.span()) ASSERT_TRUE(std::isfinite(v) && v >= 0.0f);
}

TEST(ClipFillLossy, ChannelsClippedTogetherKeepTheNeighboursHue) {
    // R and G both at 255 inside an orange flame: not a flat yellow.
    const SdrImage sdr = flame(48, 64, 0, 255, 110);
    const PlanarBuffer plain = filled(sdr, reconstruct_clipped(sdr, kEv));
    const PlanarBuffer lossy = filled(sdr, reconstruct_clipped(sdr, kEv, lossy_source_clip_options({})));
    const std::size_t c = std::size_t(24) * 64u + 32u;
    const double rg_plain = std::log2(plain.plane(0)[c] / plain.plane(1)[c]);
    const double rg_lossy = std::log2(lossy.plane(0)[c] / lossy.plane(1)[c]);
    EXPECT_NEAR(rg_plain, 0.0, 0.05);   // one ceiling: the yellow users saw
    EXPECT_GT(rg_lossy, 0.5);            // R over G, as the flame around it
    EXPECT_LE(rg_lossy, lossy_source_clip_options({}).max_partial_ev + 1e-3);
    EXPECT_GE(lossy.plane(1)[c], plain.plane(1)[c] * 0.999f);   // G never below its ceiling
}

TEST(ClipFillLossy, ACleanPixelIsNeverMoved) {
    const SdrImage sdr = flame(48, 64, 4, 250, 120);
    const ClipFill f = reconstruct_clipped(sdr, kEv, lossy_source_clip_options({}));
    ASSERT_FALSE(f.gain_log2.empty());
    const auto& s = sdr.buffer();
    for (std::size_t i = 0; i < std::size_t(48 * 64); ++i) {
        if (std::max({s.plane(0)[i], s.plane(1)[i], s.plane(2)[i]}) >= 0.94f) continue;
        for (int c = 0; c < 3; ++c) ASSERT_EQ(f.gain_log2.plane(c)[i], 0.0f) << i;
    }
}

TEST(ClipFillLossy, LossyFilesAreKnownByTheirExtension) {
    for (const char* p : {"a.jpg", "C:\\Shots\\FIRE.JPEG", "x/y.jfif", "s.webp", "h.HEIC", "a.avif", "b.jpe"})
        EXPECT_TRUE(is_lossy_still_path(p)) << p;
    for (const char* p : {"a.png", "b.tif", "c.exr", "d.dpx", "e.mov", "jpg", "dir.jpg/frame.png", "f.jpg.png"})
        EXPECT_FALSE(is_lossy_still_path(p)) << p;
}

TEST(ClipFillLossy, CompressionCodecClassificationIsIndependentOfHighlightFill) {
    EXPECT_TRUE(is_lossy_video_codec("HEVC"));
    EXPECT_TRUE(is_lossy_video_codec("h264"));
    EXPECT_FALSE(is_lossy_video_codec("ffv1"));
    EXPECT_FALSE(is_lossy_video_codec("prores"));
    EXPECT_FALSE(is_lossy_video("hevc", "yuv420p10le"));
}

TEST(ClipFillLossy, LossyMoviesAreKnownByCodecAndBitDepth) {
    for (auto [codec, fmt] : {std::pair{"h264", "yuv420p"}, {"hevc", "yuvj420p"}, {"vp9", "yuv420p"}, {"av1", "yuv420p"},
                              {"mpeg2video", "yuv422p"}, {"mjpeg", "yuvj422p"}, {"H264", "nv12"}, {"hevc", "nv21"}})
        EXPECT_TRUE(is_lossy_video(codec, fmt)) << codec << " " << fmt;
    for (auto [codec, fmt] : {std::pair{"hevc", "yuv420p10le"}, {"h264", "yuv422p10le"}, {"av1", "p010le"}, {"prores", "yuv422p10le"},
                              {"prores", "yuv444p12le"}, {"dnxhd", "yuv422p"}, {"ffv1", "gbrp16le"}, {"rawvideo", "rgb24"},
                              {"cfhd", "yuv422p10le"}, {"hevc", "p010le"}, {"h264", "yuv420p9le"}, {"av1", "gbrp12le"}})
        EXPECT_FALSE(is_lossy_video(codec, fmt)) << codec << " " << fmt;
}

#include "rudra/deliver/master.hpp"
#include "rudra/engine/project.hpp"
#include "rudra/engine/session.hpp"

TEST(ClipFillSettings, LargeDomeLimitLeavesSmallLightsAndManualPeaksAlone) {
    const SdrImage sdr = render(sky(96, 128, true));
    MasterRequest q;
    q.clip_fill_large_max_ev = 0.0;
    auto limited = clip_fill_options(q);
    limited.large_fraction = 0.1;
    auto normal = limited;
    normal.large_max_ev = 1.5;
    const auto small = reconstruct_clipped(sdr, kEv, limited);
    const auto ref = reconstruct_clipped(sdr, kEv, normal);
    ASSERT_FALSE(small.regions.empty());
    EXPECT_TRUE(std::equal(small.gain_log2.span().begin(), small.gain_log2.span().end(),
                           ref.gain_log2.span().begin(), ref.gain_log2.span().end()));

    limited.large_fraction = normal.large_fraction = 0.001;
    const auto capped = reconstruct_clipped(sdr, kEv, limited);
    const auto automatic = reconstruct_clipped(sdr, kEv, normal);
    const auto biggest = [](const ClipFill& f) {
        return *std::max_element(f.regions.begin(), f.regions.end(),
                                 [](const auto& a, const auto& b) { return a.pixels < b.pixels; });
    };
    ASSERT_FALSE(capped.regions.empty());
    ASSERT_FALSE(automatic.regions.empty());
    EXPECT_TRUE(biggest(capped).large);
    EXPECT_LT(biggest(capped).peak_nits, biggest(automatic).peak_nits);
    limited.overrides.push_back({0.5, 0.3, 2500.0});
    const auto manual = reconstruct_clipped(sdr, kEv, limited);
    ASSERT_FALSE(manual.regions.empty());
    EXPECT_TRUE(biggest(manual).overridden);
    EXPECT_NEAR(biggest(manual).peak_nits, 2500.0, 2500.0 * 0.08);
}

TEST(ClipFillSettings, LargeDomeLimitIsOptionalAndBounded) {
    MasterRequest q;
    EXPECT_EQ(clip_fill_options(q).large_max_ev, 1.5);
    EXPECT_EQ(master_request_json(q).find("clip_fill_large_max_ev"), std::string::npos);
    for (const double cap : {0.0, 0.5, 1.5}) {
        q.clip_fill_large_max_ev = cap;
        const auto back = master_request_from_json(master_request_json(q));
        ASSERT_TRUE(back);
        EXPECT_EQ(clip_fill_options(*back).large_max_ev, cap);
    }
    EXPECT_FALSE(master_request_from_json(R"({"clip_fill_large_max_ev":-0.01})"));
    EXPECT_FALSE(master_request_from_json(R"({"clip_fill_large_max_ev":1.51})"));
}

TEST(ClipFillSettings, TheRequestJsonCarriesThemOnlyWhenNotTheDefault) {
    MasterRequest q;
    EXPECT_EQ(master_request_json(q).find("clip_"), std::string::npos);   // masters before 12 Oct read the same
    q.clip_fill = false;
    q.clip_peaks.push_back({0.25, 0.75, 2500.0});
    auto back = master_request_from_json(master_request_json(q));
    ASSERT_TRUE(back);
    EXPECT_FALSE(back->clip_fill);
    ASSERT_EQ(back->clip_peaks.size(), 1u);
    EXPECT_EQ(back->clip_peaks[0].x, 0.25);
    EXPECT_EQ(back->clip_peaks[0].y, 0.75);
    EXPECT_EQ(back->clip_peaks[0].nits, 2500.0);
    EXPECT_TRUE(master_request_from_json("{}")->clip_fill);
    // 9 Nov 2026: the near-clip detail gain, in the JSON only when not 1.
    MasterRequest d;
    EXPECT_EQ(master_request_json(d).find("highlight_detail"), std::string::npos);
    d.highlight_detail = 1.8;
    auto dback = master_request_from_json(master_request_json(d));
    ASSERT_TRUE(dback);
    EXPECT_EQ(dback->highlight_detail, 1.8);
    EXPECT_EQ(clip_fill_options(*dback).detail_gain, 1.8);
    EXPECT_EQ(master_request_from_json("{}")->highlight_detail, 1.0);
    EXPECT_FALSE(master_request_from_json(R"({"highlight_detail": 9})"));
}

TEST(ClipFillSettings, TheDetailGainIsUndoneWithTheGradeAndKeptByAProject) {
    Session s;
    EXPECT_EQ(s.grade.highlight_detail, 1.0);
    EXPECT_EQ(s.params_json().find("highlight_detail"), std::string::npos);
    s.highlight_detail_press();
    s.highlight_detail_input(1.75);
    EXPECT_EQ(s.grade.highlight_detail, 1.75);
    EXPECT_NE(s.params_json().find("\"highlight_detail\":1.75"), std::string::npos) << s.params_json();
    s.highlight_detail_input(7.0);   // clamped to the range
    EXPECT_EQ(s.grade.highlight_detail, kHighlightDetailMax);
    s.undo();
    EXPECT_EQ(s.grade.highlight_detail, 1.0);
    Project p;
    p.grade.highlight_detail = 2.0;
    const auto file = std::filesystem::temp_directory_path() / "detail.rudra";
    auto back = parse_project(project_json(p, file), file);
    ASSERT_TRUE(back) << back.error().message;
    EXPECT_EQ(back->grade.highlight_detail, 2.0);
    auto old = parse_project(R"({"rudra_project": 1, "grade": {"mode": "all"}})", file);
    ASSERT_TRUE(old);
    EXPECT_EQ(old->grade.highlight_detail, 1.0);
}

TEST(ClipFillSettings, AnalyticFieldsForFollowsTheRequest) {
    const SdrImage sdr = render(sky(48, 64, true));
    MasterRequest q;
    const Fields on = analytic_fields_for(sdr, q);
    q.clip_fill = false;
    const Fields off = analytic_fields_for(sdr, q);
    float most = 0.0f;
    for (float v : on.highlight.span()) most = std::max(most, v);
    EXPECT_EQ(most, 1.0f);
    for (float v : off.residual.span()) ASSERT_EQ(v, 0.0f);
}

TEST(ClipFillSettings, ThePeaksAreUndoneWithTheGrade) {
    Session s;
    EXPECT_TRUE(s.grade.clip_fill);
    s.set_clip_peak(0.5, 0.5, 3000.0);
    s.set_clip_peak(0.505, 0.5, 1500.0);   // within 2 %: replaces it
    ASSERT_EQ(s.grade.clip_peaks.size(), 1u);
    EXPECT_EQ(s.grade.clip_peaks[0].nits, 1500.0);
    s.set_clip_peak(0.2, 0.2, 800.0);
    EXPECT_EQ(s.grade.clip_peaks.size(), 2u);
    s.set_clip_peak(0.2, 0.2, 0.0);        // 0 removes the one there
    EXPECT_EQ(s.grade.clip_peaks.size(), 1u);
    s.toggle_clip_fill();
    EXPECT_FALSE(s.grade.clip_fill);
    s.undo();
    EXPECT_TRUE(s.grade.clip_fill);
    s.clear_clip_peaks();
    EXPECT_TRUE(s.grade.clip_peaks.empty());
    s.undo();
    EXPECT_EQ(s.grade.clip_peaks.size(), 1u);
}

TEST(ClipFillSettings, AProjectKeepsThem) {
    Project p;
    p.grade.clip_fill = false;
    p.grade.clip_peaks.push_back({0.1, 0.9, 4000.0});
    const auto file = std::filesystem::temp_directory_path() / "clip.rudra";
    auto back = parse_project(project_json(p, file), file);
    ASSERT_TRUE(back) << back.error().message;
    EXPECT_FALSE(back->grade.clip_fill);
    ASSERT_EQ(back->grade.clip_peaks.size(), 1u);
    EXPECT_EQ(back->grade.clip_peaks[0].nits, 4000.0);
    // A project from before 12 Oct 2026: the fill on, no peaks.
    auto old = parse_project(R"({"rudra_project": 1, "grade": {"mode": "all"}})", file);
    ASSERT_TRUE(old);
    EXPECT_TRUE(old->grade.clip_fill);
    EXPECT_TRUE(old->grade.clip_peaks.empty());
}

TEST(ClipFillSettings, ALossySourceTravelsWithTheRequest) {
    MasterRequest q;
    EXPECT_EQ(master_request_json(q).find("lossy_source"), std::string::npos);   // masters before 1.2.6 read the same
    EXPECT_EQ(clip_fill_options(q).smooth_px, 0.0);
    q.lossy_source = true;
    q.highlight_detail = 1.5;
    auto back = master_request_from_json(master_request_json(q));
    ASSERT_TRUE(back);
    EXPECT_TRUE(back->lossy_source);
    const ClipFillOptions o = clip_fill_options(*back);
    EXPECT_GT(o.smooth_px, 0.0);
    EXPECT_TRUE(o.hue_order);
    EXPECT_EQ(o.detail_gain, 1.5);
    EXPECT_FALSE(master_request_from_json("{}")->lossy_source);
}

// Code review, 19 Nov 2026: a lossy source is denoised before the fill estimates, but what is clipped is
// read from its own codes. One pure-white pixel among orange ones stays a fully clipped region, so a peak
// override has something to act on; denoised, its chroma went off white and it read as partly clipped.
TEST(ClipFill, ALossySourceKeepsItsFullyClippedPixels) {
    const int h = 48, w = 48;
    PlanarBuffer s(3, h, w);
    for (std::size_t i = 0; i < s.plane_size(); ++i) {
        s.plane(0)[i] = 1.0f;          // orange: red clipped, green and blue not
        s.plane(1)[i] = 0.55f;
        s.plane(2)[i] = 0.12f;
    }
    const std::size_t c = std::size_t(24) * std::size_t(w) + 24;
    for (int k = 0; k < 3; ++k) s.plane(k)[c] = 1.0f;   // the one fully clipped pixel
    const SdrImage sdr(std::move(s));
    const ClipFillOptions lossy = lossy_source_clip_options({});
    ASSERT_GT(lossy.smooth_px, 0.0);
    const ClipFill f = reconstruct_clipped(sdr, kEv, lossy);
    EXPECT_NEAR(f.full_pct, 100.0 / (h * w), 1e-9);
    ASSERT_EQ(f.regions.size(), 1u);
    EXPECT_EQ(f.regions[0].x, 24);
    EXPECT_EQ(f.regions[0].y, 24);
    // The same pixel in a frame that is otherwise clean: the crop path keeps it too.
    PlanarBuffer t(3, 200, 200, 0.2f);
    for (int y = 90; y < 110; ++y)
        for (int x = 90; x < 110; ++x) {
            const std::size_t i = std::size_t(y) * 200 + std::size_t(x);
            t.plane(0)[i] = 1.0f;
            t.plane(1)[i] = 0.55f;
            t.plane(2)[i] = 0.12f;
        }
    for (int k = 0; k < 3; ++k) t.plane(k)[std::size_t(100) * 200 + 100] = 1.0f;
    const ClipFill g = reconstruct_clipped(SdrImage(std::move(t)), kEv, lossy);
    ASSERT_EQ(g.regions.size(), 1u);
    EXPECT_EQ(g.regions[0].x, 100);
    EXPECT_EQ(g.regions[0].y, 100);
}

// ---- 1.2.7 (multi-role review of 1.2.6) ----

namespace {
// A near-white door in a dark, teal-lit room (09V): the door's green and blue sit near the clip, its
// red a little lower, as the source's sky; the room around it is many stops darker and teal.
SdrImage door_in_a_dark_room(int h, int w) {
    PlanarBuffer s(3, h, w);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const bool door = x >= w / 4 && x < 3 * w / 4 && y >= h / 6 && y < 5 * h / 6;
            const float v[3] = {door ? 244.0f : 12.0f, door ? 253.0f : 40.0f, door ? 254.0f : 52.0f};
            for (int c = 0; c < 3; ++c) s.at(c, y, x) = v[c] / 255.0f;
        }
    return SdrImage(std::move(s));
}

double mean_ratio(const PlanarBuffer& b, int num, int den, int x0, int x1, int y0, int y1) {
    double n = 0, d = 0;
    for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x) n += b.at(num, y, x), d += b.at(den, y, x);
    return n / d;
}
}  // namespace

TEST(ClipFill, ADarkRoomDoesNotTintTheDoorItLooksOutOf) {
    const int h = 60, w = 80;
    const SdrImage sdr = door_in_a_dark_room(h, w);
    const PlanarBuffer base = analytic_baseline(sdr, kEv).buffer();
    const PlanarBuffer now = filled(sdr, reconstruct_clipped(sdr, kEv));
    const PlanarBuffer old = filled(sdr, reconstruct_clipped(sdr, kEv, clip_fill_options_1_2_6()));
    // The door's own blue over red, as the SDR says it (the baseline), against both fills.
    const int x0 = w / 4 + 4, x1 = 3 * w / 4 - 4, y0 = h / 6 + 4, y1 = 5 * h / 6 - 4;
    const double src = mean_ratio(base, 2, 0, x0, x1, y0, y1);
    const double fixed = mean_ratio(now, 2, 0, x0, x1, y0, y1);
    const double was = mean_ratio(old, 2, 0, x0, x1, y0, y1);
    std::cout << "[ door ] B/R baseline " << src << ", 1.2.6 " << was << ", 1.2.7 " << fixed << "\n";
    EXPECT_GT(was, src * 1.15);           // 1.2.6 borrowed the room's teal
    EXPECT_LT(fixed, src * 1.05);         // 1.2.7 keeps the door's own colour
    EXPECT_GE(fixed, src * 0.999);        // and never lifts a channel below its ceiling
}

TEST(ClipFill, TheOldBehaviourIsOneCallAway) {
    const ClipFillOptions o = clip_fill_options_1_2_6();
    EXPECT_EQ(o.partial_outlier_stops, 0.0);
    EXPECT_FALSE(o.chroma_to_stops > o.chroma_from_stops);
    EXPECT_EQ(o.near_white_lift_share, 0.0);
    EXPECT_FALSE(o.near_white_hue_to > o.near_white_hue_from);
    const ClipFillOptions now;
    EXPECT_GT(now.partial_outlier_stops, 0.0);
    EXPECT_GT(now.chroma_to_stops, now.chroma_from_stops);
    // The lossy options keep the 1.2.7 rules (they change only what they name).
    const ClipFillOptions lossy = lossy_source_clip_options({});
    EXPECT_EQ(lossy.partial_outlier_stops, now.partial_outlier_stops);
}

// A few partly clipped pixels whose borrowed chroma sends them stops over the band they sit in
// (07V: a spark under an engine) are held to the band; a band that lifts together keeps its lift.
TEST(ClipFill, ASpeckCannotOutshineItsBand) {
    const int h = 48, w = 64;
    PlanarBuffer s(3, h, w);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            float v[3] = {240.0f, 130.0f, 60.0f};                           // an orange sky
            if (y >= 20 && y < 26) v[0] = 255.0f, v[1] = 240.0f, v[2] = 150.0f;   // a band with red clipped
            if (y >= 26) v[0] = 40.0f, v[1] = 30.0f, v[2] = 24.0f;            // the ground
            if (y >= 26 && x >= 28 && x < 36) v[0] = 230.0f, v[1] = 3.0f, v[2] = 2.0f;   // a lit red rim below the band
            for (int c = 0; c < 3; ++c) s.at(c, y, x) = v[c] / 255.0f;
        }
    const SdrImage sdr(std::move(s));
    ClipFillOptions off = clip_fill_options_1_2_6(), hold = off;
    hold.partial_outlier_stops = 1.0;
    const ClipFill a = reconstruct_clipped(sdr, kEv, off), b = reconstruct_clipped(sdr, kEv, hold);
    float peak_off = 0, peak_hold = 0, band_off = 0;
    int n = 0;
    for (int y = 20; y < 26; ++y)
        for (int x = 0; x < w; ++x) {
            peak_off = std::max(peak_off, a.gain_log2.at(0, y, x));
            peak_hold = std::max(peak_hold, b.gain_log2.at(0, y, x));
            if (x < 20 || x >= 44) band_off += a.gain_log2.at(0, y, x), ++n;
        }
    band_off /= float(n);
    std::cout << "[ speck ] red lift: band " << band_off << ", peak 1.2.6 " << peak_off << ", held " << peak_hold << "\n";
    ASSERT_GT(peak_off, band_off + 1.5f);       // the setup makes a speck
    EXPECT_LT(peak_hold, 0.5f * peak_off);      // held toward the band (1 stop over its local mean)
    EXPECT_LE(peak_hold, band_off + 2.0f);
    // Far from the rim the band is as it was.
    for (int y = 20; y < 26; ++y) EXPECT_NEAR(b.gain_log2.at(0, y, 4), a.gain_log2.at(0, y, 4), 1e-4);
}

// 1.5 (09V's residual specks, reports/specks_09v_bisect.md): a lossy source's smoothed chroma is never clamped one
// channel at a time. A near-white whose red sits a little under the clip (09V's specks: G and B at 253-255, R
// 240-253) in a lavender dusk sky took the sky's chroma; red and blue then ran past 1 and, clamped alone, left
// green 2 % under both: purple, which the fill carried above the clip. Now, where the clamp would give the pixel
// a lowest channel its own codes lack, the whole chroma comes towards the pixel's luma until it fits: the luma is
// kept and the white stays white. (A flame's clipped red running over keeps the clamp: CompressionNoiseNearWhite.)
TEST(ClipFill, ALossySourcesSmoothedChromaKeepsLumaAndDoesNotTurnAWhitePurple) {
    const int h = 32, w = 32;
    PlanarBuffer s(3, h, w);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            s.at(0, y, x) = 0.93f;   // the sky
            s.at(1, y, x) = 0.90f;
            s.at(2, y, x) = 1.00f;
        }
    const int specks[2][2] = {{16, 16}, {8, 24}};
    for (const auto& p : specks) {
        s.at(0, p[0], p[1]) = 0.97f;   // red under the clip
        s.at(1, p[0], p[1]) = 1.0f;
        s.at(2, p[0], p[1]) = 1.0f;
    }
    const SdrImage sdr(s);
    const ClipFillOptions lossy = lossy_source_clip_options({});
    ASSERT_GT(lossy.smooth_px, 0.0);
    const PlanarBuffer d = lossy_denoised(sdr, lossy).buffer();
    float worst = 0.0f;
    for (std::size_t i = 0; i < s.plane_size(); ++i) {
        for (int c = 0; c < 3; ++c) {
            EXPECT_GE(d.plane(c)[i], 0.0f);
            EXPECT_LE(d.plane(c)[i], 1.0f);
        }
        worst = std::max(worst, std::abs(luma(d, i) - luma(s, i)));
    }
    EXPECT_LT(worst, 1e-4f);                              // per-channel clamping lost 0.007 of luma here
    for (const auto& p : specks) {
        const float r = d.at(0, p[0], p[1]), g = d.at(1, p[0], p[1]), b = d.at(2, p[0], p[1]);
        std::cout << "[ speck ] " << r << " " << g << " " << b << "\n";
        EXPECT_GE(g, std::min(r, b) - 0.005f);           // was 0.019 under both: purple
    }
    // smooth_px 0: the frame itself, bit for bit.
    ClipFillOptions off = lossy;
    off.smooth_px = 0.0;
    const PlanarBuffer same = lossy_denoised(sdr, off).buffer();
    for (std::size_t i = 0; i < s.span().size(); ++i) EXPECT_EQ(same.span()[i], s.span()[i]);
}

// 1.5 (3 Dec 2026, 09V's specks, reports/specks_09v_bisect_fix.md): a lossy source's smoothing near white may darken
// a noise peak, but not so as to leave a near-white a lowest channel its own codes do not have. Taken per channel it
// pulled clipped green and blue down to their neighbours while red, under the clip zone, stayed: (249, 254, 253) came
// out green lowest, purple. Judged as the master lights it under BT.1886 (code^2.4 x 2^gain): on this fill's own
// steep baseline nothing reorders, which is how it went unseen.
TEST(ClipFillLossy, TheSmoothingsDarkeningDoesNotTurnANearWhitePurple) {
    const int h = 48, w = 48;
    PlanarBuffer s(3, h, w);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {   // a JPEG's few codes of noise on a near-white, red a little under green and blue
            s.at(0, y, x) = float(244 + (x * 7 + y * 3) % 9) / 255.0f;
            s.at(1, y, x) = float(253 + (x + 2 * y) % 3) / 255.0f;
            s.at(2, y, x) = float(253 + (2 * x + y) % 3) / 255.0f;
        }
    const SdrImage sdr(s);
    const ClipFill f = reconstruct_clipped(sdr, kEv, lossy_source_clip_options({}));
    ASSERT_FALSE(f.gain_log2.empty());
    float worst = 2.0f;
    for (std::size_t i = 0; i < s.plane_size(); ++i) {
        const float r = std::pow(s.plane(0)[i], 2.4f) * std::exp2(f.gain_log2.plane(0)[i]);
        const float g = std::pow(s.plane(1)[i], 2.4f) * std::exp2(f.gain_log2.plane(1)[i]);
        worst = std::min(worst, g / r);
    }
    EXPECT_GE(worst, 0.97f);   // a speck's own test (G 3 % under R); per channel: 0.896, now 0.984
}

// 1.5 (3 Dec 2026, configs/experiments/clipfill_composite_gain_1_5.json): the clip fill hands composite() its gain,
// applied on composite's own baseline, so it is the same on every Source. As a residual against the fill's own
// baseline, an even darkening of a near-white (249, 254, 253) landed unevenly on BT.1886 and the shoulder (red, at a
// lower code, got less) and green came out lowest: 09V's remaining purple specks.
TEST(ClipFill, NearClipBlurPreservesClampedEdgesOnNarrowImages) {
    ClipFillOptions opt;
    opt.detail_gain = 2;
    opt.detail_floor_stops = 0;
    opt.detail_sigma_px = 2;
    // Radius six exceeds both narrow dimensions. Every pixel has unit weight.
    for (int h : {1, 3, 9}) for (int w : {1, 5, 17}) {
        SdrImage image(h, w);
        std::vector<float> lum;
        for (int i = 0; i < h * w; ++i) {
            const float v = 0.95f + 0.005f * float(i % 10);
            for (int c = 0; c < 3; ++c) image.buffer().plane(c)[i] = v;
            lum.push_back(2.4f * std::log2(0.2126f * v + 0.7152f * v + 0.0722f * v));
        }
        const auto gain = near_clip_detail(image, opt);
        double norm = 0;
        float kernel[13];
        for (int k = -6; k <= 6; ++k) norm += kernel[k + 6] = float(std::exp(-k * k / 8.0));
        for (auto& v : kernel) v = float(v / norm);
        for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) {
            double low = 0;
            for (int j = -6; j <= 6; ++j) {
                double row = 0;
                for (int i = -6; i <= 6; ++i)
                    row += double(kernel[i + 6]) * lum[std::clamp(y + j, 0, h - 1) * w + std::clamp(x + i, 0, w - 1)];
                low += double(kernel[j + 6]) * float(row);
            }
            EXPECT_FLOAT_EQ(gain.plane(0)[y * w + x], lum[y * w + x] - float(low));
        }
    }
}

TEST(ClipFill, TheFillsGainIsTheSameOnEverySource) {
    const int h = 8, w = 8;
    PlanarBuffer s(3, h, w);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            s.at(0, y, x) = 249.0f / 255.0f;
            s.at(1, y, x) = 254.0f / 255.0f;
            s.at(2, y, x) = 253.0f / 255.0f;
        }
    const SdrImage sdr(s);
    Fields none = analytic_fields(h, w);
    for (float& v : none.highlight.span()) v = 1.0f;   // the clip fill marks what it touched
    Fields dark = none;
    dark.gain = PlanarBuffer(3, h, w);
    for (float& v : dark.gain.span()) v = -0.2f;       // an even darkening, as the lossy smoothing gives one
    for (const SourceCurve source : {SourceCurve::Unknown, SourceCurve::Bt1886, SourceCurve::Bt1886Shoulder}) {
        CompositeParams p;
        p.source = source;
        p.own_codes = source != SourceCurve::Unknown;
        const PlanarBuffer before = composite(sdr, none, FrameScalars{}, kAnalyticConstants, p).buffer();
        const PlanarBuffer after = composite(sdr, dark, FrameScalars{}, kAnalyticConstants, p).buffer();
        for (std::size_t i = 0; i < s.plane_size(); ++i) {
            const float kr = after.plane(0)[i] / before.plane(0)[i];
            const float kg = after.plane(1)[i] / before.plane(1)[i];
            const float kb = after.plane(2)[i] / before.plane(2)[i];
            EXPECT_LT(kr, 1.0f);
            EXPECT_NEAR(kg, kr, 1e-5f) << int(source);   // one factor for the three channels
            EXPECT_NEAR(kb, kr, 1e-5f) << int(source);
            EXPECT_GT(after.plane(1)[i], after.plane(0)[i]) << int(source);   // green stays over red: not purple
        }
    }
}


// 1.5 (5 Dec 2026, row 24, configs/experiments/row24_partial_lift_shared_1_5.json): 09V frame 90 around one of the
// specks left after 3 Dec (row 4, col 4: 253/253/255, a near-white just under a clipped edge). The smoothing lifted its
// red 0.64 stop and its green not at all: purple. Partly clipped, its own codes carry its colour, so a lift that would
// change its lowest channel is shared. Fully clipped pixels (254 and up in every channel) keep per-channel lifts.
// The rule failed its gate on water's flicker (+0.013 stop against +0.01) and is off in 1.5; this test keeps it working.
TEST(ClipFillLossy, ThePartlyClippedNearWhitesLiftDoesNotTurnItPurple) {
    static const unsigned char kPatch[3][9][9] = {
        {{40, 41, 40, 40, 41, 41, 42, 45, 44}, {63, 63, 59, 59, 58, 59, 56, 59, 54}, {118, 112, 104, 102, 101, 101, 105, 104, 93},
         {225, 218, 208, 202, 201, 204, 216, 216, 196}, {255, 255, 254, 254, 253, 253, 253, 255, 255},
         {254, 253, 253, 253, 254, 254, 253, 252, 252}, {251, 251, 251, 251, 252, 252, 250, 250, 249},
         {252, 251, 251, 252, 250, 250, 249, 247, 249}, {249, 249, 249, 249, 250, 250, 247, 247, 249}},
        {{83, 84, 87, 87, 88, 88, 89, 91, 91}, {87, 87, 87, 87, 87, 88, 87, 89, 88}, {129, 123, 117, 115, 115, 115, 123, 122, 111},
         {226, 219, 212, 207, 207, 210, 222, 222, 205}, {254, 253, 254, 254, 253, 253, 253, 255, 255},
         {254, 253, 253, 253, 254, 254, 253, 252, 252}, {253, 253, 253, 253, 254, 254, 252, 252, 251},
         {254, 253, 253, 254, 255, 255, 254, 253, 254}, {254, 254, 254, 254, 255, 255, 253, 253, 254}},
        {{108, 109, 110, 110, 111, 111, 112, 115, 115}, {108, 108, 109, 109, 112, 113, 109, 111, 112},
         {144, 138, 137, 134, 134, 134, 141, 140, 130}, {236, 229, 223, 217, 217, 221, 232, 232, 217},
         {255, 255, 255, 255, 255, 255, 255, 255, 255}, {254, 253, 255, 255, 255, 255, 253, 252, 252},
         {253, 253, 253, 253, 254, 254, 252, 252, 251}, {254, 253, 255, 255, 255, 255, 253, 252, 253},
         {255, 255, 255, 255, 255, 255, 252, 252, 253}}};
    const int h = 9, w = 9;
    PlanarBuffer s(3, h, w);
    for (int c = 0; c < 3; ++c)
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) s.at(c, y, x) = kPatch[c][y][x] / 255.0f;
    const SdrImage sdr(s);
    // Green over the lower of red and blue, as the master lights it: under 0.97 is a speck.
    auto green_ratio = [&](const ClipFill& f, int y, int x) {
        float v[3];
        for (int c = 0; c < 3; ++c) v[c] = std::pow(s.at(c, y, x), 2.4f) * std::exp2(f.gain_log2.plane(c)[std::size_t(y) * w + x]);
        return v[1] / std::min(v[0], v[2]);
    };
    ClipFillOptions before = lossy_source_clip_options({});
    before.partial_lift_shared = false;   // 3 Dec's fill (7 Dec 2026: the shared lift is now on by default, row 24b)
    before.near_white_hue_from = before.near_white_hue_to = 0.0;   // 1.5.2's rule clears the speck by itself
    const ClipFill old_fill = reconstruct_clipped(sdr, kEv, before);
    ASSERT_FALSE(old_fill.gain_log2.empty());
    EXPECT_LT(green_ratio(old_fill, 4, 4), 0.97f);   // 3 Dec's fill: the speck
    ClipFillOptions after = lossy_source_clip_options({});   // the 1.5 default since 7 Dec 2026 (row 24b passed)
    after.near_white_hue_from = after.near_white_hue_to = 0.0;   // this test is row 24b's rule on its own
    EXPECT_TRUE(after.partial_lift_shared);
    EXPECT_DOUBLE_EQ(after.partial_lift_soft_stops, 0.05);
    const ClipFill f = reconstruct_clipped(sdr, kEv, after);
    ASSERT_FALSE(f.gain_log2.empty());
    for (int y = 3; y < h; ++y)
        for (int x = 1; x < w - 1; ++x) {
            const int lo = std::min({kPatch[0][y][x], kPatch[1][y][x], kPatch[2][y][x]});
            if (lo < 249 || lo > 253) continue;   // near-whites the fill classes partly clipped
            EXPECT_GE(green_ratio(f, y, x), 0.97f) << y << "," << x;
        }
    // 6 Dec 2026 (row 24b): the 5 Dec rule, all or nothing (partial_lift_soft_stops 0), clears the speck too; the soft
    // share (the default 0.05) gives the same answer wherever the reorder is plain, and never a gain outside the two.
    ClipFillOptions hard = after;
    hard.partial_lift_soft_stops = 0.0;
    const ClipFill fh = reconstruct_clipped(sdr, kEv, hard);
    ASSERT_FALSE(fh.gain_log2.empty());
    EXPECT_GE(green_ratio(fh, 4, 4), 0.97f);
    for (int c = 0; c < 3; ++c)
        for (std::size_t i = 0; i < std::size_t(h * w); ++i) {
            const float a0 = old_fill.gain_log2.plane(c)[i], a1 = fh.gain_log2.plane(c)[i], s0 = f.gain_log2.plane(c)[i];
            EXPECT_GE(s0, std::min(a0, a1) - 1e-5f) << c << "," << i;
            EXPECT_LE(s0, std::max(a0, a1) + 1e-5f) << c << "," << i;
        }
}

// 1.5.2 (27 Dec 2026; configs/experiments/row73_fill_near_white_1_5_2.json): a small lamp whose core is already nearly white,
// in an orange room. The fill took the room's colour for the core's and its lift jumped by over a stop as that colour
// moved by a few codes; held near white, the lamp stays put, and a saturated flame keeps most of its lift.
namespace {
SdrImage lamp_in_a_room(float room_g, float room_b, const float core[3]) {
    const int h = 360, w = 640;   // the lamp: 49 pixels, 0.02 % of the frame
    PlanarBuffer b(3, h, w);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const bool lamp = (y - 24) * (y - 24) + (x - 32) * (x - 32) <= 16;
            const float room[3] = {235.0f, room_g, room_b};
            for (int c = 0; c < 3; ++c) b.at(c, y, x) = (lamp ? core[c] : room[c]) / 255.0f;
        }
    return SdrImage(std::move(b));
}
double lamp_luma_gain(const SdrImage& sdr, const ClipFillOptions& o) {
    const ClipFill f = reconstruct_clipped(sdr, 0.0f, o);
    if (f.gain_log2.empty()) return 0.0;
    double before = 0.0, after = 0.0;
    const double luma[3] = {0.2126, 0.7152, 0.0722};
    for (int c = 0; c < 3; ++c) {
        const double v = double(baseline_value(sdr.buffer().at(c, 24, 32), 0.0f));
        before += luma[c] * v, after += luma[c] * v * std::exp2(double(f.gain_log2.at(c, 24, 32)));
    }
    return std::log2(after / before);
}
}  // namespace

TEST(ClipFill, ANearlyWhiteLampDoesNotPumpWithTheRoomAroundIt) {
    const float core[3] = {255.0f, 253.0f, 245.0f};
    for (bool lossy : {false, true}) {
        ClipFillOptions now, was;
        if (lossy) now = lossy_source_clip_options(now);
        was = now;
        was.near_white_lift_share = 0.0;
        was.near_white_hue_from = was.near_white_hue_to = 0.0;
        const SdrImage a = lamp_in_a_room(175.0f, 140.0f, core), b = lamp_in_a_room(120.0f, 60.0f, core);
        const double jump_was = std::abs(lamp_luma_gain(a, was) - lamp_luma_gain(b, was));
        const double jump_now = std::abs(lamp_luma_gain(a, now) - lamp_luma_gain(b, now));
        if (!lossy) EXPECT_GT(jump_was, 0.3);   // the case is a real one (an 8-bit source is smoothed first)
        EXPECT_LT(jump_now, 0.1) << "lossy " << lossy;
    }
}

// 1.5.2 (27 Dec 2026): a lamp that is white in the SDR stays white whatever surrounds it. 1.5.1 took the room's orange
// for the core's colour: 254/254/253 came out 23.7/8.1/4.4, a pink lamp and a red sun. It still gets brighter.
TEST(ClipFill, AWhiteLightStaysWhite) {
    const float cores[3][3] = {{254.0f, 254.0f, 253.0f}, {255.0f, 253.0f, 254.0f}, {255.0f, 255.0f, 255.0f}};
    for (bool lossy : {false, true})
        for (const auto& core : cores) {
            ClipFillOptions o;
            if (lossy) o = lossy_source_clip_options(o);
            const ClipFill f = reconstruct_clipped(lamp_in_a_room(150.0f, 80.0f, core), 0.0f, o);
            ASSERT_FALSE(f.gain_log2.empty());
            float lo = 1e9f, hi = -1e9f;
            for (int c = 0; c < 3; ++c) {
                const float g = f.gain_log2.at(c, 24, 32);
                lo = std::min(lo, g), hi = std::max(hi, g);
            }
            EXPECT_LT(hi - lo, 0.02f) << lossy << " " << core[0] << "/" << core[1] << "/" << core[2];
            if (!lossy) EXPECT_GE(lo, -0.01f);   // an 8-bit source's smoothing may take noise down, on all three
        }
}
