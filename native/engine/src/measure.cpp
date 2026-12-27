#include "rudra/engine/measure.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>

#include "rudra/core/baseline.hpp"
#include "rudra/core/view.hpp"

namespace rudra {

FrameMetrics FrameMeasure::frame_metrics() const {
    const ViewerMetrics& m = measured.metrics;
    FrameMetrics f;
    f.maxcll = m.maxcll;
    f.maxfall = m.maxfall;
    f.peak_nits = m.peak_nits;
    f.p99_nits = m.p99_nits;
    f.median_nits = m.median_nits;
    f.above_diffuse_white_pct = m.above_diffuse_white_pct;
    f.above_1000_nits_pct = m.above_1000_nits_pct;
    f.headroom_highlight_stops = m.headroom_highlight_stops;
    f.headroom_shadow_stops = m.headroom_shadow_stops;
    f.departure_rms_stops = m.departure_rms_stops;
    f.highlight_mask_pct = m.highlight_mask_pct;
    f.shadow_mask_pct = m.shadow_mask_pct;
    f.compose_ms = compose_ms;
    return f;
}

std::optional<ProbeInput> FrameMeasure::probe_at(double fx, double fy) const {
    const int x = int(std::floor(fx)), y = int(std::floor(fy));
    if (x < 0 || y < 0 || x >= width || y >= height) return std::nullopt;
    const Probe p = probe_pixel(model, baseline, x, y);
    ProbeInput in;
    in.x = x;
    in.y = y;
    in.model_nits = p.model.nits;
    in.baseline_nits = p.baseline.nits;
    const std::size_t i = std::size_t(y) * std::size_t(width) + std::size_t(x);
    if (sdr8.size() >= (i + 1) * 3) in.sdr = std::array<int, 3>{sdr8[i * 3], sdr8[i * 3 + 1], sdr8[i * 3 + 2]};
    if (i < highlight.size()) in.hi_mask = highlight[i];
    if (i < shadow.size()) in.sh_mask = shadow[i];
    return in;
}

FrameMeasure measure_frame(const SdrImage& sdr, const Fields& fields, const FrameScalars& scalars,
                           const ModelConstants& model, const CompositeParams& params,
                           const NetworkLinearImage* baseline, double anchor_knee, bool include_scopes) {
    const auto t0 = std::chrono::steady_clock::now();
    FrameMeasure out;
    out.width = sdr.width();
    out.height = sdr.height();
    const std::size_t n = std::size_t(out.width) * std::size_t(out.height);
    out.baseline = baseline ? *baseline
                            : corrected_baseline(sdr, model.corpus_ev, baseline_curve_params(scalars, params, model.corpus_ev),
                                                 shoulder_hue_keep_of(params));
    std::vector<float> grade_gain;
    out.model = composite(sdr, fields, scalars, model, params, &grade_gain);
    out.anchor_knee = anchor_knee;
    // The hold of the picture before its grade: the master anchors, then grades.
    out.anchor_hold = anchor_hold(out.model, sdr, anchor_knee, 0.04, &grade_gain, anchor_target_knots(params),
                                  shoulder_hue_keep_of(params));
    out.range = range_stats(sdr_light_rgba(&sdr, anchor_target_knots(params), shoulder_hue_keep_of(params)), out.model, &out.baseline);
    out.highlight.assign(fields.highlight.plane(0), fields.highlight.plane(0) + n);
    out.shadow.assign(fields.shadow.plane(0), fields.shadow.plane(0) + n);
    out.sdr8.resize(n * 3);
    for (std::size_t i = 0; i < n; ++i)
        for (int c = 0; c < 3; ++c) {
            const float v = sdr.buffer().plane(c)[i];
            out.sdr8[i * 3 + std::size_t(c)] = std::uint8_t(std::lround(std::clamp(v, 0.0f, 1.0f) * 255.0f));
        }
    out.coverage = mask_coverage(out.highlight, out.shadow, out.sdr8);
    const SampleGrid grid = sample_grid(out.width, out.height);
    const PlanarBuffer model_sample = take_sample(out.model.buffer(), grid);
    const PlanarBuffer base_sample = take_sample(out.baseline.buffer(), grid);
    out.measured = measure_view(model_sample, base_sample, grid, out.highlight, out.shadow, out.coverage,
                                reduce_ladder(out.model.buffer()), reduce_ladder(out.baseline.buffer()), n, include_scopes);
    if (include_scopes) out.vector_rgba = vectorscope(model_sample);
    out.compare = compare_stats(out.model, out.baseline);
    out.support = support_stats(out.model, out.baseline, sdr);
    out.compose_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    return out;
}

FrameMeasure measure_headroom(const NetworkLinearImage& model, const NetworkLinearImage& baseline) {
    const auto t0 = std::chrono::steady_clock::now();
    FrameMeasure out;
    // The sample grid is built from the model's size and indexes both buffers:
    // an empty or mismatched pair is never sampled (an empty measure instead).
    if (model.width() <= 0 || model.height() <= 0 ||
        baseline.width() != model.width() || baseline.height() != model.height())
        return out;
    out.width = model.width();
    out.height = model.height();
    const std::size_t n = std::size_t(out.width) * std::size_t(out.height);
    out.model = model;
    out.baseline = baseline;
    out.highlight.assign(n, 0.0f);
    out.shadow.assign(n, 0.0f);
    const SampleGrid grid = sample_grid(out.width, out.height);
    const PlanarBuffer model_sample = take_sample(out.model.buffer(), grid);
    const PlanarBuffer base_sample = take_sample(out.baseline.buffer(), grid);
    out.measured = measure_view(model_sample, base_sample, grid, out.highlight, out.shadow, out.coverage,
                                reduce_ladder(out.model.buffer()), reduce_ladder(out.baseline.buffer()), n);
    out.vector_rgba = vectorscope(model_sample);
    out.compare = compare_stats(out.model, out.baseline);
    out.compose_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    return out;
}

}  // namespace rudra

namespace rudra {
FrameMeasure measure_headroom(const NetworkLinearImage& model, const NetworkLinearImage& baseline, const SdrImage* sdr) {
    FrameMeasure out = measure_headroom(model, baseline);
    if (sdr && sdr->width() == model.width() && sdr->height() == model.height()) {
        out.range = range_stats(sdr_light_rgba(sdr), model, &baseline);
        // 1.2.6 (readiness report, checklist item 2): the SDR's codes and "Clipped in source" too.
        // They were left empty here, so the learned route always read 0.00 % clipped (09V: 4.04 %).
        const std::size_t n = std::size_t(out.width) * std::size_t(out.height);
        out.sdr8.resize(n * 3);
        for (std::size_t i = 0; i < n; ++i)
            for (int c = 0; c < 3; ++c)
                out.sdr8[i * 3 + std::size_t(c)] =
                    std::uint8_t(std::lround(std::clamp(sdr->buffer().plane(c)[i], 0.0f, 1.0f) * 255.0f));
        out.coverage = mask_coverage(out.highlight, out.shadow, out.sdr8);
    }
    return out;
}
}  // namespace rudra
