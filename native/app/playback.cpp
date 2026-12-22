#include "playback.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>

#include "rudra/media/sequence.hpp"
#include "rudra/media/video_decode.hpp"
#include "rudra/media/video_probe.hpp"
#include "rudra/platform/process.hpp"
#ifdef RUDRA_HAVE_STILL_DECODE
#include "rudra/media/still.hpp"
#endif

namespace rudra::app {

struct MovieFeeder::Impl {
    std::unique_ptr<VideoDecoder> decoder;
};

namespace {

// The movie's first video stream from its headers alone, as open_sequence reads it: one quick ffprobe, no frame decoded.
Result<VideoStreamInfo> stream_headers(const std::filesystem::path& movie) {
    auto ffprobe = find_executable("ffprobe");
    if (!ffprobe) return make_error(ErrorCode::NotFound, "ffprobe is not on PATH");
    auto r = run_process({ffprobe->string(), "-v", "error", "-select_streams", "v:0", "-show_streams", "-of", "json",
                          movie.string()});
    if (!r) return r.error();
    if (r->exit_code != 0) return make_error(ErrorCode::IoError, "ffprobe could not read the movie's video stream");
    auto parsed = parse_video_probe(r->out);
    if (!parsed) return parsed.error();
    if (parsed->video_streams.empty()) return make_error(ErrorCode::NotFound, "the movie has no video stream");
    return parsed->video_streams.front();
}

}  // namespace

Result<std::unique_ptr<MovieFeeder>> MovieFeeder::start(const std::filesystem::path& movie, double fps, int start,
                                                        int count, int max_side, int ahead,
                                                        const std::optional<VideoStreamInfo>& stream,
                                                        std::function<void(SdrImage&)> prepare) {
    if (start < 0 || start >= count) return make_error(ErrorCode::InvalidArgument, "playback starts outside the movie");
    auto ffmpeg = find_executable("ffmpeg");
    if (!ffmpeg) return make_error(ErrorCode::NotFound, "ffmpeg is not on PATH");
    // 11 Dec 2026 (Ahmed's log: an untagged AI movie's Clean compression copy, "played 0 frames in 9.0 s" three times).
    // The size is all this decoder reads of the movie, and it came from open_video_source_sdr: ffprobe over every
    // frame (its timing check) on the UI thread at each Play and each turn of the loop, about 10 s for 130 frames of
    // FFV1 1080p with the app frozen (the Stop clicked meanwhile came straight after); and then a refusal of a movie
    // that tags no matrix or range, so such a movie never played in order. Neither is needed: ffmpeg converts to RGB
    // here exactly as the per-frame path does (media/sequence.cpp, through video_rgb_scale_options: the stream's own
    // matrix and range, BT.709 for an untagged HD movie; the frames are the same bits), so the tags are not this
    // decoder's to refuse on, and the shot read the size from the stream's headers when it opened.
    VideoStreamInfo st;
    if (stream) st = *stream;
    else {
        auto s = stream_headers(movie);
        if (!s) return s.error();
        st = std::move(*s);
    }
    if (st.width <= 0 || st.height <= 0) return make_error(ErrorCode::Unsupported, "the movie's frame size is not known");
    // Left to the per-frame path, as before: a movie turned by its display rotation (ffmpeg turns its frames, so they
    // are not the stream's size) and one with alpha.
    if (std::fmod(st.rotation, 360.0) != 0.0)
        return make_error(ErrorCode::Unsupported, "the movie is turned by its display rotation");
    if (has_alpha(st.pix_fmt)) return make_error(ErrorCode::Unsupported, "the movie has alpha");
    int w = st.width, h = st.height;
    char ss[64];
    std::snprintf(ss, sizeof ss, "%.6f", start / std::max(fps, 1e-6));
    // As the per-frame path decodes (media/sequence.cpp): the first video
    // stream, its own matrix and range (11 Dec 2026, audit C2), accurate seek; raw 16-bit RGB.
    std::vector<std::string> argv = {ffmpeg->string(), "-v", "error", "-nostdin", "-threads", prepare ? "6" : "0", "-accurate_seek",
                                     "-ss", ss, "-i", movie.string(), "-map", "0:v:0", "-frames:v",
                                     std::to_string(count - start)};
    // Avoid a full-machine filter pool competing with the viewer on high-rate previews.
    if (prepare) argv.insert(argv.end(), {"-filter_threads", "3"});
    // At the preview's size, made by ffmpeg (4 Nov 2026): a 4K frame came down
    // the pipe whole (50 MB of rgb48), was turned to float and only then made
    // small. The size is fit_max_side's, so the frames line up with the
    // paused path's; the stop decodes the frame again through that path.
    bool scaled = false;
    // 11 Dec 2026 (audit C2): the movie's own matrix and range, exactly as the per-frame path reads it
    // (video_rgb_scale_options; an untagged HD movie through BT.709), in the same scale as the preview's size.
    const std::string colour = video_rgb_scale_options(st);
    if (max_side > 0 && std::max(w, h) > max_side) {
        const double ratio = double(max_side) / double(std::max(h, w));
        const int nw = std::max(1, int(double(w) * ratio)), nh = std::max(1, int(double(h) * ratio));
        argv.insert(argv.end(), {"-vf", "scale=" + std::to_string(nw) + ":" + std::to_string(nh) + ":flags=area" +
                                            (colour.empty() ? std::string() : ":" + colour)});
        w = nw, h = nh, scaled = true;
    } else if (!colour.empty()) {
        argv.insert(argv.end(), {"-vf", "scale=" + colour});
    }
    argv.insert(argv.end(), {"-f", "rawvideo", "-pix_fmt", "rgb48le", "-"});
    const auto log = std::filesystem::temp_directory_path() / "rudra-playback-decode.log";
    auto d = VideoDecoder::open_command(argv, w, h, 3, count - start, log);
    if (!d) return d.error();
    std::unique_ptr<MovieFeeder> f(new MovieFeeder());
    f->impl_ = std::make_unique<Impl>();
    f->impl_->decoder = std::move(*d);
    f->start_ = start, f->count_ = count, f->max_side_ = scaled ? 0 : max_side, f->ahead_ = std::max(1, ahead);
    f->scaled_ = scaled;
    f->next_ = start;
    f->prepare_ = std::move(prepare);
    f->worker_ = std::thread([p = f.get()] { p->run(); });
    return f;
}

void MovieFeeder::stop() {
    {
        std::lock_guard lk(mu_);
        if (stop_) return;
        stop_ = true;
    }
    cv_.notify_all();
    if (impl_ && impl_->decoder) impl_->decoder->interrupt();   // ends a read in flight
}

MovieFeeder::~MovieFeeder() {
    stop();
    if (worker_.joinable()) worker_.join();
}

void MovieFeeder::run() {
    for (;;) {
        {
            std::unique_lock lk(mu_);
            cv_.wait(lk, [&] { return stop_ || int(ready_.size()) < ahead_; });
            if (stop_ || next_ >= count_) return;
        }
        auto raw = impl_->decoder->next();
        std::unique_lock lk(mu_);
        if (stop_) return;
        if (!raw) {
            failed_ = true;
            cv_.notify_all();
            return;
        }
        if (next_ < floor_) {   // skipped past while playing: decoded, not kept
            ++next_;
            continue;
        }
        lk.unlock();
        SdrImage img = rgb_from_frame(*raw);
#ifdef RUDRA_HAVE_STILL_DECODE
        if (max_side_ > 0) img = fit_max_side(img, max_side_);   // the preview's size, as the paused path
#endif
        // Let the engine consume a ready frame while the next one is prepared.
        if (prepare_) prepare_(img);
        lk.lock();
        if (stop_) return;
        if (next_ < floor_) { ++next_; continue; }
        ready_.emplace(next_++, std::move(img));
        cv_.notify_all();
    }
}

std::optional<SdrImage> MovieFeeder::take(int index, int wait_ms) {
    std::unique_lock lk(mu_);
    // Behind what this decoder still holds or will make: not from here.
    if (!covers(index) || (index < next_ && !ready_.count(index))) return std::nullopt;
    // Everything before it is no longer wanted: the room goes to what is ahead
    // (a skip to keep time, or a scrub forward while playing).
    if (index > floor_) floor_ = index;
    ready_.erase(ready_.begin(), ready_.lower_bound(index));
    cv_.notify_all();
    const bool got = cv_.wait_for(lk, std::chrono::milliseconds(wait_ms), [&] {
        // On high-rate prepared previews, buffer a few frames on the worker
        // before first delivery. Never delay a seek, short tail or failed read.
        if (stop_ || failed_) return true;
        if (prepare_ && index == start_ && ready_.count(index))
            return int(ready_.size()) >= std::min({4, ahead_, count_ - start_});
        return ready_.count(index) || next_ > index;
    });
    auto it = ready_.find(index);
    if (!got || it == ready_.end()) return std::nullopt;
    SdrImage out = std::move(it->second);
    // What is behind the playhead is not wanted again: room for what is ahead.
    ready_.erase(ready_.begin(), std::next(it));
    cv_.notify_all();
    return out;
}

}  // namespace rudra::app
