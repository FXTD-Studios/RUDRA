#include "rudra/media/sequence.hpp"

#include <cstdio>
#include <map>
#include <mutex>

#include "rudra/platform/hash.hpp"
#include "rudra/platform/process.hpp"

#include <algorithm>
#include <cmath>
#include <cctype>
#include <cstdlib>

namespace rudra {
namespace fs = std::filesystem;
namespace {

// 1.3.3 (30 Nov 2026): names and paths as UTF-8 on every platform. std::filesystem's string() is the ANSI code page on
// Windows and throws for a name that code page cannot spell (an Arabic file name on an English Windows), which a drop
// of such a frame turned into a crash; run_process takes UTF-8, and the app hands paths in as UTF-8.
std::string utf8_of(const fs::path& p) {
    const auto s = p.u8string();
    return std::string(s.begin(), s.end());
}
fs::path path_from_utf8(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }

// natural_key: re.split(r"(\d+)") gives text at even positions, digits at odd.
std::vector<std::string> split_digits(const std::string& s) {
    std::vector<std::string> parts{""};
    bool digits = false;
    for (char c : s) {
        const bool d = std::isdigit(static_cast<unsigned char>(c)) != 0;
        if (d != digits) {
            parts.emplace_back();
            digits = d;
        }
        parts.back() += c;
    }
    if (digits) parts.emplace_back();   // the split always ends on text
    return parts;
}

int compare_number(const std::string& a, const std::string& b) {
    const auto sa = a.find_first_not_of('0'), sb = b.find_first_not_of('0');
    const std::string na = sa == std::string::npos ? "" : a.substr(sa), nb = sb == std::string::npos ? "" : b.substr(sb);
    if (na.size() != nb.size()) return na.size() < nb.size() ? -1 : 1;
    return na.compare(nb) < 0 ? -1 : (na == nb ? 0 : 1);
}

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// Path.suffix: the last dot-part, but a name that is only a leading dot has none.
std::string suffix_of(const fs::path& p) {
    const std::string n = utf8_of(p.filename());
    const auto dot = n.rfind('.');
    if (dot == std::string::npos || dot == 0 || dot == n.size() - 1) return {};
    return n.substr(dot);
}

std::string strip(std::string s, const char* chars) {
    const auto b = s.find_first_not_of(chars);
    if (b == std::string::npos) return {};
    const auto e = s.find_last_not_of(chars);
    return s.substr(b, e - b + 1);
}

// PurePath's lexical clean-up, so messages and names read as str(Path) does:
// repeated separators collapse, "." parts and a trailing separator go, and
// an empty result is ".". ".." is kept, as pathlib keeps it.
fs::path pathlib_clean(const std::string& s) {
#if defined(_WIN32)
    const auto is_sep = [](char c) { return c == '/' || c == '\\'; };
    const char sep = '\\';
#else
    const auto is_sep = [](char c) { return c == '/'; };
    const char sep = '/';
#endif
    std::string out, part;
    const bool absolute = !s.empty() && is_sep(s[0]);
    std::vector<std::string> parts;
    for (std::size_t i = 0; i <= s.size(); ++i) {
        if (i == s.size() || is_sep(s[i])) {
            if (!part.empty() && part != ".") parts.push_back(part);
            part.clear();
        } else {
            part += s[i];
        }
    }
    if (absolute) out += sep;
    for (std::size_t i = 0; i < parts.size(); ++i) out += (i ? std::string(1, sep) : std::string()) + parts[i];
    if (out.empty()) out = ".";
    return path_from_utf8(out);
}

}  // namespace

namespace {

// The last run of digits in a name without its extension: the text before it and after it.
bool split_last_number(const std::string& stem, std::string& pre, std::string& post, std::size_t& digits) {
    std::size_t end = stem.size();
    while (end > 0 && !std::isdigit(static_cast<unsigned char>(stem[end - 1]))) --end;
    std::size_t begin = end;
    while (begin > 0 && std::isdigit(static_cast<unsigned char>(stem[begin - 1]))) --begin;
    if (begin == end) return false;
    pre = stem.substr(0, begin), post = stem.substr(end), digits = end - begin;
    return true;
}

struct Numbered {
    long long number = 0;
    fs::path path;
    std::size_t width = 0;   // the digits as written: 4 for 0998
};

// A frame's name split at its last run of digits: what the files of one sequence share (pre, post, extension in any
// case) and its own number. False for a name without digits.
struct NameParts {
    std::string pre, post, ext;
    long long number = 0;
    std::size_t width = 0;
    std::string key() const { return pre + '\x01' + post + '\x01' + ext; }
};
bool name_parts(const fs::path& p, NameParts& out) {
    const std::string stem = utf8_of(p.stem());
    if (!split_last_number(stem, out.pre, out.post, out.width)) return false;
    // The whole digit run (PR review: capped at 10^9 before, so shot.10000000000 and shot.10000000001 were one frame);
    // past 18 significant digits a long long would overflow: such a name is not a frame number, it stays apart.
    long long n = 0;
    std::size_t significant = 0;
    for (std::size_t i = out.pre.size(); i < out.pre.size() + out.width; ++i) {
        if (n == 0 && stem[i] == '0') continue;
        if (++significant > 18) return false;
        n = n * 10 + (stem[i] - '0');
    }
    out.number = n;
    out.ext = lower(utf8_of(p.extension()));
    return true;
}
std::string pattern_of(const NameParts& n, const fs::path& p) {
    return n.pre + std::string(n.width, '#') + n.post + utf8_of(p.extension());
}
void sort_numbered(std::vector<Numbered>& found) {
    std::stable_sort(found.begin(), found.end(), [](const Numbered& a, const Numbered& b) {
        return a.number != b.number ? a.number < b.number
                                    : natural_less(utf8_of(a.path.filename()), utf8_of(b.path.filename()));
    });
}

// The files beside `frame` that differ from it only in that run of digits, with their numbers, in number order.
// Empty for a name without digits.
std::vector<Numbered> numbered_siblings(const fs::path& frame, std::string* pattern) {
    NameParts key;
    if (!name_parts(frame, key)) return {};
    std::vector<Numbered> found;
    std::error_code ec;
    for (const auto& e : fs::directory_iterator(frame.parent_path().empty() ? fs::path(".") : frame.parent_path(), ec)) {
        NameParts o;
        if (!e.is_regular_file(ec) || !name_parts(e.path(), o) || o.pre != key.pre || o.post != key.post || o.ext != key.ext)
            continue;
        found.push_back({o.number, e.path(), o.width});
    }
    sort_numbered(found);
    if (pattern) *pattern = pattern_of(key, frame);
    return found;
}

// The sequence `frame` belongs to, from its numbered siblings `found` (in number order; empty for a still).
NumberedSequence sequence_from(const fs::path& frame, const std::vector<Numbered>& found, std::string pattern, bool asked = false) {
    NumberedSequence s;
    s.pattern = found.empty() ? utf8_of(frame.filename()) : std::move(pattern);
    // One file per number: SH010.1000.exr and SH010.01000.exr are the same frame; the first in natural order is kept.
    std::vector<const Numbered*> unique;
    for (const auto& f : found)
        if (unique.empty() || unique.back()->number != f.number) unique.push_back(&f);
    // Frames, not variants that happen to differ in a number (png8_rgb.png and png16_rgb.png, tiff8 and tiff16): the
    // numbers are padded to one width of 2 digits or more (0001, 1001), or there are 3 or more of them that fill at
    // least half of their range (frame1 ... frame12).
    bool frames = unique.size() >= 2;
    if (frames) {
        const std::size_t w = unique.front()->width;
        const bool padded = w >= 2 && std::all_of(unique.begin(), unique.end(), [w](const Numbered* f) { return f->width == w; });
        const long long range = unique.back()->number - unique.front()->number + 1;
        frames = asked || padded || (unique.size() >= 3 && static_cast<long long>(unique.size()) * 2 >= range);
    }
    if (!frames) {   // a still, a numbered frame alone, or variants: this file by itself
        s.files = s.frames = {frame};
        for (const auto* f : unique)
            if (f->path.filename() == frame.filename()) s.first = s.last = f->number;
        return s;
    }
    for (const auto* f : unique) s.files.push_back(f->path);
    s.first = unique.front()->number;
    s.last = unique.back()->number;
    const long long span = s.last - s.first + 1;
    // Frame numbers run in steps of one with the odd gap; numbers ten times sparser than that are not frames.
    if (span > static_cast<long long>(unique.size()) * 10 + 100) {
        s.frames = s.files;
        return s;
    }
    s.frames.reserve(static_cast<std::size_t>(span));
    std::size_t at = 0;   // the first file whose number is >= n
    for (long long n = s.first; n <= s.last; ++n) {
        while (unique[at]->number < n) ++at;
        if (unique[at]->number == n) {
            s.frames.push_back(unique[at]->path);
            continue;
        }
        s.missing.push_back(n);
        const Numbered& before = *unique[at - 1];   // at > 0: first is a file
        const Numbered& after = *unique[at];
        s.frames.push_back(n - before.number <= after.number - n ? before.path : after.path);
    }
    return s;
}

}  // namespace

std::vector<fs::path> numbered_sequence_of(const fs::path& frame) {
    auto found = numbered_siblings(frame, nullptr);
    if (found.empty()) return {frame};
    std::vector<fs::path> out;
    for (auto& f : found) out.push_back(std::move(f.path));
    return out;
}

NumberedSequence numbered_sequence(const fs::path& frame, bool asked) {
    std::string pattern;
    const auto found = numbered_siblings(frame, &pattern);
    return sequence_from(frame, found, std::move(pattern), asked);
}

std::vector<NumberedSequence> numbered_sequences_in(const fs::path& folder) {
    std::vector<fs::path> stills;
    std::error_code ec;
    for (const auto& e : fs::directory_iterator(folder, ec)) {
        if (!e.is_regular_file(ec)) continue;
        const std::string suf = lower(suffix_of(e.path()));
        if (std::find(frame_suffixes().begin(), frame_suffixes().end(), suf) != frame_suffixes().end())
            stills.push_back(e.path());
    }
    std::stable_sort(stills.begin(), stills.end(), [](const fs::path& x, const fs::path& y) {
        return natural_less(utf8_of(x.filename()), utf8_of(y.filename()));
    });
    // 1.3.3: one listing, grouped in memory (a folder of a thousand stills was a thousand listings).
    std::map<std::string, std::vector<Numbered>> groups;
    for (const auto& p : stills)
        if (NameParts n; name_parts(p, n)) groups[n.key()].push_back({n.number, p, n.width});
    for (auto& g : groups) sort_numbered(g.second);
    std::vector<NumberedSequence> out;
    std::map<std::string, bool> sequence_of;   // a group seen: whether it is one sequence (then already in `out`)
    for (const auto& p : stills) {
        NameParts n;
        if (!name_parts(p, n)) {   // no digits: a still
            out.push_back(sequence_from(p, {}, {}));
            continue;
        }
        const std::string key = n.key();
        if (const auto it = sequence_of.find(key); it != sequence_of.end() && it->second) continue;
        NumberedSequence s = sequence_from(p, groups[key], pattern_of(n, p));
        sequence_of[key] = s.numbered();
        out.push_back(std::move(s));
    }
    return out;
}

std::string missing_frames_text(const std::vector<long long>& missing, std::size_t max_ranges) {
    std::vector<std::pair<long long, long long>> ranges;
    for (long long n : missing) {
        if (!ranges.empty() && ranges.back().second + 1 == n) ranges.back().second = n;
        else ranges.emplace_back(n, n);
    }
    std::string out;
    for (std::size_t i = 0; i < ranges.size() && i < max_ranges; ++i) {
        out += (i ? ", " : "") + std::to_string(ranges[i].first);
        if (ranges[i].second != ranges[i].first) out += "-" + std::to_string(ranges[i].second);
    }
    if (ranges.size() > max_ranges) out += " and " + std::to_string(ranges.size() - max_ranges) + " more";
    return out;
}

const std::vector<std::string>& frame_suffixes() {
    // 1.3.2: .exr (linear Rec.709 SDR, read by still.cpp as BT.1886 codes); 1.3.3: .dpx (through ffmpeg)
    static const std::vector<std::string> s{".bmp", ".dpx", ".exr", ".jpeg", ".jpg", ".png", ".tif", ".tiff", ".webp"};
    return s;
}
const std::vector<std::string>& video_suffixes() {
    static const std::vector<std::string> s{".avi", ".m2ts", ".m4v", ".mkv", ".mov", ".mp4", ".mxf", ".ts", ".webm"};
    return s;
}

bool natural_less(const std::string& a, const std::string& b) {
    const auto pa = split_digits(a), pb = split_digits(b);
    for (std::size_t i = 0; i < std::min(pa.size(), pb.size()); ++i) {
        int c;
        if (i % 2) c = compare_number(pa[i], pb[i]);
        else {
            const std::string la = lower(pa[i]), lb = lower(pb[i]);
            c = la < lb ? -1 : (la == lb ? 0 : 1);
        }
        if (c) return c < 0;
    }
    return pa.size() < pb.size();
}

namespace {
// Cache folder -> the video it holds frames of. Never destroyed: an engine's
// decode worker can still ask for a movie frame while the process exits, and
// locking a destroyed mutex aborts on macOS ("mutex lock failed").
struct Videos {
    std::mutex mu;
    // Bound the lock count for long movies. Keep the cache registry free
    // while FFmpeg decodes a frame for the viewer or a tracking worker.
    std::mutex extraction[64];
    std::map<fs::path, FrameSequence> by_cache;
};
Videos& videos() {
    static Videos* v = new Videos;
    return *v;
}

void register_video(const FrameSequence& seq) {
    Videos& v = videos();
    std::lock_guard lk(v.mu);
    v.by_cache[seq.cache] = seq;
}

std::optional<FrameSequence> video_of(const fs::path& frame) {
    Videos& v = videos();
    std::lock_guard lk(v.mu);
    const auto it = v.by_cache.find(frame.parent_path());
    if (it == v.by_cache.end()) return std::nullopt;
    return it->second;
}
}  // namespace

Result<FrameSequence> open_sequence(const std::string& raw) {
    std::string s = strip(raw, " \t\r\n\v\f");
    if (s.empty()) return make_error(ErrorCode::InvalidArgument, "No path given.");
    s = strip(strip(s, "\""), "'");
    if (!s.empty() && s[0] == '~') {
        const char* home = std::getenv("HOME");
#if defined(_WIN32)
        if (!home) home = std::getenv("USERPROFILE");
#endif
        if (home && (s.size() == 1 || s[1] == '/' || s[1] == '\\')) s = std::string(home) + s.substr(1);
    }
    const fs::path path = pathlib_clean(s);
    std::error_code ec;
    if (!fs::exists(path, ec)) return make_error(ErrorCode::NotFound, "Nothing at " + utf8_of(path));
    FrameSequence seq;
    seq.path = path;
    if (fs::is_directory(path, ec)) {
        for (const auto& e : fs::directory_iterator(path, ec)) {
            if (!e.is_regular_file(ec)) continue;
            const std::string suf = lower(suffix_of(e.path()));
            if (std::find(frame_suffixes().begin(), frame_suffixes().end(), suf) != frame_suffixes().end())
                seq.frames.push_back(e.path());
        }
        std::stable_sort(seq.frames.begin(), seq.frames.end(), [](const fs::path& x, const fs::path& y) {
            return natural_less(utf8_of(x.filename()), utf8_of(y.filename()));
        });
        if (seq.frames.empty()) {
            std::string looked;
            for (const auto& f : frame_suffixes()) looked += (looked.empty() ? "" : " ") + f;
            return make_error(ErrorCode::NotFound, "No frames in " + utf8_of(path.filename()) + ". Looked for " + looked);
        }
        return seq;
    }
    const std::string suf = lower(suffix_of(path));
    if (std::find(video_suffixes().begin(), video_suffixes().end(), suf) == video_suffixes().end()) {
        std::string list;
        for (const auto& v : video_suffixes()) list += (list.empty() ? "" : "/") + v.substr(1);
        return make_error(ErrorCode::Unsupported, utf8_of(path.filename()) +
                                                      " is not a folder or a video RUDRA can read. Point at a folder of "
                                                      "frames, or a " + list + " file.");
    }
    if (!find_executable("ffmpeg") || !find_executable("ffprobe"))
        return make_error(ErrorCode::Unsupported,
                          "ffmpeg is not on PATH, so video cannot be read. Install it (winget install Gyan.FFmpeg) and "
                          "restart the server, or point at a folder of frames instead.");
    seq.kind = "video";
    // Inspect stream headers only; do not scan every frame a second time.
    auto headers = run_process({"ffprobe", "-v", "error", "-select_streams", "v:0",
                                "-show_streams", "-of", "json", utf8_of(path)});
    if (headers && headers->exit_code == 0) {
        auto parsed = parse_video_probe(headers->out);
        if (parsed && !parsed->video_streams.empty()) seq.stream = parsed->video_streams.front();
    }
    auto first_line = [&](std::vector<std::string> extra) -> std::string {
        std::vector<std::string> argv = {"ffprobe", "-v", "error", "-select_streams", "v:0"};
        argv.insert(argv.end(), extra.begin(), extra.end());
        argv.insert(argv.end(), {"-of", "default=nokey=1:noprint_wrappers=1", utf8_of(path)});
        auto r = run_process(argv);
        if (!r) return {};
        const std::string out = strip(r->out, " \t\r\n");
        return out.substr(0, out.find_first_of("\r\n"));
    };
    // _probe: the rate as a float (24 when it cannot be read), the count by packets.
    double fps = 24.0;
    const std::string rate = first_line({"-show_entries", "stream=avg_frame_rate"});
    if (const auto slash = rate.find('/'); slash != std::string::npos) {
        char* e1 = nullptr;
        char* e2 = nullptr;
        const std::string a = rate.substr(0, slash), b = rate.substr(slash + 1);
        const double num = std::strtod(a.c_str(), &e1), den = std::strtod(b.c_str(), &e2);
        if (e1 && *e1 == '\0' && e2 && *e2 == '\0' && !a.empty() && !b.empty()) fps = den != 0 ? num / den : 24.0;
    }
    // 11 Dec 2026 (audit C3): the count and each frame's own time from the packets' timestamps, in one pass of
    // ffprobe that decodes nothing (as -count_packets did). A frame is then fetched at its own time, so a movie whose
    // frames are not evenly spaced (a phone that dropped frames) gives every frame once, in order; seeking to
    // index / average rate repeated some frames and skipped others.
    std::vector<double> pts;
    bool pts_known = true;
    std::string probe_problem;   // 24 Dec 2026: why ffprobe gave nothing, in its own words
    {
        auto r = run_process({"ffprobe", "-v", "error", "-select_streams", "v:0", "-show_entries", "packet=pts_time",
                              "-of", "csv=p=0", utf8_of(path)});
        if (!r) {
            probe_problem = r.error().message;
        } else if (r->exit_code != 0) {
            // The first line: a broken install says "dyld: Library not loaded: ..." there, a bad file its fault.
            const std::string err = strip(r->err, " \t\r\n");
            probe_problem = strip(err.substr(0, err.find('\n')), " \t\r");
            if (probe_problem.empty()) probe_problem = "ffprobe stopped with code " + std::to_string(r->exit_code);
        }
        if (r && r->exit_code == 0) {
            std::size_t at = 0;
            while (at < r->out.size()) {
                std::size_t end = r->out.find('\n', at);
                if (end == std::string::npos) end = r->out.size();
                const std::string line = strip(r->out.substr(at, end - at), " \t\r,");
                at = end + 1;
                if (line.empty()) continue;
                char* e = nullptr;
                const double v = std::strtod(line.c_str(), &e);
                if (e && *e == '\0' && std::isfinite(v)) pts.push_back(v);
                else pts_known = false;   // N/A: a packet without a time
            }
        }
    }
    const int count = int(pts.size());
    if (!count)
        return make_error(ErrorCode::NotFound, "ffprobe found no video frames in " + utf8_of(path.filename()) +
                                                   (probe_problem.empty() ? "" : ": " + probe_problem));
    seq.fps = fps;
    if (pts_known) {
        std::sort(pts.begin(), pts.end());   // decode order to display order
        double start = pts.front();
        const std::string fmt_start = first_line({"-show_entries", "format=start_time"});
        if (char* e = nullptr; !fmt_start.empty()) {
            const double t0 = std::strtod(fmt_start.c_str(), &e);
            if (e && *e == '\0' && std::isfinite(t0) && t0 <= pts.front()) start = t0;   // -ss counts from here
        }
        const double period = 1.0 / std::max(fps, 1e-6);
        for (int i = 0; i < count; ++i) {
            seq.frame_times.push_back(pts[std::size_t(i)] - start);
            if (std::fabs((pts[std::size_t(i)] - pts.front()) - double(i) * period) > 0.5 * period) seq.variable_rate = true;
        }
    }
    // 11 Dec 2026 (audit C1): the cache is this file's, not this path's: its size and modification time are in the
    // folder's name, so a movie rendered again at the same path never shows (or masters) the old movie's frames.
    std::string identity = utf8_of(fs::weakly_canonical(fs::absolute(path, ec), ec));
    {
        std::error_code e2;
        const auto size = fs::file_size(path, e2);
        const auto when = fs::last_write_time(path, e2).time_since_epoch().count();
        identity += "|" + std::to_string(e2 ? 0 : size) + "|" + std::to_string(e2 ? 0 : (long long)when) + "|" +
                    std::to_string(count);
    }
    const std::string token = sha1_hex(std::as_bytes(std::span(identity.data(), identity.size()))).substr(0, 16);
    seq.cache = fs::temp_directory_path() / "rudra_seq" / token;
    fs::create_directories(seq.cache, ec);
    for (int i = 0; i < count; ++i) {
        char name[32];
        std::snprintf(name, sizeof name, "%06d.png", i);
        seq.frames.push_back(seq.cache / name);
    }
    register_video(seq);
    return seq;
}

std::string FrameSequence::name_of(int index) const {
    if (kind == "frames") return utf8_of(frames.at(std::size_t(index)).filename());
    char n[16];
    std::snprintf(n, sizeof n, "_%06d", index + 1);
    return utf8_of(path.stem()) + n;
}

std::string video_rgb_scale_options(const std::optional<VideoStreamInfo>& stream) {
    if (!stream) return {};
    const std::string& pix = stream->pix_fmt;
    if (pix.rfind("rgb", 0) == 0 || pix.rfind("bgr", 0) == 0 || pix.rfind("gbr", 0) == 0 || pix.rfind("argb", 0) == 0 ||
        pix.rfind("abgr", 0) == 0 || pix.rfind("gray", 0) == 0 || pix.rfind("ya", 0) == 0)
        return {};
    const std::string cs = stream->color_space.value_or("");
    std::string matrix;
    if (cs == "bt709") matrix = "bt709";
    else if (cs == "bt2020nc" || cs == "bt2020c") matrix = "bt2020";
    else if (cs == "smpte170m" || cs == "bt470bg") matrix = "bt601";
    else if (cs == "smpte240m") matrix = "smpte240m";
    else if (cs == "fcc") matrix = "fcc";
    else matrix = stream->height >= 720 || stream->width > 1024 ? "bt709" : "bt601";   // untagged, or not one swscale has
    const std::string cr = stream->color_range.value_or("");
    const bool full = cr == "pc" || (cr != "tv" && pix.rfind("yuvj", 0) == 0);
    return "in_color_matrix=" + matrix + ":in_range=" + (full ? "full" : "limited") + ":out_range=full";
}

Result<fs::path> sequence_frame_file(const FrameSequence& seq, int index) {
    if (index < 0 || index >= seq.count())
        return make_error(ErrorCode::InvalidArgument,
                          "frame " + std::to_string(index) + " is outside 0.." + std::to_string(seq.count() - 1));
    const fs::path cached = seq.frames[std::size_t(index)];
    if (seq.kind == "frames") return cached;
    std::error_code ec;
    if (fs::is_regular_file(cached, ec)) return cached;
    // Both requests use the same temporary PNG. A waiting reader can
    // consume the first reader's completed file after the atomic rename.
    std::lock_guard lock(videos().extraction[fs::hash_value(cached) % 64]);
    if (fs::is_regular_file(cached, ec)) return cached;
    // _extract: one frame, by seeking rather than decoding everything before it. 11 Dec 2026 (audit C3): to the frame's
    // own time, a quarter of a frame early, so accurate seeking lands on it whatever the rounding; index / fps when the
    // packets had no times.
    const double fps = std::max(seq.fps.value_or(24.0), 1e-6);
    const double when = std::size_t(index) < seq.frame_times.size()
                             ? std::max(0.0, seq.frame_times[std::size_t(index)] - 0.25 / fps)
                             : index / fps;
    char ss[64];
    std::snprintf(ss, sizeof ss, "%.6f", when);
    fs::path partial = cached;
    partial.replace_extension(".tmp.png");
    std::vector<std::string> argv = {"ffmpeg", "-v", "error", "-y", "-accurate_seek", "-ss", ss, "-i", utf8_of(seq.path)};
    // 11 Dec 2026 (audit C2): the video's own matrix and range (untagged: BT.709 from 720 lines), not ffmpeg's default.
    if (const std::string vf = video_rgb_scale_options(seq.stream); !vf.empty()) argv.insert(argv.end(), {"-vf", "scale=" + vf});
    // 12 Dec 2026: a movie of more than 8 bits is written at 16 bits, as the played path reads it (rgb48le). Left to
    // choose, the PNG encoder of some ffmpeg builds (gyan.dev 2025-01-05 git, first on PATH on the Windows test run of
    // 11 Dec) picks rgb24, so the paused frame lost its low bits and stepped against the playing one. The bundled
    // ffmpeg 7.1.1 already picks rgb48be here; an 8-bit movie is left as it was.
    if (seq.stream && pix_fmt_above_8_bits(seq.stream->pix_fmt)) argv.insert(argv.end(), {"-pix_fmt", "rgb48be"});
    argv.insert(argv.end(), {"-frames:v", "1", utf8_of(partial)});
    auto r = run_process(argv);
    if (!r || r->exit_code != 0 || !fs::is_regular_file(partial, ec)) {
        fs::remove(partial, ec);
        std::string last = "unknown error";
        if (r) {
            const std::string e = strip(r->err, " \t\r\n");
            if (!e.empty()) last = strip(e.substr(e.find_last_of('\n') == std::string::npos ? 0 : e.find_last_of('\n') + 1), "\r");
        }
        return make_error(ErrorCode::IoError, "ffmpeg could not read frame " + std::to_string(index) + ": " + last);
    }
    // Renamed last, so a cache entry never exists half-written.
    fs::rename(partial, cached, ec);
    if (ec) return make_error(ErrorCode::IoError, "ffmpeg could not read frame " + std::to_string(index) + ": " + ec.message());
    return cached;
}

Result<fs::path> ensure_frame_file(const fs::path& frame) {
    std::error_code ec;
    if (fs::is_regular_file(frame, ec)) return frame;
    if (auto v = video_of(frame)) {
        int index = 0;
        std::sscanf(utf8_of(frame.stem()).c_str(), "%d", &index);
        return sequence_frame_file(*v, index);
    }
    return frame;   // the decoder reports what is wrong with it
}

}  // namespace rudra
