#include "qa.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <set>
#include <stdexcept>
#include <string_view>
#include <type_traits>

#include "rudra/core/decimal.hpp"
#include "rudra/core/qa_report.hpp"
#include "rudra/deliver/exr.hpp"
#include "rudra/platform/hash.hpp"
#ifdef RUDRA_HAVE_STILL_DECODE
#include "rudra/media/still.hpp"
#endif

namespace rudra {
namespace {
namespace fs = std::filesystem;
using namespace qa;
using Usage = std::invalid_argument;
using ErrorQA = std::runtime_error;
constexpr auto help =
    "rudra-native qa EXR_DIR --primaries rec709|rec2020|p3d65|ap0|ap1 --unit-nits N --referred scene|display\n"
    "  [--out DIR] [--first INDEX] [--count N] [--cuts I,J,...] [--peak-nits N]\n"
    "  [--declared-maxcll N] [--declared-maxfall N] [--declared-referred scene|display]\n"
#ifdef RUDRA_HAVE_STILL_DECODE
    "  [--source-dir PNG_DIR [--source-transfer srgb|rec709|gamma22|gamma24 --source-primaries rec709|rec2020]]\n"
#endif
    "Writes qa_report.json and qa_report.md once. Exit 0 PASS/REVIEW, 1 FAIL, 2 I/O, 64 usage.\n";

template<class T> T number(std::string_view s) {
    T value{};
    const auto end = s.data() + s.size();
    // Floating point through rudra::parse_double: Apple libc++ has no std::from_chars for double.
    std::from_chars_result result{end, std::errc{}};
    if constexpr (std::is_floating_point_v<T>) result.ec = parse_double(s, value);
    else result = std::from_chars(s.data(), end, value);
    if (result.ec != std::errc{} || result.ptr != end || value < 0 || !std::isfinite(double(value)))
        throw Usage("Invalid number: " + std::string(s));
    return value;
}

struct Job {
    fs::path render, source, out;
    ReportOptions opt;
    Declaration declared;
    std::size_t first = 0;
    std::optional<std::size_t> count;
};

Job parse(const std::vector<std::string>& args) {
    if (args.empty() || args.front().empty() || args.front().starts_with("--")) throw Usage("Expected EXR directory");
    Job j;
    j.out = j.render = args.front();
    auto& o = j.opt;
    std::set<std::string> seen;
    for (std::size_t i = 1; i < args.size(); i += 2) {
        const auto& k = args[i];
        if (!seen.insert(k).second || i+1 == args.size() || args[i+1].empty() || args[i+1].starts_with("--"))
            throw Usage("Duplicate or incomplete option: " + k);
        const auto& v = args[i+1];
        if (k == "--primaries") o.primaries = v;
        else if (k == "--unit-nits") o.unit_nits = number<double>(v);
        else if (k == "--referred") o.referred = v;
        else if (k == "--peak-nits") o.mastering_peak_nits = number<double>(v);
        else if (k == "--out") j.out = v;
        else if (k == "--first") j.first = number<std::size_t>(v);
        else if (k == "--count") j.count = number<std::size_t>(v);
        else if (k == "--declared-maxcll") j.declared.maxcll = number<double>(v);
        else if (k == "--declared-maxfall") j.declared.maxfall = number<double>(v);
        else if (k == "--declared-referred") j.declared.referred = v;
#ifdef RUDRA_HAVE_STILL_DECODE
        else if (k == "--source-dir") j.source = v;
        else if (k == "--source-transfer") o.source_transfer = v;
        else if (k == "--source-primaries") o.source_primaries = v;
#endif
        else if (k == "--cuts") {
            o.cuts.emplace();
            std::string_view rest(v);
            for (;;) {
                auto comma = rest.find(',');
                int cut = number<int>(rest.substr(0, comma));
                if (!o.cuts->empty() && cut <= o.cuts->back()) throw Usage("Cuts must increase");
                o.cuts->push_back(cut);
                if (comma == rest.npos) break;
                rest.remove_prefix(comma+1);
            }
        } else throw Usage("Unknown option: " + k);
    }
    if (j.count == 0) throw Usage("Expected positive --count");
    if (!o.source_transfer.empty() || !o.source_primaries.empty()) {
        if (j.source.empty() || (o.source_primaries != "rec709" && o.source_primaries != "rec2020") ||
            (o.source_transfer != "gamma24" && o.source_transfer != "gamma22" &&
             o.source_transfer != "srgb" && o.source_transfer != "rec709"))
            throw Usage("Give source directory, transfer and primaries together");
    }
    if (o.primaries.empty() || o.referred.empty() || o.unit_nits <= 0)
        throw Usage("Render primaries, unit nits and reference are required");
    return j;
}

std::vector<fs::path> sequence(const fs::path& dir, const std::string& ext) {
    std::vector<fs::path> result;
    for (const auto& entry : fs::directory_iterator(dir)) {
        auto name = entry.path().filename().string();
        for (char& c : name) if (c >= 'A' && c <= 'Z') c = char(c + ('a'-'A'));
        if (name.ends_with(ext) && !name.ends_with(".mattes.exr") && entry.is_regular_file())
            result.push_back(entry.path());
    }
    if (result.empty()) throw ErrorQA("No " + ext + " frames in " + dir.string());
    std::sort(result.begin(), result.end());
    return result;
}

std::optional<int> frame_number(const fs::path& path) {
    const auto stem = path.stem().string();
    const auto end = stem.find_last_of("0123456789");
    if (end == stem.npos) return {};
    const auto begin = stem.find_last_not_of("0123456789", end) + 1;
    try { return number<int>(stem.substr(begin, end+1-begin)); }
    catch (const Usage&) { throw ErrorQA("Frame number out of range: " + stem); }
}

void check_space(const ExrImage& img, const std::string& space, const fs::path& path,
                 const std::string& option = "--primaries") {
    const Chromaticities p3{0.680,0.320,0.265,0.690,0.150,0.060,0.3127,0.3290};
    const auto& xy = space == "ap0" ? kAp0Chromaticities : space == "ap1" ? kAp1Chromaticities :
                     space == "rec709" ? kRec709Chromaticities : space == "rec2020" ? kRec2020Chromaticities : p3;
    for (const auto& [key, bytes] : img.attributes) {
        if (key != "chromaticities") continue;
        if (bytes.size() != 8*sizeof(float)) throw ErrorQA("Invalid EXR chromaticities in " + path.string());
        for (std::size_t i = 0; i < 8; ++i) {
            float v;
            std::memcpy(&v, bytes.data()+i*sizeof(float), sizeof(float));
            if (!std::isfinite(v) || std::abs(v-xy[i]) > 0.0001)
                throw ErrorQA("EXR chromaticities conflict with " + option + " in " + path.string());
        }
    }
}

void add_frame(ReportMeter& meter, const fs::path& path, const std::string& space,
               const fs::path& source) {
    auto img = read_exr(path);
    if (!img) throw ErrorQA(path.string() + ": " + img.error().message);
    check_space(*img, space, path);
    const auto& p = img->pixels;
    if (p.channels() < 3) throw ErrorQA("Expected RGB in " + path.string());
    ReportFrame f;
    f.number = frame_number(path);
    f.width = p.width();
    f.height = p.height();
    std::vector<float> rgb(p.plane_size()*3);
    for (std::size_t i = 0; i < p.plane_size(); ++i)
        for (int c = 0; c < 3; ++c) rgb[3*i+c] = p.plane(c)[i];
    f.rgb = rgb;
    if (img->reconstruction_mask) f.reconstructed = img->reconstruction_mask->span();
#ifdef RUDRA_HAVE_STILL_DECODE
    std::vector<std::uint8_t> codes;
    if (!source.empty()) {
        if (frame_number(source) != f.number) throw ErrorQA("Source numbering mismatch at " + source.string());
        auto decoded = read_qa_codes(source, f.width, f.height);
        if (!decoded) throw ErrorQA(decoded.error().message);
        codes = std::move(decoded).value();
        f.codes = codes;
    }
#else
    (void)source;
#endif
    meter.add(f);
}

// Exclusive creation keeps competing jobs from replacing an existing report.
// Publish JSON last so a pipeline watching for JSON can also read the Markdown.
void write_new(const fs::path& path, const std::string& data) {
#ifdef _WIN32
    auto* file = _wfopen(path.c_str(), L"wbx");
#else
    auto* file = std::fopen(path.c_str(), "wbx");
#endif
    if (!file) throw ErrorQA("Cannot create " + path.string() + " exclusively. Choose a new --out directory");
    const auto n = std::fwrite(data.data(), 1, data.size(), file);
    if (std::fclose(file) != 0 || n != data.size()) {
        fs::remove(path);
        throw ErrorQA("Failed writing " + path.string());
    }
}

void write_pair(const fs::path& md, const fs::path& json, const Report& report) {
    write_new(md, report.markdown);
    try { write_new(json, report.json); }
    catch (...) {
        fs::remove(md);
        throw;
    }
}

fs::path beside(const fs::path& output, const char* suffix) {
    auto path = output.parent_path() / output.stem();
    path += suffix;
    return path;
}

int run(Job j) {
    auto paths = sequence(j.render, ".exr");
    if (j.first >= paths.size()) throw ErrorQA("Empty frame range");
    const auto count = std::min(paths.size()-j.first, j.count.value_or(paths.size()));
    if (j.opt.cuts && std::size_t(j.opt.cuts->back()) >= count) throw Usage("Cut outside selected range");
    const auto sources = j.source.empty() ? std::vector<fs::path>{} : sequence(j.source, ".png");
    if (!sources.empty() && sources.size() != paths.size()) throw ErrorQA("Render and source counts differ");
    j.opt.render_path = j.render.string();
    j.opt.first_file = paths[j.first].filename().string();
    j.opt.last_file = paths[j.first+count-1].filename().string();
    ReportMeter meter(j.opt);
    for (auto i = j.first; i < j.first+count; ++i)
        add_frame(meter, paths[i], j.opt.primaries, sources.empty() ? fs::path{} : sources[i]);
    const auto report = meter.report(j.declared);
    fs::create_directories(j.out);
    const auto md = j.out / "qa_report.md", json = j.out / "qa_report.json";
    write_pair(md, json, report);
    std::printf("%s%s: %s\n", report.verdict.c_str(), report.complete ? "" : " (incomplete)", json.string().c_str());
    return report.verdict == "FAIL" ? 1 : 0;
}
} // namespace

bool verify_linear_colour(const std::vector<fs::path>& frames, const std::string& space) {
    try {
        for (const auto& path : frames) {
            auto ext = path.extension().string();
            for (char& c : ext) if (c >= 'A' && c <= 'Z') c = char(c + ('a'-'A'));
            if (ext == ".npy") continue;
            if (ext != ".exr") throw ErrorQA("Expected linear EXR or NPY input");
            const auto img = read_exr(path);
            if (!img) throw ErrorQA(path.string() + ": " + img.error().message);
            check_space(*img, space, path, "--source-space");
        }
        return true;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "rudra-native deliver: %s\n", e.what());
        return false;
    }
}

bool qa_paths_available(const fs::path& output) {
    for (const char* suffix : {"_qa.json", "_qa.md"}) {
        const auto path = beside(output, suffix);
        std::error_code ec;
        if (fs::symlink_status(path, ec).type() != fs::file_type::not_found) {
            std::fprintf(stderr, "Cannot reserve QA output %s. Choose a new render name.\n", path.string().c_str());
            return false;
        }
    }
    return true;
}

int qa_publish(const fs::path& output, const qa::ReportMeter& meter, const std::string& stage) {
    try {
        auto hash = sha256_file(output);
        if (!hash) throw ErrorQA(hash.error().message);
        auto report = meter.report({}, false, {output.string(), *hash, stage});
        auto json = beside(output, "_qa.json");
        write_pair(beside(output, "_qa.md"), json, report);
        std::fprintf(stderr, "QA %s%s: %s\n", report.verdict.c_str(),
                     report.complete ? "" : " (incomplete)", json.string().c_str());
        return report.verdict == "FAIL" ? 1 : 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "Render saved, QA publication failed: %s\n", e.what());
        return 2;
    }
}

int qa_saved_master(const fs::path& output, const std::string& container) {
    try {
        qa::ReportOptions opt;
        opt.primaries = container == "aces" ? "ap0" : container == "acescg" ? "ap1" :
                        container == "rec709" ? "rec709" : "rec2020";
        opt.unit_nits = 203;
        opt.referred = "scene";
        qa::ReportMeter meter(opt);
        add_frame(meter, output, opt.primaries, {});
        return qa_publish(output, meter, "saved_exr");
    } catch (const std::exception& e) {
        std::fprintf(stderr, "Master saved, QA readback failed: %s\n", e.what());
        return 2;
    }
}

int cmd_qa(const std::vector<std::string>& args) {
    if (args.size() == 1 && args.front() == "--help") {
        std::fputs(help, stdout);
        return 0;
    }
    try { return run(parse(args)); }
    catch (const Usage& e) {
        std::fprintf(stderr, "rudra-native qa: %s\n%s", e.what(), help);
        return 64;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "rudra-native qa: %s\n", e.what());
        return 2;
    }
}
} // namespace rudra
