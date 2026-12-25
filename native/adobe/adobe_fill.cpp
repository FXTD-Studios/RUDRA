#include "adobe_fill.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <list>
#include <memory>
#include <mutex>
#include <random>
#include <set>
#include <string>
#include <system_error>

namespace rudra_adobe {

namespace {

constexpr unsigned char kMagic[4] = {'R', 'D', 'A', 'F'};
constexpr std::uint32_t kVersion = 1;
constexpr double kSuggestWait = 45.0;   // the OFX plug-in's
constexpr std::size_t kIdBytes = 16;
static_assert(4 + 4 + kIdBytes + 6 * 4 + kMaxPrompt <= kStateBytes, "the state fits its parameter");

void put(std::vector<unsigned char>& b, std::size_t at, std::uint32_t v) {
    for (int k = 0; k < 4; ++k) b[at + std::size_t(k)] = static_cast<unsigned char>(v >> (8 * k));
}
std::uint32_t get(const unsigned char* b, std::size_t at) {
    return std::uint32_t(b[at]) | std::uint32_t(b[at + 1]) << 8 | std::uint32_t(b[at + 2]) << 16 | std::uint32_t(b[at + 3]) << 24;
}
bool hex_id(const std::string& s) {
    return s.size() == kIdBytes && s.find_first_not_of("0123456789abcdef") == std::string::npos;
}

// A number no earlier picture of this effect had. Not a counter: after an undo a counter comes back to a number whose
// frames the host still holds, and those would never be rendered, so never collected.
std::uint32_t another(std::uint32_t old) {
    static std::mutex m;
    static std::mt19937 rng{std::random_device{}()};
    std::lock_guard<std::mutex> lock(m);
    std::uint32_t v = old;
    while (v == old || v == 0) v = std::uint32_t(rng());
    return v;
}

// The last few frames rendered, for Suggest prompt (an effect may not ask the host for one while it handles a button).
struct Kept {
    std::string shot;
    int frame = 0, width = 0, height = 0;
    int flat_top = 0;   // rudra_ofx::flat_top_below_white: Generate refuses a clipped picture that arrives re-encoded
    std::vector<unsigned char> rgb;
};
constexpr std::size_t kKeep = 6;
std::mutex& kept_mutex() {
    static std::mutex m;
    return m;
}
std::list<Kept>& kept() {
    static auto* l = new std::list<Kept>();   // never destroyed: a render may outlive statics
    return *l;
}

void keep_frame(const std::string& shot, int frame, const std::vector<float>& rgba, int w, int h) {
    const int step = std::max(1, (std::max(w, h) + 1919) / 1920);   // every step-th pixel: codes stay codes
    Kept k{shot, frame, w / step, h / step, rudra_ofx::flat_top_below_white(rgba.data(), std::ptrdiff_t(w) * 4, w, h), {}};
    if (k.width <= 0 || k.height <= 0) return;
    k.rgb.resize(std::size_t(k.width) * std::size_t(k.height) * 3);
    for (int y = 0; y < k.height; ++y)
        for (int x = 0; x < k.width; ++x)
            for (int c = 0; c < 3; ++c) {
                const float v = rgba[(std::size_t(y * step) * std::size_t(w) + std::size_t(x * step)) * 4 + std::size_t(c)];
                k.rgb[(std::size_t(y) * std::size_t(k.width) + std::size_t(x)) * 3 + std::size_t(c)] =
                    static_cast<unsigned char>(std::lround((std::isfinite(v) ? std::clamp(v, 0.0f, 1.0f) : 0.0f) * 255.0f));
            }
    std::lock_guard<std::mutex> lock(kept_mutex());
    auto& l = kept();
    l.remove_if([&](const Kept& o) { return o.shot == shot && o.frame == frame; });
    l.push_front(std::move(k));
    while (l.size() > kKeep) l.pop_back();
}

// This shot's kept frame nearest `frame`; false when there is none.
bool kept_frame(const std::string& shot, int frame, Kept& out) {
    std::lock_guard<std::mutex> lock(kept_mutex());
    const Kept* best = nullptr;
    for (const Kept& k : kept())
        if (k.shot == shot && (!best || std::abs(k.frame - frame) < std::abs(best->frame - frame))) best = &k;
    if (!best) return false;
    out = *best;
    return true;
}

// The frames a ready fill could not be shown on, as the picture under them has changed: Generate then makes it anew.
std::mutex& changed_mutex() {
    static std::mutex m;
    return m;
}
std::set<std::string>& changed() {
    static auto* s = new std::set<std::string>();
    return *s;
}
std::string fill_name(const rudra_ofx::Settings& s) { return s.shot_id + "|" + s.clip_key + "|" + std::to_string(s.frame); }

void log_once(const std::string& line) {
    static std::mutex m;
    static auto* last = new std::string();
    {
        std::lock_guard<std::mutex> lock(m);
        if (line == *last) return;
        *last = line;
    }
    log(line);
}

Ui::Progress progress_of(const rudra_ofx::Settings& s) {
    const rudra_ofx::AiProgress p = rudra_ofx::ai_progress(s);
    Ui::Progress out;
    out.text = p.text;
    out.fraction = p.fraction;
    if (p.state == "running" && p.fraction > 0.0) out.text = std::to_string(int(p.fraction * 100.0)) + "%. " + out.text;
    if (p.state == "collecting" && s.host_label == "Premiere Pro") out.text += " Use Sequence > Render In to Out: playback skips frames.";
    if (p.state == "collecting" && s.host_label == "After Effects") out.text += " Preview the layer with Resolution at Full.";
    if (p.state == "done") out.text += " Press Refresh status in the effect to see it on frames already drawn.";
    out.ended = p.state != "collecting" && p.state != "running";
    return out;
}

void show_progress(const Ui& ui, const rudra_ofx::Settings& s) {
    if (ui.progress) ui.progress([s] { return progress_of(s); }, [s] { return rudra_ofx::ai_cancel(s); });
}

}  // namespace

// ---- the hidden parameter ----

std::string trim_prompt(const std::string& in) {
    std::string s;
    bool gap = false;
    for (const char c : in) {
        const auto u = static_cast<unsigned char>(c);
        if (u <= 0x20 || u == 0x7f) {
            gap = !s.empty();
            continue;
        }
        if (gap) s += ' ';
        gap = false;
        s += c;
    }
    if (s.size() > kMaxPrompt) {
        std::size_t n = kMaxPrompt;
        while (n > 0 && (static_cast<unsigned char>(s[n]) & 0xC0) == 0x80) --n;   // not inside a UTF-8 character
        s.resize(n);
    }
    return s;
}

std::vector<unsigned char> pack(const FillState& s) {
    std::vector<unsigned char> b(kStateBytes, 0);
    std::memcpy(b.data(), kMagic, 4);
    put(b, 4, kVersion);
    if (hex_id(s.shot_id)) std::memcpy(b.data() + 8, s.shot_id.data(), kIdBytes);
    const std::string prompt = trim_prompt(s.prompt);
    std::size_t at = 8 + kIdBytes;
    for (const std::uint32_t v : {std::uint32_t(s.origin), std::uint32_t(s.first), std::uint32_t(s.count), std::uint32_t(s.take), s.shown,
                                  std::uint32_t(prompt.size())}) {
        put(b, at, v);
        at += 4;
    }
    std::memcpy(b.data() + at, prompt.data(), prompt.size());
    return b;
}

FillState unpack(const void* data, std::size_t bytes) {
    FillState s;
    const auto* b = static_cast<const unsigned char*>(data);
    if (!b || bytes < kStateBytes || std::memcmp(b, kMagic, 4) != 0 || get(b, 4) != kVersion) return s;
    const std::string id(reinterpret_cast<const char*>(b) + 8, kIdBytes);
    if (hex_id(id)) s.shot_id = id;
    std::size_t at = 8 + kIdBytes;
    const auto next = [&] {
        const std::uint32_t v = get(b, at);
        at += 4;
        return v;
    };
    s.origin = std::int32_t(next()), s.first = std::int32_t(next()), s.count = std::int32_t(next()), s.take = std::int32_t(next());
    s.shown = next();
    const std::size_t n = std::min<std::size_t>(next(), kMaxPrompt);
    s.prompt = trim_prompt(std::string(reinterpret_cast<const char*>(b) + at, n));
    if (s.first < 1 || s.count < 0) s.first = s.count = 0;
    return s;
}

// ---- the host's clip ----

int frame_at(std::int64_t time, std::int64_t step) {
    step = std::abs(step);
    if (step == 0) return 0;
    const std::int64_t n = 2 * time + step, d = 2 * step;   // floor(time / step + 1/2)
    return int(n >= 0 ? n / d : -((-n + d - 1) / d));
}

Clip layer_clip(double in_s, double out_s, double frame_s, int current) {
    Clip c;
    c.current = current;
    frame_s = std::fabs(frame_s);
    if (!(frame_s > 0.0) || !std::isfinite(in_s) || !std::isfinite(out_s)) {
        c.first = c.last = current;
        return c;
    }
    if (out_s < in_s) std::swap(in_s, out_s);
    c.first = int(std::floor(in_s / frame_s + 0.5));
    c.last = std::max(c.first, int(std::floor(out_s / frame_s + 0.5)) - 1);
    return c;
}

Clip timeline_clip(int current, int duration, int into_clip) {
    Clip c;
    c.current = current;
    if (duration < 1) duration = 1;
    c.first = into_clip >= 0 && into_clip < duration ? current - into_clip : current;
    c.last = c.first + duration - 1;
    return c;
}

// ---- settings and render ----

rudra_ofx::Settings fill_settings(const Params& p, const FillState& st, const std::string& host_label, int frame, bool full_size) {
    rudra_ofx::Settings s = settings(p, host_label);
    s.alpha = p.alpha == 2 ? "ai_fill" : "source";
    s.ai_fill = p.ai_fill;
    // Immediate Adobe renders can race the prefetch worker on a new prompt.
    // Let the fill job own the cache write.
    s.prefetch_prompt = false;
    s.shot_id = st.shot_id;
    s.prompt = st.prompt;
    s.prompt_strength = p.prompt_strength;
    s.steps = p.steps;
    s.seed = p.seed;
    s.full_size = full_size;
    s.frame = frame - st.origin + 1;
    s.first_frame = std::max(1, st.first);
    s.last_frame = s.first_frame + std::max(1, st.count) - 1;
    s.clip_key = "clip " + std::to_string(st.origin) + (st.take > 0 ? " take " + std::to_string(st.take) : "");
    return s;
}

rudra_ofx::Outcome render_fill(const Params& p, const FillState& st, const std::string& host_label, int frame, bool full_size,
                               const Image& in, const Image& out) {
    const rudra_ofx::Settings s = fill_settings(p, st, host_label, frame, full_size);
    std::vector<float> codes;
    const rudra_ofx::Outcome o = render(s, in, out, st.shot_id.empty() ? nullptr : &codes);
    if (!codes.empty()) keep_frame(st.shot_id, s.frame, codes, in.width, in.height);
    if (!s.ai_fill || !o.error.empty()) {
        if (!o.error.empty()) log_once(o.error);
        return o;
    }
    if (full_size) {
        std::lock_guard<std::mutex> lock(changed_mutex());
        // "The picture coming in has changed since Generate", or is another size: fill_store.cpp fill_frame's words.
        if (o.note.find("has changed since Generate") != std::string::npos || o.note.find("AI fill was made from") != std::string::npos)
            changed().insert(fill_name(s));
        else
            changed().erase(fill_name(s));
    }
    if (!o.log.empty()) log_once(o.log);
    else if (!o.guide.empty()) log_once("Shown in the picture: " + o.guide);
    return o;
}

std::string cache_token(const rudra_ofx::Settings& s) {
    if (!s.ai_fill) return "off";
    const rudra_ofx::AiProgress p = rudra_ofx::ai_progress(s);
    // Collecting: not how many are in, which each stored frame changes; `shown` gives a new Generate new frames.
    return p.state == "running" || p.state == "failed" ? p.state + "|" + p.detail : p.state;
}

// ---- the buttons ----

namespace {

// The frames Generate takes from the clip: From .. To, 1 the clip's first; "" or why not.
std::string take_frames(const Params& p, const Clip& clip, FillState& st) {
    const int n = clip.last - clip.first + 1;
    const int from = p.from > 0 ? p.from : 1, to = p.to > 0 ? std::min(p.to, n) : n;
    if (from > n) return "From frame (" + std::to_string(from) + ") is after the clip's last frame (" + std::to_string(n) + ").";
    if (p.to > 0 && p.to < from)
        return "To frame (" + std::to_string(p.to) + ") is before From frame (" + std::to_string(from) + "). Set To frame to 0 to fill to the clip's end.";
    st.origin = clip.first;
    st.first = from;
    st.count = to - from + 1;
    return {};
}

void suggest(const Params& p, FillState& st, const std::string& host_label, const Clip& clip, const Ui& ui, Pressed& r) {
    rudra_ofx::Settings s = fill_settings(p, st, host_label, clip.current, true);
    Kept k;
    if (!kept_frame(st.shot_id, s.frame, k)) {
        st.shown = another(st.shown);   // the host renders this frame, and it is kept
        r.state = true;
        ui.message("RUDRA has not drawn this frame yet; it is drawn now. Press Suggest prompt again when it is on screen.");
        return;
    }
    // The wait shows in the progress window; this thread, the host's, waits for the answer as the OFX plug-in's does.
    struct Wait {
        std::atomic<double> gone{0.0};
        std::atomic<bool> stop{false};
    };
    const auto wait = std::make_shared<Wait>();
    if (ui.progress)
        ui.progress([wait] { return Ui::Progress{"Reading frame for a prompt (Florence-2 loads the first time)...", wait->gone.load(), false}; },
                    [wait] {
                        wait->stop = true;
                        return std::string();
                    });
    const rudra_ofx::PromptSuggestion a = rudra_ofx::ai_suggest(s, k.rgb.data(), k.width, k.height, kSuggestWait, [&](double f) {
        wait->gone = f;
        if (ui.serve) ui.serve();
        return !wait->stop.load();
    });
    if (ui.close_progress) ui.close_progress();
    if (!a.ready) {
        if (!a.error.empty()) ui.message("Suggest prompt: " + a.error);
        else if (!wait->stop.load()) ui.message("Suggest prompt is still reading the frame (Florence-2 loads the first time). Press it again in a minute.");
        log("Suggest prompt, frame " + std::to_string(k.frame) + ": " + (a.error.empty() ? "no answer yet" : a.error));
        return;
    }
    std::string note = "Suggested from frame " + std::to_string(k.frame) + ": " + a.label;
    if (!a.reason.empty()) note += " (" + a.reason + ")";
    for (std::size_t i = 0; i < a.others.size(); ++i) note += (i ? ", " : ". Others: ") + a.others[i];
    if (!a.note.empty()) note += ". " + a.note;
    log(note + ". Prompt: " + a.text);
    std::string text = a.text;
    if (!ui.edit_prompt(text, note + ".")) return;
    text = trim_prompt(text);
    if (text != st.prompt) st.prompt = text, r.state = true;
}

}  // namespace

Pressed press(Press what, const Params& given, FillState& st, const std::string& host_label, const Clip& clip, const Ui& ui) {
    Pressed r;
    Params p = given;
    if (st.shot_id.empty() && what != Press::clear && what != Press::cancel) {   // from the first press: the frames are then kept for Suggest
        st.shot_id = rudra_ofx::new_shot_id();
        st.origin = clip.first;   // From and To, and the messages, count from here
        r.state = true;
    }
    if (what == Press::ai_fill) return r;   // the checkbox itself changes the picture
    if (what == Press::prompt) {
        std::string text = st.prompt;
        if (ui.edit_prompt(text, "What the clipped highlights show, for example: overcast sky over the sea. Empty draws from the picture alone.")) {
            text = trim_prompt(text);
            if (text != st.prompt) st.prompt = text, r.state = true;
        }
        return r;
    }
    if (what == Press::suggest) {
        suggest(p, st, host_label, clip, ui, r);
        return r;
    }
    if (what == Press::generate) {
        if (const std::string why = take_frames(p, clip, st); !why.empty()) {
            ui.message("AI fill: " + why);
            return r;
        }
        if (!p.ai_fill) p.ai_fill = r.turn_on = true;
        rudra_ofx::Settings s = fill_settings(p, st, host_label, clip.current, true);
        if (rudra_ofx::ai_progress(s).state == "done") {
            bool redo = false;
            {
                std::lock_guard<std::mutex> lock(changed_mutex());
                redo = changed().count(fill_name(s)) > 0;   // the frame on screen is not the one it was made from
            }
            if (redo) {   // collect again beside the old one, which an undo brings back
                ++st.take;
                s = fill_settings(p, st, host_label, clip.current, true);
            }
        }
        if (Kept k; kept_frame(st.shot_id, s.frame, k)) s.flat_top = k.flat_top;
        const std::string why = rudra_ofx::ai_generate(s);
        st.shown = another(st.shown);   // refused too: the picture says why
        r.state = true;
        log("Generate in " + host_label + ": the clip's frames " + std::to_string(clip.first) + " to " + std::to_string(clip.last) +
            " (host), AI fill frames " + std::to_string(s.first_frame) + " to " + std::to_string(s.last_frame) + ", steps " +
            std::to_string(s.steps) + ": " + (why.empty() ? rudra_ofx::ai_status(s) : why));
        if (!why.empty()) ui.message(why);
        else show_progress(ui, s);
        return r;
    }
    const rudra_ofx::Settings s = fill_settings(p, st, host_label, clip.current, true);
    if (what == Press::cancel) {
        const std::string why = rudra_ofx::ai_cancel(s);
        log("Cancel: " + (why.empty() ? rudra_ofx::ai_status(s) : why));
        if (st.shot_id.empty() || st.count == 0) return r;   // nothing was started
        if (!why.empty()) ui.message(why);
        st.shown = another(st.shown);
        r.state = true;
    } else if (what == Press::refresh) {
        st.shown = another(st.shown);
        r.state = true;
        log("Refresh status: " + rudra_ofx::ai_status(s));
        show_progress(ui, s);
    } else if (what == Press::clear) {
        if (st.shot_id.empty()) {
            ui.message("AI fill: nothing is stored for this effect.");
            return r;
        }
        if (!ui.confirm("Delete the frames and fills stored for this effect from the disk? Copies of this effect use the same ones. "
                        "This cannot be undone.")) return r;
        const std::string why = rudra_ofx::ai_clear(s);
        log("Clear stored fill: " + (why.empty() ? std::string("cleared") : why));
        if (!why.empty()) {
            ui.message(why);
            return r;
        }
        if (ui.close_progress) ui.close_progress();
        st.first = st.count = st.take = 0;
        st.shown = another(st.shown);
        r.state = true;
    }
    return r;
}

void log(const std::string& line) {
    static std::mutex m;
    std::error_code ec;
    const char* aside = std::getenv("RUDRA_OFX_LOG_DIR");
    const std::filesystem::path dir = aside && *aside ? std::filesystem::path(aside) : std::filesystem::temp_directory_path(ec);
    if (ec) return;
    std::lock_guard<std::mutex> lock(m);
    std::ofstream f(dir / "rudra_adobe.log", std::ios::app);
    const std::time_t now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    char stamp[32] = {};
    std::strftime(stamp, sizeof stamp, "%Y-%m-%d %H:%M:%S", std::localtime(&now));
    f << stamp << "  " << line << "\n";
}

void shut_down() { rudra_ofx::stop_engine(); }

}  // namespace rudra_adobe
