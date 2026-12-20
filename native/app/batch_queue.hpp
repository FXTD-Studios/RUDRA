#pragma once
// The batch queue (28 Oct 2026): shots (movies, numbered image sequences,
// stills) each with its own Deliver choice, name and render folder, rendered
// one after another through the learned ACES 2.0 model kept loaded
// (aces_engine.hpp, the same `master` request as the Deliver tab). The queue is
// a JSON file, saved on every change, so it survives a crash or a restart: a
// job that was running comes back as pending ("interrupted").
//
// The analytic source's movie exports already have their own queue (the
// Export sheet and the Queue window); the batch runs the learned model only.

#include <QJsonArray>
#include <QJsonObject>
#include <QString>

#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

#include "deliver_choice.hpp"
#include "video_queues.hpp"

namespace rudra::app {

class AcesEngine;

// A shot: a movie (one file), a numbered sequence (its frames, in order) or a still.
struct BatchShot {
    QString title;                              // "clip.mov", "SH010", "plate.png"
    QString kind = "still";                     // "movie", "sequence" or "still"
    std::vector<std::filesystem::path> sources; // the movie, the frames, or the still
    bool operator==(const BatchShot&) const = default;
};

// What a drop or an Add brings: each movie is a shot; stills are grouped by
// their numbered name (SH010.1001.png, SH010_1002.png ...) into sequences;
// a lone still is a shot of its own. A folder is read the same way, with its
// sub-folders (one level) as shots of their own. Order: as given, then by name.
std::vector<BatchShot> batch_shots_from(const std::vector<std::filesystem::path>& paths);

struct BatchJob {
    QString id;
    BatchShot shot;
    DeliverChoice choice;          // the learned source's choice (fitted to the shot when it runs)
    QString render_dir, name;
    int start = 1001;
    double strength = 1.0, saturation = 1.0, peak_nits = 0.0;   // the colorist's trims (core/aces_v2_trims.hpp)
    double exposure_ev = 0.0, contrast = 1.0;
    QString timecode, reel;        // "" = the movie's own (stills: none) / the movie's or file's name
    QString source_display = "bt1886";   // the display the SDR was made for: bt1886, srgb or gamma22
    QJsonObject edl;               // the EDL event it came from (event, reel, rec_in, rec_out, src_in, warnings): provenance
    int first = -1, last = -1;     // a movie's frames to render (an EDL event with handles); -1 = all
    double maxcll = 0, maxfall = 0;   // what the render measured (nits, scene-referred)
    QString status = "pending";    // pending, running, done, failed, stopped
    int done = 0, total = 0;       // frames
    QString out, error, note;      // the folder written; why it failed; "interrupted"
    // 1.5 final (Ahmed, 5 Dec 2026: every render starts in Batch): a shot on the analytic route, no model. `request` is
    // the analytic reconstruction's settings when it was added (master_request_json: the Source curve, the clip fill,
    // Clean skies, the region, the masks ...), rendered by the window (BatchRunner::analytic) without the engine.
    bool analytic = false;
    QString request;
    bool steady = true;           // legacy jobs used the export's default shot hold
    QJsonObject input_overrides;  // only missing tags explicitly confirmed for this movie
    QString movie_format;          // the Export sheet's own format (hdr10, prores4444_logc4, rgb16mov ...), when added from it
    bool operator==(const BatchJob&) const = default;
    QJsonObject to_json() const;
    static std::optional<BatchJob> from_json(const QJsonObject& o);
};

// 1.5: the GPU lane waits while another program uses the GPU: over kBatchGpuWaitMb held by others
// (as tmp/RUN_V5_ANALYTIC_123.ps1 waits), or kBatchGpuWaitPct busy between two shots, when RUDRA's
// own engine is idle (Windows reports no memory per program, so the utilisation is what tells there).
constexpr int kBatchGpuWaitMb = 6144;
constexpr int kBatchGpuWaitPct = 50;
bool batch_gpu_should_wait(int util_pct, int other_mb);

// 1.5 final (Ahmed, 5 Dec 2026: "organised as the VFX industry does"): where a shot renders: <root>/<shot>, and when
// that is already there <shot>_v002, <shot>_v003 ... Its files carry the folder's name (<shot>.1001.exr, <shot>.mov) and
// each pass has a folder of its own inside it (mattes, <shot>_aifill). Empty when 999 versions are there.
std::filesystem::path batch_shot_folder(const std::filesystem::path& root, const QString& name);

// 1.5 final (the Batch board): what a row's output picker offers for this job, and which of them it has now (-1: its own,
// as it was added). An analytic job: the ACES 2065-1 EXR the analytic route writes, and for a movie its HDR10, HLG and
// ProRes 4444 PQ exports; a learned job: the built-in and saved presets. Each keeps the job's own frames (a still stays
// a still).
struct BatchRowOutput {
    QString name;
    DeliverChoice choice;
    bool movie = false;
};
std::vector<BatchRowOutput> batch_row_outputs(const BatchJob& j, const QJsonArray& saved_presets = {});
int batch_row_output_index(const BatchJob& j, const std::vector<BatchRowOutput>& outs);
// The export format of an analytic movie job (the video export's --format): hdr10 for HEVC PQ, else the Deliver tab's.
QString batch_analytic_movie_format(const DeliverChoice& c);

// A job's choice in the queue file, and back (also the presets' format).
QJsonObject batch_choice_json(const DeliverChoice& c);
DeliverChoice batch_choice_from(const QJsonObject& o);

// 1.5 (PLAN_1_4_BATCH step 4): presets for the batch. Built-in ones (ACES 2065-1 half, ACEScg half / float,
// EXR + AI fill, ProRes 4444 XQ PQ, HDR10 MP4, DPX LogC4) and the user's, saved as
// [{"name", "choice"}] (QSettings "batch/presets"); a saved preset never hides a built-in one.
struct BatchPreset {
    QString name;
    DeliverChoice choice;
    bool builtin = false;
};
std::vector<BatchPreset> batch_builtin_presets();
std::vector<BatchPreset> batch_presets(const QJsonArray& saved);
// The saved list with <name> replaced by choice (nullptr: removed).
QJsonArray batch_preset_saved(QJsonArray saved, const QString& name, const DeliverChoice* choice);

// 1.5 (PLAN_1_4_BATCH step 1): the exports queued before ("queue/entries": "<queue file>\t<title>"),
// as the Batch tab lists them. Never dropped silently: a line whose queue file is gone goes to `gone`
// (its title, or the line) for the log.
std::vector<QueueEntry> batch_export_entries(const QStringList& lines, QStringList* gone);

// The choice this job writes: the learned source, fitted to its shot, no AI fill.
DeliverChoice batch_effective(const BatchJob& j);
// What a job writes, in a few words ("ACES 2065-1 EXR, float32", "RGB 16-bit MOV, PQ").
QString batch_output_text(const BatchJob& j);
// 1.5: whether two choices write different files (output, format, colour, encoding, bits, codec, kept EXR, size).
bool batch_format_differs(const DeliverChoice& a, const DeliverChoice& b);
// The engine's `master` request for the job, with a new folder <render_dir>/<name>
// (else _2, _3 ...); empty with the reason when it cannot run.
QJsonObject batch_request(const BatchJob& j, QString* why = nullptr);
// A render name from a title: letters, digits, space, '.', '_' and '-'.
QString batch_clean_name(const QString& title);

// 7 Dec 2026 (the review of 1.5): what the AI fill of a queued shot's master reads. The region fill (the one AI fill
// since v3 was retired) draws from the shot's own source; it took the shot open in the window instead, so a queued
// shot could be filled from another shot's picture. `source`: the job's movie, or the folder its frames are in.
// `start`: the source frame of the master's first frame (a movie's frame; in a folder, the place of the first frame
// rendered among the folder's pictures, as rudra/genfill/decode.py lists them). `condition`: the route's inverse,
// "bt1886" (analytic) or "aces" (learned). nullopt and `why` when the folder's pictures, in that order, are not this
// job's frames one after another: no fill is better than one drawn from the wrong frames.
struct BatchFillSource {
    QString source;
    int start = 0;
    QString condition;
};
std::optional<BatchFillSource> batch_fill_source(const BatchJob& j, QString* why = nullptr);

// The trims go with each job as they are when it is added; apply() changes them.
struct BatchTrims {
    double strength = 1.0, saturation = 1.0, peak_nits = 0.0;
    double exposure_ev = 0.0, contrast = 1.0;
};

class BatchQueue {
public:
    explicit BatchQueue(std::filesystem::path file);
    const std::filesystem::path& file() const { return file_; }
    const std::vector<BatchJob>& jobs() const { return jobs_; }
    BatchJob* find(const QString& id);

    // Adds shots with this choice, folder and start frame; returns their ids.
    std::vector<QString> add(const std::vector<BatchShot>& shots, const DeliverChoice& choice, const QString& render_dir,
                             int start, BatchTrims trims = {});
    void remove(const std::vector<QString>& ids);
    void move(const QString& id, int delta);        // -1 up, +1 down
    // The choice (and folder and start, when given) on these jobs (all when none).
    void apply(const std::vector<QString>& ids, const DeliverChoice& choice, const QString& render_dir, int start,
               std::optional<BatchTrims> trims = std::nullopt);
    void rename(const QString& id, const QString& name);
    // 1.5: the waiting jobs (all when none given) render to this folder; returns how many changed.
    int set_render_dir(const QString& render_dir, const std::vector<QString>& ids = {});
    // A movie's frames first..last (inclusive); -1, -1 for all. False when it is not a movie or not a range.
    bool set_range(const QString& id, int first, int last);
    void retry(const std::vector<QString>& ids);
    // The AI fill on or off for these jobs (all waiting ones when none); EXR stills and sequences only run it.
    void set_ai_fill(const std::vector<QString>& ids, bool on);     // failed or stopped (or done) back to pending
    void clear_finished();                           // drops the done jobs
    std::optional<QString> next_pending() const;
    void save() const;
    // Set when the queue file could not be read (it is kept aside): for the window to show.
    QString load_warning() const { return load_warning_; }
    // Called after every change (the window refreshes).
    std::function<void()> changed;
    void touch();                                    // save, then changed

private:
    void load();
    QString load_warning_;
    std::filesystem::path file_;
    std::vector<BatchJob> jobs_;
};

// Runs the queue's pending jobs, one at a time, through the engine.
class BatchRunner {
public:
    BatchRunner(BatchQueue& queue, std::function<AcesEngine*()> engine);
    ~BatchRunner();
    // Starts with the next pending job; false with the reason when it cannot.
    bool start(QString* why = nullptr);
    void stop_after_current();                       // the job in hand finishes
    void stop_now();                                 // the job in hand stops after its frame
    bool running() const { return running_; }
    bool stopping() const { return stop_after_; }
    QString current() const { return current_; }     // the running job's id
    std::function<void()> changed;                   // progress, a job ended, the run ended
    std::function<void(const QString&)> log;         // one line per event
    // The AI fill of a finished job's master (the window's genfill job): false with
    // `why` when it cannot start; else `done` is called when it ends.
    std::function<bool(const BatchJob&, QString* why, std::function<void(bool ok, const QString& text)> done)> fill;
    // 1.5 (PLAN_1_4_BATCH step 2), the GPU lane. Before each shot: the GPU's utilisation (%) and the MiB
    // other programs hold on it ({-1, -1}: not known, no wait); while batch_gpu_should_wait, the shot waits
    // (checked again every gpu_wait_ms) instead of fighting another program for the GPU. Then the shot's
    // disk need against free_bytes(render folder) (-1: not known): a shot that cannot fit fails on its own
    // and the batch goes on (the next may render to another drive).
    std::function<std::pair<int, int>()> gpu_load;
    // 1.5 (#57): the same, off the window's thread: called with a callback that gets the load (at once or later,
    // on the window's thread). Used when gpu_load is not set; the app's runs nvidia-smi on a worker.
    std::function<void(std::function<void(std::pair<int, int>)>)> gpu_load_async;
    bool checking_gpu() const { return checking_gpu_; }
    std::function<qint64(const QString& dir)> free_bytes;
    int gpu_wait_ms = 30000;
    bool waiting_for_gpu() const { return waiting_gpu_; }
    // 1.5 (PLAN_1_4_BATCH step 1), the two lanes: gpu_lane(true) claims the GPU lane before a shot and
    // is false when an export that runs the model already has the GPU (the shot then waits as above);
    // gpu_lane(false) gives it back while the batch waits and when it ends. The exports' side:
    // VideoQueues::gpu_lane_busy. Never two GPU jobs at once.
    std::function<bool(bool claim)> gpu_lane;
    QString wait_reason() const { return wait_reason_; }
    // 1.5 final: an analytic job (BatchJob::analytic) is rendered by the window, not the engine: it starts the render
    // and returns a function that stops it, or returns {} with `why` when it cannot. `progress(done, total)` and
    // `done(reply)` (the engine's reply: ok, cancelled, frames, error, out) are called on the window's thread. No model
    // and no GPU lane are needed for it, so a queue of analytic shots runs without the learned model.
    using AnalyticRender = std::function<std::function<void()>(BatchJob& job, std::function<void(int, int)> progress,
                                                               std::function<void(const QJsonObject&)> done, QString* why)>;
    AnalyticRender analytic;
    // What start() needs: the learned model for a learned job; nothing more for an analytic one.
    bool can_run(const BatchJob& j) const;

private:
    void run_next();
    void finished(const QString& id, const QJsonObject& reply);
    BatchQueue& queue_;
    std::function<AcesEngine*()> engine_;
    bool running_ = false, stop_after_ = false, stop_now_ = false;
    QString current_;
    bool waiting_gpu_ = false;
    QString wait_reason_;
    int wait_gen_ = 0;     // a GPU wait's timer acts only for the wait it was set for
    bool checking_gpu_ = false, in_load_call_ = false, load_ready_ = false;   // gpu_load_async in flight / answered
    std::pair<int, int> load_{-1, -1};
    int load_gen_ = 0;     // an answer acts only for the check it was asked for
    int request_id_ = 0;   // the engine's master request for the running job
    std::function<void()> analytic_stop_;   // the running analytic job's stop
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
};

}  // namespace rudra::app
