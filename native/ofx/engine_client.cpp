#include "engine_client.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <cstdio>
#include <chrono>
#include <ctime>
#include <deque>
#include <fstream>
#include <memory>
#include <mutex>
#include <thread>

#include <nlohmann/json.hpp>

#include "rudra/platform/hash.hpp"
#include "rudra/platform/process.hpp"

namespace rudra::ofx_engine {
namespace fs = std::filesystem;
using nlohmann::json;

namespace {

// 1.3.3 (30 Nov 2026): the plug-in runs in the host's process, in the host's code page (RUDRA's own programs run in
// UTF-8, cmake/utf8.manifest; Nuke and Resolve do not). A narrow getenv or path::string() there mangles, or throws for,
// a name outside that code page: a Windows user name in Arabic put LOCALAPPDATA out of reach and stopped the learned
// route. The environment is read wide and paths go out as UTF-8, which Process and run_process read.
fs::path env_path(const char* name) {
#ifdef _WIN32
    const std::wstring wname(name, name + std::strlen(name));
    const wchar_t* v = _wgetenv(wname.c_str());
#else
    const char* v = std::getenv(name);
#endif
    return v && *v ? fs::path(v) : fs::path();
}

fs::path utf8_path(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }

std::string utf8(const fs::path& p) {
    const std::u8string u = p.u8string();
    return std::string(u.begin(), u.end());
}

std::string path_list(const std::vector<fs::path>& dirs) {
#ifdef _WIN32
    constexpr char sep = ';';
#else
    constexpr char sep = ':';
#endif
    std::string s;
    for (const auto& d : dirs) {
        if (!s.empty()) s.push_back(sep);
        s += utf8(d);
    }
    return s;
}

// What an engine's exit code means (Windows NTSTATUS codes for a program that never got going).
std::string exit_text(int code) {
    char hex[16];
    std::snprintf(hex, sizeof hex, "0x%08X", unsigned(code));
    switch (unsigned(code)) {
        case 0xC0000135u: return std::string("exit ") + hex + ": a DLL it needs was not found";
        case 0xC0000139u: return std::string("exit ") + hex + ": a DLL of another version was loaded (entry point not found)";
        case 0xC000007Bu: return std::string("exit ") + hex + ": a 32-bit or broken DLL was loaded";
        case 0xC0000005u: return std::string("exit ") + hex + ": it crashed";
        default: return "exit " + std::to_string(code) + (code < 0 || code > 255 ? std::string(" (") + hex + ")" : std::string());
    }
}

// The last line the engine wrote to its log, if any.
std::string log_tail(const fs::path& log) {
    std::ifstream f(log, std::ios::binary);
    std::string s((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ')) s.pop_back();
    if (s.empty()) return ": the log is empty";
    const auto nl = s.find_last_of('\n');
    std::string last = nl == std::string::npos ? s : s.substr(nl + 1);
    if (!last.empty() && last.back() == '\r') last.pop_back();
    if (last.size() > 300) last = last.substr(0, 300) + "...";
    return ": " + last;
}

void put16(std::vector<std::uint8_t>& b, std::uint16_t v) { b.push_back(std::uint8_t(v & 0xff)), b.push_back(std::uint8_t(v >> 8)); }
void put32(std::vector<std::uint8_t>& b, std::uint32_t v) {
    for (int i = 0; i < 4; ++i) b.push_back(std::uint8_t((v >> (8 * i)) & 0xff));
}

// The engine, one per host process.
class Engine {
public:
    Result<PlanarBuffer> master(const SdrImage& codes, double strength, const std::string& region_json) {
        std::lock_guard<std::mutex> lock(mu_);
        // 27 Nov 2026: the frames already made, by their codes and settings. A host asks for the same frame again
        // and again (the viewer, its alpha, a changed Exposure or Output, scrubbing back): each was a full trip
        // through the engine, a second or more at 1080p ("slow, every frame, learned").
        const std::uint64_t key = cache_key(codes, strength, region_json);
        ++asked_;
        for (const auto& [k, planes] : cache_)
            if (k == key) {
                ++hits_;
                return planes;
            }
        const auto t0 = std::chrono::steady_clock::now();
        for (int attempt = 0; attempt < 2; ++attempt) {
            if (!proc_ || !proc_->running()) {
                auto started = start();
                if (!started) return started.error();
            }
            gave_up_ = false;
            auto r = request(codes, strength, region_json);
            if (r) {
                remember(key, *r);
                const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
                if (++made_ == 1 || made_ % 25 == 0)   // what a frame costs, now and then, in the plug-in's log
                    log_line("learned route: " + std::to_string(codes.width()) + " x " + std::to_string(codes.height()) + " in " +
                             std::to_string(int(ms)) + " ms (the engine's own " + std::to_string(int(last_engine_ms_)) + " ms); " +
                             std::to_string(hits_) + " of " + std::to_string(asked_) + " frames from the cache");
            }
            if (r || (proc_ && proc_->running())) return r;   // a refused frame is an answer; a dead engine is retried once
            if (gave_up_) return r;                            // 28 Nov 2026: not a hung or stopped one (another wait)
            proc_.reset();
            cache_.clear();
            if (attempt == 1) return r;
        }
        return make_error(ErrorCode::IoError, "RUDRA's learned engine stopped.");
    }

    // 28 Nov 2026 (review P2/P3): a frame waiting on the engine gives up at once (it took mu_ for as long as
    // the engine took, so a hung engine held the host's exit), and the engine gets a moment to quit.
    void stop() {
        ++stopping_;
        std::lock_guard<std::mutex> lock(mu_);
        --stopping_;
        cache_.clear();   // the next engine may be another model or settings file
        if (proc_ && proc_->running()) {
            static const char quit[] = "{\"op\":\"quit\"}\n";
            proc_->write({reinterpret_cast<const std::uint8_t*>(quit), sizeof quit - 1});
            proc_->close_input();
            const auto until = std::chrono::steady_clock::now() + kQuitWait;
            while (proc_->running() && std::chrono::steady_clock::now() < until) std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        proc_.reset();   // ends it if it has not
    }

private:
    static std::uint64_t cache_key(const SdrImage& codes, double strength, const std::string& region_json) {
        const auto data = codes.buffer().span();
        const std::uint64_t h = xxh64(std::as_bytes(data));
        const std::string k = std::to_string(h) + "|" + std::to_string(codes.width()) + "x" + std::to_string(codes.height()) + "|" +
                              std::to_string(strength) + "|" + region_json;
        return xxh64(std::as_bytes(std::span<const char>(k.data(), k.size())));
    }

    // At most ~600 MB of masters (about 8 frames of 1080p, 2 of 4K), the oldest out first.
    void remember(std::uint64_t key, const PlanarBuffer& planes) {
        static constexpr std::size_t kBytes = std::size_t(600) << 20;
        cache_.emplace_back(key, planes);
        std::size_t total = 0;
        for (const auto& e : cache_) total += e.second.span().size() * sizeof(float);
        while (cache_.size() > 1 && total > kBytes) {
            total -= cache_.front().second.span().size() * sizeof(float);
            cache_.pop_front();
        }
    }

    // <temp>, or RUDRA_OFX_LOG_DIR when set (1.3.2: the tests keep their lines out of the user's log).
    static fs::path log_dir(std::error_code& ec) {
        const fs::path aside = env_path("RUDRA_OFX_LOG_DIR");
        return !aside.empty() ? aside : fs::temp_directory_path(ec);
    }

    static void log_line(const std::string& text) {
        std::error_code ec;
        const fs::path dir = log_dir(ec);
        if (ec) return;
        std::ofstream f(dir / "rudra_ofx.log", std::ios::app);
        const std::time_t now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
        char stamp[32] = {};
        std::strftime(stamp, sizeof stamp, "%Y-%m-%d %H:%M:%S", std::localtime(&now));
        f << stamp << "  " << text << "\n";
    }

    Result<void> start() {
        auto cfg = load_engine_config();
        if (!cfg) return cfg.error();
        std::error_code ec;
        const fs::path log = log_dir(ec) / "rudra_ofx_engine.log";
        auto p = Process::start_duplex({utf8(cfg->cli), "aces-v2-serve", utf8(cfg->package), "--runtime", cfg->runtime,
                                        "--device", cfg->device},
                                       log, path_list(cfg->path_prepend));
        if (!p) return make_error(ErrorCode::NotFound, "RUDRA's learned engine did not start.", utf8(cfg->cli));
        proc_ = std::move(*p);
        buffer_.clear();
        // The model loads, then the engine says ready (or why not).
        const auto deadline = std::chrono::steady_clock::now() + timeout(kLoadTimeout);
        for (;;) {
            std::string text;
            const Read got = read_line(text, deadline);
            if (got == Read::TimedOut || got == Read::Stopped) {
                give_up();
                if (got == Read::Stopped) return make_error(ErrorCode::Cancelled, "RUDRA's learned engine was stopped.");
                return make_error(ErrorCode::IoError, "RUDRA's learned engine did not finish loading in " + seconds(timeout(kLoadTimeout)) +
                                                          "; it was stopped" + log_tail(log) + "; see " + utf8(log));
            }
            const std::optional<std::string> line = got == Read::Line ? std::optional<std::string>(text) : std::nullopt;
            if (!line) {
                const int code = proc_->wait();
                proc_.reset();
                return make_error(ErrorCode::IoError, "RUDRA's learned engine stopped while loading (" + exit_text(code) + ")" +
                                                          log_tail(log) + "; see " + utf8(log));
            }
            json j = json::parse(*line, nullptr, false);
            if (j.is_discarded()) continue;
            const std::string ev = j.value("event", std::string());
            if (ev == "ready") return {};
            if (ev == "error") {
                proc_.reset();
                return make_error(ErrorCode::IoError, "RUDRA's learned engine could not load the model: " + j.value("message", j.dump()));
            }
        }
    }

    Result<PlanarBuffer> request(const SdrImage& codes, double strength, const std::string& region_json) {
        const int w = codes.width(), h = codes.height();
        const std::uint64_t id = ++next_id_;
        const fs::path dir = fs::temp_directory_path();
        const std::string stem = "rudra_ofx_" + std::to_string(std::uintptr_t(this)) + "_" + std::to_string(id);
        const fs::path still = dir / (stem + ".tif"), planes = dir / (stem + ".f32");
        struct Cleanup {
            fs::path a, b;
            ~Cleanup() {
                std::error_code ec;
                fs::remove(a, ec), fs::remove(b, ec);
            }
        } cleanup{still, planes};
        if (auto ok = write_tiff16(still, codes); !ok) return ok.error();
        json req = {{"id", id}, {"op", "preview"}, {"source", utf8(still)}, {"frame", 0}, {"keep", false},
                    {"guard", true}, {"model_out", utf8(planes)}, {"trims", {{"strength", strength}}}};
        if (!region_json.empty()) {   // 26 Nov 2026: the luminance limit (aces_v2_serve's reconstruction_region)
            json rr = json::parse(region_json, nullptr, false);
            if (rr.is_discarded() || !rr.is_object()) return make_error(ErrorCode::InvalidArgument, "The luminance limit is not valid JSON.");
            req["reconstruction_region"] = rr;
        }
        const std::string line = req.dump() + "\n";
        if (!proc_->write({reinterpret_cast<const std::uint8_t*>(line.data()), line.size()}))
            return make_error(ErrorCode::IoError, "RUDRA's learned engine stopped.");
        const auto deadline = std::chrono::steady_clock::now() + timeout(kFrameTimeout);
        for (;;) {
            std::string ans;
            const Read got = read_line(ans, deadline);
            if (got == Read::Stopped) {
                give_up();
                return make_error(ErrorCode::Cancelled, "RUDRA's learned engine was stopped.");
            }
            if (got == Read::TimedOut) {
                give_up();
                std::error_code lec;
                return make_error(ErrorCode::IoError, "RUDRA's learned engine did not answer in " + seconds(timeout(kFrameTimeout)) +
                                                          "; it was stopped and starts again with the next frame (see " +
                                                          utf8((log_dir(lec) / "rudra_ofx_engine.log")) + ").");
            }
            if (got == Read::End) return make_error(ErrorCode::IoError, "RUDRA's learned engine stopped.");
            json j = json::parse(ans, nullptr, false);
            if (j.is_discarded() || !j.contains("id") || j["id"] != id) continue;
            if (!j.value("ok", false)) return make_error(ErrorCode::IoError, "RUDRA's learned engine: " + j.value("error", j.dump()));
            last_engine_ms_ = j.value("ms", 0.0);
            break;
        }
        const std::size_t n = std::size_t(w) * std::size_t(h);
        std::error_code ec;
        if (fs::file_size(planes, ec) != n * 3 * sizeof(float))
            return make_error(ErrorCode::IoError, "RUDRA's learned engine wrote a master of another size.");
        PlanarBuffer out(3, h, w);
        std::ifstream f(planes, std::ios::binary);
        for (int c = 0; c < 3; ++c) f.read(reinterpret_cast<char*>(out.plane(c)), std::streamsize(n * sizeof(float)));
        if (!f) return make_error(ErrorCode::IoError, "Could not read the learned master.", utf8(planes));
        return out;
    }

    enum class Read { Line, End, TimedOut, Stopped };

    // One line of the engine's stdout into `line`, without its newline. Waits until `deadline` at most, in
    // short slices so that stop() is seen at once (28 Nov 2026).
    Read read_line(std::string& line, std::chrono::steady_clock::time_point deadline) {
        for (;;) {
            const auto nl = buffer_.find('\n');
            if (nl != std::string::npos) {
                line = buffer_.substr(0, nl);
                buffer_.erase(0, nl + 1);
                if (!line.empty() && line.back() == '\r') line.pop_back();
                return Read::Line;
            }
            if (stopping_.load() > 0) return Read::Stopped;
            const auto now = std::chrono::steady_clock::now();
            if (now >= deadline) return Read::TimedOut;
            const auto slice = std::min<std::chrono::steady_clock::duration>(deadline - now, kSlice);
            std::array<std::uint8_t, 4096> chunk{};
            if (!proc_) return Read::End;
            const auto got = proc_->read_some_for(chunk, std::chrono::duration_cast<std::chrono::milliseconds>(slice) +
                                                             std::chrono::milliseconds(1));
            if (!got) continue;
            if (*got == 0) return Read::End;
            buffer_.append(reinterpret_cast<const char*>(chunk.data()), *got);
        }
    }

    // A hung or stopped engine is ended; the next frame starts another (and is not retried at once).
    void give_up() {
        if (proc_) proc_->kill();
        proc_.reset();
        cache_.clear();
        buffer_.clear();
        gave_up_ = true;
    }

    // How long the engine may take: kLoadTimeout to load, kFrameTimeout a frame; RUDRA_OFX_ENGINE_TIMEOUT_S
    // (seconds) sets both (a slow GPU, the tests).
    static std::chrono::milliseconds timeout(std::chrono::milliseconds fallback) {
        const char* v = std::getenv("RUDRA_OFX_ENGINE_TIMEOUT_S");
        if (!v || !*v) return fallback;
        char* end = nullptr;
        const double s = std::strtod(v, &end);
        if (end == v || !(s > 0.0) || s > 86400.0) return fallback;
        return std::chrono::milliseconds(static_cast<long long>(s * 1000.0));
    }
    static std::string seconds(std::chrono::milliseconds ms) {
        const long long s = (ms.count() + 999) / 1000;
        return std::to_string(s) + (s == 1 ? " second" : " seconds");
    }

    static constexpr std::chrono::milliseconds kLoadTimeout{std::chrono::minutes(5)};   // a cold model and CUDA start
    static constexpr std::chrono::milliseconds kFrameTimeout{std::chrono::minutes(2)};  // a 4K frame takes seconds
    static constexpr std::chrono::milliseconds kSlice{100};
    static constexpr std::chrono::milliseconds kQuitWait{2000};

    std::mutex mu_;
    std::deque<std::pair<std::uint64_t, PlanarBuffer>> cache_;
    std::uint64_t asked_ = 0, hits_ = 0, made_ = 0;
    double last_engine_ms_ = 0.0;
    std::unique_ptr<Process> proc_;
    std::string buffer_;
    std::atomic<std::uint64_t> next_id_{0};
    std::atomic<int> stopping_{0};
    bool gave_up_ = false;
};

Engine& engine() {
    static Engine* e = new Engine();   // never destroyed: the host may unload in any order
    return *e;
}

}  // namespace

// The settings file as JSON (an object), or why not.
Result<json> read_config_json(fs::path* at_out = nullptr) {
    const fs::path at = engine_config_path();
    if (at_out) *at_out = at;
    std::error_code ec;
    if (at.empty() || !fs::is_regular_file(at, ec))
        return make_error(ErrorCode::NotFound, "no " + (at.empty() ? std::string("ofx_engine.json") : utf8(at)) +
                                                   " (install RUDRA, or run tmp\\BUILD_OFX.ps1 -Install).");
    std::ifstream f(at);
    json j = json::parse(f, nullptr, false);
    if (j.is_discarded() || !j.is_object()) return make_error(ErrorCode::InvalidArgument, "Could not read the engine settings.", utf8(at));
    return j;
}

fs::path engine_config_path() {
    if (fs::path p = env_path("RUDRA_OFX_ENGINE_CONFIG"); !p.empty()) return p;
#ifdef _WIN32
    const fs::path base = env_path("LOCALAPPDATA");
#elif defined(__APPLE__)
    const fs::path base = env_path("HOME").empty() ? fs::path() : env_path("HOME") / "Library" / "Application Support";
#else
    const fs::path base = !env_path("XDG_DATA_HOME").empty() ? env_path("XDG_DATA_HOME")
                          : env_path("HOME").empty()         ? fs::path()
                                                             : env_path("HOME") / ".local" / "share";
#endif
    return base.empty() ? fs::path() : base / "FXTD Studios" / "RUDRA" / "ofx_engine.json";
}

Result<EngineConfig> load_engine_config() {
    fs::path at;
    auto jr = read_config_json(&at);
    if (!jr) {
        // The tests' wording since phase 2: the learned route says what it needs.
        if (jr.error().code == ErrorCode::NotFound)
            return make_error(ErrorCode::NotFound, "The learned route needs RUDRA's engine: " + jr.error().message);
        return jr.error();
    }
    const json& j = *jr;
    std::error_code ec;
    EngineConfig c;
    c.from = at;
    c.cli = utf8_path(j.value("cli", std::string()));
    c.package = utf8_path(j.value("package", std::string()));
    c.runtime = j.value("runtime", c.runtime);
    c.device = j.value("device", c.device);
    if (j.contains("path_prepend") && j["path_prepend"].is_array())
        for (const auto& d : j["path_prepend"])
            if (d.is_string()) c.path_prepend.push_back(utf8_path(d.get<std::string>()));
    if (j.contains("genfill") && j["genfill"].is_object()) {
        const json& g = j["genfill"];
        c.genfill = {utf8_path(g.value("python", std::string())), utf8_path(g.value("repo", std::string())),
                     utf8_path(g.value("base", std::string())), utf8_path(g.value("lora", std::string()))};
    }
    if (c.cli.empty() || !fs::is_regular_file(c.cli, ec))
        return make_error(ErrorCode::NotFound, "RUDRA's learned engine is not where the settings say.", utf8(c.cli));
    if (c.package.empty() || !fs::is_regular_file(c.package / "manifest.json", ec))
        return make_error(ErrorCode::NotFound, "The learned ACES 2.0 model is not where the settings say (File > Model packages in RUDRA).",
                          utf8(c.package));
    return c;
}

Result<void> write_tiff16(const fs::path& path, const SdrImage& codes) {
    const int w = codes.width(), h = codes.height();
    if (w <= 0 || h <= 0) return make_error(ErrorCode::InvalidArgument, "No picture.");
    const std::uint32_t data_bytes = std::uint32_t(w) * std::uint32_t(h) * 6;
    // Header, then the pixels, then the directory (and the 3 bits-per-sample values).
    std::vector<std::uint8_t> b;
    b.reserve(std::size_t(data_bytes) + 256);
    b.push_back('I'), b.push_back('I');
    put16(b, 42);
    const std::uint32_t data_at = 8, bps_at = data_at + data_bytes, ifd_at = bps_at + 6;
    put32(b, ifd_at);
    const PlanarBuffer& s = codes.buffer();
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            for (int c = 0; c < 3; ++c) {
                float v = s.at(c, y, x);
                v = v != v ? 0.0f : v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v;
                put16(b, std::uint16_t(v * 65535.0f + 0.5f));
            }
    put16(b, 16), put16(b, 16), put16(b, 16);
    struct Tag {
        std::uint16_t id, type;
        std::uint32_t count, value;
    };
    const Tag tags[] = {{256, 4, 1, std::uint32_t(w)}, {257, 4, 1, std::uint32_t(h)}, {258, 3, 3, bps_at}, {259, 3, 1, 1},
                        {262, 3, 1, 2},  {273, 4, 1, data_at}, {277, 3, 1, 3},  {278, 4, 1, std::uint32_t(h)},
                        {279, 4, 1, data_bytes}, {284, 3, 1, 1}};
    put16(b, std::uint16_t(std::size(tags)));
    for (const auto& t : tags) {
        put16(b, t.id), put16(b, t.type), put32(b, t.count);
        if (t.type == 3 && t.count == 1) put16(b, std::uint16_t(t.value)), put16(b, 0);
        else put32(b, t.value);
    }
    put32(b, 0);
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    f.write(reinterpret_cast<const char*>(b.data()), std::streamsize(b.size()));
    if (!f) return make_error(ErrorCode::IoError, "Could not write the frame for the engine.", utf8(path));
    return {};
}

Result<GenFillConfig> load_genfill_config() {
    auto jr = read_config_json();
    if (!jr) {
        if (jr.error().code == ErrorCode::NotFound)
            return make_error(ErrorCode::NotFound, "AI fill needs RUDRA installed on this computer: " + jr.error().message);
        return jr.error();
    }
    const json& j = *jr;
    if (!j.contains("genfill") || !j["genfill"].is_object())
        return make_error(ErrorCode::NotFound, "AI fill is not set up for the plug-in: set up AI fill in RUDRA (Reconstruct > AI generation > Setup), then choose Help > Install for this plug-in (OFX, or After Effects and Premiere Pro) again.");
    const json& g = j["genfill"];
    GenFillConfig c{utf8_path(g.value("python", std::string())), utf8_path(g.value("repo", std::string())),
                    utf8_path(g.value("base", std::string())), utf8_path(g.value("lora", std::string()))};
    std::error_code ec;
    if (c.python.empty() || !fs::is_regular_file(c.python, ec))
        return make_error(ErrorCode::NotFound, "AI fill: no Python with PyTorch where the settings say.", utf8(c.python));
    if (c.repo.empty() || !fs::is_regular_file(c.repo / "rudra" / "genfill" / "ofx_job.py", ec))
        return make_error(ErrorCode::NotFound, "AI fill: RUDRA's Python source (rudra/genfill/ofx_job.py) is not where the settings say.", utf8(c.repo));
    if (c.base.empty() || !fs::is_regular_file(c.base / "transformer" / "config.json", ec))
        return make_error(ErrorCode::NotFound, "AI fill: the Wan2.1-VACE-1.3B base model is not where the settings say.", utf8(c.base));
    if (c.lora.empty() || !fs::is_regular_file(c.lora, ec))
        return make_error(ErrorCode::NotFound, "AI fill v5 is not installed (File > Model packages in RUDRA).", utf8(c.lora));
    const auto florence_at = [&ec](const fs::path& d) { return !d.empty() && fs::is_regular_file(d / "config.json", ec); };
    if (const fs::path f = utf8_path(g.value("florence", std::string())); florence_at(f))
        c.florence = f;
    else if (florence_at(c.base.parent_path() / "Florence-2-base"))
        c.florence = c.base.parent_path() / "Florence-2-base";
    return c;
}

Result<PlanarBuffer> learned_master(const SdrImage& codes, double strength, const std::string& region_json) {
    return engine().master(codes, strength, region_json);
}

void stop_engine() { engine().stop(); }

}  // namespace rudra::ofx_engine
