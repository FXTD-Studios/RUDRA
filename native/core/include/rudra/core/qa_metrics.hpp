#pragma once
// M2 (gap G08), slice 1: the arithmetic of rudra/qa/hdr_qa.py that the native QA meter is held to by goldens
// (docs/roadmap/RUDRA_M2_QA_PORT_PLAN.md, native/tests/data/qa_golden). JSON itself is rudra::pyjson (byte-identical
// to json.dumps); this is what goes into it. Built with floating-point contraction off: every result here must equal
// NumPy's bit for bit.

#include <array>
#include <cstdint>
#include <optional>
#include <span>

namespace rudra::qa {

// _round(v, 6): six significant digits, correctly rounded from the exact double (Python's f"{v:.6g}" read back);
// nullopt for NaN and infinities, which the report writes as null.
std::optional<double> round6(double v);

// _Hist: 0..4 stops in 4000 bins of 0.001 (np.linspace(0, 4, 4001)), as tools/step10_flicker.Meter keeps it.
class StopHistogram {
public:
    static constexpr int kBins = 4000;
    // np.linspace(0.0, 4.0, 4001)[i]: i * 0.001 in float64, the last edge exactly 4.0.
    static double edge(int i);
    // hist += np.histogram(np.minimum(d, 4 - 1e-6), BINS)[0] with d float32 (NumPy 2's weak-scalar rule makes the
    // cap float32 too), and max over the uncapped values.
    void add(std::span<const float> d);
    std::int64_t n() const;
    // BINS[min(searchsorted(cumsum(hist), q * n) + 1, 4000)]; nullopt when empty.
    std::optional<double> quantile(double q) const;
    double max() const { return max_; }
    const std::array<std::int64_t, kBins>& counts() const { return hist_; }

private:
    std::array<std::int64_t, kBins> hist_{};
    double max_ = 0.0;
};

// Rec.2020 luminance of interleaved float32 RGB (Rec.2020 primaries), float32 arithmetic in the order
// (r * 0.2627f + g * 0.6780f) + b * 0.0593f. Whether that equals NumPy's float32 matmul is what the goldens decide.
void luminance_2020(std::span<const float> rgb, std::span<float> y);

}  // namespace rudra::qa
