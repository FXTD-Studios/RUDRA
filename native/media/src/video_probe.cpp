#include "rudra/media/video_probe.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <regex>
#include <cstdlib>
#include <numeric>

#include <nlohmann/json.hpp>

#include "rudra/platform/process.hpp"

namespace rudra {
namespace fs = std::filesystem;
using nlohmann::json;

namespace {

Error refuse(std::string message) { return make_error(ErrorCode::Unsupported, std::move(message)); }

std::optional<std::string> string_key(const json& j, const char* key) {
    const auto it = j.find(key);
    if (it == j.end() || !it->is_string()) return std::nullopt;
    return it->get<std::string>();
}

// Python float() of a JSON value: a number, or a string holding one.
std::optional<double> to_float(const json& v) {
    if (v.is_number()) return v.get<double>();
    if (!v.is_string()) return std::nullopt;
    const std::string s = v.get<std::string>();
    const char* begin = s.c_str();
    while (*begin == ' ' || *begin == '\t' || *begin == '\n') ++begin;
    char* end = nullptr;
    const double d = std::strtod(begin, &end);   // correctly rounded, as Python's float()
    if (end == begin) return std::nullopt;
    while (*end == ' ' || *end == '\t' || *end == '\n') ++end;
    if (*end) return std::nullopt;
    return d;
}

}  // namespace

Result<VideoProbe> parse_video_probe(std::string_view streams_json, std::string_view frames_json) {
    VideoProbe out;
    out.streams_json = std::string(streams_json);
    out.frames_json = std::string(frames_json);
    json info, frames;
    try {
        info = json::parse(streams_json);
        if (!frames_json.empty()) frames = json::parse(frames_json);
    } catch (const json::exception& e) {
        return make_error(ErrorCode::ParseError, "ffprobe output is not JSON", e.what());
    }
    const auto streams = info.find("streams");
    if (streams == info.end() || !streams->is_array())
        return make_error(ErrorCode::ParseError, "ffprobe output has no streams");
    for (const auto& s : *streams) {
        if (s.value("codec_type", "") != "video") continue;
        VideoStreamInfo v;
        v.index = s.value("index", 0);
        if (!s.contains("width") || !s.contains("height") || !s["width"].is_number_integer() ||
            !s["height"].is_number_integer())
            return make_error(ErrorCode::ParseError, "Video stream without a size");
        v.width = s["width"].get<int>();
        v.height = s["height"].get<int>();
        v.codec_name = s.value("codec_name", "");
        v.pix_fmt = s.value("pix_fmt", "");
        v.color_transfer = string_key(s, "color_transfer");
        v.color_primaries = string_key(s, "color_primaries");
        v.color_space = string_key(s, "color_space");
        v.color_range = string_key(s, "color_range");
        if (auto f = string_key(s, "field_order")) v.field_order = *f;
        if (auto f = string_key(s, "sample_aspect_ratio")) v.sample_aspect_ratio = *f;
        if (auto f = string_key(s, "avg_frame_rate")) v.avg_frame_rate = *f;
        if (auto f = string_key(s, "time_base")) v.time_base = *f;
        // rotation = float(tags.get('rotate', 0)); then each side data's rotation wins.
        if (const auto tags = s.find("tags"); tags != s.end() && tags->contains("rotate")) {
            const auto r = to_float((*tags)["rotate"]);
            if (!r) return make_error(ErrorCode::ParseError, "Unreadable rotate tag");
            v.rotation = *r;
        }
        if (const auto side = s.find("side_data_list"); side != s.end() && side->is_array()) {
            for (const auto& d : *side) {
                if (!d.contains("rotation")) continue;
                const auto r = to_float(d["rotation"]);
                if (!r) return make_error(ErrorCode::ParseError, "Unreadable display rotation");
                v.rotation = *r;
            }
        }
        out.video_streams.push_back(std::move(v));
    }
    if (!frames_json.empty()) {
        const auto list = frames.find("frames");
        if (list != frames.end() && list->is_array()) {
            for (const auto& f : *list) {
                VideoFrameInfo fi;
                if (f.contains("best_effort_timestamp_time")) fi.pts = to_float(f["best_effort_timestamp_time"]);
                fi.width = f.value("width", 0);
                fi.height = f.value("height", 0);
                out.frames.push_back(fi);
            }
        }
    }
    return out;
}

Result<VideoProbe> probe_video(const fs::path& file, rudra::stop_token stop, const fs::path& probe_executable) {
    if (stop.stop_requested()) return make_error(ErrorCode::Cancelled, "Video probing was cancelled");
    auto ffprobe = probe_executable.empty() ? require_executable("ffprobe") : Result<fs::path>(probe_executable);
    if (!ffprobe) return ffprobe.error();
    const std::string exe = ffprobe->string();
    const std::string path = file.string();
    auto streams = run_tool({exe, "-v", "error", "-show_streams", "-show_format", "-of", "json", path}, stop);
    if (!streams) return streams.error();
    auto frames = run_tool({exe, "-v", "error", "-show_streams", "-show_format", "-select_streams", "v:0",
                            "-show_frames", "-show_entries",
                            "frame=best_effort_timestamp_time,duration_time,pkt_duration_time,width,height,"
                            "color_transfer,color_primaries,color_space,color_range:frame_side_data",
                            "-of", "json", path}, stop);
    if (!frames) return frames.error();
    auto parsed = parse_video_probe(*streams, *frames);
    if (stop.stop_requested()) return make_error(ErrorCode::Cancelled, "Video probing was cancelled");
    return parsed;
}

bool has_alpha(std::string_view pix_fmt) {
    for (const char* s : {"rgba", "bgra", "argb", "abgr", "yuva", "gbrap", "ya"})
        if (pix_fmt.find(s) != std::string_view::npos) return true;
    return false;
}

Result<InputContract> input_contract(const VideoStreamInfo& stream, const VideoArgs& args) {
    if (stream.color_transfer == "smpte2084" || stream.color_transfer == "arib-std-b67")
        return refuse("Input is already HDR; this command accepts SDR only");
    const std::string& pix = stream.pix_fmt;
    if (has_alpha(pix)) {
        if (args.format != "prores4444") return refuse("Alpha input requires --format prores4444");
        if (args.alpha_mode != "straight")
            return refuse("Declare --alpha-mode straight; premultiplied input must be unpremultiplied first");
    }
    if (stream.field_order != "progressive" && stream.field_order != "unknown")
        return refuse("Interlaced input must be deinterlaced explicitly");
    if (std::fmod(stream.rotation, 360.0) != 0.0) return refuse("Bake the input display rotation before conversion");
    const std::string& sar = stream.sample_aspect_ratio;
    if (sar != "1:1" && sar != "0:1" && sar != "N/A")
        return refuse("Anamorphic input must be converted to square pixels explicitly");
    if (stream.width % 2 || stream.height % 2)
        return refuse("HDR10 4:2:0 requires even dimensions; crop or pad explicitly");

    auto pick = [](const std::optional<std::string>& tag,
                   std::initializer_list<std::pair<const char*, const char*>> map) -> std::string {
        if (!tag) return {};
        for (const auto& [from, to] : map)
            if (*tag == from) return to;
        return {};
    };
    std::string transfer = args.input_transfer;
    if (transfer == "auto")
        transfer = pick(stream.color_transfer, {{"bt709", "rec709"}, {"iec61966-2-1", "srgb"}, {"gamma22", "gamma22"}});
    std::string primaries = args.input_primaries;
    if (primaries == "auto") primaries = pick(stream.color_primaries, {{"bt709", "rec709"}, {"bt2020", "rec2020"}});
    const bool rgb = pix.starts_with("rgb") || pix.starts_with("bgr") || pix.starts_with("gbr");
    std::string matrix = args.input_matrix;
    if (matrix == "auto")
        matrix = rgb ? "gbr" : pick(stream.color_space, {{"bt709", "bt709"}, {"bt2020nc", "bt2020nc"}});
    std::string range = args.input_range;
    if (range == "auto") range = rgb ? "full" : pick(stream.color_range, {{"tv", "limited"}, {"pc", "full"}});
    for (const auto& [name, value] : {std::pair<const char*, const std::string*>{"transfer", &transfer},
                                      {"primaries", &primaries}, {"matrix", &matrix}, {"range", &range}}) {
        if (value->empty())
            return refuse(std::string("Missing/unsupported colour ") + name + "; specify --input-" + name);
    }
    if (rgb && (range != "full" || matrix != "gbr")) return refuse("RGB input requires full range and GBR matrix");
    return InputContract{transfer, primaries, matrix, range};
}

Result<VideoClock> video_timing(const VideoStreamInfo& stream, const std::vector<VideoFrameInfo>& frames) {
    // Fraction('0/0') raises in Python; here it is the same refusal as a zero rate.
    const auto fps = parse_fraction(stream.avg_frame_rate);
    if (!fps || fps->num <= 0 || frames.empty()) return refuse("No valid video frame rate/timestamps");
    std::vector<double> pts;
    pts.reserve(frames.size());
    for (const auto& f : frames) {
        if (!f.pts || !std::isfinite(*f.pts)) return refuse("Invalid video timestamps");
        pts.push_back(*f.pts);
    }
    const auto tb = parse_fraction(stream.time_base);
    if (!tb) return make_error(ErrorCode::ParseError, "Invalid video time base");
    const double tick = tb->value();
    const double tolerance = std::max(tick * 1.5, 0.000002);
    const double period = Fraction{fps->den, fps->num}.value();   // float(1 / fps)
    for (std::size_t i = 0; i < pts.size(); ++i) {
        if (std::fabs((pts[i] - pts[0]) - static_cast<double>(i) * period) > tolerance)
            return refuse("Variable frame rate or discontinuous timestamps: normalize explicitly before conversion");
    }
    return VideoClock{fps->str(), static_cast<int>(pts.size()), pts[0], static_cast<double>(pts.size()) * period,
                      tolerance};
}

std::string decoder_filter(const InputContract& contract, bool alpha) {
    const std::string matrix = contract.matrix == "bt709"      ? "709"
                               : contract.matrix == "bt2020nc" ? "2020_ncl"
                                                               : "gbr";
    return "zscale=matrixin=" + matrix + ":rangein=" + contract.range + ":matrix=gbr:range=full," +
           (alpha ? "format=gbrap16le,format=rgba64le" : "format=gbrp16le,format=rgb48le");
}

Result<VideoSource> open_video_source(const VideoProbe& probe, const VideoArgs& args) {
    if (probe.video_streams.size() != 1) return refuse("Select a source containing exactly one video stream");
    const VideoStreamInfo& stream = probe.video_streams.front();
    auto contract = input_contract(stream, args);
    if (!contract) return contract.error();
    auto clock = video_timing(stream, probe.frames);
    if (!clock) return clock.error();
    for (const auto& f : probe.frames)
        if (f.width != stream.width || f.height != stream.height)
            return refuse("Changing frame dimensions are unsupported");
    return VideoSource{stream, *contract, *clock, has_alpha(stream.pix_fmt), probe.streams_json};
}

Result<VideoSource> open_video_source(const fs::path& file, const VideoArgs& args) {
    auto probe = probe_video(file);
    if (!probe) return probe.error();
    return open_video_source(*probe, args);
}

Result<VideoSource> open_video_source_sdr(const VideoProbe& probe, std::vector<std::string>* assumed) {
    if (assumed) assumed->clear();
    auto strict = open_video_source(probe, VideoArgs{});
    if (strict || probe.video_streams.size() != 1) return strict;
    const VideoStreamInfo& s = probe.video_streams.front();
    VideoArgs a;
    auto known = [](const std::optional<std::string>& tag, std::initializer_list<const char*> ok) {
        if (!tag) return false;
        for (const char* k : ok)
            if (*tag == k) return true;
        return false;
    };
    if (!known(s.color_transfer, {"bt709", "iec61966-2-1", "gamma22", "smpte2084", "arib-std-b67"})) {
        a.input_transfer = "rec709";
        if (assumed) assumed->push_back("transfer");
    }
    if (!known(s.color_primaries, {"bt709", "bt2020"})) {
        a.input_primaries = "rec709";
        if (assumed) assumed->push_back("primaries");
    }
    if (a.input_transfer == "auto" && a.input_primaries == "auto") return strict;   // something else is missing
    auto v = open_video_source(probe, a);
    if (!v && assumed) assumed->clear();
    return v;
}

Result<VideoSource> open_video_source_sdr(const fs::path& file, std::vector<std::string>* assumed) {
    auto probe = probe_video(file);
    if (!probe) return probe.error();
    return open_video_source_sdr(*probe, assumed);
}

bool SourceWhiteProbe::present() const noexcept {
    const int k = 1 << std::max(bits - 8, 0);
    return measured && above_share() >= 1e-4 && max_code >= white_code + 2 * k;
}

int planar_luma_bits(std::string_view pix_fmt) {
    static const std::regex re(R"(yuva?4[0-4][0-4]p(?:(9|10|12|14|16)le)?)");
    std::cmatch m;
    if (!std::regex_match(pix_fmt.data(), pix_fmt.data() + pix_fmt.size(), m, re)) return 0;
    return m[1].matched ? std::atoi(m[1].str().c_str()) : 8;
}

bool pix_fmt_above_8_bits(std::string_view p) {
    if (p.size() < 3) return false;
    const std::string_view end = p.substr(p.size() - 2);
    if (end != "le" && end != "be") return false;
    std::size_t first = p.size() - 2;
    while (first > 0 && p[first - 1] >= '0' && p[first - 1] <= '9') --first;
    const std::string_view digits = p.substr(first, p.size() - 2 - first);
    if (digits.empty() || digits.size() > 3) return false;
    int n = 0;
    for (const char c : digits) n = n * 10 + (c - '0');
    if (n >= 100) n %= 100;   // y210, p210, p410, p216, p416, y212: the depth is the last two digits
    switch (n) {
        case 9: case 10: case 12: case 14: case 16: case 20: case 30: case 32: case 36: case 48: case 64: return true;
        default: return false;   // 565, 555, 444: packed 8-bit-or-less formats
    }
}

void add_source_white_samples(SourceWhiteProbe& s, const std::uint16_t* luma, std::size_t n) {
    for (std::size_t i = 0; i < n; ++i) {
        const int c = luma[i];
        s.max_code = std::max(s.max_code, c);
        if (c > s.white_code) ++s.above;
        else if (c < s.black_code) ++s.below;
    }
    s.samples += n;
}

Result<SourceWhiteProbe> probe_source_whites(const fs::path& file, const VideoStreamInfo& stream, int frames, double fps,
                                           int samples, rudra::stop_token stop, std::function<void()> before_sample) {
    SourceWhiteProbe s;
    const int bits = planar_luma_bits(stream.pix_fmt);
    const bool limited = stream.color_range.value_or("tv") == "tv";   // untagged YCbCr is read as limited
    if (bits == 0 || !limited || stream.width <= 0 || stream.height <= 0) return s;
    s.bits = bits;
    const int k = 1 << (bits - 8);
    s.white_code = 235 * k;
    s.black_code = 16 * k;
    auto ffmpeg = require_executable("ffmpeg");
    if (!ffmpeg) return ffmpeg.error();
    const std::size_t n = std::size_t(stream.width) * std::size_t(stream.height);
    const std::size_t bytes = bits == 8 ? 1 : 2;
    samples = std::max(1, samples);
    const double seconds = fps > 0 && frames > 1 ? (frames - 1) / fps : 0.0;   // to the last frame's start
    std::vector<std::uint16_t> luma(n);
    for (int i = 0; i < samples; ++i) {
        if (before_sample) before_sample();
        if (stop.stop_requested()) break;
        char at[32];
        std::snprintf(at, sizeof at, "%.3f", seconds > 0 ? seconds * (i + 0.5) / samples : 0.0);
        auto r = run_process({ffmpeg->string(), "-v", "error", "-nostdin", "-ss", at, "-i", file.string(), "-map",
                              "0:" + std::to_string(stream.index), "-frames:v", "1", "-f", "rawvideo", "-pix_fmt",
                              stream.pix_fmt, "-"},
                             stop);
        if (!r) return r.error();
        if (r->exit_code != 0 || r->out.size() < n * bytes) continue;   // a sample past the end: skip it
        const auto* p = reinterpret_cast<const unsigned char*>(r->out.data());   // the Y plane comes first
        for (std::size_t j = 0; j < n; ++j)
            luma[j] = bytes == 1 ? std::uint16_t(p[j]) : std::uint16_t(p[2 * j] | (p[2 * j + 1] << 8));
        add_source_white_samples(s, luma.data(), n);
        ++s.frames;
        if (seconds <= 0) break;   // no clock: the first frame only
    }
    s.measured = s.frames > 0;
    return s;
}

}  // namespace rudra
