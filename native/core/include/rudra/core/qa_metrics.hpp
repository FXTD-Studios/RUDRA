#pragma once
// M2 (gap G08), slices 1 through 3: the arithmetic of rudra/qa/hdr_qa.py that the native QA meter is held to by goldens
// (docs/roadmap/RUDRA_M2_QA_PORT_PLAN.md, native/tests/golden/qa_meter). JSON itself is rudra::pyjson (byte-identical
// to json.dumps); this is what goes into it. Built with floating-point contraction off: every result here must equal
// NumPy's bit for bit.

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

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
    // Differences of two float32 frame means are computed in double.
    void add_change(double change);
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

// One accumulator per render. The caller supplies linear luminance at full size and
// interleaved RGB codes. Use detect_shots or explicit cut indices, never compare across a cut.
enum class StillVerdict { NotMeasured, Pass, Fail };

struct StillReport {
    std::int64_t pixels;
    std::optional<double> p50, p95, maximum;
    StillVerdict verdict;
};

// Diagnostic only. Output exposure includes legitimate scene changes.
struct OutputExposure {
    std::int64_t comparisons;
    std::optional<double> p95, maximum;
};

class StillBands {
public:
    // y is finite linear luminance in the reference encoding's units. An empty source
    // invalidates still coverage but does not interrupt output-only exposure.
    void add(int width, int height, std::span<const float> y, std::span<const std::uint8_t> codes, bool cut);
    // Call on both meters once for each size mismatch recorded in the integrity report.
    void skip_size_mismatch();
    std::optional<double> exposure_change() const { return change_; }
    OutputExposure output_exposure() const;
    const StopHistogram& band(std::size_t i) const { return bands_.at(i); }
    StillVerdict verdict(std::size_t i) const;
    StillReport report(std::size_t i) const;
    int analysis_width() const { return aw_; }
    int analysis_height() const { return ah_; }

private:
    int w_ = 0, h_ = 0, aw_ = 0, ah_ = 0;
    bool complete_ = true;
    std::vector<float> last_y_;
    std::vector<std::uint8_t> last_codes_, last_full_;
    std::array<StopHistogram, 4> bands_;
    StopHistogram exposure_;
    std::optional<double> last_mean_, change_;
    void update_exposure(std::span<const float> light, bool cut);
};

enum class ExposureVerdict { NotMeasured, Pass, Review };

struct ExposureReport {
    std::size_t comparisons = 0;
    std::optional<double> mean, p95, maximum, local_p95, local_maximum;
    std::optional<std::size_t> max_frame;
    ExposureVerdict verdict = ExposureVerdict::NotMeasured;
};

// Full-resolution linear output luminance and interleaved 8-bit source RGB.
// Pass unit_nits for unscaled masters. Default assumes absolute nits.
// max_frame is the zero-based index within the render, independent of source timecode.
class RelativeExposure {
public:
    RelativeExposure(std::string_view transfer, std::string_view primaries);
    void skip_size_mismatch();
    void add(int width, int height, std::span<const float> light, std::span<const std::uint8_t> codes,
             bool cut, double unit_nits = 1.);
    ExposureReport report() const;
    std::optional<std::pair<double, double>> last_change() const;

private:
    int width_ = 0, height_ = 0;
    std::size_t index_ = 0, max_frame_ = 0, last_pair_ = 0;
    bool tagged_ = false, complete_ = true;
    std::array<std::array<double, 256>, 3> weighted_{};
    std::vector<double> last_source_, last_render_, global_, local_;
    double max_ = -1;
};

// Plain float32 separable blur at the two scales used by the reference structure test.
std::vector<float> structure_blur(std::span<const float> plane, int width, int height, int sigma);

struct StructureFrame {
    std::optional<std::size_t> pixels;  // absent if there was no source
    std::optional<double> detail_ratio, correlation;
};

enum class StructureVerdict { NotMeasured, Pass, Review };

struct StructureReport {
    bool uses_transfer = false;
    std::size_t frames_measured = 0;
    std::optional<double> pixels_mean, ratio_min, ratio_median, ratio_max, correlation_min, correlation_median;
    std::optional<std::size_t> ratio_min_frame, correlation_min_frame;
    StructureVerdict lost = StructureVerdict::NotMeasured;
    StructureVerdict added = StructureVerdict::NotMeasured;
    StructureVerdict correlation = StructureVerdict::NotMeasured;
};

class StructureMeter {
public:
    // Empty tags select the reference's approximate code-luma basis.
    StructureMeter(std::string_view transfer, std::string_view primaries);
    // Full resolution, finite output luminance and interleaved source RGB. Use the
    // original zero-based render index, including any frames skipped for integrity.
    StructureFrame add(std::size_t index, int width, int height, std::span<const float> y,
                       std::span<const std::uint8_t> codes);
    StructureReport report() const;

private:
    struct Sample { std::size_t index, pixels; double ratio, corr; };
    std::vector<Sample> samples_;
    std::array<std::array<double, 256>, 3> weighted_{};
    bool tagged_, rec2020_;
};

}  // namespace rudra::qa
