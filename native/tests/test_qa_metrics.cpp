#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <optional>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <limits>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "rudra/core/metadata.hpp"
#include "rudra/core/gamut.hpp"
#include "rudra/core/qa_metrics.hpp"
#include "rudra/platform/npy.hpp"

// M2 slice 1 (docs/roadmap/RUDRA_M2_QA_PORT_PLAN.md): the QA meter's arithmetic against what rudra/qa/hdr_qa.py and
// NumPy give. Every expected value below was computed by Python/NumPy, not by hand. The whole-report goldens
// (tests/golden/qa_meter, tools/emit_qa_golden.py) come in with the later slices.

using namespace rudra::qa;

// The RC1 cross-machine rule (20 Dec 2026; tests/qa_agree.py has the same): values the Python meter wrote agree when
// within 1e-6 + 2e-5 * |x|, and pixel counts within 1 in 10,000 or one pixel. GitHub's Windows runners land a few last
// bits apart in this float32 work (0.0431137 against 0.0431142). RUDRA_QA_GOLDEN_EXACT=1 asks for equality, as on the
// machine that wrote the goldens. Verdicts, frame indices and other integers stay exact.
bool qa_exact() {
    const char* v = std::getenv("RUDRA_QA_GOLDEN_EXACT");
    return v && std::string(v) == "1";
}
double qa_value(double v) { return v; }
double qa_value(const std::optional<double>& v) { return v ? *v : std::numeric_limits<double>::quiet_NaN(); }
template <class A, class E>
::testing::AssertionResult qa_agrees(const char* a_text, const char* e_text, const A& a, const E& e, bool pixels) {
    const double x = qa_value(a), want = double(e);
    const double limit = pixels ? std::max(1.0, 1e-4 * std::abs(want)) : 1e-6 + 2e-5 * std::abs(want);
    if (qa_exact() ? x == want : std::abs(x - want) <= limit) return ::testing::AssertionSuccess();
    return ::testing::AssertionFailure() << a_text << " is " << x << ", " << e_text << " is " << want
                                         << (qa_exact() ? " (exact asked)" : " (beyond the cross-machine rule)");
}
template <class A, class E>
::testing::AssertionResult qa_near(const char* at, const char* et, const A& a, const E& e) { return qa_agrees(at, et, a, e, false); }
template <class A, class E>
::testing::AssertionResult qa_pixels(const char* at, const char* et, const A& a, const E& e) { return qa_agrees(at, et, a, e, true); }
#define EXPECT_QA_NEAR(a, e) EXPECT_PRED_FORMAT2(qa_near, a, e)
#define EXPECT_QA_PIXELS(a, e) EXPECT_PRED_FORMAT2(qa_pixels, a, e)

TEST(QaMetrics, Round6IsPythonsSixSignificantDigits) {
    const std::vector<std::pair<double, double>> cases = {
        {0.1234565, 0.123456}, {1234565.0, 1234560.0}, {2.5e-07, 2.5e-07}, {9.9999949999, 9.99999},
        {0.5000005, 0.5},      {1e-300, 1e-300},       {123456.5, 123456.0}, {-0.000123456789, -0.000123457},
        {3.14159265358979, 3.14159}};
    for (auto [in, want] : cases) {
        auto got = round6(in);
        ASSERT_TRUE(got.has_value()) << in;
        EXPECT_EQ(*got, want) << in;   // exact: the same double, not merely close
    }
    EXPECT_FALSE(round6(std::numeric_limits<double>::quiet_NaN()).has_value());
    EXPECT_FALSE(round6(std::numeric_limits<double>::infinity()).has_value());
}

TEST(QaMetrics, BinEdgesAreNumpysLinspace) {
    EXPECT_EQ(StopHistogram::edge(0), 0.0);
    EXPECT_EQ(StopHistogram::edge(1), 0.001);
    EXPECT_EQ(StopHistogram::edge(123), 0.123);
    EXPECT_EQ(StopHistogram::edge(4000), 4.0);
}

TEST(QaMetrics, HistogramBinsCapsAndQuantilesAsNumpy) {
    StopHistogram h;
    const std::vector<float> d = {0.0005f, 0.001f, 0.0015f, 0.0999f, 0.1f, 3.9999995f, 4.0f, 5.0f, 2.0f};
    h.add(d);
    EXPECT_EQ(h.n(), 9);
    const std::vector<std::pair<int, int>> nonzero = {{0, 1}, {1, 2}, {99, 1}, {100, 1}, {2000, 1}, {3999, 3}};
    int seen = 0;
    for (int i = 0; i < StopHistogram::kBins; ++i) {
        if (h.counts()[static_cast<std::size_t>(i)] == 0) continue;
        ASSERT_LT(seen, static_cast<int>(nonzero.size()));
        EXPECT_EQ(i, nonzero[static_cast<std::size_t>(seen)].first);
        EXPECT_EQ(h.counts()[static_cast<std::size_t>(i)], nonzero[static_cast<std::size_t>(seen)].second);
        ++seen;
    }
    EXPECT_EQ(seen, static_cast<int>(nonzero.size()));
    EXPECT_EQ(h.max(), 5.0);                     // the uncapped maximum, as _Hist keeps it
    EXPECT_EQ(*h.quantile(0.5), 0.101);
    EXPECT_EQ(*h.quantile(0.95), 4.0);
    EXPECT_EQ(*h.quantile(1.0), 4.0);
    EXPECT_FALSE(StopHistogram{}.quantile(0.95).has_value());
}

TEST(QaMetrics, LuminanceIsFloat32AsNumpy) {
    const std::vector<float> rgb = {1.f, 1.f, 1.f, 203.f, 0.f, 0.f, 0.1f, 0.2f, 0.3f};
    std::vector<float> y(3);
    luminance_2020(rgb, y);
    EXPECT_EQ(y[0], std::ldexp(0x1.fffffep0f, -1));                    // 0x1.fffffe0000000p-1
    EXPECT_EQ(y[1], 0x1.aa9ff2p+5f);
    EXPECT_EQ(y[2], 0x1.6ff196p-3f);
    std::vector<float> wrong(2);
    EXPECT_THROW(luminance_2020(rgb, wrong), std::invalid_argument);
}

TEST(QaMetrics, ClippedToleranceAndCutReset) {
    StillBands meter;
    std::vector<float> y(1000, 100.f);
    std::vector<std::uint8_t> codes(3000, 250);
    meter.add(100, 10, y, codes, false);
    y.assign(1000, 200.f);
    meter.add(100, 10, y, codes, true);
    EXPECT_EQ(meter.band(3).n(), 0);
    codes.assign(3000, 252);
    y.assign(1000, 220.f);
    meter.add(100, 10, y, codes, false);
    EXPECT_EQ(meter.band(3).n(), 1000);
    EXPECT_EQ(meter.verdict(3), StillVerdict::Fail);
    codes.assign(3000, 255);
    meter.add(100, 10, y, codes, false);
    EXPECT_EQ(meter.band(3).n(), 1000);
    EXPECT_EQ(meter.verdict(1), StillVerdict::NotMeasured);
    EXPECT_FALSE(meter.report(1).maximum.has_value());
    meter.add(100, 10, y, {}, false);
    EXPECT_EQ(meter.verdict(3), StillVerdict::NotMeasured);
}

TEST(QaMetrics, BlockAverageCannotHideMotion) {
    StillBands meter;
    std::vector<float> y(1920 * 4, 20.f);
    std::vector<std::uint8_t> codes(3 * y.size(), 128);
    meter.add(1920, 4, y, codes, false);
    codes[0] = 127;
    codes[3] = 129;
    meter.add(1920, 4, y, codes, false);
    EXPECT_EQ(meter.band(1).n(), 1919);
    EXPECT_EQ(meter.verdict(1), StillVerdict::Pass);
}

TEST(QaMetrics, RelativeExposureDistinguishesGlobalAndLocalChanges) {
    std::vector<float> light(64 * 36, 203.f);
    std::vector<std::uint8_t> codes(light.size() * 3, 128);
    RelativeExposure meter("rec709", "rec709");
    meter.add(64, 36, light, codes, true);
    EXPECT_EQ(meter.report().verdict, ExposureVerdict::NotMeasured);
    std::fill(light.begin(), light.end(), 406.f);
    meter.add(64, 36, light, codes, false);
    EXPECT_EQ(meter.report().verdict, ExposureVerdict::Review);
    EXPECT_EQ(meter.report().p95, round6(std::log2(2049. / 1025.)));
    meter.add(64, 36, light, codes, true);
    EXPECT_EQ(meter.report().comparisons, 1u);
    meter.add(64, 36, light, {}, false);
    meter.add(64, 36, light, codes, false);
    EXPECT_EQ(meter.report().comparisons, 1u);
    EXPECT_EQ(meter.report().verdict, ExposureVerdict::NotMeasured);
    EXPECT_FALSE(meter.report().p95);
    RelativeExposure local("srgb", "rec2020");
    std::fill_n(light.begin(), light.size()/2, 203.f);
    local.add(64, 36, light, codes, true);
    std::reverse(light.begin(), light.end());
    local.add(64, 36, light, codes, false);
    EXPECT_EQ(local.report().p95, 0.);
    EXPECT_EQ(local.report().local_p95, round6(std::log2(2049. / 1025.)));
    EXPECT_EQ(local.report().verdict, ExposureVerdict::Pass);
    EXPECT_THROW(local.add(36, 64, light, codes, false), std::invalid_argument);
    EXPECT_THROW(local.add(64, 36, light, std::span(codes).first(3), false), std::invalid_argument);
    EXPECT_THROW(RelativeExposure("unknown", "rec709"), std::invalid_argument);
    EXPECT_THROW(RelativeExposure("rec709", "unknown"), std::invalid_argument);
}

TEST(QaMetrics, RelativeExposureSubtractsSourceAndGatesBeforeRounding) {
    const std::array<float, 1> black{0.f}, white{203.f}, invalid{std::numeric_limits<float>::infinity()};
    const std::array<std::uint8_t, 3> low{0, 0, 0}, high{255, 255, 255};
    RelativeExposure meter("gamma22", "rec709");
    meter.add(1, 1, black, low, true);
    EXPECT_THROW(meter.add(1, 1, invalid, low, false), std::invalid_argument);
    meter.add(1, 1, white, high, false);
    meter.add(1, 1, black, low, false);
    EXPECT_EQ(meter.report().comparisons, 2u);
    EXPECT_EQ(meter.report().maximum, 0.);
    EXPECT_EQ(meter.report().max_frame, 1u);
    auto step = [&](float value) {
        RelativeExposure ev("rec709", "rec709");
        ev.add(1, 1, white, high, true);
        ev.add(1, 1, std::array<float, 1>{value}, high, false);
        return ev.report();
    };
    constexpr float above = 217.58424377441406f;
    EXPECT_EQ(step(above).p95, .10);
    EXPECT_EQ(step(above).verdict, ExposureVerdict::Review);
    EXPECT_EQ(step(std::nextafter(above, 0.f)).verdict, ExposureVerdict::Pass);
}

TEST(QaMetrics, OutputExposureIsIndependentOfSourceAndCuts) {
    StillBands meter;
    std::vector<std::uint8_t> codes(6, 128);
    const std::array<float, 2> a{1.f, -1.f}, b{64.f, 0.f}, black{0.f, 0.f};
    meter.add(2, 1, a, codes, true);
    EXPECT_FALSE(meter.exposure_change());
    EXPECT_FALSE(meter.output_exposure().p95);
    meter.add(2, 1, b, {}, false);
    EXPECT_EQ(meter.exposure_change(), 6.);
    EXPECT_EQ(meter.output_exposure().p95, 4.);
    EXPECT_EQ(meter.output_exposure().maximum, 6.);
    meter.add(2, 1, a, codes, false);
    EXPECT_EQ(meter.exposure_change(), 6.);
    EXPECT_EQ(meter.band(1).n(), 0);
    meter.add(2, 1, b, codes, true);
    EXPECT_FALSE(meter.exposure_change());
    meter.add(2, 1, black, codes, false);
    EXPECT_FALSE(meter.exposure_change());
    meter.add(2, 1, a, codes, false);
    EXPECT_FALSE(meter.exposure_change());
    meter.skip_size_mismatch();
    meter.add(2, 1, b, codes, false);
    EXPECT_FALSE(meter.exposure_change());
    EXPECT_EQ(meter.output_exposure().comparisons, 2);
    const std::array<float, 2> invalid{1.f, std::numeric_limits<float>::quiet_NaN()};
    EXPECT_THROW(meter.add(2, 1, invalid, {}, false), std::invalid_argument);
    meter.add(2, 1, b, {}, false);
    EXPECT_EQ(meter.exposure_change(), 0.);
}

TEST(QaMetrics, OutputExposureUsesDoubleChangesAndAnalysisLight) {
    StopHistogram h;
    h.add_change(std::nextafter(.1, 0.));
    h.add_change(.1);
    EXPECT_EQ(h.counts()[99], 1);
    EXPECT_EQ(h.counts()[100], 1);
    StillBands meter;
    std::vector<float> light(1920 * 4, 1.f);
    meter.add(1920, 4, light, {}, false);
    for (std::size_t i = 0; i < light.size(); i += 2) light[i] = 3.f;
    meter.add(1920, 4, light, {}, false);
    EXPECT_EQ(meter.exposure_change(), 1.);
    EXPECT_EQ(meter.output_exposure().p95, 1.001);
}

TEST(QaMetrics, OutputExposureReducesTheEntirePositiveSelection) {
    // NumPy 2.5.1: abs(float(np.log2(x[:n]).mean()) - 3), serialized to six significant digits.
    const std::array<std::pair<int, double>, 4> cases{{
        {8191, .00200748}, {8192, .00197601}, {8193, .00196195}, {9216, .00134873}}};
    for (const auto& [count, expected] : cases) {
        SCOPED_TRACE(count);
        StillBands meter;
        std::vector<float> x(96*96, 8.f);
        meter.add(96, 96, x, {}, true);
        for (int i = 0; i < 96*96; ++i) x[i] = i < count ? float(i*37 % 1151 + 1) / 53.f : 0.f;
        meter.add(96, 96, x, {}, false);
        EXPECT_EQ(meter.exposure_change(), expected);
    }
}

TEST(QaMetrics, SizeMismatchSkipsBothHistoriesAndPreservesMaxIndex) {
    StillBands meter;
    RelativeExposure source("rec709", "rec709");
    std::vector<float> light(1000, 203.f);
    std::vector<std::uint8_t> codes(3000, 128);
    auto add = [&] {
        meter.add(100, 10, light, codes, false);
        source.add(100, 10, light, codes, false);
    };
    add();
    meter.skip_size_mismatch();
    source.skip_size_mismatch();
    std::fill(light.begin(), light.end(), 101.5f);
    add();
    EXPECT_EQ(source.report().comparisons, 0u);
    EXPECT_EQ(meter.output_exposure().comparisons, 0);
    EXPECT_EQ(meter.band(1).n(), 0);
    std::fill(light.begin(), light.end(), 203.f);
    add();
    EXPECT_EQ(source.report().comparisons, 1u);
    EXPECT_EQ(source.report().max_frame, 3u);
    EXPECT_EQ(source.report().verdict, ExposureVerdict::Review);
    EXPECT_EQ(meter.output_exposure().comparisons, 1);
    EXPECT_EQ(meter.band(1).n(), 1000);
    EXPECT_EQ(meter.verdict(1), StillVerdict::Fail);
}

TEST(QaMetrics, OutputExposureMatchesAreaResizeStrips) {
    // Python OpenCV 5.0 INTER_AREA followed by the pinned NumPy log mean.
    struct Strip { int w, h; std::array<double, 3> changes; };
    const std::array<Strip, 4> strips{{
        {1920, 32, {.000481129, .0000357628, .000457764}},
        {3840, 64, {.000135422, .000124454, .0001688}},
        {1440, 24, {.000148296, .000844002, .0010314}},
        {4096, 72, {.0000901222, .000169754, .000246048}}}};
    for (const auto& s : strips) {
        SCOPED_TRACE(s.w);
        std::vector<float> light(std::size_t(s.w) * s.h);
        std::vector<std::uint8_t> codes(3 * light.size(), 128);
        StillBands tagged, output;
        for (int f = 0; f < 4; ++f) {
            SCOPED_TRACE(f);
            for (std::size_t i = 0; i < light.size(); ++i)
                light[i] = float((i*97 + (i/s.w)*191 + f*317) % 8191 + 1) / 31.f;
            tagged.add(s.w, s.h, light, codes, f == 0);
            output.add(s.w, s.h, light, {}, f == 0);
            if (f) {
                EXPECT_QA_NEAR(tagged.exposure_change(), s.changes[f-1]);
                EXPECT_QA_NEAR(output.exposure_change(), s.changes[f-1]);
            }
        }
        EXPECT_EQ(tagged.analysis_width(), 960);
        EXPECT_EQ(tagged.analysis_height(), 16);
        EXPECT_EQ(tagged.band(1).n(), 960*16*3);
        EXPECT_EQ(output.verdict(1), StillVerdict::NotMeasured);
    }
}

TEST(QaMetrics, OutputExposureMatchesEveryGoldenFrame) {
    using nlohmann::json;
    namespace fs = std::filesystem;
    for (const std::string name : {"still_bands", "cuts_given", "cuts_detected", "wide_resize",
                                   "gaps_and_size", "invalid_gamut", "provenance"}) {
        SCOPED_TRACE(name);
        const auto dir = fs::path(RUDRA_GOLDEN_DIR) / "qa_meter" / name;
        const auto spec = json::parse(std::ifstream(dir / "case.json"));
        const auto report = json::parse(std::ifstream(dir / "golden.json"));
        const auto& want = report.at("measured").at("temporal").at("exposure_change");
        const bool ap1 = spec.at("encoding").at("primaries") == "ap1";
        ASSERT_TRUE(ap1 || spec.at("encoding").at("primaries") == "rec2020");
        StillBands meter;
        int width = 0, height = 0, index = 0;
        std::vector<rudra::FrameStats> stats;
        ASSERT_EQ(spec.at("frames").size(), report.at("frames").size());
        for (const auto& f : spec.at("frames")) {
            SCOPED_TRACE(index);
            const auto& rec = report.at("frames").at(index);
            auto rgb = rudra::read_npy(dir / f.at("rgb").at("file").get<std::string>());
            ASSERT_TRUE(rgb);
            const int h = int(rgb->shape[0]), w = int(rgb->shape[1]);
            if (index == 0) { width = w; height = h; }
            if (width != w || height != h) {
                meter.skip_size_mismatch();
                stats.clear();
                EXPECT_TRUE(rec.contains("size_mismatch"));
                EXPECT_FALSE(rec.contains("exposure_change"));
                EXPECT_FALSE(meter.exposure_change());
                ++index;
                continue;
            }
            rudra::PlanarBuffer clean(3, h, w);
            for (std::size_t i = 0; i < rgb->data.size(); ++i) {
                const float v = rgb->data[i];
                clean.plane(int(i % 3))[i / 3] = std::isfinite(v) ? v : 0.f;
            }
            if (ap1) clean = rudra::convert_primaries(clean, rudra::Primaries::Ap1, rudra::Primaries::Rec2020);
            rudra::NitsFrame frame(h, w);
            const float unit = spec.at("encoding").at("unit_nits").get<float>();
            for (std::size_t i = 0; i < rgb->data.size(); ++i) {
                const float v = clean.plane(int(i % 3))[i / 3];
                rgb->data[i] = v;
                frame.plane(int(i % 3))[i / 3] = v * unit;
            }
            stats.push_back(rudra::analyze_frame(frame, index));
            const auto& given = spec.at("cuts");
            const bool cut = index == 0 || (given.is_null()
                ? stats.size() >= 2 && rudra::detect_shots(std::span(stats).last(2)).size() > 1
                : std::find(given.begin(), given.end(), index) != given.end());
            EXPECT_EQ(cut, rec.at("cut").get<bool>());
            std::vector<float> y(frame.plane_size());
            luminance_2020(rgb->data, y);
            meter.add(w, h, y, {}, cut);
            if (rec.contains("exposure_change")) {
                ASSERT_TRUE(meter.exposure_change());
                EXPECT_QA_NEAR(*meter.exposure_change(), rec.at("exposure_change").get<double>());
            } else {
                EXPECT_FALSE(meter.exposure_change());
            }
            ++index;
        }
        const auto result = meter.output_exposure();
        EXPECT_EQ(result.comparisons, want.at("comparisons").get<std::int64_t>());
        EXPECT_QA_NEAR(result.p95, want.at("p95").get<double>());
        EXPECT_QA_NEAR(result.maximum, want.at("max").get<double>());
    }
}

TEST(QaMetrics, PlainGaussianReflectsBeyondSmallImages) {
    std::vector<float> x(11*23);
    for (int i = 0; i < 11*23; ++i) x[i] = float((i*131)%457 - 200) / 13.f;
    // Pinned _blur on a signed float32 plane, including both corners.
    const auto fine = structure_blur(x, 23, 11, 2);
    const auto coarse = structure_blur(x, 23, 11, 8);
    EXPECT_EQ(fine[0], 1.2989178895950317f);
    EXPECT_EQ(fine[25], 1.2664709091186523f);
    EXPECT_EQ(fine[104], 2.659449815750122f);
    EXPECT_EQ(fine.back(), 1.5716147422790527f);
    EXPECT_EQ(coarse[0], 1.8679364919662476f);
    EXPECT_EQ(coarse[25], 1.8716727495193481f);
    EXPECT_EQ(coarse[104], 1.9286681413650513f);
    EXPECT_EQ(coarse.back(), 1.91860830783844f);
    EXPECT_THROW(structure_blur(x, 23, 10, 2), std::invalid_argument);
    EXPECT_THROW(structure_blur(x, 23, 11, 3), std::invalid_argument);
}

TEST(QaMetrics, StructureExcludesInvalidNeighbourhoodsAndRejectsMissingEvidence) {
    StructureMeter meter("", "");
    std::vector<float> y(32*32, 20.f);
    std::vector<std::uint8_t> codes(y.size()*3, 100);
    EXPECT_FALSE(meter.add(0, 32, 32, y, {}).pixels);
    EXPECT_EQ(meter.add(1, 32, 32, y, codes).pixels, 0u);
    for (int i = 0; i < 32*32; ++i)
        std::fill_n(codes.begin() + 3*i, 3, (i%2) ? 16 : 249);
    EXPECT_EQ(meter.add(2, 32, 32, y, codes).pixels, 1024u);
    codes[3*(16*32+16)] = 250;
    std::fill_n(codes.begin(), 3, 15);
    y.back() = 0;
    const auto small = meter.add(3, 32, 32, y, codes);
    EXPECT_EQ(small.pixels, 1024u - 13*13 - 2*7*7);
    EXPECT_FALSE(small.detail_ratio);
    EXPECT_EQ(meter.report().lost, StructureVerdict::NotMeasured);
    EXPECT_THROW(StructureMeter("srgb", ""), std::invalid_argument);
    EXPECT_THROW(StructureMeter("srgb", "unknown"), std::invalid_argument);
    EXPECT_THROW(meter.add(4, 32, 32, y, std::span(codes).first(3)), std::invalid_argument);
    y.front() = std::numeric_limits<float>::infinity();
    EXPECT_THROW(meter.add(4, 32, 32, y, codes), std::invalid_argument);
}

TEST(QaMetrics, StructureReviewsLostAndAddedDetail) {
    constexpr int w = 160, h = 72;
    std::vector<float> y(w*h);
    std::vector<std::uint8_t> codes(w*h*3);
    StructureMeter meter("", "");
    for (int f = 0; f < 3; ++f) {
        for (int i = 0; i < w*h; ++i) {
            const int level = 40 + i%w;
            const int texture = (i + i/w)%2 ? 8 : -8;
            std::fill_n(codes.begin() + 3*i, 3, level + texture);
            y[i] = std::exp2(float(level + (f == 1 ? 2.f : .25f)*texture)/32.f);
        }
        const auto r = meter.add(10+f, w, h, y, codes);
        ASSERT_TRUE(r.detail_ratio);
        if (f == 1) {
            EXPECT_GT(*r.detail_ratio, 1.25);
        } else {
            EXPECT_LT(*r.detail_ratio, .85);
        }
    }
    const auto r = meter.report();
    EXPECT_EQ(r.lost, StructureVerdict::Review);
    EXPECT_EQ(r.added, StructureVerdict::Review);
    EXPECT_EQ(r.ratio_min_frame, 10u);
    EXPECT_EQ(r.frames_measured, 3u);
}

TEST(QaMetrics, StructureMatchesOddColourPlanesAndMissingMiddleSource) {
    // Pinned Python _structure_frame on configs/experiments/m2_structure_colours_1_5.json.
    struct Case {
        const char* transfer;
        const char* primaries;
        std::array<double, 2> ratio, correlation;
        double median_ratio, median_correlation;
        StructureVerdict added;
    };
    const std::array<Case, 3> cases{{
        {"srgb", "rec2020", {1.20524, 1.20703}, {.945951, .946335}, 1.20613, .946143, StructureVerdict::Pass},
        {"gamma22", "rec709", {1.24911, 1.25143}, {.953039, .953491}, 1.25027, .953265, StructureVerdict::Review},
        {"", "", {1.16377, 1.16525}, {.939574, .939809}, 1.16451, .939691, StructureVerdict::Pass}}};
    constexpr int w = 131, h = 79;
    for (const auto& item : cases) {
        SCOPED_TRACE(item.transfer);
        StructureMeter meter(item.transfer, item.primaries);
        std::vector<float> light(w*h);
        std::vector<std::uint8_t> codes(w*h*3);
        for (int p = 0; p < 2; ++p) {
            for (int y = 0; y < h; ++y) {
                for (int x = 0; x < w; ++x) {
                    const int i = y*w+x, t = (17*x+31*y+7*p)%19-9;
                    int r = 36+x+2*t, g = 48+x+y/3+t, b = 130-x/2+t;
                    if (x >= 61 && x <= 64 && y >= 30 && y <= 32) r = g = b = 250;
                    codes[3*i] = std::uint8_t(r);
                    codes[3*i+1] = std::uint8_t(g);
                    codes[3*i+2] = std::uint8_t(b);
                    light[i] = float(r+2*g+b+1)/4.f;
                }
            }
            light[9*w+7] = 0.f;
            if (p) {
                EXPECT_FALSE(meter.add(1, w, h, light, {}).pixels);
            }
            const auto frame = meter.add(2*p, w, h, light, codes);
            EXPECT_EQ(frame.pixels, 9940u);
            EXPECT_EQ(frame.detail_ratio, item.ratio[p]);
            EXPECT_EQ(frame.correlation, item.correlation[p]);
        }
        const auto r = meter.report();
        EXPECT_EQ(r.frames_measured, 2u);
        EXPECT_EQ(r.ratio_median, item.median_ratio);
        EXPECT_EQ(r.correlation_median, item.median_correlation);
        EXPECT_EQ(r.ratio_min_frame, 0u);
        EXPECT_EQ(r.correlation_min_frame, 0u);
        EXPECT_EQ(r.lost, StructureVerdict::Pass);
        EXPECT_EQ(r.added, item.added);
        EXPECT_EQ(r.correlation, StructureVerdict::Pass);
    }
}

TEST(QaMetrics, StructureMatchesAllPythonCases) {
    using nlohmann::json;
    namespace fs = std::filesystem;
    for (const std::string name : {"still_bands", "cuts_given", "cuts_detected", "wide_resize",
                                   "gaps_and_size", "invalid_gamut", "provenance"}) {
        SCOPED_TRACE(name);
        const auto dir = fs::path(RUDRA_GOLDEN_DIR) / "qa_meter" / name;
        const auto spec = json::parse(std::ifstream(dir / "case.json"));
        const auto report = json::parse(std::ifstream(dir / "golden.json"));
        auto tag = [&](const char* key) {
            return spec.at(key).is_null() ? std::string{} : spec.at(key).get<std::string>();
        };
        StructureMeter meter(tag("source_transfer"), tag("source_primaries"));
        std::size_t index = 0;
        for (const auto& f : spec.at("frames")) {
            SCOPED_TRACE(index);
            const auto& rec = report.at("frames").at(index);
            if (!f.contains("codes") || f.at("codes").is_null()) {
                EXPECT_FALSE(rec.contains("structure_pixels"));
                EXPECT_FALSE(rec.contains("detail_ratio"));
                EXPECT_FALSE(rec.contains("structure_correlation"));
                if (!rec.contains("size_mismatch")) {
                    const auto& shape = f.at("rgb").at("shape");
                    const int w = shape.at(1).get<int>(), h = shape.at(0).get<int>();
                    // With no source the structure result must be absent for any valid output.
                    const std::vector<float> light(std::size_t(w)*h, 1.f);
                    const auto missing = meter.add(index, w, h, light, {});
                    EXPECT_FALSE(missing.pixels);
                    EXPECT_FALSE(missing.detail_ratio);
                    EXPECT_FALSE(missing.correlation);
                }
                ++index;
                continue;
            }
            const auto rgb = rudra::read_npy(dir / f.at("rgb").at("file").get<std::string>());
            const auto source = rudra::read_npy(dir / f.at("codes").at("file").get<std::string>());
            ASSERT_TRUE(rgb && source);
            const int h = int(rgb->shape[0]), w = int(rgb->shape[1]);
            std::vector<float> light(std::size_t(w)*h);
            luminance_2020(rgb->data, light);
            std::vector<std::uint8_t> codes;
            codes.reserve(source->data.size());
            for (float value : source->data) codes.push_back(static_cast<std::uint8_t>(value));
            const auto frame = meter.add(index, w, h, light, codes);
            EXPECT_QA_PIXELS(frame.pixels, rec.at("structure_pixels").get<std::size_t>());
            if (rec.contains("detail_ratio")) {
                EXPECT_QA_NEAR(frame.detail_ratio, rec.at("detail_ratio").get<double>());
                EXPECT_QA_NEAR(frame.correlation, rec.at("structure_correlation").get<double>());
            } else {
                EXPECT_FALSE(frame.detail_ratio);
                EXPECT_FALSE(frame.correlation);
            }
            ++index;
        }
        const auto result = meter.report();
        const auto& expected = report.at("measured").at("structure");
        EXPECT_EQ(result.uses_transfer, expected.at("basis").get<std::string>().find("log2") != std::string::npos);
        EXPECT_EQ(result.frames_measured, expected.at("frames_measured").get<std::size_t>());
        if (expected.contains("detail_ratio")) {
            const auto& d = expected.at("detail_ratio");
            const auto& c = expected.at("correlation");
            EXPECT_QA_PIXELS(result.pixels_mean, expected.at("pixels_mean").get<double>());
            EXPECT_QA_NEAR(result.ratio_min, d.at("min").get<double>());
            EXPECT_QA_NEAR(result.ratio_median, d.at("median").get<double>());
            EXPECT_QA_NEAR(result.ratio_max, d.at("max").get<double>());
            EXPECT_EQ(result.ratio_min_frame, d.at("min_frame").get<std::size_t>());
            EXPECT_QA_NEAR(result.correlation_min, c.at("min").get<double>());
            EXPECT_QA_NEAR(result.correlation_median, c.at("median").get<double>());
            EXPECT_EQ(result.correlation_min_frame, c.at("min_frame").get<std::size_t>());
        } else {
            EXPECT_FALSE(result.pixels_mean);
            EXPECT_FALSE(result.ratio_min);
            EXPECT_FALSE(result.correlation_min);
        }
        auto check = [&](const std::string& key, StructureVerdict verdict) {
            const auto& list = report.at("checks");
            const auto it = std::find_if(list.begin(), list.end(), [&](const auto& c) {
                return c.at("id") == "structure." + key;
            });
            ASSERT_NE(it, list.end());
            const auto label = verdict == StructureVerdict::Pass ? "PASS" :
                               verdict == StructureVerdict::Review ? "REVIEW" : "NOT_MEASURED";
            EXPECT_EQ(it->at("verdict").get<std::string>(), label);
        };
        check("detail_lost", result.lost);
        check("detail_added", result.added);
        check("correlation", result.correlation);
    }
}

TEST(QaMetrics, StillBandsMatchPythonReports) {
    using nlohmann::json;
    namespace fs = std::filesystem;
    const std::array<std::string, 4> keys{"shadows", "midtones", "highlights", "clipped"};
    for (const std::string name : {"still_bands", "cuts_given", "cuts_detected", "wide_resize"}) {
        SCOPED_TRACE(name);
        const auto dir = fs::path(RUDRA_GOLDEN_DIR) / "qa_meter" / name;
        const auto spec = json::parse(std::ifstream(dir / "case.json"));
        const auto report = json::parse(std::ifstream(dir / "golden.json"));
        const auto& temporal = report.at("measured").at("temporal");
        std::vector<int> cuts;
        std::vector<rudra::FrameStats> stats;
        StillBands meter;
        auto tag = [&](const char* key) {
            return spec.at(key).is_null() ? std::string{} : spec.at(key).get<std::string>();
        };
        RelativeExposure exposure(tag("source_transfer"), tag("source_primaries"));
        int index = 0;
        for (const auto& f : spec.at("frames")) {
            const auto rgb = rudra::read_npy(dir / f.at("rgb").at("file").get<std::string>());
            const auto source = rudra::read_npy(dir / f.at("codes").at("file").get<std::string>());
            ASSERT_TRUE(rgb && source);
            const int h = int(rgb->shape[0]), w = int(rgb->shape[1]);
            rudra::NitsFrame frame(h, w);
            std::vector<float> light(frame.plane_size());
            std::vector<std::uint8_t> codes;
            for (std::size_t i = 0; i < rgb->data.size(); ++i) {
                frame.plane(int(i % 3))[i / 3] = rgb->data[i];
                codes.push_back(static_cast<std::uint8_t>(source->data[i]));
            }
            stats.push_back(rudra::analyze_frame(frame, index));
            const auto& given = spec.at("cuts");
            const bool cut = index == 0 || (given.is_null()
                ? rudra::detect_shots(std::span(stats).last(2)).size() > 1
                : std::find(given.begin(), given.end(), index) != given.end());
            if (cut) cuts.push_back(index);
            luminance_2020(rgb->data, light);
            meter.add(w, h, light, codes, cut);
            const auto& expected_frame = report.at("frames").at(index);
            if (expected_frame.contains("exposure_change")) {
                ASSERT_TRUE(meter.exposure_change());
                EXPECT_QA_NEAR(*meter.exposure_change(), expected_frame.at("exposure_change").get<double>());
            } else {
                EXPECT_FALSE(meter.exposure_change());
            }
            exposure.add(w, h, light, codes, cut);
            ++index;
        }
        EXPECT_EQ(json(cuts), temporal.at("cuts").at("frames"));
        EXPECT_EQ(meter.analysis_height(), temporal.at("analysis_size")[0]);
        EXPECT_EQ(meter.analysis_width(), temporal.at("analysis_size")[1]);
        const auto result_ev = exposure.report();
        const auto& ev = temporal.at("source_relative_exposure");
        EXPECT_EQ(result_ev.comparisons, ev.at("comparisons").get<std::size_t>());
        if (ev.contains("p95")) {
            EXPECT_QA_NEAR(result_ev.mean, ev.at("mean").get<double>());
            EXPECT_QA_NEAR(result_ev.p95, ev.at("p95").get<double>());
            EXPECT_QA_NEAR(result_ev.maximum, ev.at("max").get<double>());
            EXPECT_EQ(result_ev.max_frame, ev.at("max_frame").get<std::size_t>());
            EXPECT_QA_NEAR(result_ev.local_p95, ev.at("local_p95").get<double>());
            EXPECT_QA_NEAR(result_ev.local_maximum, ev.at("local_max").get<double>());
        } else {
            EXPECT_FALSE(result_ev.p95);
        }
        const auto& all_checks = report.at("checks");
        const auto rel = std::find_if(all_checks.begin(), all_checks.end(), [](const auto& c) {
            return c.at("id") == "temporal.source_relative_exposure";
        });
        ASSERT_NE(rel, all_checks.end());
        const std::string status = result_ev.verdict == ExposureVerdict::Pass ? "PASS" :
            result_ev.verdict == ExposureVerdict::Review ? "REVIEW" : "NOT_MEASURED";
        EXPECT_EQ(status, rel->at("verdict").get<std::string>());
        for (std::size_t i = 0; i < keys.size(); ++i) {
            SCOPED_TRACE(keys[i]);
            const auto& want = temporal.at("still_pixel_flicker").at(keys[i]);
            const auto result = meter.report(i);
            EXPECT_QA_PIXELS(result.pixels, want.at("pixels").get<std::int64_t>());
            EXPECT_QA_NEAR(result.p50, want.at("p50").get<double>());
            EXPECT_QA_NEAR(result.p95, want.at("p95").get<double>());
            EXPECT_QA_NEAR(result.maximum, want.at("max").get<double>());
            const auto verdict = result.verdict;
            const std::string label = verdict == StillVerdict::Pass ? "PASS" :
                                      verdict == StillVerdict::Fail ? "FAIL" : "NOT_MEASURED";
            const auto& checks = report.at("checks");
            const auto check = std::find_if(checks.begin(), checks.end(), [&](const auto& c) {
                return c.at("id") == "temporal.still_p95." + keys[i];
            });
            ASSERT_NE(check, checks.end());
            EXPECT_EQ(label, check->at("verdict").get<std::string>());
        }
    }
}
