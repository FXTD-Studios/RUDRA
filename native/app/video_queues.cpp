#include "video_queues.hpp"

#include <chrono>
#include <fstream>
#include <iterator>

#include <nlohmann/json.hpp>
#include <QMessageBox>
#include <QStringList>

#include "rudra/platform/pyjson.hpp"
#include "rudra/platform/process.hpp"
#include "paths.hpp"

namespace rudra::app {
namespace fs = std::filesystem;

std::optional<VideoStreamInfo> movie_header(const std::filesystem::path& movie) {
    const auto r = run_process({"ffprobe", "-v", "error", "-select_streams", "v:0", "-show_streams", "-of", "json", from_path(movie).toStdString()});
    if (!r || r->exit_code != 0) return std::nullopt;
    const auto probe = parse_video_probe(r->out);
    if (!probe || probe->video_streams.empty()) return std::nullopt;
    return probe->video_streams.front();
}

QStringList assume_movie_input(const VideoStreamInfo& stream, VideoArgs& input) {
    if (input_contract(stream, input)) return {};
    const auto missing = [](const std::optional<std::string>& tag) {
        return !tag || tag->empty() || *tag == "unknown" || *tag == "unspecified";
    };
    VideoArgs proposed = input;
    QStringList assumptions;
    if (missing(stream.color_transfer)) {
        proposed.input_transfer = "rec709";
        assumptions << "Rec.709 transfer";
    }
    if (missing(stream.color_primaries)) {
        proposed.input_primaries = "rec709";
        assumptions << "Rec.709 primaries";
    }
    const auto& pix = stream.pix_fmt;
    if (!pix.starts_with("rgb") && !pix.starts_with("bgr") && !pix.starts_with("gbr")) {
        if (missing(stream.color_space)) {
            proposed.input_matrix = "bt709";
            assumptions << "BT.709 matrix";
        }
        if (missing(stream.color_range)) {
            proposed.input_range = "limited";
            assumptions << "limited range";
        }
    }
    // A known unsupported tag must not be replaced by an SDR assumption.
    if (assumptions.isEmpty() || !input_contract(stream, proposed)) return {};
    input = proposed;
    return assumptions;
}

bool confirm_movie_input(QWidget* parent, const VideoStreamInfo& stream, VideoArgs& input) {
    VideoArgs proposed = input;
    const QStringList assumptions = assume_movie_input(stream, proposed);
    if (assumptions.isEmpty()) return true;
    if (QMessageBox::question(parent, "Source colour",
                              QStringLiteral("The movie is missing colour information. Use %1 for this export?")
                                  .arg(assumptions.join(", ")),
                              QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes)
        return false;
    input = proposed;
    return true;
}

QueueJobState read_queue_state(const fs::path& queue) {
    QueueJobState s;
    fs::path state = queue;
    state += ".state.json";
    std::ifstream in(state, std::ios::binary);
    if (!in) return s;
    try {
        const auto j = nlohmann::json::parse(std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()));
        if (!j.contains("jobs") || j["jobs"].empty()) return s;
        const auto& job = j["jobs"][0];
        s.status = job.value("status", "pending");
        s.error = job.value("error", "");
        if (job.contains("progress") && job["progress"].is_object()) {
            s.phase = job["progress"].value("phase", "");
            s.frames_done = job["progress"].value("frames_done", 0);
            s.frames_total = job["progress"].value("frames_total", 0);
        }
    } catch (const nlohmann::json::exception&) {
        // a state file being replaced: read it on the next tick
    }
    return s;
}

bool export_queue_uses_model(const fs::path& queue) {
    std::ifstream in(queue, std::ios::binary);
    if (!in) return false;
    try {
        const auto j = nlohmann::json::parse(std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()));
        auto is_manifest = [](const nlohmann::json& v) {
            return v.is_string() && fs::path(v.get<std::string>()).filename() == "manifest.json";
        };
        if (j.contains("defaults") && j["defaults"].is_object() && is_manifest(j["defaults"].value("checkpoint", nlohmann::json())))
            return true;
        if (j.contains("jobs") && j["jobs"].is_array())
            for (const auto& job : j["jobs"])
                if (job.is_object() && is_manifest(job.value("checkpoint", nlohmann::json()))) return true;
    } catch (const nlohmann::json::exception&) {
    }
    return false;
}

VideoQueues::~VideoQueues() {
    {
        std::lock_guard lk(mu_);
        pending_.clear();
    }
    cancel_ = true;
    if (worker_.joinable()) worker_.join();
}

void VideoQueues::run(const QueueEntry& entry, const VideoQueueOptions& options, bool retry_failed) {
    {
        std::lock_guard lk(mu_);
        bool known = false;
        for (auto& e : entries_)
            if (e.queue == entry.queue) known = true;
        if (!known) entries_.push_back(entry);
        for (const auto& p : pending_)
            if (p.queue == entry.queue) return;
        if (current_ == entry.queue) return;
        pending_.push_back({entry.queue, options, retry_failed});
    }
    pump();
}

void VideoQueues::pump() {
    if (running_.exchange(true)) return;   // the worker takes what was added
    if (worker_.joinable()) worker_.join();
    cancel_ = false;
    worker_ = std::thread([this] {
        for (;;) {
            Pending next;
            {
                std::lock_guard lk(mu_);
                if (pending_.empty() || cancel_) {
                    current_.reset();
                    running_ = false;
                    return;
                }
                next = pending_.front();
                pending_.pop_front();
                current_ = next.queue;
            }
            // The GPU lane: a model export waits while the batch has a shot on the GPU.
            if (gpu_lane_busy && export_queue_uses_model(next.queue)) {
                // PR #109 review: a batch can claim the lane between the wait ending and held_ being cleared, see
                // held() still true and keep it. So held_ is cleared first and the lane read again after it
                // (Dekker, as the batch side does): whichever comes second sees the other and waits.
                for (;;) {
                    held_ = true;
                    while (gpu_lane_busy && !cancel_) std::this_thread::sleep_for(std::chrono::milliseconds(200));
                    held_ = false;
                    if (cancel_ || !gpu_lane_busy) break;
                }
                if (cancel_) {
                    std::lock_guard lk(mu_);
                    pending_.push_front(next);   // still waiting: Stop leaves it queued, as it was
                    current_.reset();
                    running_ = false;
                    return;
                }
            }
            next.options.cancel = &cancel_;
            Result<int> r = make_error(ErrorCode::Unsupported, "This build has no video pipeline (OpenCV is off)");
#ifdef RUDRA_HAVE_STILL_DECODE
            r = run_video_queue(next.queue, next.retry, next.options);
#endif
            // 11 Dec 2026 (audit Mo5): a Stop while a queue runs is for that queue only (the header's "the running one").
            // Before, the worker left with the others still pending: they read "waiting" with nothing running them
            // until another export was added, then ran before it. Shutting down clears pending_ first, so the loop
            // ends there. A Stop while one waits for the GPU keeps it queued, as before (Batch test of the lanes).
            {
                std::lock_guard lk(mu_);
                current_.reset();
                cancel_ = false;
            }
            if (finished) finished(next.queue, r);
        }
    });
}

void VideoQueues::stop() {
    std::lock_guard lk(mu_);
    if (current_) cancel_ = true;
}

bool VideoQueues::cancel(const fs::path& queue) {
    std::lock_guard lk(mu_);
    if (current_ == queue) {
        cancel_ = true;
        return false;
    }
    if (!std::erase_if(pending_, [&](const Pending& p) { return p.queue == queue; })) return false;
    std::erase_if(entries_, [&](const QueueEntry& e) { return e.queue == queue; });
    return true;
}

bool VideoQueues::active(const fs::path& queue) const {
    std::lock_guard lk(mu_);
    if (current_ == queue) return true;
    for (const auto& p : pending_)
        if (p.queue == queue) return true;
    return false;
}

std::optional<fs::path> VideoQueues::current() const {
    std::lock_guard lk(mu_);
    return current_;
}

bool VideoQueues::waiting(const fs::path& queue) const {
    std::lock_guard lk(mu_);
    for (const auto& p : pending_)
        if (p.queue == queue) return true;
    return false;
}

std::vector<QueueEntry> VideoQueues::entries() const {
    std::lock_guard lk(mu_);
    return entries_;
}

void VideoQueues::forget(const fs::path& queue) {
    std::lock_guard lk(mu_);
    std::erase_if(entries_, [&](const QueueEntry& e) { return e.queue == queue && current_ != queue; });
    std::erase_if(pending_, [&](const Pending& p) { return p.queue == queue; });
}

void VideoQueues::set_entries(std::vector<QueueEntry> e) {
    std::lock_guard lk(mu_);
    entries_ = std::move(e);
}

Result<fs::path> write_export_queue(const fs::path& movie, const fs::path& output, const fs::path& manifest,
                                    const std::string& format, const fs::path& grade,
                                    std::optional<double> temporal_smoothing, const VideoArgs& input) {
    const fs::path dir = output.parent_path();
    std::error_code ec;
    fs::create_directories(dir, ec);
    const std::string base = output.stem().string() + "." + format;
    fs::path queue = dir / (base + ".queue.json");
    for (int n = 2; fs::exists(queue, ec); ++n) queue = dir / (base + " " + std::to_string(n) + ".queue.json");
    pyjson::Dict options{{"format", format}};
    if (input.input_transfer != "auto") options.emplace_back("input-transfer", input.input_transfer);
    if (input.input_primaries != "auto") options.emplace_back("input-primaries", input.input_primaries);
    if (input.input_matrix != "auto") options.emplace_back("input-matrix", input.input_matrix);
    if (input.input_range != "auto") options.emplace_back("input-range", input.input_range);
    if (!grade.empty()) options.emplace_back("grade", grade.string());
    if (temporal_smoothing) options.emplace_back("temporal-smoothing", *temporal_smoothing);
    const pyjson::Value spec = pyjson::Dict{
        {"version", 1},
        {"defaults", pyjson::Dict{{"checkpoint", (manifest.empty() ? grade : manifest).string()}}},
        {"jobs", pyjson::List{pyjson::Dict{{"input", movie.string()},
                                           {"output", output.string()},
                                           {"options", options}}}}};
    std::ofstream out(queue, std::ios::binary);
    out << pyjson::dumps(spec, 2) << "\n";
    if (!out) return make_error(ErrorCode::IoError, "Could not write the queue", queue.string());
    return queue;
}

}  // namespace rudra::app
