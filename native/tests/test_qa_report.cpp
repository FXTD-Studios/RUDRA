#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <filesystem>
#include <fstream>
#include <limits>
#include <nlohmann/json.hpp>

#include "rudra/core/qa_report.hpp"
#include "rudra/core/qa_metrics.hpp"
#include "rudra/core/measure.hpp"
#include "rudra/core/scopes.hpp"
#include "rudra/core/hdr10.hpp"
#include "rudra/platform/npy.hpp"

namespace {
using namespace rudra::qa;
using Json = nlohmann::json;
namespace fs = std::filesystem;

std::string bytes(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    if (!in) throw std::runtime_error("Missing QA fixture: " + file.string());
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

// How the C++ report must agree with a golden written by the Python meter on another machine (RC1, 20 Dec 2026; the
// same rule as tests/qa_agree.py). On GitHub's Windows runners the float32 work lands a few last bits apart, which
// shows in the sixth significant digit, and a borderline pixel can fall the other way. So: every key, list length,
// string, bool, null and verdict, and every integer that is not a pixel count, equal; other numbers within
// 1e-6 + 2e-5 * |x|; pixel counts (keys naming "pixels") within 1 in 10,000 or one pixel. Empty when they agree.
// RUDRA_QA_GOLDEN_EXACT=1 asks for the committed bytes instead, as on the machine that wrote the goldens.
std::string disagreement(const Json& golden, const Json& got, const std::string& path, bool pixels = false) {
    if (golden.is_object()) {
        if (!got.is_object() || got.size() != golden.size()) return path + ": keys differ";
        for (auto it = golden.begin(); it != golden.end(); ++it) {
            if (!got.contains(it.key())) return path + ": no " + it.key();
            const bool px = it.key().find("pixels") != std::string::npos;
            if (auto why = disagreement(it.value(), got.at(it.key()), path + "." + it.key(), px); !why.empty()) return why;
        }
        return {};
    }
    if (golden.is_array()) {
        if (!got.is_array() || got.size() != golden.size()) return path + ": list lengths differ";
        for (std::size_t i = 0; i < golden.size(); ++i)
            if (auto why = disagreement(golden[i], got[i], path + "[" + std::to_string(i) + "]", pixels); !why.empty())
                return why;
        return {};
    }
    const bool numbers = golden.is_number() && got.is_number();
    if (numbers && (pixels || golden.is_number_float())) {
        const double a = golden.get<double>(), b = got.get<double>();
        const double limit = pixels ? std::max(1.0, 1e-4 * std::abs(a)) : 1e-6 + 2e-5 * std::abs(a);
        if (std::abs(a - b) <= limit) return {};
        return path + ": " + golden.dump() + " against " + got.dump();
    }
    if (golden != got) return path + ": " + golden.dump() + " against " + got.dump();
    return {};
}

Report render_fixture(const fs::path& dir) {
    const auto spec = Json::parse(bytes(dir / "case.json"));
    const auto& enc = spec.at("encoding");
    ReportOptions opt;
    opt.primaries = enc.at("primaries").get<std::string>();
    opt.unit_nits = enc.at("unit_nits").get<double>();
    opt.referred = enc.at("referred").get<std::string>();
    if (!spec.at("mastering_peak_nits").is_null()) opt.mastering_peak_nits = spec.at("mastering_peak_nits").get<double>();
    if (!spec.at("cuts").is_null()) opt.cuts = spec.at("cuts").get<std::vector<int>>();
    if (!spec.at("source_transfer").is_null()) {
        opt.source_transfer = spec.at("source_transfer").get<std::string>();
        opt.source_primaries = spec.at("source_primaries").get<std::string>();
    }
    ReportMeter meter(opt);
    for (const auto& f : spec.at("frames")) {
        auto floats = [&](const char* key) -> std::vector<float> {
            if (!f.contains(key) || f.at(key).is_null()) return {};
            auto a = rudra::read_npy(dir / f.at(key).at("file").get<std::string>());
            if (!a) throw std::runtime_error("Cannot read QA fixture array");
            return std::move(a->data);
        };
        auto u8 = [&](const char* key) {
            std::vector<std::uint8_t> values;
            for (float v : floats(key)) values.push_back(static_cast<std::uint8_t>(v));
            return values;
        };
        const auto rgb = floats("rgb"), conf = floats("conf"), recon = floats("recon");
        const auto codes = u8("codes"), classes = u8("class");
        const auto& shape = f.at("rgb").at("shape");
        ReportFrame frame;
        frame.width = shape[1].get<int>();
        frame.height = shape[0].get<int>();
        frame.rgb = rgb;
        if (!f.at("frame_number").is_null()) frame.number = f.at("frame_number").get<int>();
        frame.codes = codes;
        frame.pixel_class = classes;
        frame.confidence = conf;
        frame.reconstructed = recon;
        meter.add(frame);
    }
    const auto native = meter.report();
    const auto canonical = meter.report({}, true);
    auto normalized = Json::parse(native.json);
    EXPECT_EQ(normalized.at("tool").at("name"), "rudra-native");
    normalized["tool"]["name"] = "canonical";
    normalized["tool"]["rudra_version"] = nullptr;
    EXPECT_EQ(normalized, Json::parse(canonical.json));
    return canonical;
}

TEST(QaReport, CanonicalBytesAndReadableReport) {
    for (const auto* name : {"still_bands", "cuts_given", "cuts_detected", "wide_resize",
                             "gaps_and_size", "invalid_gamut", "provenance"}) {
        SCOPED_TRACE(name);
        const auto dir = fs::path(RUDRA_GOLDEN_DIR) / "qa_meter" / name;
        const auto report = render_fixture(dir);
        const auto expected = bytes(dir / "golden.json");
        const char* exact_env = std::getenv("RUDRA_QA_GOLDEN_EXACT");
        const bool exact = exact_env && std::string(exact_env) == "1";
        const auto why = report.json == expected ? std::string()
                                                 : disagreement(Json::parse(expected), Json::parse(report.json), name);
        if (report.json != expected && !exact && why.empty())
            std::cout << name << ": not the committed bytes, but within the cross-machine tolerance\n";
        if (report.json != expected && (exact || !why.empty())) {
            if (!why.empty()) ADD_FAILURE() << "Disagrees: " << why;
            const auto first = std::mismatch(expected.begin(), expected.end(), report.json.begin(), report.json.end());
            const auto pos = std::size_t(first.first - expected.begin());
            const auto offset = pos > 30 ? pos-30 : 0;
            ADD_FAILURE() << "First byte mismatch at " << pos << "\nExpected " << expected.substr(offset, 110)
                          << "\nActual " << report.json.substr(offset, 110)
                          << "\nFields " << Json::diff(Json::parse(expected), Json::parse(report.json)).dump().substr(0, 500);
        }
        const auto data = Json::parse(expected);
        EXPECT_EQ(report.verdict, data.at("verdict").get<std::string>());
        EXPECT_EQ(report.complete, data.at("complete").get<bool>());
        EXPECT_NE(report.markdown.find("0.001-stop histogram bin"), std::string::npos);
        EXPECT_NE(report.markdown.find("**" + report.verdict + "**"), std::string::npos);
        EXPECT_EQ(report.markdown.find("Incomplete measurement coverage") == std::string::npos, report.complete);
        for (const auto& c : data.at("checks"))
            EXPECT_NE(report.markdown.find(c.at("id").get<std::string>()), std::string::npos);
        for (auto k : {"MaxCLL", "MaxFALL", "p95 stops", "Provenance", "Source and integrity",
                       "Exposure and detail", "Gamut and clipping", "Peak at frame"})
            EXPECT_NE(report.markdown.find(k), std::string::npos);
        if (data.at("measured").at("structure").contains("detail_ratio"))
            EXPECT_NE(report.markdown.find("Minimum correlation"), std::string::npos);
    }
}

ReportOptions display() {
    ReportOptions opt;
    opt.primaries = "rec2020";
    opt.unit_nits = 1.;
    opt.referred = "display";
    return opt;
}

TEST(QaReport, RunningLightMatchesEverySnapshot) {
    ReportMeter meter(display());
    EXPECT_FALSE(meter.running_light());
    std::vector<float> rgb(12, 0);
    ReportFrame f;
    f.width = f.height = 2;
    f.rgb = rgb;
    for (int i = 0; i < 4; ++i) {
        if (i == 1) rgb[0] = 500.125f;
        if (i == 2) std::fill(rgb.begin(), rgb.end(), 200.25f);
        if (i == 3) { f.width = 1; f.height = 4; rgb[0] = 2000; }
        meter.add(f);
        const auto current = meter.running_light();
        ASSERT_TRUE(current);
        const auto ref = Json::parse(meter.report().json)["measured"]["luminance"];
        EXPECT_EQ(current->maxcll, ref["maxcll"].get<int>());
        EXPECT_EQ(current->maxfall, ref["maxfall"].get<int>());
    }
    EXPECT_EQ(meter.running_light()->maxcll, 501);
    EXPECT_EQ(meter.running_light()->maxfall, 201);
}

TEST(DeliveryScopes, ParadeAndMaximumUseEncodedCodes) {
    using namespace rudra;
    for (auto scale : {ScopeScale::LogNits, ScopeScale::PqCode, ScopeScale::HlgCode}) {
        const auto narrow = delivery_scopes(PlanarBuffer(3, 3, 17, .25f), scale);
        ASSERT_EQ(narrow.max_rgb.mid.size(), 17u);
        for (double value : narrow.max_rgb.mid) EXPECT_LT(value, 1.);
    }
    PlanarBuffer rgb(3, 2, 230);
    for (auto scale : {ScopeScale::PqCode, ScopeScale::HlgCode}) {
        for (int c = 0; c < 3; ++c)
            for (int x = 0; x < 230; ++x) {
                const double v = std::pow(double(x)/229, c+1);
                const float code = scale == ScopeScale::PqCode ? pq_oetf(float(10000*v)) : float(hlg_oetf(v));
                rgb.at(c, 0, x) = rgb.at(c, 1, x) = code;
            }
        auto out = delivery_scopes(rgb, scale);
        for (int x = 0; x < 230; ++x) {
            for (int c = 0; c < 3; ++c)
                EXPECT_NEAR(out.parade[c].mid[x], rgb.at(c, 0, x), 1./1023);
            EXPECT_NEAR(out.max_rgb.mid[x], rgb.at(0, 0, x), 1./1023);
        }
    }
    rgb.at(0, 0, 0) = std::numeric_limits<float>::infinity();
    EXPECT_THROW(delivery_scopes(rgb, ScopeScale::PqCode), std::invalid_argument);
}

TEST(DeliveryScopes, HlgDisplayUsesLuminanceGamma) {
    using namespace rudra;
    PlanarBuffer code(3, 1, 4);
    const double scene[4][3] = {{0,0,0}, {1,1,1}, {1./12,1./12,1./12}, {.6,.08,.03}};
    for (int x = 0; x < 4; ++x)
        for (int c = 0; c < 3; ++c) code.at(c, 0, x) = float(hlg_oetf(scene[x][c]));
    const auto light = hlg_display_nits(code, 1000);
    for (int x = 0; x < 4; ++x) {
        const double y = .2627*scene[x][0] + .678*scene[x][1] + .0593*scene[x][2];
        for (int c = 0; c < 3; ++c) {
            const double target = 1000*scene[x][c]*std::pow(y, .2);
            EXPECT_NEAR(light.at(c, 0, x), target, .01*target);
        }
    }
    EXPECT_THROW(hlg_display_nits(code, 0), std::invalid_argument);
}

TEST(QaReport, MetadataUsesReferenceAndRawTolerance) {
    ReportMeter meter(display());
    const std::vector<float> pixels(12, 100.f);
    ReportFrame frame;
    frame.width = frame.height = 2;
    frame.rgb = pixels;
    meter.add(frame);
    const auto plain = meter.report();
    EXPECT_FALSE(plain.complete);
    EXPECT_EQ(plain.verdict, "PASS");
    const auto ok = meter.report({101, 99, "display"});
    EXPECT_EQ(ok.verdict, "PASS");
    const auto bad = meter.report({102, 100, "display"});
    EXPECT_EQ(bad.verdict, "FAIL");
    EXPECT_NE(bad.markdown.find("metadata.maxcll"), std::string::npos);
    const auto other = meter.report({200, 300, "scene"});
    EXPECT_EQ(other.verdict, "PASS");
    EXPECT_NE(other.markdown.find("Comparison unavailable"), std::string::npos);
    EXPECT_EQ(other.markdown.find("metadata.maxcll"), std::string::npos);
    EXPECT_FALSE(Json::parse(other.json)["measured"]["metadata"]["maxcll"]["comparable"].get<bool>());
    EXPECT_EQ(plain.json, meter.report().json);
    EXPECT_EQ(Json::parse(plain.json)["tool"]["name"], "rudra-native");
    EXPECT_THROW(meter.report({100, 100, "unknown"}), std::invalid_argument);
    EXPECT_THROW(meter.report({-1, 10, "display"}), std::invalid_argument);
}

TEST(QaReport, SceneUnitsAndPartialSnapshotsMatchPython) {
    auto opt = display();
    opt.unit_nits = 203.;
    opt.referred = "scene";
    opt.source_transfer = opt.source_primaries = "rec709";
    opt.cuts = std::vector<int>{};
    ReportMeter meter(opt);
    std::vector<float> rgb(3*1024);
    const std::vector<std::uint8_t> codes(3*1024, 128);
    ReportFrame input;
    input.width = input.height = 32;
    input.rgb = rgb;
    input.codes = codes;
    Report first;
    for (int f = 0; f < 3; ++f) {
        for (int i = 0; i < 1024; ++i)
            std::fill_n(rgb.begin()+3*i, 3, float((i*71+17*f)%127+1)/127.f);
        meter.add(input);
        if (f == 0) first = meter.report();
    }
    const auto final = meter.report();
    EXPECT_NE(final.markdown.find("Scene light levels"), std::string::npos);
    EXPECT_EQ(Json::parse(first.json)["render"]["frames"], 1);
    const auto data = Json::parse(final.json);
    const auto& frames = data.at("frames");
    EXPECT_FALSE(frames.at(0).contains("relative_exposure_flicker"));
    EXPECT_EQ(frames.at(1).at("relative_exposure_flicker"), .0194569);
    EXPECT_EQ(frames.at(2).at("relative_exposure_flicker"), .0170716);
    EXPECT_EQ(frames.at(1).at("relative_exposure_flicker_local"), .832999);
    EXPECT_EQ(frames.at(2).at("relative_exposure_flicker_local"), .842085);
    const auto& rel = data.at("measured").at("temporal").at("source_relative_exposure");
    EXPECT_EQ(rel.at("p95"), .0193376);
    EXPECT_EQ(rel.at("local_p95"), .841631);
    EXPECT_EQ(rel.at("max_frame"), 1);
    EXPECT_EQ(final.json, meter.report().json);
}

TEST(QaReport, ChunkedLightMatchesFullFrameAndRejectsOverflow) {
    auto opt = display();
    opt.unit_nits = 203.;
    ReportMeter meter(opt);
    rudra::NitsFrame reference(301, 503);
    std::vector<float> rgb(reference.plane_size()*3);
    for (std::size_t i = 0; i < reference.plane_size(); ++i) {
        for (int c = 0; c < 3; ++c) {
            const float v = float(int(((3*i+c)*797)%511001)-120000)/35000.f;
            rgb[3*i+c] = v;
            reference.plane(c)[i] = v*203.f;
        }
    }
    ReportFrame f;
    f.width = 503;
    f.height = 301;
    f.rgb = rgb;
    meter.add(f);
    const auto ref = rudra::analyze_frame(reference);
    const auto light = Json::parse(meter.report().json).at("frames").at(0).at("maxrgb_nits");
    EXPECT_EQ(light.at("min"), *round6(ref.min_nits));
    EXPECT_EQ(light.at("avg"), *round6(ref.avg_nits));
    EXPECT_EQ(light.at("max"), *round6(ref.max_nits));
    EXPECT_EQ(light.at("p99_98"), *round6(ref.percentiles_nits.back()));
    rgb.back() = 1e20f;
    EXPECT_THROW(meter.add(f), std::overflow_error);
    EXPECT_EQ(Json::parse(meter.report().json).at("frames").size(), 1u);
}

TEST(QaReport, MismatchAndNumberingAreExplicitAndBounded) {
    ReportMeter meter(display());
    const std::vector<float> pixels(12, 100.f);
    const std::vector<std::uint8_t> codes(3, 128);
    ReportFrame f;
    f.width = f.height = 2;
    f.rgb = pixels;
    f.codes = codes;
    f.number = std::numeric_limits<int>::min();
    meter.add(f);
    f.number = std::numeric_limits<int>::max();
    meter.add(f);
    const auto result = Json::parse(meter.report().json);
    EXPECT_EQ(result["measured"]["integrity"]["missing_frames"].size(), 1000u);
    EXPECT_EQ(result["measured"]["integrity"]["missing_count"], 4294967294LL);
    EXPECT_EQ(result["source"]["mismatched_frames"], Json::array({0,1}));
    EXPECT_EQ(result["source"]["present"], false);
    EXPECT_EQ(result["verdict"], "FAIL");
    EXPECT_EQ(result["complete"], false);
    f.pixel_class = codes;
    EXPECT_THROW(meter.add(f), std::invalid_argument);
    EXPECT_THROW(ReportMeter(ReportOptions{}), std::invalid_argument);
    EXPECT_EQ(Json::parse(meter.report().json)["render"]["frames"], 2);
}
}  // namespace
