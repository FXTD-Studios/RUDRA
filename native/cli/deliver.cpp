#include "deliver.hpp"
#include "qa.hpp"
#include <cmath>

#include <algorithm>
#include <cstdio>
#include <cstdlib>

#include "rudra/core/measure.hpp"
#include "rudra/deliver/sequence_encode.hpp"
#include "rudra/platform/pyjson.hpp"

namespace rudra {
namespace fs = std::filesystem;

// rudra/delivery/cli.py _cmd_deliver: the frames into Rec.2020 first, then the
// roll-off into the peak (the shoulder weighs Rec.2020 luminance; 9 Oct 2026),
// MaxCLL and MaxFALL measured from that, and the frames encoded as they are.
int cmd_deliver(const std::vector<std::string>& args) {
    auto usage = [](const std::string& m) {
        std::fprintf(stderr, "rudra-native deliver: error: %s\n", m.c_str());
        return 64;
    };
    if (args.empty()) return usage("the following arguments are required: input");
    fs::path input = args[0], output;
    SequenceEncodeOptions o;
    bool qa_report = false;
    bool strict_colour = false;
    int spaces = 0, scales = 0;
    o.source = Primaries::Rec709;   // `deliver`'s default --source-space
    double nits_scale = 203.0;
    std::string space = "rec709";
    for (std::size_t i = 1; i < args.size(); ++i) {
        const std::string& k = args[i];
        if (k == "--strict-colour") { strict_colour = true; continue; }
        if (k == "--no-verify-tags") { o.verify_tags = false; continue; }
        if (i + 1 >= args.size()) return usage("argument " + k + ": expected one argument");
        const std::string v = args[++i];
        char* end = nullptr;
        const double d = std::strtod(v.c_str(), &end);
        const bool num = end && *end == '\0' && !v.empty();
        if (k == "--output") output = v;
        else if (k == "--hevc-quality") {
            if (o.hevc_qp4 || v != "qp4") return usage("expected --hevc-quality qp4 once");
            o.hevc_qp4 = true;
        }
        else if (k == "--qa-report" && (v == "on" || v == "off")) qa_report = v == "on";
        else if (k == "--target") {
            if (!find_sequence_target(v)) return usage("invalid --target: " + v);
            o.target = v;
        } else if (k == "--fps" && num) o.fps = d;
        else if (k == "--peak-nits" && num) o.peak_nits = d;
        else if (k == "--min-nits" && num) o.min_nits = d;
        else if (k == "--nits-scale" && num) { nits_scale = d; ++scales; }
        else if (k == "--peak-fit") {   // luminance (default) | scale (the Python's)
            const auto f = peak_fit_from_name(v);
            if (!f) return usage("invalid --peak-fit: " + v + " (luminance or scale)");
            o.peak_fit = *f;
        }
        else if (k == "--source-space") {
            ++spaces;
            if (v == "rec2020") o.source = Primaries::Rec2020;
            else if (v == "rec709") o.source = Primaries::Rec709;
            else if (v == "p3d65") o.source = Primaries::P3D65;
            else return usage("invalid --source-space: " + v);
            space = v;
        } else return usage("unrecognized or invalid argument: " + k + " " + v);
    }
    if (output.empty()) return usage("the following arguments are required: --output");
    if (o.hevc_qp4 && o.target != "hdr10" && o.target != "hlg")
        return usage("--hevc-quality qp4 requires --target hdr10 or hlg");
    if (strict_colour && (spaces != 1 || scales != 1 || !std::isfinite(nits_scale) || nits_scale <= 0))
        return usage("--strict-colour requires exactly one --source-space and one positive finite --nits-scale");
    auto fail = [](const Error& e) {
        std::fprintf(stderr, "error: %s\n", e.message.c_str());
        return 2;
    };
    auto paths = list_linear_frames(input);
    if (!paths) return fail(paths.error());
    if (strict_colour && !verify_linear_colour(*paths, space)) return 2;

    std::optional<qa::ReportMeter> meter;
    if (qa_report) {
        if (!std::isfinite(o.peak_nits) || o.peak_nits <= 0 || !std::isfinite(nits_scale) || nits_scale <= 0)
            return usage("QA requires a positive finite peak and nits scale");
        auto movie = output;
        movie.replace_extension(find_sequence_target(o.target)->suffix);
        if (!qa_paths_available(movie)) return 2;
        qa::ReportOptions opt;
        opt.primaries = "rec2020";
        opt.unit_nits = 1;
        opt.referred = "display";
        opt.mastering_peak_nits = o.peak_nits;
        meter.emplace(opt);
        o.observe_master = [&](const NitsFrame& frame, std::size_t index) {
            std::vector<float> rgb(3*frame.plane_size());
            for (std::size_t i = 0; i < frame.plane_size(); ++i)
                for (int c = 0; c < 3; ++c) rgb[3*i+c] = float(frame.plane(c)[i]);
            qa::ReportFrame f;
            f.width = frame.width();
            f.height = frame.height();
            f.number = int(index);
            f.rgb = rgb;
            meter->add(f);
        };
    }

    o.note = [](const std::string& n) { std::fprintf(stderr, "%s\n", n.c_str()); };
    auto delivered = deliver_linear_frames(*paths, output, o, nits_scale);
    if (!delivered) return fail(delivered.error());
    const fs::path* out = &delivered->file;
    const StaticMetadata sm = delivered->metadata;

    auto tags_value = [](const std::optional<ColourTags>& t) -> pyjson::Value {
        if (!t) return nullptr;
        pyjson::Dict d;
        for (const auto& [k, v] : *t) d.emplace_back(k, v);
        return d;
    };
    auto tags = colour_tags(*out);
    const SequenceTarget* t = find_sequence_target(o.target);
    // Only ProRes has frame headers: scanning HEVC for 'icpf' can match
    // compressed data and report tags that do not exist.
    const bool prores = std::find(t->codec.begin(), t->codec.end(), "prores_ks") != t->codec.end();
    pyjson::Dict report{
        {"file", out->string()},
        {"frames", int(paths->size())},
        {"target", o.target},
        {"fps", o.fps},
        {"peak_nits", o.peak_nits},
        {"maxcll", sm.maxcll},
        {"maxfall", sm.maxfall},
        {"colour_tags", tags ? tags_value(*tags) : pyjson::Value()},
        {"prores_frame_tags", prores ? tags_value(prores_frame_tags(*out)) : pyjson::Value()},
        {"tags_verified", o.verify_tags},
        {"note", t->note},
    };
    // Only when it differs from the Python's, so `--peak-fit scale` reports exactly as `rudra deliver` does.
    if (o.peak_fit != PeakFit::Scale) report.emplace_back("peak_fit", peak_fit_name(o.peak_fit));
    if (o.hevc_qp4) report.emplace_back("hevc_quality", "qp4");
    if (strict_colour)
        report.emplace_back("input_colour", pyjson::Dict{{"primaries", space}, {"nits_scale", nits_scale},
                                                        {"how_known", "user"}, {"strict", true}});
    std::printf("%s\n", pyjson::dumps(report, 2).c_str());
    return meter ? qa_publish(*out, *meter, "linear_pre_encode") : 0;
}

}  // namespace rudra
