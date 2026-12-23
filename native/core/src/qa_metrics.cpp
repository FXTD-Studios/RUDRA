#include "rudra/core/qa_metrics.hpp"
#include "rudra/core/color.hpp"
#include "rudra/core/decimal.hpp"
#include "rudra/core/video_predict.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <stdexcept>
#include <system_error>

#if defined(__clang__)
#pragma STDC FP_CONTRACT OFF
#endif

namespace rudra::qa {

std::optional<double> round6(double v) {
    if (!std::isfinite(v)) return std::nullopt;
    char buf[64];
    auto r = std::to_chars(buf, buf + sizeof buf, v, std::chars_format::general, 6);
    if (r.ec != std::errc{}) throw std::runtime_error("round6: to_chars failed");
    double out = 0.0;
    // std::from_chars where the toolchain has it, the classic-locale fallback where not (Apple libc++).
    if (parse_double(std::string_view(buf, static_cast<std::size_t>(r.ptr - buf)), out) != std::errc{})
        throw std::runtime_error("round6: from_chars failed");
    return out;
}

double StopHistogram::edge(int i) {
    if (i >= kBins) return 4.0;
    return static_cast<double>(i) * (4.0 / 4000.0);
}

namespace {
// searchsorted(BINS, v, side="right") - 1. Correct the arithmetic guess at bin edges.
std::size_t stop_bin(double v) {
    int i = std::clamp(int(v / .001), 0, StopHistogram::kBins - 1);
    while (i > 0 && StopHistogram::edge(i) > v) --i;
    while (i + 1 < StopHistogram::kBins && StopHistogram::edge(i + 1) <= v) ++i;
    return static_cast<std::size_t>(i);
}
}  // namespace

void StopHistogram::add(std::span<const float> d) {
    if (d.empty()) return;
    const float cap = static_cast<float>(4.0 - 1e-6);
    float hi = d[0];
    for (float x : d) {
        if (x > hi || std::isnan(x)) hi = x;
        const double v = static_cast<double>(std::min(x, cap));
        if (!(v >= 0.0) || v > 4.0) continue;            // np.histogram drops values outside [0, 4]
        ++hist_[stop_bin(v)];
    }
    max_ = std::max(max_, static_cast<double>(hi));
}

void StopHistogram::add_change(double change) {
    if (!(change >= 0.) || !std::isfinite(change))
        throw std::invalid_argument("StopHistogram: invalid exposure change");
    max_ = std::max(max_, change);
    ++hist_[stop_bin(std::min(change, 4. - 1.e-6))];
}

std::int64_t StopHistogram::n() const {
    std::int64_t s = 0;
    for (auto c : hist_) s += c;
    return s;
}

std::optional<double> StopHistogram::quantile(double q) const {
    const std::int64_t total = n();
    if (total == 0) return std::nullopt;
    const double target = q * static_cast<double>(total);
    std::int64_t cum = 0;
    int k = kBins;                                         // searchsorted past the end
    for (int i = 0; i < kBins; ++i) {
        cum += hist_[static_cast<std::size_t>(i)];
        if (static_cast<double>(cum) >= target) { k = i; break; }
    }
    return edge(std::min(k + 1, kBins));
}

void luminance_2020(std::span<const float> rgb, std::span<float> y) {
    if (rgb.size() != y.size() * 3) throw std::invalid_argument("luminance_2020: rgb must hold 3 values per pixel");
    const float wr = 0.2627f, wg = 0.6780f, wb = 0.0593f;
    for (std::size_t i = 0; i < y.size(); ++i) {
        const float a = rgb[3 * i] * wr;
        const float b = rgb[3 * i + 1] * wg;
        const float c = rgb[3 * i + 2] * wb;
        const float ab = a + b;
        y[i] = ab + c;
    }
}

namespace {
struct Tap {
    int index;
    float weight;
};

// Fraction of each destination cell covered by a source pixel, in increasing source order.
std::vector<std::vector<Tap>> area_weights(int from, int to) {
    const double scale = double(from) / to;
    std::vector<std::vector<Tap>> table(static_cast<std::size_t>(to));
    for (int i = 0; i < to; ++i) {
        const double left = i * scale, right = std::min(double(from), (i + 1) * scale);
        for (int j = int(std::floor(left)); j < right; ++j) {
            const double overlap = std::min(right, double(j + 1)) - std::max(left, double(j));
            if (overlap > 1.e-3)
                table[static_cast<std::size_t>(i)].push_back({j, float(overlap / (right - left))});
        }
    }
    return table;
}

struct Cell {
    float y = 0, still = 0;
    float rgb[3]{};
    void accumulate(const Cell& other, float weight) {
        y += other.y * weight;
        still += other.still * weight;
        for (int k = 0; k < 3; ++k) rgb[k] += other.rgb[k] * weight;
    }
};

int movement(const std::uint8_t* a, const std::uint8_t* b) {
    return std::max({std::abs(a[0] - b[0]), std::abs(a[1] - b[1]), std::abs(a[2] - b[2])});
}
}  // namespace

StillVerdict StillBands::verdict(std::size_t i) const {
    const auto& hist = band(i);
    if (!complete_ || hist.n() < 1000) return StillVerdict::NotMeasured;
    return *hist.quantile(0.95) > 0.10 ? StillVerdict::Fail : StillVerdict::Pass;
}

StillReport StillBands::report(std::size_t i) const {
    // Python evaluates the gate on the raw histogram edge, then _clean rounds all report floats.
    const auto& hist = band(i);
    const auto count = hist.n();
    if (!count) return {0, std::nullopt, std::nullopt, std::nullopt, StillVerdict::NotMeasured};
    return {count, round6(*hist.quantile(.50)), round6(*hist.quantile(.95)), round6(hist.max()), verdict(i)};
}

void StillBands::skip_size_mismatch() {
    last_mean_.reset();
    change_.reset();
    last_y_.clear();
    last_codes_.clear();
    last_full_.clear();
}

OutputExposure StillBands::output_exposure() const {
    const auto n = exposure_.n();
    if (!n) return {0, std::nullopt, std::nullopt};
    return {n, round6(*exposure_.quantile(.95)), round6(exposure_.max())};
}

void StillBands::add(int width, int height, std::span<const float> y, std::span<const std::uint8_t> codes, bool cut) {
    if (width <= 0 || height <= 0 || y.size() != std::size_t(width) * height ||
        (!codes.empty() && codes.size() != 3 * y.size()))
        throw std::invalid_argument("StillBands: invalid luminance or source shape");
    if (w_ && (width != w_ || height != h_))
        throw std::invalid_argument("StillBands: frame size changed");
    if (!std::all_of(y.begin(), y.end(), [](float v) { return std::isfinite(v); }))
        throw std::invalid_argument("StillBands: clean and record invalid RGB before measuring");
    w_ = width;
    h_ = height;
    aw_ = std::min(960, w_);
    ah_ = w_ == aw_ ? h_ : std::max(1, int(std::nearbyint(double(h_) * aw_ / w_ / 2)) * 2);
    const bool source = !codes.empty();
    if (!source) {
        complete_ = false;
        last_y_.clear();
        last_codes_.clear();
        last_full_.clear();
        if (w_ == aw_) {
            update_exposure(y, cut);
            return;
        }
    }
    const bool compare = !cut && !last_y_.empty();
    const auto n = std::size_t(aw_) * ah_;
    std::vector<float> light(n);
    std::vector<std::uint8_t> small(source ? 3 * n : 0);
    std::array<std::vector<float>, 4> changes;
    auto consume = [&](std::size_t i, float value, const std::uint8_t* rgb, bool still) {
        light[i] = value;
        if (!source) return;
        std::copy_n(rgb, 3, small.data() + 3 * i);
        if (!compare || !(value > 0 && last_y_[i] > 0)) return;
        const int top = std::max({rgb[0], rgb[1], rgb[2]});
        if (top == 0) return;
        const std::size_t b = top >= 250 ? 3 : top >= 192 ? 2 : top >= 64 ? 1 : 0;
        if (b == 3 ? movement(rgb, last_codes_.data() + 3 * i) > 2 : !still) return;
        changes[b].push_back(std::abs(std::log2(value) - std::log2(last_y_[i])));
    };

    if (w_ == aw_) {
        for (std::size_t i = 0; i < n; ++i) {
            const auto* src = codes.data() + 3 * i;
            consume(i, y[i], src, compare && movement(src, last_codes_.data() + 3 * i) == 0);
        }
    } else {
        const auto xs = area_weights(w_, aw_), ys = area_weights(h_, ah_);
        const bool half = w_ == 2 * aw_ && h_ == 2 * ah_;
        for (std::size_t row = 0; row < ys.size(); ++row) {
            for (std::size_t col = 0; col < xs.size(); ++col) {
                Cell avg;
                for (const auto& ty : ys[row]) {
                    Cell line;
                    for (const auto& tx : xs[col]) {
                        const auto i = std::size_t(ty.index) * w_ + tx.index;
                        if (!source) {
                            line.y += y[i] * tx.weight;
                            continue;
                        }
                        const auto* src = codes.data() + 3 * i;
                        // A matching block average can conceal motion. Test each original RGB triplet.
                        const bool still = compare && movement(src, last_full_.data() + 3 * i) == 0;
                        line.accumulate({y[i], float(still), {float(src[0]), float(src[1]), float(src[2])}}, tx.weight);
                    }
                    avg.accumulate(line, ty.weight);
                }
                std::uint8_t rgb[3];
                for (int k = 0; k < 3; ++k)
                    rgb[k] = static_cast<std::uint8_t>(half ? std::floor(avg.rgb[k] + .5f) : std::nearbyint(avg.rgb[k]));
                consume(row * aw_ + col, avg.y, rgb, avg.still >= 1.f - 1.e-6f);
            }
        }
        if (source) last_full_.assign(codes.begin(), codes.end());
    }
    update_exposure(light, cut);
    if (!source) return;
    for (std::size_t b = 0; b < changes.size(); ++b) bands_[b].add(changes[b]);
    last_y_.swap(light);
    last_codes_.swap(small);
}

namespace {
// Match NumPy's contiguous reduction order, including the eight partial sums.
template<class T>
T pair_sum(std::span<const T> x) {
    const auto n = x.size();
    if (n < 8) {
        T s = T(-0.);
        for (T v : x) s += v;
        return s;
    }
    if (n > 128) {
        const auto mid = (n / 16) * 8;
        return pair_sum(x.first(mid)) + pair_sum(x.subspan(mid));
    }
    T a[8];
    std::copy_n(x.begin(), 8, a);
    std::size_t i = 8;
    for (; i + 8 <= n; i += 8)
        for (std::size_t j = 0; j < 8; ++j) a[j] += x[i + j];
    T s = ((a[0] + a[1]) + (a[2] + a[3])) + ((a[4] + a[5]) + (a[6] + a[7]));
    for (; i < n; ++i) s += x[i];
    return s;
}

double average(std::span<const double> v) {
    return pair_sum(v) / double(v.size());
}

double percentile95(std::vector<double> v) {
    std::sort(v.begin(), v.end());
    const double at = .95 * double(v.size() - 1);
    const auto i = std::size_t(at);
    const double f = at - double(i);
    if (f == 0.) return v[i];
    const double delta = v[i + 1] - v[i];
    return f < .5 ? v[i] + delta * f : v[i + 1] - delta * (1. - f);
}
}  // namespace

void StillBands::update_exposure(std::span<const float> light, bool cut) {
    // The pinned NumPy mean reduces logy[pos] as one contiguous float32 array.
    std::vector<float> positive;
    positive.reserve(light.size());
    for (float v : light) {
        if (v > 0) positive.push_back(std::log2(std::max(v, 1.e-12f)));
    }
    change_.reset();
    if (positive.empty()) {
        last_mean_.reset();
        return;
    }
    const double mean = double(pair_sum<float>(positive) / float(positive.size()));
    if (!cut && last_mean_) {
        const double raw = std::abs(mean - *last_mean_);
        exposure_.add_change(raw);
        change_ = round6(raw);
    }
    last_mean_ = mean;
}

namespace {
bool source_weights(std::string_view transfer, std::string_view primaries,
                    std::array<std::array<double, 256>, 3>& weighted) {
    if ((!transfer.empty() && transfer != "srgb" && transfer != "rec709" &&
         transfer != "gamma22" && transfer != "gamma24") ||
        (!primaries.empty() && primaries != "rec709" && primaries != "rec2020"))
        throw std::invalid_argument("Unknown QA source colour");
    if (transfer.empty() || primaries.empty()) return false;
    // Evaluate three isolated ramps through the exporter's own transfer and luma weights once.
    PlanarBuffer ramps(3, 3, 256);
    std::fill(ramps.span().begin(), ramps.span().end(), 0.f);
    for (int c = 0; c < 3; ++c)
        for (int k = 0; k < 256; ++k) ramps.plane(c)[c * 256 + k] = float(k) / 255.f;
    const auto y = source_luminance(ramps, transfer, primaries);
    for (std::size_t c = 0; c < 3; ++c) std::copy_n(y.data() + c * 256, 256, weighted[c].begin());
    return true;
}
}  // namespace

RelativeExposure::RelativeExposure(std::string_view transfer, std::string_view primaries) {
    tagged_ = source_weights(transfer, primaries, weighted_);
}

void RelativeExposure::skip_size_mismatch() {
    ++index_;
    last_source_.clear();
    last_render_.clear();
}

void RelativeExposure::add(int width, int height, std::span<const float> light,
                           std::span<const std::uint8_t> codes, bool cut, double unit_nits) {
    if (!(unit_nits > 0 && std::isfinite(unit_nits)) || width <= 0 || height <= 0 ||
        light.size() != std::size_t(width) * height ||
        (!codes.empty() && codes.size() != 3 * light.size()) ||
        (width_ && (width_ != width || height_ != height)))
        throw std::invalid_argument("RelativeExposure: invalid frame shape");
    if (!std::all_of(light.begin(), light.end(), [](float v) { return std::isfinite(v); }))
        throw std::invalid_argument("RelativeExposure: clean and record invalid RGB before measuring");
    width_ = width;
    height_ = height;
    const auto frame = index_++;
    if (codes.empty()) complete_ = false;
    if (!tagged_ || codes.empty()) {
        last_source_.clear();
        last_render_.clear();
        return;
    }
    std::vector<double> plane(light.size());
    for (std::size_t i = 0; i < plane.size(); ++i)
        plane[i] = weighted_[0][codes[3*i]] + weighted_[1][codes[3*i+1]] + weighted_[2][codes[3*i+2]];
    auto source = exposure_cells(plane, height, width);
    for (std::size_t i = 0; i < plane.size(); ++i) plane[i] = double(light[i]) * (unit_nits / kDiffuseWhite.v);
    auto render = exposure_cells(plane, height, width);
    if (!cut && !last_source_.empty()) {
        const double g = std::abs((average(render) - average(last_render_)) -
                                  (average(source) - average(last_source_)));
        if (g > max_) {
            max_ = g;
            max_frame_ = frame;
        }
        global_.push_back(g);
        last_pair_ = frame;
        for (std::size_t i = 0; i < render.size(); ++i)
            last_render_[i] = std::abs((render[i] - last_render_[i]) - (source[i] - last_source_[i]));
        local_.push_back(average(last_render_));
    }
    last_source_.swap(source);
    last_render_.swap(render);
}

std::optional<std::pair<double, double>> RelativeExposure::last_change() const {
    if (global_.empty() || index_ == 0 || last_pair_ != index_ - 1) return std::nullopt;
    return std::pair{global_.back(), local_.back()};
}

ExposureReport RelativeExposure::report() const {
    ExposureReport r;
    r.comparisons = global_.size();
    if (!complete_ || global_.empty()) return r;
    const double p95 = percentile95(global_);
    r.mean = round6(average(global_));
    r.p95 = round6(p95);
    r.maximum = round6(max_);
    r.max_frame = max_frame_;
    r.local_p95 = round6(percentile95(local_));
    r.local_maximum = round6(*std::max_element(local_.begin(), local_.end()));
    r.verdict = p95 > .10 ? ExposureVerdict::Review : ExposureVerdict::Pass;
    return r;
}

namespace {
int reflect101(int pos, int size) {
    if (size == 1) return 0;
    while (pos < 0 || pos >= size)
        pos = pos < 0 ? -pos : size - 2 - (pos - size);
    return pos;
}

std::vector<float> gaussian_weights(int sigma) {
    const int radius = 4 * sigma;
    std::vector<double> weights(2 * radius + 1);
    double sum = 0.;
    for (int i = -radius; i <= radius; ++i) {
        const double w = std::exp(-double(i*i) / (2. * sigma * sigma));
        weights[i + radius] = w;
        sum += w;
    }
    std::vector<float> kernel;
    for (double v : weights) kernel.push_back(float(v / sum));
    return kernel;
}
}  // namespace

std::vector<float> structure_blur(std::span<const float> plane, int width, int height, int sigma) {
    if (width <= 0 || height <= 0 || std::size_t(width) * height != plane.size() ||
        (sigma != 2 && sigma != 8))
        throw std::invalid_argument("structure_blur: invalid shape or scale");
    const auto k = gaussian_weights(sigma);
    const int r = 4 * sigma;
    const auto w = std::size_t(width);
    std::vector<float> tmp(plane.size()), padded(w + 2*r);
    for (int row = 0; row < height; ++row) {
        const auto* src = plane.data() + row*w;
        auto* dst = tmp.data() + row*w;
        if (width == 1) {
            *dst = *src;
            continue;
        }
        std::copy_n(src, w, padded.data() + r);
        for (int i = 0; i < r; ++i) {
            padded[i] = src[reflect101(i-r, width)];
            padded[w+r+i] = src[reflect101(width+i, width)];
        }
        // The pinned float path accumulates horizontal taps from left to right.
        for (std::size_t j = 0; j < k.size(); ++j)
            for (std::size_t x = 0; x < w; ++x) dst[x] += k[j] * padded[x+j];
    }
    if (height == 1) return tmp;
    std::vector<float> out(plane.size());
    for (int row = 0; row < height; ++row) {
        auto* dst = out.data() + row*w;
        const auto* center = tmp.data() + row*w;
        for (std::size_t x = 0; x < w; ++x) dst[x] = center[x] * k[r];
        // Vertical filtering adds symmetric row pairs, center first.
        for (int j = 1; j <= r; ++j) {
            const auto* a = tmp.data() + reflect101(row-j, height)*w;
            const auto* b = tmp.data() + reflect101(row+j, height)*w;
            for (std::size_t x = 0; x < w; ++x) dst[x] += (a[x] + b[x]) * k[r+j];
        }
    }
    return out;
}

namespace {
// Separable binary dilation. Outside the image there are no exclusions.
void expand_mask(std::vector<std::uint8_t>& mask, int w, int h) {
    constexpr int radius = 6;
    std::vector<std::uint8_t> row_mask(mask.size());
    for (int y = 0; y < h; ++y) {
        const auto offset = std::size_t(y)*w;
        int last = -2*radius - 1;
        for (int x = -radius; x < w; ++x) {
            if (x+radius < w && mask[offset + (x+radius)]) last = x+radius;
            if (x >= 0) row_mask[offset+x] = last >= x-radius;
        }
    }
    std::vector<int> last(w, -2*radius - 1);
    for (int y = -radius; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            if (y+radius < h && row_mask[std::size_t(y+radius)*w+x]) last[x] = y+radius;
            if (y >= 0) mask[std::size_t(y)*w+x] = last[x] >= y-radius;
        }
    }
}

std::vector<std::uint8_t> texture_mask(int w, int h, std::span<const float> y,
                                      std::span<const std::uint8_t> rgb, std::span<const float> luma) {
    std::vector<std::uint8_t> mask(y.size());
    std::vector<float> square(y.size());
    for (std::size_t i = 0; i < y.size(); ++i) {
        const int top = std::max({rgb[3*i], rgb[3*i+1], rgb[3*i+2]});
        mask[i] = top < 16 || top > 249 || y[i] <= 0;
        square[i] = luma[i] * luma[i];
    }
    expand_mask(mask, w, h);
    const auto mean = structure_blur(luma, w, h, 2);
    const auto second = structure_blur(square, w, h, 2);
    for (std::size_t i = 0; i < y.size(); ++i)
        mask[i] = !mask[i] && std::sqrt(std::max(0.f, second[i] - mean[i]*mean[i])) >= 2.f;
    return mask;
}

struct Curve {
    std::vector<double> x, y;
    double map(double value) const {
        const auto last = x.size()-1;
        if (value < x[0]) return y[0] + (value-x[0])*(y[1]-y[0])/(x[1]-x[0]);
        if (value > x[last])
            return y[last] + (value-x[last])*(y[last]-y[last-1])/(x[last]-x[last-1]);
        const auto hi = std::size_t(std::lower_bound(x.begin(), x.end(), value) - x.begin());
        if (x[hi] == value) return y[hi];
        const double slope = (y[hi]-y[hi-1])/(x[hi]-x[hi-1]);
        return y[hi-1] + slope*(value-x[hi-1]);
    }
};

Curve fit_curve(int w, int h, std::span<const float> source, std::span<const float> output,
                std::span<const std::uint8_t> keep) {
    const auto x = structure_blur(source, w, h, 8);
    const auto y = structure_blur(output, w, h, 8);
    double lo = x.front(), hi = lo;
    bool found = false;
    for (std::size_t i = 0; i < keep.size(); ++i) {
        if (!keep[i]) continue;
        lo = found ? std::min(lo, double(x[i])) : x[i];
        hi = found ? std::max(hi, double(x[i])) : x[i];
        found = true;
    }
    if (hi-lo < 1.e-9) return {};
    std::array<double, 64> sx{}, sy{};
    std::array<std::size_t, 64> count{};
    for (std::size_t i = 0; i < keep.size(); ++i) {
        if (!keep[i]) continue;
        const int bin = std::clamp(int((x[i]-lo)/(hi-lo)*64.), 0, 63);
        ++count[bin];
        sx[bin] += x[i];
        sy[bin] += y[i];
    }
    Curve curve;
    for (std::size_t i = 0; i < count.size(); ++i) {
        if (count[i] < 16) continue;
        curve.x.push_back(sx[i] / double(count[i]));
        curve.y.push_back(sy[i] / double(count[i]));
    }
    return curve;
}

std::vector<double> residuals(int w, int h, std::span<const float> image,
                              std::span<const std::uint8_t> keep, std::size_t count) {
    const auto blurred = structure_blur(image, w, h, 2);
    std::vector<double> result;
    result.reserve(count);
    for (std::size_t i = 0; i < keep.size(); ++i)
        if (keep[i]) result.push_back(double(image[i] - blurred[i]));
    return result;
}

double product_mean(std::span<const double> x, std::span<const double> y, std::vector<double>& scratch) {
    for (std::size_t i = 0; i < x.size(); ++i) scratch[i] = x[i]*y[i];
    return average(scratch);
}

double median(std::vector<double> values) {
    std::sort(values.begin(), values.end());
    return .5 * (values[(values.size()-1)/2] + values[values.size()/2]);
}
}  // namespace

StructureMeter::StructureMeter(std::string_view transfer, std::string_view primaries)
    : tagged_(source_weights(transfer, primaries, weighted_)), rec2020_(primaries == "rec2020") {
    if (transfer.empty() != primaries.empty())
        throw std::invalid_argument("StructureMeter: supply both source tags or neither");
}

StructureFrame StructureMeter::add(std::size_t index, int w, int h, std::span<const float> y,
                                   std::span<const std::uint8_t> rgb) {
    if (w <= 0 || h <= 0 || std::size_t(w)*h != y.size() || (!rgb.empty() && rgb.size() != 3*y.size()) ||
        !std::all_of(y.begin(), y.end(), [](float v) { return std::isfinite(v); }))
        throw std::invalid_argument("StructureMeter: invalid frame shape or nonfinite light");
    if (rgb.empty()) return {};
    std::vector<float> source(y.size());
    for (std::size_t i = 0; i < y.size(); ++i) {
        const float r = rgb[3*i], g = rgb[3*i+1], b = rgb[3*i+2];
        source[i] = rec2020_ ? (r*.2627f + g*.6780f) + b*.0593f : (r*.2126f + g*.7152f) + b*.0722f;
    }
    const auto keep = texture_mask(w, h, y, rgb, source);
    const auto count = std::size_t(std::count(keep.begin(), keep.end(), 1));
    StructureFrame result{count, std::nullopt, std::nullopt};
    if (count < 1000) return result;
    auto source_log = [&](std::size_t i) {
        const double light = weighted_[0][rgb[3*i]] + weighted_[1][rgb[3*i+1]] + weighted_[2][rgb[3*i+2]];
        return std::log2(std::max(light, 1.e-12));
    };
    std::vector<float> out(y.size());
    for (std::size_t i = 0; i < y.size(); ++i) {
        if (tagged_) source[i] = float(source_log(i));
        out[i] = std::log2(std::max(y[i], 1.e-12f));
    }
    const auto curve = fit_curve(w, h, source, out, keep);
    if (curve.x.size() < 2) return result;
    // The fit uses float32 blurred levels, but evaluation uses the unrounded log source.
    for (std::size_t i = 0; i < y.size(); ++i)
        source[i] = float(curve.map(tagged_ ? source_log(i) : double(source[i])));
    auto ho = residuals(w, h, out, keep, count);
    auto hr = residuals(w, h, source, keep, count);
    std::vector<double> scratch(count);
    const double er = std::sqrt(product_mean(hr, hr, scratch));
    const double eo = std::sqrt(product_mean(ho, ho, scratch));
    if (!(er > 0 && eo > 0)) return result;
    const double mo = average(ho), mr = average(hr);
    for (std::size_t i = 0; i < count; ++i) {
        ho[i] -= mo;
        hr[i] -= mr;
    }
    const double so = std::sqrt(product_mean(ho, ho, scratch));
    const double sr = std::sqrt(product_mean(hr, hr, scratch));
    if (!(so > 0 && sr > 0)) return result;
    const double ratio = eo / er;
    const double corr = product_mean(ho, hr, scratch) / (so * sr);
    samples_.push_back({index, count, ratio, corr});
    result.detail_ratio = round6(ratio);
    result.correlation = round6(corr);
    return result;
}

StructureReport StructureMeter::report() const {
    StructureReport r;
    r.uses_transfer = tagged_;
    r.frames_measured = samples_.size();
    if (samples_.empty()) return r;
    std::vector<double> ratios, correlations;
    double pixels = 0.;
    for (const auto& sample : samples_) {
        ratios.push_back(sample.ratio);
        correlations.push_back(sample.corr);
        pixels += double(sample.pixels);
    }
    const auto lo = std::min_element(ratios.begin(), ratios.end());
    const auto hi = std::max_element(ratios.begin(), ratios.end());
    const auto least = std::min_element(correlations.begin(), correlations.end());
    r.ratio_min_frame = samples_[std::size_t(lo-ratios.begin())].index;
    r.correlation_min_frame = samples_[std::size_t(least-correlations.begin())].index;
    r.pixels_mean = round6(pixels / double(samples_.size()));
    r.ratio_min = round6(*lo);
    r.ratio_median = round6(median(ratios));
    r.ratio_max = round6(*hi);
    r.correlation_min = round6(*least);
    r.correlation_median = round6(median(correlations));
    r.lost = *lo < .85 ? StructureVerdict::Review : StructureVerdict::Pass;
    r.added = *hi > 1.25 ? StructureVerdict::Review : StructureVerdict::Pass;
    r.correlation = *least < .90 ? StructureVerdict::Review : StructureVerdict::Pass;
    return r;
}

}  // namespace rudra::qa
