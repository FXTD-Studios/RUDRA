#include "rudra/core/qa_report.hpp"

#include "qa_config.hpp"
#include "parallel.hpp"
#include "rudra/core/gamut.hpp"
#include "rudra/core/metadata.hpp"
#include "rudra/core/numeric.hpp"
#include "rudra/core/qa_metrics.hpp"

#include <nlohmann/json.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <set>
#include <sstream>
#include <stdexcept>

namespace rudra::qa {
namespace {
using J = nlohmann::ordered_json;
constexpr std::array bands{"shadows", "midtones", "highlights", "clipped"};
constexpr std::array classes{"preserved", "follows", "reconstructed", "estimated", "generated"};
constexpr std::array spaces{"rec709", "p3d65", "rec2020", "ap0"};
constexpr std::array invalid_names{"nan", "inf", "negative_luminance", "negative_stored", "outside_ap0"};

const J& config() {
    static const auto cfg = [] {
        auto raw = J::parse(kQaConfig);
        // Compiled kernels implement one reference profile. Never emit a report claiming
        // the limits of a different profile if the embedded config changes.
        const J fixed = {{"flicker_still_p95_max_stops", .1}, {"temporal_min_pixels", 1000},
                         {"clip_code", 250}, {"still_codes_clipped", 2}, {"still_codes_other", 0},
                         {"band_lower_codes", {{"shadows", 1}, {"midtones", 64}, {"highlights", 192}, {"clipped", 250}}},
                         {"temporal_analysis_width", 960}, {"relative_exposure_p95_review_stops", .1},
                         {"structure_sigma_px", 2.}, {"structure_code_range", {16, 249}},
                         {"structure_texture_min_codes", 2.}, {"structure_min_pixels", 1000},
                         {"detail_ratio_review_min", .85}, {"detail_ratio_review_max", 1.25},
                         {"correlation_review_min", .9}};
        for (auto it = fixed.begin(); it != fixed.end(); ++it)
            if (raw.at(it.key()).at("value") != it.value())
                throw std::invalid_argument("Unsupported compiled QA profile for " + it.key());
        return raw;
    }();
    return cfg;
}
const J& limit(const char* key) { return config().at(key).at("value"); }
double number(const char* key) { return limit(key).get<double>(); }

Primaries primaries(const std::string& s) {
    if (s == "rec2020") return Primaries::Rec2020;
    if (s == "rec709") return Primaries::Rec709;
    if (s == "p3d65") return Primaries::P3D65;
    if (s == "ap0") return Primaries::Ap0;
    if (s == "ap1") return Primaries::Ap1;
    throw std::invalid_argument("Unsupported QA primaries");
}

template<class T> J optional(const std::optional<T>& x) { return x ? J(*x) : J(nullptr); }
J tag(const std::string& s) { return s.empty() ? J(nullptr) : J(s); }

// Convert only at the report boundary. Decisions and extrema use unrounded measurements.
pyjson::Value serialize(const J& x) {
    if (x.is_null()) return nullptr;
    if (x.is_boolean()) return x.get<bool>();
    if (x.is_number_integer()) return x.get<std::int64_t>();
    if (x.is_number_float()) {
        const auto v = round6(x.get<double>());
        return v ? pyjson::Value(*v) : pyjson::Value(nullptr);
    }
    if (x.is_string()) return x.get<std::string>();
    if (x.is_array()) {
        pyjson::List values;
        for (const auto& v : x) values.push_back(serialize(v));
        return values;
    }
    pyjson::Dict fields;
    for (auto i = x.begin(); i != x.end(); ++i) fields.emplace_back(i.key(), serialize(i.value()));
    return fields;
}

struct Decisions {
    J checks = J::array(), absent = J::array();
    std::string verdict = "PASS";
    bool complete = true;

    void check(const std::string& id, J value, J threshold, std::string status, const char* key = nullptr) {
        std::string reason;
        if (key) {
            const auto& cfg = config().at(key);
            reason = cfg.value("reason", "") + " (source: " + cfg.value("source", "unstated") + ")";
        }
        checks.push_back({{"id", id}, {"section", "measured"}, {"value", value}, {"limit", threshold},
                          {"verdict", status}, {"reason", reason}});
        if (status == "FAIL" || (status == "REVIEW" && verdict == "PASS")) verdict = status;
        if (status == "NOT_MEASURED") complete = false;
    }
    void missing(const std::string& what, const std::string& kind, const std::string& why) {
        absent.push_back({{"what", what}, {"kind", kind}, {"why", why}});
    }
};

using Counts = std::array<std::int64_t, 5>;
J shares(const Counts& counts, double n) {
    J result = J::object();
    for (std::size_t i = 0; i < counts.size(); ++i) result[classes[i]] = double(counts[i])/n;
    return result;
}

bool outside(const Mat3& m, const float* rgb, float tol) {
    float low = 0.f, high = 0.f;
    for (const auto& row : m) {
        const float v = (float(row[0])*rgb[0] + float(row[1])*rgb[1]) + float(row[2])*rgb[2];
        low = std::min(low, v);
        high = std::max(high, std::abs(v));
    }
    return low < -tol * high;
}

struct FrameLight {
    FrameStats stats;
    std::vector<float> y;
    explicit FrameLight(int h, int w) : y(std::size_t(h)*w) {}
};

std::string markdown(const J& report);
}  // namespace

struct ReportMeter::Impl {
    ReportOptions opt;
    Primaries space;
    std::array<Mat3, 4> matrices;
    Mat3 to2020;
    StillBands still;
    RelativeExposure relative;
    StructureMeter structure;
    int width = 0, height = 0;
    bool have_source = true, continuous = false;
    std::set<int> numbers;
    std::vector<int> sizes, cuts;
    std::vector<FrameStats> stats;
    StaticMetadata running{};
    J frames = J::array(), mismatches = J::array();
    std::size_t mismatch_count = 0;
    Counts class_total{};
    std::int64_t class_pixels = 0, conf_pixels = 0, recon_frames = 0;
    double conf_sum = 0., recon_sum = 0.;

    explicit Impl(ReportOptions options) : opt(std::move(options)), space(primaries(opt.primaries)),
        to2020(rgb_to_rgb_matrix(space, Primaries::Rec2020)),
        relative(opt.source_transfer, opt.source_primaries), structure(opt.source_transfer, opt.source_primaries) {
        if (!(opt.unit_nits > 0 && std::isfinite(opt.unit_nits)) ||
            (opt.referred != "scene" && opt.referred != "display") ||
            (opt.mastering_peak_nits && !(*opt.mastering_peak_nits > 0 && std::isfinite(*opt.mastering_peak_nits))))
            throw std::invalid_argument("Invalid QA encoding or mastering peak");
        for (std::size_t i = 0; i < spaces.size(); ++i)
            matrices[i] = rgb_to_rgb_matrix(space, primaries(spaces[i]));
    }

    FrameLight measure(const ReportFrame& input, J& rec) const;
    void provenance(const ReportFrame& input, J& rec);
    J temporal(Decisions& d, bool source) const;
    J detail(Decisions& d, bool source) const;
    J assemble(const Declaration& declared, bool canonical) const;
};

ReportMeter::ReportMeter(ReportOptions options) : impl_(std::make_unique<Impl>(std::move(options))) {}
std::optional<StaticMetadata> ReportMeter::running_light() const {
    if (impl_->stats.empty()) return std::nullopt;
    return impl_->running;
}
ReportMeter::~ReportMeter() = default;

FrameLight ReportMeter::Impl::measure(const ReportFrame& f, J& rec) const {
    FrameLight result(f.height, f.width);
    const auto n = result.y.size();
    const float tol = float(number("gamut_tolerance"));
    const float floor = float(number("gamut_floor_white")*203./opt.unit_nits);
    struct Partial {
        Counts invalid{};
        std::array<std::size_t, 3> out{};
        std::array<std::size_t, kLogHistBins> hist{};
        std::size_t at_peak = 0;
        double low = std::numeric_limits<double>::infinity(), high = 0.;
        bool overflow = false;
    };
    std::vector<float> maxrgb(n);
    std::vector<double> maxima(n);
    const int workers = rudra::detail::worker_count(n, 65536);
    std::vector<Partial> parts(static_cast<std::size_t>(workers));
    rudra::detail::parallel_chunks(n, workers, [&](int worker, std::size_t first, std::size_t last) {
        Partial part;
        for (std::size_t i = first; i < last; ++i) {
            float rgb[3], linear[3];
            float big = 0;
            for (int c = 0; c < 3; ++c) {
                const float v = f.rgb[3*i+c];
                part.invalid[0] += std::isnan(v);
                part.invalid[1] += std::isinf(v);
                rgb[c] = std::isfinite(v) ? v : 0.f;
                part.invalid[3] += rgb[c] < 0;
                big = std::max(big, std::abs(rgb[c]));
                maxrgb[i] = std::max(maxrgb[i], rgb[c]);
                const float nit = rgb[c]*float(opt.unit_nits);
                if (!std::isfinite(nit) || double(nit) > std::numeric_limits<int>::max())
                    part.overflow = true;
            }
            for (int c = 0; c < 3; ++c) {
                const auto& m = to2020[c];
                linear[c] = space == Primaries::Rec2020 ? rgb[c] :
                    float(m[0]*rgb[0] + m[1]*rgb[1] + m[2]*rgb[2]);
            }
            const float y = (linear[0]*.2627f + linear[1]*.6780f) + linear[2]*.0593f;
            result.y[i] = y;
            part.invalid[2] += y < -tol*big;
            part.invalid[4] += outside(matrices[3], rgb, tol);
            if (y > floor)
                for (std::size_t g = 0; g < part.out.size(); ++g) part.out[g] += outside(matrices[g], rgb, tol);
            if (opt.mastering_peak_nits && maxrgb[i]*float(opt.unit_nits) >= float(*opt.mastering_peak_nits)) ++part.at_peak;
            if (part.overflow) break;
            const double m = maxima[i] = maxrgb[i]*float(opt.unit_nits);
            part.low = std::min(part.low, m);
            part.high = std::max(part.high, m);
            const double l = std::log2(std::max(m, 1e-4));
            if (l >= kLogHistLo && l <= kLogHistHi) {
                constexpr double step = (kLogHistHi - kLogHistLo)/kLogHistBins;
                const auto bin = std::min(int((l-kLogHistLo)/step), kLogHistBins-1);
                ++part.hist[std::size_t(bin)];
            }
        }
        parts[std::size_t(worker)] = part;
    });
    Counts invalid{};
    std::array<std::size_t, 3> out{};
    std::size_t at_peak = 0;
    auto& st = result.stats;
    st.index = int(frames.size());
    st.min_nits = std::numeric_limits<double>::infinity();
    for (const auto& part : parts) {
        if (part.overflow) throw std::overflow_error("QA light exceeds metadata range");
        for (std::size_t k = 0; k < invalid.size(); ++k) invalid[k] += part.invalid[k];
        for (std::size_t k = 0; k < out.size(); ++k) out[k] += part.out[k];
        for (std::size_t k = 0; k < part.hist.size(); ++k) st.log_hist[k] += double(part.hist[k]);
        at_peak += part.at_peak;
        st.min_nits = std::min(st.min_nits, part.low);
        st.max_nits = std::max(st.max_nits, part.high);
    }
    for (auto& count : st.log_hist) count /= double(n);
    // Preserve NumPy summation order before partitioning. QA needs only p99.98.
    st.avg_nits = np_mean(maxima);
    const double rank = (kStatPercentiles.back()/100.)*double(n-1);
    const auto lo = std::size_t(rank);
    auto it = maxima.begin() + std::ptrdiff_t(lo);
    std::nth_element(maxima.begin(), it, maxima.end());
    const double a = *it, b = lo+1 < n ? *std::min_element(it+1, maxima.end()) : a;
    const double t = rank-double(lo);
    st.percentiles_nits.back() = t >= .5 ? b-(b-a)*(1.-t) : a+(b-a)*t;
    J inv = J::object();
    for (std::size_t k = 0; k < invalid.size(); ++k) inv[invalid_names[k]] = invalid[k];
    rec["invalid"] = inv;
    rec["maxrgb_nits"] = {{"min", st.min_nits}, {"avg", st.avg_nits}, {"max", st.max_nits},
                          {"p99_98", st.percentiles_nits.back()}};
    const double peak = *std::max_element(maxrgb.begin(), maxrgb.end());
    const float edge = float(peak*(1.-number("plateau_rel")));
    rec["plateau_share"] = peak*opt.unit_nits > 203. ?
        double(std::count_if(maxrgb.begin(), maxrgb.end(), [=](float v) { return v >= edge; }))/double(n) : 0.;
    if (opt.mastering_peak_nits) rec["at_peak_share"] = double(at_peak)/double(n);
    J gamut = J::object();
    for (std::size_t g = 0; g < out.size(); ++g) gamut[spaces[g]] = double(out[g])/double(n);
    rec["outside_share"] = gamut;
    return result;
}

void ReportMeter::Impl::provenance(const ReportFrame& f, J& rec) {
    if (!f.pixel_class.empty()) {
        Counts counts{};
        for (auto cls : f.pixel_class) ++counts[std::min<std::size_t>(cls, 4)];
        for (std::size_t i = 0; i < counts.size(); ++i) class_total[i] += counts[i];
        class_pixels += std::int64_t(f.pixel_class.size());
        rec["class_share"] = shares(counts, double(f.pixel_class.size()));
    }
    if (!f.confidence.empty()) {
        std::vector<double> changed;
        for (std::size_t i = 0; i < f.confidence.size(); ++i)
            if (f.pixel_class.empty() ? f.confidence[i] < 1.f : f.pixel_class[i] >= 2)
                changed.push_back(f.confidence[i]);
        conf_sum += np_pairwise_sum(changed);
        conf_pixels += std::int64_t(changed.size());
    }
    if (!f.reconstructed.empty()) {
        const auto count = std::count_if(f.reconstructed.begin(), f.reconstructed.end(), [](float v) { return v > 0; });
        const double share = double(count)/double(f.reconstructed.size());
        rec["reconstructed_share"] = share;
        recon_sum += share;
        ++recon_frames;
    }
}

void ReportMeter::add(const ReportFrame& f) {
    auto& m = *impl_;
    const auto n = std::size_t(f.width)*f.height;
    if (f.width <= 0 || f.height <= 0 || n > std::numeric_limits<std::size_t>::max()/3 ||
        f.rgb.size() != 3*n || (!f.pixel_class.empty() && f.pixel_class.size() != n) ||
        (!f.confidence.empty() && f.confidence.size() != n) ||
        (!f.reconstructed.empty() && f.reconstructed.size() != n))
        throw std::invalid_argument("Invalid QA frame or side plane dimensions");
    const int index = int(m.frames.size());
    J rec = {{"index", index}, {"frame_number", optional(f.number)}};
    if (index && (m.width != f.width || m.height != f.height)) {
        rec["size_mismatch"] = {f.height, f.width};
        m.sizes.push_back(index);
        m.still.skip_size_mismatch();
        m.relative.skip_size_mismatch();
        m.continuous = false;
    } else {
        auto light = m.measure(f, rec);
        m.width = f.width;
        m.height = f.height;
        m.stats.push_back(light.stats);
        const auto levels = maxcll_maxfall(std::span(m.stats).last(1));
        m.running.maxcll = std::max(m.running.maxcll, levels.maxcll);
        m.running.maxfall = std::max(m.running.maxfall, levels.maxfall);
        const auto& given = m.opt.cuts;
        const bool cut = !index || (given ? std::find(given->begin(), given->end(), index) != given->end() :
            m.continuous && detect_shots(std::span(m.stats).last(2), number("cut_threshold")).size() > 1);
        if (cut) m.cuts.push_back(index);
        rec["cut"] = cut;
        m.continuous = true;
        auto codes = f.codes;
        if (f.source_mismatch || (!codes.empty() && codes.size() != 3*n)) {
            if (++m.mismatch_count <= 100) m.mismatches.push_back(index);
            codes = {};
        }
        if (codes.empty()) {
            m.have_source = false;
        } else {
            const int threshold = limit("clip_code").get<int>();
            std::size_t clipped = 0;
            for (std::size_t i = 0; i < n; ++i)
                clipped += std::max({codes[3*i], codes[3*i+1], codes[3*i+2]}) >= threshold;
            rec["source_clipped_share"] = double(clipped)/double(n);
        }
        m.still.add(m.width, m.height, light.y, codes, cut);
        if (const auto delta = m.still.exposure_change()) rec["exposure_change"] = *delta;
        m.relative.add(m.width, m.height, light.y, codes, cut, m.opt.unit_nits);
        if (const auto delta = m.relative.last_change()) {
            rec["relative_exposure_flicker"] = delta->first;
            rec["relative_exposure_flicker_local"] = delta->second;
        }
        const auto detail = m.structure.add(index, m.width, m.height, light.y, codes);
        if (detail.pixels) rec["structure_pixels"] = *detail.pixels;
        if (detail.detail_ratio) {
            rec["detail_ratio"] = *detail.detail_ratio;
            rec["structure_correlation"] = *detail.correlation;
        }
        m.provenance(f, rec);
    }
    if (f.number) m.numbers.insert(*f.number);
    m.frames.push_back(std::move(rec));
}

J ReportMeter::Impl::temporal(Decisions& d, bool source) const {
    const auto exp = still.output_exposure();
    J size = J::array();
    if (width) size = {still.analysis_height(), still.analysis_width()};
    J t = {{"analysis_size", size},
           {"analysis_note", width > still.analysis_width() ?
               "light area-averaged to the flicker gate's width before the temporal measures" : "at the render's own size"},
           {"cuts", {{"from", opt.cuts ? "given" : "detected"}, {"frames", cuts}}},
           {"exposure_change", {{"p95", optional(exp.p95)}, {"max", optional(exp.maximum)},
              {"comparisons", exp.comparisons}, {"note", "output only; includes legitimate scene change, so it is not gated"}}}};
    J flicker = J::object();
    constexpr auto key = "flicker_still_p95_max_stops";
    for (std::size_t i = 0; i < bands.size(); ++i) {
        const auto b = still.report(i);
        flicker[bands[i]] = {{"p50", optional(b.p50)}, {"p95", optional(b.p95)},
                             {"max", optional(b.maximum)}, {"pixels", b.pixels}};
        const auto id = std::string("temporal.still_p95.") + bands[i];
        if (!source) {
            d.check(id, nullptr, limit(key), "NOT_MEASURED", key);
            d.missing(id, "missing_input", mismatch_count ?
                "source frames do not match the render (" + std::to_string(mismatch_count) + " frames)" :
                "no source frames (or not one for every frame)");
        } else if (b.verdict == StillVerdict::NotMeasured) {
            d.check(id, optional(b.p95), limit(key), "NOT_MEASURED", "temporal_min_pixels");
            d.missing(id, "too_few_pixels", std::to_string(b.pixels) + " still-pixel comparisons, under " +
                      limit("temporal_min_pixels").dump());
        } else {
            d.check(id, optional(b.p95), limit(key), b.verdict == StillVerdict::Pass ? "PASS" : "FAIL", key);
        }
    }
    t["still_pixel_flicker"] = flicker;
    const auto e = relative.report();
    J rel = {{"basis", "rudra/video.py exposure_cells: log2 of a 36 x 64 area thumbnail, 1.0 = diffuse white"},
             {"source_transfer", tag(opt.source_transfer)}, {"source_primaries", tag(opt.source_primaries)},
             {"comparisons", e.comparisons}};
    constexpr auto id = "temporal.source_relative_exposure";
    constexpr auto evkey = "relative_exposure_p95_review_stops";
    if (e.verdict == ExposureVerdict::NotMeasured) {
        d.check(id, nullptr, limit(evkey), "NOT_MEASURED", evkey);
        if (!source || opt.source_transfer.empty())
            d.missing(id, "missing_input", !source ? "no source frames" :
                "the source's transfer and primaries were not given (the meter does not assume them)");
        else d.missing(id, "too_few_pixels", "no two frames of one shot to compare");
    } else {
        rel["p95"] = *e.p95;
        rel["max"] = *e.maximum;
        rel["mean"] = *e.mean;
        rel["max_frame"] = *e.max_frame;
        rel["local_p95"] = *e.local_p95;
        rel["local_max"] = *e.local_maximum;
        d.check(id, *e.p95, limit(evkey), e.verdict == ExposureVerdict::Review ? "REVIEW" : "PASS", evkey);
    }
    t["source_relative_exposure"] = rel;
    return t;
}

J ReportMeter::Impl::detail(Decisions& d, bool source) const {
    const auto s = structure.report();
    J st = {{"basis", s.uses_transfer ? "the source's log2 luminance through its transfer" :
            "the source's luma code, an approximation (no transfer given: the curve's bend and colour detail move the ratio by up to about 0.1)"},
            {"sigma_px", limit("structure_sigma_px")}, {"frames_measured", s.frames_measured},
            {"note", "the render's own tone curve is fitted from the source first, so a curve, an exposure or a fade changes nothing here; a ratio under 1 is detail lost (or noise cleaned), over 1 detail added"}};
    if (!s.frames_measured) {
        for (auto id : {"structure.detail_lost", "structure.detail_added", "structure.correlation"})
            d.check(id, nullptr, nullptr, "NOT_MEASURED");
        if (!source) d.missing("structure", "missing_input", "no source frames");
        else d.missing("structure", "too_few_pixels", "no frame had " + limit("structure_min_pixels").dump() +
                        " textured pixels the source neither clips nor crushes");
    } else {
        st["detail_ratio"] = {{"min", *s.ratio_min}, {"median", *s.ratio_median}, {"max", *s.ratio_max},
                              {"min_frame", *s.ratio_min_frame}};
        st["correlation"] = {{"min", *s.correlation_min}, {"median", *s.correlation_median},
                             {"min_frame", *s.correlation_min_frame}};
        st["pixels_mean"] = *s.pixels_mean;
        auto check = [&](const char* id, double value, const char* k, StructureVerdict status) {
            d.check(id, value, limit(k), status == StructureVerdict::Review ? "REVIEW" : "PASS", k);
        };
        check("structure.detail_lost", *s.ratio_min, "detail_ratio_review_min", s.lost);
        check("structure.detail_added", *s.ratio_max, "detail_ratio_review_max", s.added);
        check("structure.correlation", *s.correlation_min, "correlation_review_min", s.correlation);
    }
    return st;
}

J ReportMeter::Impl::assemble(const Declaration& declared, bool canonical) const {
    Decisions d;
    J missing = J::array();
    std::int64_t missing_count = 0;
    if (!numbers.empty()) {
        std::int64_t next = *numbers.begin();
        for (int v : numbers) {
            missing_count += v-next;
            while (next < v && missing.size() < 1000) missing.push_back(next++);
            next = std::int64_t(v)+1;
        }
    }
    J integrity = {{"frames", frames.size()}, {"missing_frames", missing}, {"missing_count", missing_count},
                   {"size_mismatch_frames", sizes}, {"numbered", !numbers.empty()}};
    d.check("integrity.missing_frames", missing_count, 0, missing_count ? "FAIL" : "PASS");
    d.check("integrity.size_mismatch", sizes.size(), 0, sizes.empty() ? "PASS" : "FAIL");

    J totals = J::object(), affected = J::object(), plateau_frames = J::array();
    for (auto key : invalid_names) {
        totals[key] = 0;
        affected[key] = J::array();
    }
    double plateau = 0, at_peak = 0;
    std::array<std::vector<double>, 3> shares_by_space;
    std::vector<double> clipped;
    for (const auto& f : frames) {
        if (!f.contains("invalid")) continue;
        for (auto key : invalid_names) {
            const auto count = f.at("invalid").at(key).get<std::int64_t>();
            totals[key] = totals[key].get<std::int64_t>() + count;
            if (count && affected[key].size() < 100) affected[key].push_back(f.at("index"));
        }
        const double share = f.at("plateau_share").get<double>();
        plateau = std::max(plateau, share);
        if (share*100 > number("plateau_review_pct") && plateau_frames.size() < 100)
            plateau_frames.push_back(f.at("index"));
        at_peak = std::max(at_peak, f.value("at_peak_share", 0.));
        for (std::size_t g = 0; g < 3; ++g)
            shares_by_space[g].push_back(f.at("outside_share").at(spaces[g]).get<double>());
        if (f.contains("source_clipped_share")) clipped.push_back(f.at("source_clipped_share").get<double>());
    }
    constexpr std::array invalid_limits{"nan_max", "inf_max", "negative_max"};
    for (std::size_t i = 0; i < 3; ++i) {
        const auto key = invalid_limits[i];
        const auto& count = totals.at(invalid_names[i]);
        d.check(std::string("invalid.") + invalid_names[i], count, limit(key),
                count > limit(key) ? "FAIL" : "PASS", key);
    }

    J luminance = {{"referred", opt.referred}};
    if (!stats.empty()) {
        const auto meta = maxcll_maxfall(stats);
        double p99 = 0.;
        const auto* brightest = &stats.front();
        for (const auto& frame : stats) {
            p99 = std::max(p99, frame.percentiles_nits.back());
            if (frame.max_nits > brightest->max_nits) brightest = &frame;
        }
        const double ratio = meta.maxcll / std::max(p99, 203.);
        luminance["maxcll"] = meta.maxcll;
        luminance["maxfall"] = meta.maxfall;
        luminance["max_p99_98_nits"] = p99;
        luminance["peak_frame"] = brightest->index;
        luminance["speck_ratio"] = ratio;
        const bool speck = ratio > number("speck_ratio") && meta.maxcll > number("speck_min_nits");
        d.check("luminance.maxcll_speck", ratio, limit("speck_ratio"), speck ? "REVIEW" : "PASS", "speck_ratio");
    }
    J clipping = {{"plateau_share_max", stats.empty() ? J(nullptr) : J(plateau)},
                  {"plateau_frames_over_limit", plateau_frames}};
    if (opt.mastering_peak_nits) {
        clipping["at_peak_share_max"] = stats.empty() ? J(nullptr) : J(at_peak);
        clipping["mastering_peak_nits"] = *opt.mastering_peak_nits;
    }
    d.check("clipping.plateau", plateau*100, limit("plateau_review_pct"),
            plateau*100 > number("plateau_review_pct") ? "REVIEW" : "PASS", "plateau_review_pct");

    J gamut = J::object();
    double p3 = 0.;
    for (std::size_t i = 0; i < 3; ++i) {
        const auto& values = shares_by_space[i];
        const auto name = std::string("outside_") + spaces[i];
        const double worst = values.empty() ? 0. : *std::max_element(values.begin(), values.end())*100;
        gamut[name+"_max_pct"] = values.empty() ? J(nullptr) : J(worst);
        gamut[name+"_mean_pct"] = values.empty() ? J(nullptr) : J(np_mean(values)*100);
        if (i == 1) p3 = worst;
    }
    d.check("gamut.outside_p3d65", p3, limit("outside_p3d65_review_pct"),
            p3 > number("outside_p3d65_review_pct") ? "REVIEW" : "PASS", "outside_p3d65_review_pct");

    const bool present = have_source && !stats.empty();
    J source = {{"present", present}};
    if (present) {
        source["clipped_share_mean"] = np_mean(clipped);
        source["clip_code"] = limit("clip_code");
    }
    if (mismatch_count) source["mismatched_frames"] = mismatches;
    const auto time = temporal(d, present);
    J metadata = J::object();
    auto compare = [&](const std::string& key, std::optional<double> value) {
        if (!value || stats.empty()) return;
        const int measured = luminance.at(key).get<int>();
        J pair = {{"declared", *value}, {"measured", measured}};
        if (!declared.referred.empty() && declared.referred != opt.referred) {
            pair["comparable"] = false;
            pair["why"] = "declared " + declared.referred + "-referred, render " + opt.referred + "-referred";
        } else {
            const double tol = std::max(number("metadata_tol_nits"),
                number("metadata_tol_rel")*std::max(std::abs(double(measured)), std::abs(double(*value))));
            const double diff = std::abs(double(*value)-measured);
            pair["difference"] = diff;
            pair["tolerance"] = tol;
            pair["comparable"] = true;
            d.check("metadata."+key, diff, tol, diff > tol ? "FAIL" : "PASS", "metadata_tol_rel");
        }
        metadata[key] = pair;
    };
    compare("maxcll", declared.maxcll);
    compare("maxfall", declared.maxfall);

    J estimated = {{"note", "rudra.confidence is a constraint score (how tightly the SDR pins the value), not a calibrated probability"}};
    J inferred = {{"wording", {{"estimated", "extrapolated where the SDR held no information"},
                               {"generated", "generated: plausible, not recovered"}}}};
    if (class_pixels) {
        const auto dist = shares(class_total, double(class_pixels));
        inferred["class_share"] = dist;
        inferred["estimated_share"] = dist.at("estimated");
        inferred["generated_share"] = dist.at("generated");
        inferred["share"] = dist.at("estimated").get<double>() + dist.at("generated").get<double>();
    } else d.missing("inferred.class_share", "missing_input", "no pixel class plane (rudra.class)");
    if (conf_pixels) {
        estimated["mean_confidence_changed"] = conf_sum/double(conf_pixels);
        estimated["changed_pixels"] = conf_pixels;
    } else d.missing("estimated.mean_confidence_changed", "missing_input", "no confidence plane (rudra.confidence)");
    if (recon_frames) inferred["reconstructed_mask_share_mean"] = recon_sum/double(recon_frames);
    const auto structure_section = detail(d, present);
    d.missing("motion_consistency", "not_in_v1", "needs the motion module; planned with the temporal engine");

    J tool = {{"name", canonical ? "canonical" : "rudra-native"}, {"rudra_version", canonical ? J(nullptr) : J(kQaVersion)},
              {"config_sha256", kQaConfigHash}};
    J encoding = {{"primaries", opt.primaries}, {"unit_nits", opt.unit_nits}, {"referred", opt.referred}};
    J render = {{"frames", frames.size()}, {"width", width}, {"height", height}, {"encoding", encoding}};
    if (!opt.render_path.empty()) {
        render["path"] = opt.render_path;
        render["first_file"] = opt.first_file;
        render["last_file"] = opt.last_file;
    }
    J measured = {{"integrity", integrity}, {"invalid", {{"totals", totals}, {"frames", affected}}},
                  {"luminance", luminance}, {"clipping", clipping}, {"gamut", gamut}, {"temporal", time},
                  {"structure", structure_section}, {"metadata", metadata}};
    return {{"schema", "rudra.hdr_qa"}, {"version", 2}, {"tool", tool}, {"render", render},
            {"source", source}, {"measured", measured}, {"estimated", estimated}, {"inferred", inferred},
            {"checks", d.checks}, {"not_measured", d.absent}, {"verdict", d.verdict},
            {"complete", d.complete}, {"frames", frames}};
}

namespace {
std::string markdown(const J& r) {
    const auto& render = r.at("render");
    const auto& enc = render.at("encoding");
    const auto& light = r.at("measured").at("luminance");
    const auto& time = r.at("measured").at("temporal");
    std::ostringstream out;
    out << "# HDR QA report\n\n**" << r.at("verdict").get<std::string>() << "**";
    if (!r.at("complete").get<bool>()) out << " · Incomplete measurement coverage";
    out << "\n\n" << render.at("frames") << " frames, " << render.at("width") << " x " << render.at("height")
        << ", " << enc.at("primaries").get<std::string>() << ", " << enc.at("referred").get<std::string>()
        << "-referred, " << enc.at("unit_nits") << " nits per unit.\n\n";
    if (render.contains("measurement_stage")) {
        out << (render.at("measurement_stage") == "saved_exr"
                    ? "Measured the saved EXR."
                    : "Measured linear frames before target encoding. Codec and decoded movie quality were not checked.")
            << "\n\nOutput SHA-256 " << render.at("sha256").get<std::string>() << "\n\n";
    }
    if (light.contains("maxcll"))
        out << "MaxCLL " << light.at("maxcll") << " nits, MaxFALL " << light.at("maxfall")
            << " nits. Peak at frame " << light.at("peak_frame") << ".\n\n";
    if (enc.at("referred") == "scene")
        out << "Scene light levels require a display transform before delivery.\n\n";
    const auto& m = r.at("measured");
    const auto& integrity = m.at("integrity");
    out << "## Source and integrity\n\n";
    if (r.at("source").at("present").get<bool>())
        out << "Mean source clipping " << r.at("source").at("clipped_share_mean").get<double>() * 100
            << "% at code " << r.at("source").at("clip_code") << " or higher.\n\n";
    else out << "Source frames are missing or incomplete.\n\n";
    out << "Frame indices start at zero. Shot starts " << time.at("cuts").at("frames") << ".\n\n";
    if (integrity.at("missing_count") != 0)
        out << "Missing numbers " << integrity.at("missing_frames") << " (up to 1,000 shown).\n\n";
    if (!integrity.at("size_mismatch_frames").empty())
        out << "Frame size changed at " << integrity.at("size_mismatch_frames") << ".\n\n";
    for (const auto& item : m.at("invalid").at("frames").items())
        if (!item.value().empty()) out << "- `" << item.key() << "` on frames " << item.value() << "\n";
    out << "\n";
    out << "## Checks\n\n| Check | Result | Value | Limit |\n|---|---|---:|---:|\n";
    for (const auto& c : r.at("checks"))
        out << "| " << c.at("id").get<std::string>() << " | " << c.at("verdict").get<std::string>() << " | "
            << (c.at("value").is_null() ? "-" : c.at("value").dump()) << " | "
            << (c.at("limit").is_null() ? "-" : c.at("limit").dump()) << " |\n";
    out << "\n## Coverage\n\n";
    for (const auto& gap : r.at("not_measured"))
        out << "- **" << gap.at("what").get<std::string>() << "** — " << gap.at("why").get<std::string>() << "\n";
    out << "\n## Still pixels\n\n"
           "p50 and p95 use the upper edge of each 0.001-stop histogram bin. "
           "They can slightly exceed the measured maximum.\n\n"
           "| Band | Comparisons | p50 stops | p95 stops | Maximum stops |\n"
           "|---|---:|---:|---:|---:|\n";
    for (auto band : bands) {
        const auto& b = time.at("still_pixel_flicker").at(band);
        out << "| " << band << " | " << b.at("pixels");
        for (auto key : {"p50", "p95", "max"}) out << " | " << (b.at(key).is_null() ? "-" : b.at(key).dump());
        out << " |\n";
    }
    out << "\n## Exposure and detail\n\n";
    const auto& exp = time.at("exposure_change");
    if (exp.at("comparisons") != 0)
        out << "Output change p95 " << exp.at("p95") << " stop across " << exp.at("comparisons")
            << " comparisons. This includes changes in the scene.\n\n";
    const auto& rel = time.at("source_relative_exposure");
    if (rel.contains("p95"))
        out << "Source-relative change p95 " << rel.at("p95") << " stop. Maximum " << rel.at("max")
            << " stop at frame " << rel.at("max_frame") << ". Local p95 " << rel.at("local_p95") << " stop.\n\n";
    const auto& st = m.at("structure");
    if (st.contains("detail_ratio")) {
        const auto& ratio = st.at("detail_ratio");
        const auto& corr = st.at("correlation");
        out << "Measured " << st.at("frames_measured") << " frames. Median detail ratio "
            << ratio.at("median") << ", minimum " << ratio.at("min") << " at frame " << ratio.at("min_frame")
            << ". Minimum correlation " << corr.at("min") << " at frame " << corr.at("min_frame") << ".\n\n";
        if (rel.at("source_transfer").is_null()) out << "Detail uses approximate source code luma.\n\n";
    }
    out << "## Gamut and clipping\n\n";
    if (light.contains("maxcll")) {
        for (const auto* space : {"rec709", "p3d65", "rec2020"})
            out << "- Outside " << space << " in the worst frame "
                << m.at("gamut").at(std::string("outside_")+space+"_max_pct") << "%\n";
        const auto& clip = m.at("clipping");
        out << "- Largest plateau " << 100*clip.at("plateau_share_max").get<double>() << "%\n";
        if (clip.contains("mastering_peak_nits"))
            out << "- Largest share at or above " << clip.at("mastering_peak_nits") << " nits "
                << 100*clip.at("at_peak_share_max").get<double>() << "%\n";
    }
    if (!m.at("metadata").empty()) {
        out << "\n## Declared metadata\n\n";
        for (const auto& item : m.at("metadata").items()) {
            const auto& v = item.value();
            out << "- " << item.key() << " declared " << v.at("declared") << ", measured " << v.at("measured");
            if (v.at("comparable").get<bool>())
                out << ", difference " << v.at("difference") << " nits, tolerance " << v.at("tolerance") << " nits";
            else out << ". Comparison unavailable (" << v.at("why").get<std::string>() << ")";
            out << ".\n";
        }
    }
    out << "\n## Provenance\n\n";
    const auto& inf = r.at("inferred");
    if (inf.contains("class_share"))
        out << "Estimated share " << inf.at("estimated_share") << ", generated share " << inf.at("generated_share")
            << ". Generated detail is plausible synthesis.\n\n";
    else out << "Pixel classes were unavailable.\n\n";
    if (r.at("estimated").contains("mean_confidence_changed"))
        out << "Mean confidence on changed pixels " << r.at("estimated").at("mean_confidence_changed")
            << ". This measures source constraints.\n\n";
    out << "Schema " << r.at("schema").get<std::string>() << " v" << r.at("version")
        << " · Config `" << r.at("tool").at("config_sha256").get<std::string>() << "`\n";
    return out.str();
}
}  // namespace

Report ReportMeter::report(const Declaration& declared, bool canonical, const RenderEvidence& evidence) const {
    if ((!declared.referred.empty() && declared.referred != "scene" && declared.referred != "display") ||
        !std::isfinite(declared.maxcll.value_or(0)) || !std::isfinite(declared.maxfall.value_or(0)) ||
        declared.maxcll.value_or(0) < 0 || declared.maxfall.value_or(0) < 0)
        throw std::invalid_argument("Invalid declared QA metadata");
    auto data = impl_->assemble(declared, canonical);
    if (!evidence.stage.empty()) {
        auto& render = data.at("render");
        render["path"] = evidence.path;
        render["sha256"] = evidence.sha256;
        render["measurement_stage"] = evidence.stage;
    }
    const auto json = pyjson::dumps(serialize(data), 1) + "\n";
    data.erase("frames");
    const auto summary = J::parse(pyjson::dumps(serialize(data)));
    return {json, markdown(summary), data.at("verdict").get<std::string>(), data.at("complete").get<bool>()};
}

}  // namespace rudra::qa
