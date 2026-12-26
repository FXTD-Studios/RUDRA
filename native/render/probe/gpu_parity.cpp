// rudra-gpu-parity: day 8 of NATIVE_ARCHITECTURE.md section 12. The composite
// shader on this machine's GPU against the C++ reference (composite.cpp), on
// the composite goldens tools/emit_composite_golden.py writes.
//
//   rudra-gpu-parity [--api d3d12|d3d11|metal|vulkan|gl] [--golden DIR] [--report FILE] [--bench]
//
// --bench also times one composite pass at 1080p and 4K into the viewer's
// RGBA16F target (GPU timestamps where the backend has them), for the budget
// table in NATIVE_ARCHITECTURE.md 6.6. Budgets: 4 ms at 1080p, 12 ms at 4K,
// composite and view together; this times the composite.
//
// Every case runs twice: into an RGBA32F target, held to the C++ fp32 result
// (atol 1e-6, rtol 2e-4, network units), and into RGBA16F, the viewer's
// format, held to 2 half-float ulp of the C++ result rounded to half.
//
// Then the display pass (docs/view.spec.md section 2, Phase 2 step 4): seven
// views of each frame's default composite and its baseline, into an RGBA8
// target, held to core/view.cpp within 1 code.
//
// Then the static hold while playing (shaders/hold.frag, 11 Oct 2026): a
// short shot (probe/hold_sequence.hpp) held on the GPU, frame by frame,
// against ShadowSmoother::hold_pixels, within the composite's fp32 bound.
// Exit 0 when every case passes.

#include <QCommandLineParser>
#include <QFile>
#include <QFloat16>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTextStream>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <map>
#include <utility>

#include <nlohmann/json.hpp>

#include "rudra/core/baseline.hpp"
#include "rudra/core/calibration.hpp"
#include "rudra/core/composite.hpp"
#include "rudra/core/masks.hpp"
#include "rudra/core/view.hpp"
#include "rudra/platform/npy.hpp"
#include "rudra/render/gpu_composite.hpp"
#include "hold_sequence.hpp"

using namespace rudra;
namespace fs = std::filesystem;

namespace {

// Roadmap 3.3: a painted highlights mask, one soft stroke across the frame.
std::shared_ptr<const rudra::MaskSet> painted_mask(const rudra::SdrImage& sdr) {
    auto set = std::make_shared<rudra::MaskSet>();
    set->width = sdr.width();
    set->height = sdr.height();
    auto plane = rudra::empty_plane(sdr.width(), sdr.height());
    rudra::Brush brush;
    brush.size_px = std::max(8.0, sdr.width() * 0.3);
    brush.softness = 0.6;
    brush.flow = 0.8;
    rudra::paint_stroke(*plane, sdr.width(), sdr.height(), sdr.width() * 0.2, sdr.height() * 0.3, sdr.width() * 0.8,
                        sdr.height() * 0.7, brush);
    set->planes[0] = std::move(plane);
    return set;
}

}  // namespace

namespace {

constexpr double kAtol = 1e-6, kRtol = 2e-4;
constexpr int kMaxHalfUlp = 2;

PlanarBuffer load(const fs::path& dir, const nlohmann::json& e) {
    auto a = read_npy(dir / e.at("file").get<std::string>());
    if (!a) return {};
    return PlanarBuffer(int(a->shape[0]), int(a->shape[1]), int(a->shape[2]), std::move(a->data));
}

// Distance in representable halves, with +0 and -0 equal.
int half_ulp(float got, float want) {
    auto key = [](float v) {
        const qfloat16 h(v);
        std::uint16_t b;
        std::memcpy(&b, &h, 2);
        return (b & 0x8000) ? -int(b & 0x7fff) : int(b);
    };
    return std::abs(key(got) - key(want));
}

struct Row {
    std::string label;
    double f32_abs = 0.0, f32_excess = -1.0, py_abs = 0.0;
    int f16_ulp = 0;
    bool ok() const { return f32_excess <= 0.0 && f16_ulp <= kMaxHalfUlp; }
};

}  // namespace

int main(int argc, char** argv) {
    QGuiApplication app(argc, argv);
    QCommandLineParser cli;
    cli.setApplicationDescription("RUDRA day 8: GPU composite vs the C++ reference");
    cli.addHelpOption();
    QCommandLineOption api_opt("api", "d3d12, d3d11, metal, vulkan, gl or auto", "api", "auto");
    QCommandLineOption golden_opt("golden", "composite golden folder", "dir", RUDRA_COMPOSITE_GOLDEN_DIR);
    QCommandLineOption report_opt("report", "write a JSON report here", "file");
    QCommandLineOption bench_opt("bench", "also time the composite at 1080p and 4K");
    // Roadmap 3.3: the control-latency gate. A slider move is one composite +
    // display pass; with --budget, each timed pass must be within the budget
    // file's "control_latency" row for this --machine, api, pass and size, or
    // the probe fails as it does on a parity miss.
    QCommandLineOption budget_opt("budget", "native/bench/latency_budgets.json: fail a timed pass over its control_latency budget", "file");
    QCommandLineOption machine_opt("machine", "the budget file's machine label (e.g. rtx4080s-win)", "label");
    // 7 Dec 2026 (row 53): --api d3d12 stopped inside the NVIDIA driver before it printed anything. --trace says each
    // step on stderr, flushed, before it runs and each case's result after it, so the last line is where it stopped;
    // --skip leaves out cases by name and --only keeps only those (the reductions and the static hold always run).
    QCommandLineOption trace_opt("trace", "say each step on stderr before it runs (the last line is where a crash was)");
    QCommandLineOption skip_opt("skip", "leave out every case whose name contains this text", "text");
    QCommandLineOption only_opt("only", "run only the cases whose name contains this text (and the reductions and the hold)", "text");
    QCommandLineOption no_ts_opt("no-timestamps", "make the device without GPU timestamps, as the app's viewer does");
    // 9 Dec 2026 (row 69): on Direct3D 12 the run stopped in the NVIDIA driver once it had made every check (158),
    // at the static hold; any four checks fewer and it finished. Each check makes its own textures, bindings and
    // pipeline, so the hold and the timings now get a device of their own (--one-device keeps the old way, to
    // look for what fills up), and --debug-layer turns on Direct3D's debug layer for that search.
    QCommandLineOption one_device_opt("one-device", "run the static hold and the timings on the same device as the checks");
    QCommandLineOption debug_layer_opt("debug-layer", "Direct3D's debug layer (D3D12, D3D11; needs Windows' Graphics Tools)");
    cli.addOptions({api_opt, golden_opt, report_opt, bench_opt, budget_opt, machine_opt, trace_opt, skip_opt, only_opt, no_ts_opt,
                    one_device_opt, debug_layer_opt});
    cli.process(app);
    const bool tracing = cli.isSet(trace_opt);
    const QString skip = cli.value(skip_opt), only = cli.value(only_opt);
    auto trace = [tracing](const std::string& what) {
        if (!tracing) return;
        std::fprintf(stderr, "rudra-gpu-parity: %s\n", what.c_str());
        std::fflush(stderr);
    };
    auto skipped = [&skip, &only](const std::string& label) {
        const QString l = QString::fromStdString(label);
        return (!skip.isEmpty() && l.contains(skip)) || (!only.isEmpty() && !l.contains(only));
    };
    auto verdict = [](bool ok, const std::string& what) { return std::string(ok ? "  pass " : "  FAIL ") + what; };
    auto num = [](double v) { return QString::number(v, 'e', 2).toStdString(); };

    const QString a = cli.value(api_opt).toLower();
    const GpuApi api = a == "d3d12" ? GpuApi::D3D12 : a == "d3d11" ? GpuApi::D3D11 : a == "metal" ? GpuApi::Metal
                     : a == "vulkan" ? GpuApi::Vulkan : a == "gl" ? GpuApi::OpenGL : GpuApi::Auto;
    QTextStream out(stdout);
    trace("creating the GPU compositor (" + a.toStdString() + (cli.isSet(no_ts_opt) ? ", no timestamps)" : ")"));
    auto gpu = GpuCompositor::create(api, !cli.isSet(no_ts_opt), cli.isSet(debug_layer_opt));
    if (!gpu) {
        out << "rudra-gpu-parity: " << QString::fromStdString(gpu.error().message) << " "
            << QString::fromStdString(gpu.error().detail) << "\n";
        return 2;
    }
    const auto info = (*gpu)->info();
    trace("created: " + info.backend + " on " + info.device);

    const fs::path dir = cli.value(golden_opt).toStdString();
    std::ifstream in(dir / "index.json");
    if (!in) {
        out << "rudra-gpu-parity: no goldens at " << QString::fromStdString(dir.string()) << "\n";
        return 2;
    }
    const nlohmann::json idx = nlohmann::json::parse(in);
    const auto& mj = idx.at("model");
    const ModelConstants model{mj.at("log_scale").get<float>(), mj.at("max_hdr").get<float>(),
                               mj.at("corpus_ev").get<float>()};

    std::vector<Row> rows;
    for (const auto& [name, f] : idx.at("frames").items()) {
        const SdrImage sdr(load(dir, f.at("sdr")));
        const Fields fields{load(dir, f.at("residual")), load(dir, f.at("highlight")), load(dir, f.at("shadow"))};
        FrameScalars sc;
        sc.shadow_weight = f.at("shadow_weight").get<float>();
        sc.curve_params = f.at("curve_params").get<std::vector<float>>();

        std::vector<std::pair<std::string, CompositeParams>> cases;
        std::vector<PlanarBuffer> python;
        for (const auto& c : f.at("composites")) {
            CompositeParams p;
            const auto m = c.at("mode").get<std::string>();
            p.mode = m == "highlights" ? RecoveryMode::Highlights : m == "shadows" ? RecoveryMode::Shadows
                   : m == "off" ? RecoveryMode::Off : RecoveryMode::All;
            p.strength = c.at("strength").get<float>();
            p.preserve_outside = c.at("preserve").get<bool>();
            cases.emplace_back(name + " " + m + " s" + std::to_string(int(std::lround(p.strength * 100))) +
                               (p.preserve_outside ? " preserve" : ""), p);
            python.push_back(load(dir, c.at("expected")));
        }
        CompositeParams graded;
        for (const auto& b : f.at("master").at("bands"))
            graded.regions.push_back({b.at("low_nits").get<double>(), b.at("high_nits").get<double>(), b.at("ev").get<double>()});
        cases.emplace_back(name + " region EV", graded);
        python.emplace_back();
        // 13 Oct 2026: the master exposure, alone and before the bands (frame.z in the shader).
        {
            CompositeParams e;
            e.exposure_ev = 1.25;
            e.source = SourceCurve::Bt1886;
            cases.emplace_back(name + " exposure +1.25", e);
            python.emplace_back();
            CompositeParams ge = graded;
            ge.exposure_ev = -0.75;
            cases.emplace_back(name + " exposure -0.75 region EV", ge);
            python.emplace_back();
        }
        // Roadmap 3.1: the source curve rides the CurveHead's path with one knot
        // per code; the shader's 72-vec4 buffer and curveLog2 must read it as
        // the CPU does. Three curves, on top of the frame's own head.
        // 7 Dec 2026: the BT.1886 shoulder (the default since 1.3.3), whose baseline keeps its hue (row 21b, the
        // shader's hueKept), read both ways.
        for (SourceCurve s : {SourceCurve::Hable, SourceCurve::CameraLog, SourceCurve::Bt1886, SourceCurve::Bt1886Shoulder}) {
            CompositeParams p;
            p.source = s;
            cases.emplace_back(name + " source " + std::string(source_curve_id(s)), p);
            python.emplace_back();
        }
        {
            CompositeParams p;
            p.source = SourceCurve::Bt1886Shoulder;
            p.own_codes = true;
            cases.emplace_back(name + " source bt1886_shoulder own codes", p);
            python.emplace_back();
        }
        // Roadmap 3.2: three anchors over the filmic curve, the same knot path.
        {
            CompositeParams p;
            p.source = SourceCurve::Hable;
            p.calibration = {{8, 0.3}, {118, 18.0}, {235, 400.0}};
            cases.emplace_back(name + " calibrated hable", p);
            python.emplace_back();
        }
        // Roadmap 3.3: a painted mask on the highlights band (a soft stroke
        // across the frame) gating a three-band grade; the shader samples the
        // RGBA8 mask texture where the CPU reads the plane.
        {
            CompositeParams p = graded;
            p.masks = painted_mask(sdr);
            cases.emplace_back(name + " masked region EV", p);
            python.emplace_back();
        }
        // Roadmap 3.4: a reference fit over the filmic curve, a target at
        // every code (the frame's own baseline +0.4 stops with a lifted
        // shoulder), the same knot path again.
        {
            CompositeParams p;
            p.source = SourceCurve::Hable;
            ReferenceFit fit;
            fit.file = "parity.exr";
            fit.samples_per_code.assign(std::size_t(kSourceCurveKnots), 64);
            for (int c = 0; c < kSourceCurveKnots; ++c) {
                const double t = std::clamp((c - 180.0) / 75.0, 0.0, 1.0);
                const double lift = 0.4 + 0.35 * t * t * (3.0 - 2.0 * t);
                fit.target_log2_nits.push_back(float(std::log2(std::max(source_code_nits(SourceCurve::Hable, c, model.corpus_ev), 1e-6)) + lift));
            }
            fit.codes_seen = kSourceCurveKnots;
            fit.samples = 64LL * kSourceCurveKnots;
            p.reference = std::move(fit);
            cases.emplace_back(name + " reference hable", p);
            python.emplace_back();
        }

        for (std::size_t k = 0; k < cases.size(); ++k) {
            const auto& [label, p] = cases[k];
            if (skipped(label)) continue;
            trace("composite " + label);
            const auto ref = composite(sdr, fields, sc, model, p);
            auto g32 = (*gpu)->composite(sdr, fields, sc, model, p, GpuPrecision::Fp32);
            auto g16 = (*gpu)->composite(sdr, fields, sc, model, p, GpuPrecision::Fp16);
            if (!g32 || !g16) {
                out << "rudra-gpu-parity: " << QString::fromStdString((!g32 ? g32.error() : g16.error()).message) << "\n";
                return 2;
            }
            Row r;
            r.label = label;
            const auto want = ref.buffer().span();
            const auto got32 = g32->span(), got16 = g16->span();
            for (std::size_t i = 0; i < want.size(); ++i) {
                const double d = std::abs(double(got32[i]) - double(want[i]));
                r.f32_abs = std::max(r.f32_abs, d);
                r.f32_excess = std::max(r.f32_excess, d - (kAtol + kRtol * std::abs(double(want[i]))));
                r.f16_ulp = std::max(r.f16_ulp, half_ulp(got16[i], want[i]));
                if (!python[k].empty())
                    r.py_abs = std::max(r.py_abs, std::abs(double(got32[i]) - double(python[k].span()[i])));
            }
            rows.push_back(r);
            trace(verdict(r.ok(), label + " fp32 max|d| " + num(r.f32_abs) + " fp16 ulp " + std::to_string(r.f16_ulp)));
        }
    }

    // The display pass on each frame's default composite and baseline.
    struct ViewRow {
        std::string label;
        int max_code = 0;
        std::size_t off = 0;
        bool ok() const { return max_code <= 1; }
    };
    std::vector<ViewRow> vrows;
    const std::vector<std::pair<std::string, ViewParams>> views = {
        {"image 203", view_params(ViewMode::Image, 203.0)},
        {"image 1000", view_params(ViewMode::Image, 1000.0)},
        {"baseline", view_params(ViewMode::Image, 203.0, ViewSource::Baseline)},
        {"false colour", view_params(ViewMode::FalseColour, 203.0)},
        {"difference", view_params(ViewMode::Difference, 203.0, ViewSource::Model, -1.0, 0.0012, 2000.0)},
        {"wipe 0.37", view_params(ViewMode::Image, 406.0, ViewSource::Model, 0.37, 0.02)},
        {"wipe false colour", view_params(ViewMode::FalseColour, 203.0, ViewSource::Model, 0.61, 0.02)},
        {"changes 203", [] { auto v = view_params(ViewMode::Image, 203.0); v.show_changes = true; return v; }()},
        {"invented 203", view_params(ViewMode::Invented, 203.0)},
        {"invented wipe 1000", view_params(ViewMode::Invented, 1000.0, ViewSource::Model, 0.37, 0.02)},
        {"changes wipe 1000", [] {
             auto v = view_params(ViewMode::Image, 1000.0, ViewSource::Model, 0.37, 0.02);
             v.show_changes = true;
             return v;
         }()},
        // Revision 6 (1 Nov 2026): the viewer exposure and gamma, the Sdr
        // source, the A | B wipe, both zebras and the Range layer.
        {"view -2 EV gamma 2.2", [] {
             auto v = view_params(ViewMode::Image, 203.0);
             v.view_ev = -2.0;
             v.view_gamma = 2.2;
             return v;
         }()},
        {"sdr source -1 EV", [] {
             auto v = view_params(ViewMode::Image, 203.0, ViewSource::Sdr);
             v.view_ev = -1.0;
             return v;
         }()},
        {"wipe sdr | model -3 EV zebras", [] {
             auto v = view_params(ViewMode::Image, 203.0, ViewSource::Model, 0.5, 0.02);
             v.wipe_left = ViewSource::Sdr;
             v.view_ev = -3.0;
             v.clamp_zebra = v.clip_zebra = true;
             return v;
         }()},
        {"zebras 203", [] {
             auto v = view_params(ViewMode::Image, 203.0);
             v.clamp_zebra = v.clip_zebra = true;
             return v;
         }()},
        {"range", view_params(ViewMode::Range, 203.0)},
        {"range wipe sdr | model", [] {
             auto v = view_params(ViewMode::Range, 203.0, ViewSource::Model, 0.5, 0.02);
             v.wipe_left = ViewSource::Sdr;
             return v;
         }()},
    };
    for (const auto& [name, f] : idx.at("frames").items()) {
        const SdrImage sdr(load(dir, f.at("sdr")));
        const Fields fields{load(dir, f.at("residual")), load(dir, f.at("highlight")), load(dir, f.at("shadow"))};
        FrameScalars sc;
        sc.shadow_weight = f.at("shadow_weight").get<float>();
        sc.curve_params = f.at("curve_params").get<std::vector<float>>();
        const auto m = composite(sdr, fields, sc, model, CompositeParams{});
        const auto b = corrected_baseline(sdr, model.corpus_ev, sc.curve_params);
        // Roadmap 3.3: the anchor live on the picture, with this frame's hold,
        // on its own and across a wipe (the baseline side stays unanchored).
        std::vector<std::pair<std::string, ViewParams>> frame_views = views;
        {
            auto v = view_params(ViewMode::Image, 1000.0);
            v.anchor = true;
            v.anchor_knee = 0.9;
            v.anchor_hold = anchor_hold(m, sdr, 0.9);
            frame_views.emplace_back("anchored 1000", v);
            auto w = view_params(ViewMode::Image, 406.0, ViewSource::Model, 0.37, 0.02);
            w.anchor = true;
            w.anchor_knee = 0.8;
            w.anchor_hold = anchor_hold(m, sdr, 0.8);
            frame_views.emplace_back("anchored wipe knee 0.8", w);
            // 13 Oct 2026: the anchor's target follows the Source picker (BT.1886, the default).
            auto k = view_params(ViewMode::Image, 1000.0);
            k.anchor = true;
            k.anchor_knee = 0.9;
            CompositeParams bt;
            bt.source = SourceCurve::Bt1886;
            k.anchor_knots = anchor_target_knots(bt);
            k.anchor_hold = anchor_hold(m, sdr, 0.9, 0.04, nullptr, k.anchor_knots);
            frame_views.emplace_back("anchored BT.1886 1000", k);
            // 1.5.2: the default Source, whose target keeps the SDR's hue.
            CompositeParams sh;
            sh.source = SourceCurve::Bt1886Shoulder;
            sh.own_codes = true;
            k.anchor_knots = anchor_target_knots(sh);
            k.anchor_hue = shoulder_hue_keep_of(sh);
            k.anchor_hold = anchor_hold(m, sdr, 0.9, 0.04, nullptr, k.anchor_knots, k.anchor_hue);
            frame_views.emplace_back("anchored BT.1886 shoulder 1000", k);
            // Roadmap 3.3: the mask being painted, tinted over the picture.
            auto t = view_params(ViewMode::Image, 1000.0);
            t.paint_band = 0;
            t.masks = painted_mask(sdr);
            frame_views.emplace_back("painted mask tint", t);
        }
        for (const auto& [vname, vp] : frame_views) {
            if (skipped(name + " " + vname)) continue;
            trace("view " + name + " " + vname);
            const Rgb8Image want = render_view_rgb8(m, b, vp, &sdr);
            auto got = (*gpu)->view(m, b, vp, &sdr);
            if (!got) {
                out << "rudra-gpu-parity: " << QString::fromStdString(got.error().message) << "\n";
                return 2;
            }
            ViewRow r;
            r.label = name + " " + vname;
            for (std::size_t i = 0; i < want.rgb.size(); ++i) {
                const int d = std::abs(int(got->rgb[i]) - int(want.rgb[i]));
                r.max_code = std::max(r.max_code, d);
                r.off += d != 0;
            }
            vrows.push_back(r);
            trace(verdict(r.ok(), r.label + " max code " + std::to_string(r.max_code)));
        }
    }

    // The HDR output paths (Phase 2 step 5): the values each swapchain would
    // be written with, RGBA32F against core/view.cpp and RGBA16F within 2 ulp.
    struct HdrRow {
        std::string label;
        double f32_excess = 0.0, f32_rel = 0.0, f32_abs = 0.0;
        int f16_ulp = 0;
        bool ok() const { return f32_excess <= 0.0 && f16_ulp <= kMaxHalfUlp; }
    };
    std::vector<HdrRow> hrows;
    const std::vector<std::pair<std::string, DisplayTarget>> targets = {
        {"scRGB 1000", DisplayTarget::scrgb(1000.0)},
        {"HDR10 1000", DisplayTarget::hdr10(1000.0)},
        {"EDR P3 1600", DisplayTarget::edr(1600.0)},
        {"EDR 709 1600", DisplayTarget::edr(1600.0, Primaries::Rec709)},
    };
    const std::vector<std::pair<std::string, ViewParams>> hdr_views = {
        {"image", view_params(ViewMode::Image, 10000.0)},
        {"image view peak 600", view_params(ViewMode::Image, 600.0)},
        {"false colour", view_params(ViewMode::FalseColour, 203.0)},
        {"difference", view_params(ViewMode::Difference, 203.0)},
        {"wipe", view_params(ViewMode::Image, 10000.0, ViewSource::Model, 0.37, 0.02)},
        {"changes", [] { auto v = view_params(ViewMode::Image, 600.0); v.show_changes = true; return v; }()},
        {"invented", view_params(ViewMode::Invented, 600.0)},
        // Revision 6.
        {"view -2 EV gamma 1.8", [] {
             auto v = view_params(ViewMode::Image, 1000.0);
             v.view_ev = -2.0;
             v.view_gamma = 1.8;
             return v;
         }()},
        {"wipe sdr | model zebras", [] {
             auto v = view_params(ViewMode::Image, 1000.0, ViewSource::Model, 0.5, 0.02);
             v.wipe_left = ViewSource::Sdr;
             v.clamp_zebra = v.clip_zebra = true;
             return v;
         }()},
        {"range", view_params(ViewMode::Range, 203.0)},
    };
    for (const auto& [name, f] : idx.at("frames").items()) {
        const SdrImage sdr(load(dir, f.at("sdr")));
        const Fields fields{load(dir, f.at("residual")), load(dir, f.at("highlight")), load(dir, f.at("shadow"))};
        FrameScalars sc;
        sc.shadow_weight = f.at("shadow_weight").get<float>();
        sc.curve_params = f.at("curve_params").get<std::vector<float>>();
        const auto m = composite(sdr, fields, sc, model, CompositeParams{});
        const auto b = corrected_baseline(sdr, model.corpus_ev, sc.curve_params);
        for (const auto& [tname, t] : targets)
            for (auto [vname, vp] : hdr_views) {
                if (skipped(name + " " + tname + " " + vname)) continue;
                trace("hdr " + name + " " + tname + " " + vname);
                vp.target = t;
                const PlanarBuffer want = render_view(m, b, vp, &sdr);
                auto g32 = (*gpu)->view_values(m, b, vp, GpuPrecision::Fp32, &sdr);
                auto g16 = (*gpu)->view_values(m, b, vp, GpuPrecision::Fp16, &sdr);
                if (!g32 || !g16) {
                    out << "rudra-gpu-parity: " << QString::fromStdString((!g32 ? g32.error() : g16.error()).message) << "\n";
                    return 2;
                }
                HdrRow r;
                r.label = name + " " + tname + " " + vname;
                // PQ codes near black: the GPU's pow on a tiny base is not
                // correctly rounded, and PQ's exponents amplify it. A twentieth
                // of a 10-bit code (the swapchain's own step) is the floor there.
                const bool pq = t.path == OutputPath::Hdr10;
                constexpr double kPqFloor = 1.0 / 1023.0 / 20.0;
                for (std::size_t i = 0; i < want.span().size(); ++i) {
                    const double wv = want.span()[i], d = std::abs(double(g32->span()[i]) - wv);
                    const double d16 = std::abs(double(g16->span()[i]) - wv);
                    const double excess = d - (1e-5 + kRtol * std::abs(wv));
                    r.f32_excess = std::max(r.f32_excess, pq ? std::min(excess, d - kPqFloor) : excess);
                    r.f32_rel = std::max(r.f32_rel, d / std::max(std::abs(wv), 1e-3));
                    r.f32_abs = std::max(r.f32_abs, d);
                    const int ulp = half_ulp(g16->span()[i], float(wv));
                    r.f16_ulp = std::max(r.f16_ulp, (pq && d16 <= kPqFloor) ? std::min(ulp, kMaxHalfUlp) : ulp);
                }
                hrows.push_back(r);
                trace(verdict(r.ok(), r.label + " fp32 rel " + num(r.f32_rel) + " fp16 ulp " + std::to_string(r.f16_ulp)));
            }
    }

    // The reduction ladder (Phase 2 step 6): peak exact, sum exact when the
    // GPU adds in IEEE fp32 as the ladder is specified.
    struct ReduceRow {
        std::string label;
        double peak_d = 0.0, sum_rel = 0.0;
        bool ok() const { return peak_d == 0.0 && sum_rel <= 1e-6; }
    };
    std::vector<ReduceRow> rrows;
    for (const auto& [name, f] : idx.at("frames").items()) {
        const SdrImage sdr(load(dir, f.at("sdr")));
        const Fields fields{load(dir, f.at("residual")), load(dir, f.at("highlight")), load(dir, f.at("shadow"))};
        FrameScalars sc;
        sc.shadow_weight = f.at("shadow_weight").get<float>();
        sc.curve_params = f.at("curve_params").get<std::vector<float>>();
        const auto m = composite(sdr, fields, sc, model, CompositeParams{});
        const auto b = corrected_baseline(sdr, model.corpus_ev, sc.curve_params);
        for (const auto& [label, img] : {std::pair{std::string("model"), &m}, std::pair{std::string("baseline"), &b}}) {
            trace("reduce " + name + " " + label);
            const Reductions want = reduce_ladder(img->buffer());
            auto got = (*gpu)->reduce(*img);
            if (!got) {
                out << "rudra-gpu-parity: " << QString::fromStdString(got.error().message) << "\n";
                return 2;
            }
            ReduceRow r;
            r.label = name + " " + label;
            r.peak_d = std::abs(double(got->peak) - double(want.peak));
            r.sum_rel = std::abs(double(got->sum) - double(want.sum)) / std::max(std::abs(double(want.sum)), 1e-30);
            rrows.push_back(r);
            trace(verdict(r.ok(), r.label + " peak |d| " + num(r.peak_d) + " sum rel " + num(r.sum_rel)));
        }
    }

    out << "GPU composite parity: " << QString::fromStdString(info.backend) << " on "
        << QString::fromStdString(info.device) << "\n";
    out << QString("  %1 %2 %3 %4  %5\n").arg("case", -34).arg("fp32 max|d|", 12).arg("fp16 ulp", 9)
               .arg("vs Python", 11).arg("");
    bool all = true;
    QJsonArray jrows;
    for (const auto& r : rows) {
        all = all && r.ok();
        out << QString("  %1 %2 %3 %4  %5\n").arg(QString::fromStdString(r.label), -34)
                   .arg(r.f32_abs, 12, 'e', 2).arg(r.f16_ulp, 9)
                   .arg(r.py_abs > 0 ? QString::number(r.py_abs, 'e', 2) : QString("-"), 11)
                   .arg(r.ok() ? "pass" : "FAIL");
        jrows.append(QJsonObject{{"case", QString::fromStdString(r.label)}, {"fp32_max_abs", r.f32_abs},
                                 {"fp16_max_ulp", r.f16_ulp}, {"vs_python_max_abs", r.py_abs}, {"pass", r.ok()}});
    }
    out << "  bound: fp32 atol " << kAtol << " rtol " << kRtol << "; fp16 " << kMaxHalfUlp << " half ulp\n";
    out << "Display pass, RGBA8, against core/view.cpp\n";
    QJsonArray jviews;
    for (const auto& r : vrows) {
        all = all && r.ok();
        out << QString("  %1 %2 %3  %4\n").arg(QString::fromStdString(r.label), -34)
                   .arg(QString("max %1 code").arg(r.max_code), 12).arg(QString("%1 off").arg(r.off), 9)
                   .arg(r.ok() ? "pass" : "FAIL");
        jviews.append(QJsonObject{{"case", QString::fromStdString(r.label)}, {"max_code", r.max_code},
                                  {"values_off", qint64(r.off)}, {"pass", r.ok()}});
    }
    out << "  bound: 1 code in 8 bits\n";
    out << "HDR output paths, against core/view.cpp\n";
    QJsonArray jhdr;
    int worst_hdr_ulp = 0;
    double worst_hdr_rel = 0.0;
    bool hdr_ok = true;
    for (const auto& r : hrows) {
        hdr_ok = hdr_ok && r.ok();
        worst_hdr_ulp = std::max(worst_hdr_ulp, r.f16_ulp);
        worst_hdr_rel = std::max(worst_hdr_rel, r.f32_rel);
        if (!r.ok())
            out << QString("  %1 fp32 rel %2  fp16 %3 ulp  FAIL\n").arg(QString::fromStdString(r.label), -44)
                       .arg(r.f32_rel, 0, 'e', 2).arg(r.f16_ulp);
        jhdr.append(QJsonObject{{"case", QString::fromStdString(r.label)}, {"fp32_max_rel", r.f32_rel}, {"fp32_max_abs", r.f32_abs},
                                {"fp16_max_ulp", r.f16_ulp}, {"pass", r.ok()}});
    }
    all = all && hdr_ok;
    out << QString("  %1 cases (scRGB, HDR10, EDR P3, EDR 709 x %2 views x %3 frames): fp32 max rel %4, fp16 max %5 ulp  %6\n")
               .arg(hrows.size()).arg(hdr_views.size()).arg(idx.at("frames").size()).arg(worst_hdr_rel, 0, 'e', 2).arg(worst_hdr_ulp)
               .arg(hdr_ok ? "pass" : "FAIL");
    out << "  bound: fp32 1e-5 + " << kRtol << " |ref|; fp16 " << kMaxHalfUlp << " half ulp; HDR10 codes also pass within 1/20 of a 10-bit step\n";
    out << "Reductions (peak, fp32 sum of max RGB), against core/view.cpp reduce_ladder\n";
    QJsonArray jred;
    for (const auto& r : rrows) {
        all = all && r.ok();
        out << QString("  %1 peak |d| %2  sum rel %3  %4\n").arg(QString::fromStdString(r.label), -24)
                   .arg(r.peak_d, 0, 'e', 1).arg(r.sum_rel, 0, 'e', 1).arg(r.ok() ? "pass" : "FAIL");
        jred.append(QJsonObject{{"case", QString::fromStdString(r.label)}, {"peak_abs", r.peak_d},
                                {"sum_rel", r.sum_rel}, {"pass", r.ok()}});
    }
    out << "  bound: peak exact; sum 1e-6 relative\n";

    // The static hold while playing (11 Oct 2026): hold.frag over a short shot
    // against ShadowSmoother::hold_pixels, frame by frame.
    if (!cli.isSet(one_device_opt)) {   // row 69: a fresh device for the hold and the timings
        trace("a fresh GPU device for the static hold and the timings");
        (*gpu).reset();
        auto fresh = GpuCompositor::create(api, !cli.isSet(no_ts_opt), cli.isSet(debug_layer_opt));
        if (!fresh) {
            out << "rudra-gpu-parity: " << QString::fromStdString(fresh.error().message) << "\n";
            return 2;
        }
        *gpu = std::move(*fresh);
    }
    out << "Static hold (hold.frag), against core ShadowSmoother::hold_pixels\n";
    QJsonArray jhold;
    // 1.5 row 20: as shipped, then with bright still pixels held too (bright_still_hold).
    for (int mode = 0; mode < 3; ++mode) {
        const bool bright = mode == 1, adaptive = mode == 2;
        if (adaptive) {
            trace("adaptive hold, Rec.709");
            out << "  adaptive hold, Rec.709\n";
        } else {
            trace(bright ? "static hold, bright still pixels too" : "static hold");
            out << (bright ? "  bright still pixels held too (1.5 row 20)\n" : "  as shipped\n");
        }
        const hold_case::Shot shot = hold_case::make_shot(adaptive);
        const std::vector<PlanarBuffer> want = hold_case::reference(shot, hold_case::kRetention, bright, adaptive);
        auto got = (*gpu)->hold_sequence(shot.sdr, shot.hdr, hold_case::kRetention, bright, adaptive);
        if (!got) {
            out << "rudra-gpu-parity: " << QString::fromStdString(got.error().message) << "\n";
            return 2;
        }
        bool hold_ok = true;
        for (std::size_t f = 0; f < want.size(); ++f) {
            double worst_rel = 0.0, worst_abs = 0.0;
            bool ok = true;
            for (int c = 0; c < 3; ++c)
                for (std::size_t i = 0; i < want[f].plane_size(); ++i) {
                    const double g = (*got)[f].plane(c)[i], w = want[f].plane(c)[i];
                    const double d = std::abs(g - w);
                    worst_abs = std::max(worst_abs, d);
                    worst_rel = std::max(worst_rel, d / std::max(std::abs(w), 1e-30));
                    if (!(d <= kAtol + kRtol * std::abs(w))) {
                        if (ok) out << "  first hold mismatch at x=" << int(i % want[f].width())
                                    << " y=" << int(i / want[f].width()) << " channel=" << c
                                    << " GPU=" << g << " CPU=" << w << "\n";
                        ok = false;
                    }
                }
            hold_ok = hold_ok && ok;
            out << QString("  frame %1  max rel %2  max |d| %3  %4\n").arg(f).arg(worst_rel, 0, 'e', 2)
                       .arg(worst_abs, 0, 'e', 2).arg(ok ? "pass" : "FAIL");
            jhold.append(QJsonObject{{"frame", int(f)}, {"bright_still", bright}, {"adaptive", adaptive}, {"max_rel", worst_rel}, {"max_abs", worst_abs}, {"pass", ok}});
        }
        all = all && hold_ok;
        out << "  bound: " << kAtol << " + " << kRtol << " |ref|, network units\n";
    }
    out << "  => " << (all ? "PASS" : "FAIL") << "\n";

    QJsonArray jbench;
    // The control-latency budgets for this machine and api: (pass, size) -> max wall ms.
    std::map<std::pair<QString, QString>, double> budgets;
    if (cli.isSet(budget_opt) && cli.isSet(machine_opt)) {
        QFile bf(cli.value(budget_opt));
        if (!bf.open(QIODevice::ReadOnly)) {
            out << "cannot read " << cli.value(budget_opt) << "\n";
            return 2;
        }
        const auto bj = QJsonDocument::fromJson(bf.readAll()).object();
        for (const auto& v : bj.value("control_latency").toArray()) {
            const auto b = v.toObject();
            if (b.value("machine").toString() != cli.value(machine_opt) || b.value("api").toString() != a) continue;
            budgets[{b.value("pass").toString(), b.value("size").toString()}] = b.value("max_wall_ms").toDouble();
        }
        if (budgets.empty()) out << "no control_latency budget for " << cli.value(machine_opt) << " " << a << ": timings reported, not checked\n";
    }
    auto check_budget = [&](const QString& pass, int w, int h, double wall_ms) {
        const auto it = budgets.find({pass, QString("%1x%2").arg(w).arg(h)});
        if (it == budgets.end()) return;
        const bool ok = wall_ms <= it->second;
        out << QString("    budget %1 ms: %2\n").arg(it->second, 0, 'f', 2).arg(ok ? "within" : "OVER");
        if (!ok) all = false;
    };
    if (cli.isSet(bench_opt)) {
        out << "Composite pass, RGBA16F target, median of 50 after one warm-up\n";
        for (auto [w, h] : {std::pair{1920, 1080}, std::pair{3840, 2160}}) {
            trace("bench composite " + std::to_string(w) + "x" + std::to_string(h));
            auto t = (*gpu)->benchmark(w, h, 50);
            if (!t) {
                out << "  " << w << "x" << h << "  " << QString::fromStdString(t.error().message) << "\n";
                continue;
            }
            out << QString("  %1x%2  gpu %3  wall %4 ms\n").arg(w).arg(h)
                       .arg(t->has_gpu_timestamps ? QString::number(t->gpu_ms, 'f', 3) + " ms" : QString("n/a"))
                       .arg(t->wall_ms, 0, 'f', 3);
            out << "BENCH composite " << a << " " << w << "x" << h << " " << (t->has_gpu_timestamps ? t->gpu_ms : -1.0)
                << " " << t->wall_ms << "\n";
            check_budget("composite", w, h, t->wall_ms);
            jbench.append(QJsonObject{{"size", QString("%1x%2").arg(w).arg(h)},
                                      {"gpu_ms", t->has_gpu_timestamps ? QJsonValue(t->gpu_ms) : QJsonValue()},
                                      {"wall_ms", t->wall_ms}});
        }
            out << "Composite + display pass (a slider move: RGBA32F composite, RGBA16F scRGB picture), median of 50\n";
        for (auto [w, h] : {std::pair{1920, 1080}, std::pair{3840, 2160}}) {
            trace("bench view " + std::to_string(w) + "x" + std::to_string(h));
            auto t = (*gpu)->benchmark_view(w, h, 50);
            if (!t) {
                out << "  " << w << "x" << h << "  " << QString::fromStdString(t.error().message) << "\n";
                continue;
            }
            out << QString("  %1x%2  gpu %3  wall %4 ms\n").arg(w).arg(h)
                       .arg(t->has_gpu_timestamps ? QString::number(t->gpu_ms, 'f', 3) + " ms" : QString("n/a"))
                       .arg(t->wall_ms, 0, 'f', 3);
            out << "BENCH view " << a << " " << w << "x" << h << " " << (t->has_gpu_timestamps ? t->gpu_ms : -1.0) << " "
                << t->wall_ms << "\n";
            check_budget("composite+view", w, h, t->wall_ms);
            jbench.append(QJsonObject{{"size", QString("%1x%2").arg(w).arg(h)}, {"pass", "composite+view"},
                                      {"gpu_ms", t->has_gpu_timestamps ? QJsonValue(t->gpu_ms) : QJsonValue()},
                                      {"wall_ms", t->wall_ms}});
        }
    }
    if (cli.isSet(report_opt)) {
        QFile f(cli.value(report_opt));
        if (f.open(QIODevice::WriteOnly | QIODevice::Truncate))
            f.write(QJsonDocument(QJsonObject{{"backend", QString::fromStdString(info.backend)},
                                              {"device", QString::fromStdString(info.device)},
                                              {"api", a}, {"pass", all}, {"cases", jrows}, {"views", jviews}, {"hdr", jhdr}, {"reduce", jred}, {"hold", jhold}, {"bench", jbench}})
                        .toJson());
    }
    return all ? 0 : 1;
}
