#include <gtest/gtest.h>

#include <cmath>
#include <limits>
#include <utility>
#include <vector>

#include "rudra/core/qa_metrics.hpp"

// M2 slice 1 (docs/roadmap/RUDRA_M2_QA_PORT_PLAN.md): the QA meter's arithmetic against what rudra/qa/hdr_qa.py and
// NumPy give. Every expected value below was computed by Python/NumPy, not by hand. The whole-report goldens
// (tests/golden/qa_meter, tools/emit_qa_golden.py) come in with the later slices.

using namespace rudra::qa;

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
