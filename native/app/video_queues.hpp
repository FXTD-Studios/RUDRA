#pragma once
// The app's video exports (Phase 4, step 11): each export from the sheet is a
// queue file beside its master, in rudra/batch.py's format, run by the video
// queue runner on a worker thread, one queue at a time. The state the runner
// writes (<queue>.state.json) is what the queue window shows, so a queue
// stopped here resumes here or from `rudra-native batch run`.

#include <QStringList>

#include <atomic>
#include <deque>
#include <filesystem>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "rudra/video/queue_runner.hpp"
#include "rudra/media/video_probe.hpp"

class QWidget;

namespace rudra::app {

// Offer only missing SDR tags. Explicit HDR, unsupported values and ambiguous
// formats still go through the normal refusal path.
// What a movie with missing colour tags is taken for (Rec.709, BT.709, limited range): set in `input` and named. Empty and
// unchanged when nothing is missing, or when a tag that is there is not supported.
// The first video stream as the file's header gives it: no packet is read, however long the movie is.
std::optional<VideoStreamInfo> movie_header(const std::filesystem::path& movie);
QStringList assume_movie_input(const VideoStreamInfo& stream, VideoArgs& input);
bool confirm_movie_input(QWidget* parent, const VideoStreamInfo& stream, VideoArgs& input);

struct QueueEntry {
    std::filesystem::path queue;
    std::string title;     // the shot and the format, "clip.mp4 → HDR10"
};

// What a queue's state file says about its (single) job.
struct QueueJobState {
    std::string status = "pending";   // pending, running, complete, failed, interrupted, waiting
    std::string phase;                // starting, inference, encoding, quality_check, complete
    int frames_done = 0, frames_total = 0;
    std::string error;
};
QueueJobState read_queue_state(const std::filesystem::path& queue);
// 1.5 (PLAN_1_4_BATCH step 1): an export that runs the model (its checkpoint is a package's
// manifest.json) is GPU work; one on the analytic grade alone is CPU work.
bool export_queue_uses_model(const std::filesystem::path& queue);

class VideoQueues {
public:
    ~VideoQueues();
    // Adds (or re-adds) a queue and runs it after any already waiting.
    void run(const QueueEntry& entry, const VideoQueueOptions& options, bool retry_failed = false);
    void stop();                                   // the running one, as Ctrl+C stops it
    // Atomically stop this job or remove it before it starts. True if no worker will write its state.
    bool cancel(const std::filesystem::path& queue);
    bool active(const std::filesystem::path& queue) const;
    bool running() const { return running_; }
    std::optional<std::filesystem::path> current() const;
    bool waiting(const std::filesystem::path& queue) const;
    std::vector<QueueEntry> entries() const;
    void forget(const std::filesystem::path& queue);   // off the list; the files stay
    void set_entries(std::vector<QueueEntry> e);        // restored from settings
    // Called on the worker thread when a queue ends (its result).
    std::function<void(const std::filesystem::path&, const Result<int>&)> finished;
    // 1.5 (PLAN_1_4_BATCH step 1), the two lanes: while the batch's GPU lane has a shot in hand (the
    // window sets this), an export that runs the model waits before it starts; analytic-only
    // exports (CPU) go on beside it. Never two GPU jobs at once.
    std::atomic<bool> gpu_lane_busy{false};
    bool held() const { return held_; }            // an export waiting for the GPU lane

private:
    void pump();
    struct Pending {
        std::filesystem::path queue;
        VideoQueueOptions options;
        bool retry = false;
    };
    mutable std::mutex mu_;
    std::vector<QueueEntry> entries_;
    std::deque<Pending> pending_;
    std::optional<std::filesystem::path> current_;
    std::atomic<bool> running_{false}, cancel_{false}, held_{false};
    std::thread worker_;
};

// The queue file for one export (batch.py's format), written beside the master.
// `grade`: the app's settings for the export (a master-params JSON, see
// video/convert.hpp), named by the job's "grade" option; with an analytic
// grade it is also the job's checkpoint (no package), else the package's
// manifest is. `temporal_smoothing`: the job's "temporal-smoothing" option
// (seconds; 0 holds nothing; unset leaves the runner's default).
Result<std::filesystem::path> write_export_queue(const std::filesystem::path& movie, const std::filesystem::path& output,
                                                 const std::filesystem::path& package_manifest, const std::string& format,
                                                 const std::filesystem::path& grade = {},
                                                 std::optional<double> temporal_smoothing = {},
                                                 const VideoArgs& input = {});

}  // namespace rudra::app
