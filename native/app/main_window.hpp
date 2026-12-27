#pragma once
// The main window (Phase 3). Its menubar is the Studio's, built from
// engine/actions (the page's menus, labels, keys and check states, step 2);
// every action runs through run(id), which the session (step 3) takes over.
// The rails, toolbar and panels arrive with step 4.

#include <QMainWindow>
#include <QString>
#include <QStringList>

#include <array>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

#include <QDialog>
#include <QElapsedTimer>
#include <QColor>
#include <QImage>
#include <QPointF>
#include <QPointer>
#include <QProcess>
#include <QTimer>
#include <QTemporaryDir>
#include <QJsonObject>

#include <thread>

#include "clean_compression.hpp"
#include "rudra/core/composite.hpp"
#include "rudra/core/dead_pixels.hpp"
#include "rudra/core/highlight_end.hpp"
#include "rudra/core/fill_region.hpp"
#include "rudra/core/model_manifest.hpp"
#include "rudra/core/scopes.hpp"
#include "rudra/engine/headroom_preview.hpp"
#include "rudra/engine/master_job.hpp"
#include "rudra/engine/measure.hpp"
#include "rudra/engine/model_catalog.hpp"
#include "rudra/engine/playback_hold.hpp"
#include "rudra/engine/project.hpp"
#include "rudra/infer/self_test.hpp"
#include "rudra/engine/session.hpp"
#include "rudra/media/exr_input.hpp"
#include "rudra/media/sequence.hpp"
#include "rudra/media/still_metadata.hpp"
#include "batch_preflight.hpp"
#include "batch_queue.hpp"
#include "media_scan.hpp"
#include "rudra/core/aces_v2_trims.hpp"
#include "deliver_choice.hpp"
#include "model_downloads.hpp"
#include "video_queues.hpp"

#include <atomic>
#include <chrono>

class QAction;
class QLabel;
namespace rudra::app { class DeadPixelView; class LiveScanView; class PixelScanView; class GenFillJob; class GenFillServer; class LogPanel; class MediaLibrary; class MediaPanel; struct QcReport; }
class QLineEdit;
class QMenu;
class QNetworkAccessManager;
class QPlainTextEdit;
class QPushButton;
class QSlider;
class QStackedWidget;
class QVBoxLayout;
class QComboBox;
class QCheckBox;
class QDoubleSpinBox;

namespace rudra {
class FrameEngine;
class InferenceBackend;
struct ReadyFrame;
struct ModelConstants;
struct ViewerStatus;
class ViewerWindow;
struct ViewParams;
struct OcioViewTransform;
struct OcioInputTransform;
namespace ocio_viewer { class Config; }
}  // namespace rudra

namespace rudra::app {

class AcesEngine;
class BatchPage;
class CheckRow;
class IconButton;
class RegionEditor;
class SourcePanel;
class MaskPanel;
class ScopePlot;
class VectorscopeView;
class ScrubBar;
class ShuttleMeter;
class Seg;

// The Open dialog's filter: stills, every movie the reader opens, projects.
QString open_file_filter();
QString media_import_filter();   // 1.5: Media's Import (videos and images)

class MainWindow : public QMainWindow {
public:
    // viewer: false builds the window without the QRhi viewer (tests, and
    // builds without Qt Shader Tools).
    // headroom_capable: the session and project reader accept the experimental
    // bt1886-headroom-v1 policy and movies preview through the headroom driver
    // (E1). Off in every public entry point; the workflow check and tests opt in.
    explicit MainWindow(bool viewer = true, bool headroom_capable = false);
    ~MainWindow() override;

    // A model package from a folder picker (or `preset`): use_model on it.
    void open_package(const QString& preset = {});

    // The checkpoint manager (Phase 3 step 10). The roots searched, the
    // catalog they give, and a switch that keeps the session: frames, grade,
    // undo and the frame on screen stay; the new model's fields replace the
    // old ones when they arrive. Files are verified, the backend opened and,
    // the first time this package runs on this backend, the goldens checked
    // (infer/self_test), all off the UI thread; a package that fails keeps
    // the model in use. `done` gets whether it switched and why not.
    void set_model_roots(std::vector<std::filesystem::path> roots);   // instead of package_roots() (tests)
    std::vector<std::filesystem::path> model_roots() const;
    void add_model_root(const std::filesystem::path& root);              // remembered between runs
    void rescan_models();
    const Catalog& catalog() const { return catalog_; }
    void use_model(const std::filesystem::path& package, std::optional<BackendChoice> choice = std::nullopt,
                   std::function<void(bool, QString)> done = {});
    bool loading_model() const { return loading_model_; }
    std::filesystem::path model_package() const { return manifest_ ? manifest_->root : std::filesystem::path(); }
    std::optional<BackendChoice> model_backend() const { return backend_choice_; }
    // Stand-ins for the runtimes (the tests): how a package is opened and tested.
    struct ModelHooks {
        std::function<Result<OpenedBackend>(const ModelManifest&, std::optional<BackendChoice>)> open;
        std::function<Result<SelfTestReport>(const ModelManifest&, InferenceBackend&)> test;
        bool verify_files = true;
    };
    void set_model_hooks(ModelHooks h) { hooks_ = std::move(h); }
    // What RUDRA does on a bare start: the first-run check once, then the
    // package used last (on its backend), else the catalog's pick.
    void boot();
    void open_model_manager();
    // Model downloads (29 Oct 2026, model_downloads.hpp): the list we publish, fetched
    // on demand; a finished download is added to the model folders and, for the learned
    // ACES 2.0 model, loaded when none is.
    ModelDownloads* model_downloads();
    // The learned ACES 2.0 package to load (remembered as aces/package); false and why when it cannot.
    bool use_aces_package(const std::filesystem::path& package, QString* why = nullptr);
    bool have_aces_package();           // a learned ACES 2.0 package and its engine are on this computer
    // Help > About (29 Oct 2026): the version, the model, the GPU, the links.
    void open_about();
    QString update_state() const { return update_state_; }   // "Up to date", "RUDRA x is available", "" unchecked
    // Deliver > Learned ACES 2.0 master… (aces_master.hpp): the learned ACES 2.0
    // model's masters, run by the ACES v2 rudra-native as a child process.
    void open_aces_master();
    // The learned ACES 2.0 model kept loaded (aces_engine.hpp): started at
    // launch when aces/preload is on (the default) and an engine and package are found.
    void preload_aces_engine();
    AcesEngine* aces_engine();
    // The main viewer shows the learned ACES 2.0 master of each frame, through
    // the kept-loaded engine, when it is ready and aces/viewer is on (default).
    bool aces_routed() const;
    void set_aces_viewer(bool on);
    bool aces_viewer() const { return aces_view_; }
    // The colorist's trims on the learned master (28 Oct 2026, core/aces_v2_trims.hpp):
    // in every viewer frame, Deliver render and batch job; kept between runs.
    const aces_v2::AcesTrims& aces_trims() const { return aces_trims_; }
    void set_aces_trims(const aces_v2::AcesTrims& t);
    // The Deliver tab's start timecode and reel for stills and sequences ("" = none;
    // a movie carries its own timecode and reel unless these are set).
    QString render_timecode() const;
    // The monitoring transform on the learned route (28 Oct 2026): "scene" (the
    // master's scene light, as before), "sdr100" or "hdr1000" (the ACES 2.0
    // output, in display light, with the view peak set to it). Kept between runs.
    QString aces_monitor() const { return aces_monitor_; }
    void set_aces_monitor(const QString& m);
    // The display the SDR was made for (28 Oct 2026 review): bt1886 (what the model
    // reads), srgb or gamma22 (re-encoded to BT.1886 codes first, the same light).
    QString aces_source_display() const { return aces_source_display_; }
    void set_aces_source_display(const QString& s);
    // The playback cache: how many frames are in, and whether it plays in real time now.
    int aces_cached_frames() const;   // in RAM or on disk
    void aces_cache_fresh();
    bool aces_cache_ram_put(int index, std::shared_ptr<const NetworkLinearImage> model, std::shared_ptr<const NetworkLinearImage> base,
                            std::shared_ptr<const SdrImage> sdr, std::vector<float> codes);
    bool aces_frame_ready(int index);
    void aces_stream_ahead(int from);
    QString aces_full_disk_id() const;   // 1.5: the disk cache's folder for full-size (paused) frames of this look
    void open_cache_settings();       // 1.5: the playback cache's RAM and disk
    void maybe_ask_cache_folder();    // 1.5: once, where the disk cache is (a faster drive?)
    bool aces_preview_pending() const { return aces_busy_ || aces_next_ >= 0; }
    bool aces_realtime_playing() const { return aces_rt_playing_; }
    bool aces_playing() const { return aces_playing_; }   // through the model, frame by frame
    QString aces_cache_key() const;   // the shot, trims, monitor and source display it was made with
    // The playback cache, filled by the view while playing and by the background prefetch (3 Nov 2026).
    bool aces_cache_put(int index, std::shared_ptr<const NetworkLinearImage> model, std::shared_ptr<const NetworkLinearImage> base,
                        std::shared_ptr<const SdrImage> sdr, std::vector<float> codes);
    QJsonObject aces_request_json(int index, const QString& source, bool movie, const QString& prefix);
    void aces_prefetch_soon(int delay_ms);
    void aces_prefetch_next();
    void aces_after_prefetch(const QJsonObject& o, int index, const QString& key, const QJsonObject& req);
    void aces_rt_stop();
    // Per-shot trims (28 Oct 2026 review): remembered with each shot (the movie, the
    // folder or the still); a new shot keeps the trims in hand. Copy / paste between shots.
    void copy_aces_trims();
    void paste_aces_trims();
    QString shot_trim_key() const;
    std::optional<aces_v2::AcesTrims> remembered_trims(const QString& key) const;
    // Reference stills (28 Oct 2026): the learned frame on screen kept (Ctrl+Alt+G),
    // then compared in the baseline's place (Baseline, Wipe and B show it).
    int grab_reference_still();                   // its index, -1 when there is no learned frame
    void set_reference_compare(bool on, int index = -1);
    bool reference_compare() const { return ref_compare_; }
    bool reference_shown() const { return aces_ref_shown_; }   // the frame on screen is compared with it
    int reference_count() const { return int(ref_stills_.size()); }
    const NetworkLinearImage* reference_still() const;
    const std::vector<float>& aces_codes() const { return aces_codes_; }
    QString render_reel() const;
    int aces_shown() const { return aces_shown_; }      // the frame the ACES route last showed (-1: none)
    const NetworkLinearImage* aces_preview() const { return aces_model_img_.get(); }
    bool aces_from_disk() const { return aces_from_disk_; }
    QString frame_info() const { return frame_info_; }
    // 12 Nov 2026: the technical readouts (the range line under the viewer's tools, the pipeline bar under
    // the picture, the frame's timings) show only when asked: View > Technical details. A window made in
    // code shows them (as before); the app starts without them (main.cpp).
    void set_details(bool on);
    bool details() const { return details_; }
    // The Deliver tab (27 Oct 2026, deliver_choice.hpp): the source (the learned
    // ACES 2.0 model when it is ready, else the analytic reconstruction), still,
    // sequence or MOV, EXR 32/16-bit or DPX 10-bit, ACES 2065-1 or ACEScg, LogC4,
    // ACEScct or PQ, and a 10- or 16-bit movie. Render runs the choice.
    const DeliverChoice& deliver_choice() const { return deliver_; }   // what was chosen
    DeliverChoice deliver_effective() const;     // what Render writes for this shot and source
    DeliverChoice deliver_for_batch() const;     // deliver_ as the batch takes it: no AI fill while AI generation is off
    bool ai_generation() const { return ai_generation_; }   // Reconstruct > AI generation (21 Nov 2026)
    bool deliver_aces() const;                   // the learned model renders the files
    // 1.5 Step 7: the Auto button (core/auto_settings.hpp): curve, route, AI fill and a grading-master
    // output for the shot on screen, applied, with the reason in one line (returned, logged, shown).
    QString run_auto();
    // 1.5 Step 18: a Deliver preset per screen (deliver_choice.hpp deliver_presets), every choice in one click.
    // Not apply_deliver_preset: that is Simple's Deliver (master, hdr10, hlg, custom).
    void apply_deliver_for(const QString& id);
    // The learned model is chosen and set up (loading, failed or ready): the
    // Deliver tab then never falls back to the analytic look (28 Oct 2026 review).
    bool deliver_learned_wanted() const;
    // One choice by its key ("source", "output", "image", "gamut", "encoding",
    // "bits", "codec", "keep_exr", "fps"; the AI fill: "ai_generation" (Reconstruct's switch),
    // "ai_fill" (Deliver's checkbox), "ai_tau_high", "ai_tau_low", "ai_seed", "ai_steps",
    // "ai_prompt_highlight", "ai_prompt_shadow"), as the controls set it.
    void set_deliver(const QString& key, const QString& value);
    void deliver_render();                       // the Render button (action "master")
    bool aces_delivering() const { return aces_deliver_id_ != 0; }
    // 1.3.2 (user request): this shot's render, shown under Deliver's Render card apart from the Batch queue:
    // renderProgress (what is written, frames done of all, the share, the time left), Stop, and Open folder when it
    // ends. Every render the Render card starts reports here: the analytic and learned masters, a frames' MOV and
    // its encode, the AI-filled movie, the headroom export. total <= 0: busy, no count. A new stage restarts the clock.
    void render_progress(const QString& stage, qint64 done, qint64 total);
    // The end: "Done: N frames in 1 min 12 s", "Stopped after N frames", or "Stopped" (the status says why).
    void render_progress_end(bool ok, bool cancelled, qint64 frames, const QString& folder = {});
    void stop_render();   // the bar's Stop: what Master EXR's click stops while a render runs, and nothing else
    bool render_busy() const;
    // 1.3.2 (user request, Media's right-click): frees the GPU memory RUDRA holds and can let go of now: the AI fill
    // preview's model (about 16 GB; it loads again at the next preview), and the learned ACES 2.0 engine's cache (it is
    // restarted at once, so the learned view keeps working). Refused while a render or an AI fill runs. What it said.
    QString clear_vram();
    // The AI fill (layer 3, genfill_job.hpp) of a learned EXR render: runs after the
    // render when chosen, or on any master folder; a Render click while it runs stops it.
    bool genfill_running() const;
    bool start_genfill(const QString& master_dir, QString* why = nullptr, std::function<void(bool, QString)> finished = {});
    // The same with its own options and output base (<base>_aifill) and a
    // callback when it ends (true when done): the batch's AI fill (29 Oct 2026).
    bool start_genfill_with(const QString& master_dir, const GenFillOptions& options, const QString& out_base,
                            std::function<void(bool done, QString text)> finished, QString* why = nullptr);
    QString genfill_last_out() const { return genfill_last_out_; }
    // The review of an AI fill folder (the last one, else one picked); false and why when there is none.
    bool review_genfill(const QString& dir = {}, QString* why = nullptr);
    // The AI fill preview (genfill_preview.hpp, 4 Nov 2026): the learned master of a
    // few frames around the playhead, filled with Deliver's AI fill settings by a fill
    // model kept loaded, and shown in the viewer: "fill", "master" or "mask" (the
    // invented pixels). A second click on Preview stops it.
    void preview_genfill();
    void start_analytic_preview_master(const QString& mdir, int a, int b, std::function<void(const QJsonObject&)> done);
    void show_genfill_preview(const QString& which);
    // 1.2.7 (multi-role review of 1.2.6, "I cannot see what it does"): a finished preview opens where
    // it can be seen: the wipe off, the view exposure at -2 EV when it was at 0 (the fill sits above
    // SDR white), and a line on the AI generation card that says so. genfill/previewFrames = false turns it off.
    void frame_genfill_preview();
    // 1.2.6 (18 Nov 2026, user feedback on 09V.mp4): where AI fill v3 acts on the frame on screen
    // (core/fill_region.hpp, the rule of masks.py) with Deliver's thresholds; nullopt without a
    // frame. `sdr` gets the SDR it was measured on.
    std::optional<AiFillRegion> ai_fill_region_now(std::shared_ptr<const SdrImage>* sdr = nullptr);
    // The AI fill card's line on this frame ("fills 0.3 % · its model sees 8 %", or why it fills
    // nothing), and the viewer's "Where it fills" picture while that is on.
    void sync_ai_frame_info();
    void set_ai_region_view(bool on);
    // 1.2.6 (user request): the AI fill's progress bar (the AI generation card; 21 Nov 2026: no bar over the viewer):
    // `share` 0..1 of the whole run, or below 0 for "busy, no count yet" (a model loading); `what`
    // names the phase. ai_progress_done() hides them.
    void set_ai_progress(double share, const QString& what);
    void ai_progress_done();
    double ai_progress_share() const { return ai_progress_; }
    bool ai_region_view() const { return ai_region_view_; }
    // RUDRA 1.1: the AI fill's "Suggest" button: rudra.genfill.prompts on the current frame,
    // then a menu of suggestions and presets that fills the highlight / shadow prompt.
    void suggest_genfill_prompt();
    // 6 Nov 2026: the suggestions, at the top of the AI generation card (Reconstruct). `popup`: the
    // menu too (the button). `quiet`: no message when the fill is not set up (the automatic run on a preview).
    void run_prompt_suggestions(bool popup, bool quiet = false);
    void refresh_prompt_chips();
    // 21 Nov 2026: the viewer's one AI fill button and the AI generation card's Preview button,
    // from the state (was sync_ai_prompt_bar, for the prompt bar over the viewer, now gone).
    void sync_ai_generation();
    // Applies one suggestion to its prompt box (highlight or shadow).
    void use_prompt_suggestion(const PromptSuggestion& p);
    // RUDRA 1.1: the region tint on the viewer and the card's histogram, from the session.
    void refresh_view_region();
    // What the region tint shows (7 Nov 2026): the analytic composite's gate on the analytic
    // route; the region's own weight on the learned route (what it and the AI fill apply).
    RegionOverlayGate region_overlay_gate() const;
    bool genfill_previewing() const;
    // The batch queue (28 Oct 2026, batch_queue.hpp): shots rendered one after
    // another through the learned ACES 2.0 model. Its file is the setting
    // batch/file, else batch_queue.json in the app's data folder.
    BatchQueue& batch_queue();
    BatchRunner& batch_runner();
    bool batch_running() const { return batch_runner_ && batch_runner_->running(); }
    void open_batch();                            // the Batch tab (1.3; Deliver > Batch queue… opens it)
    BatchPage* batch_page();                      // the Batch tab's page, made when first shown
    // The shot on screen, with the Deliver tab's choice, name and start frame
    // (Ctrl+B); `dir` overrides the Deliver tab's render folder.
    // `export_format` (1.5 final, the Export sheet's Add to Batch): the analytic route with that export's own format
    // ("exr" for the Master EXR, else the video export's: hdr10, hlg, prores4444_logc4 ...), whatever Deliver says.
    bool batch_add_current(QString* why = nullptr, const QString& dir = {}, const QString& export_format = {});
    void sync_batch_count();   // 1.5 final: "Queue · 3" on the tab while shots wait
    // 1.5 final (every render starts in Batch): an analytic job, rendered here without the model (BatchRunner::analytic):
    // EXR stills and sequences through a MasterJob (any shot, a movie's frames too), MOVs of a movie through the video
    // export (the CLI on the job's own settings). Returns its stop, or {} with `why`.
    std::function<void()> batch_run_analytic(BatchJob& job, std::function<void(int, int)> progress,
                                             std::function<void(const QJsonObject&)> done, QString* why);
    bool batch_start(QString* why = nullptr);
    // Check a copy of the waiting shots on a worker. The callback runs on the window's thread;
    // a change to the pending jobs blocks the batch.
    void batch_check_async(std::function<void(const BatchPreflight&)> done);
    // An EDL into the batch (edl.hpp): one shot per matched video event, only its
    // frames plus `handles`, named <event>_<reel>, as a sequence (or the Deliver
    // tab's MOV). Returns the shots added; `report` says what did not match.
    int batch_import_edl(const QString& edl, const QString& media_folder, int handles, const QString& render_dir,
                         QString* report = nullptr);
    QString queue_render_dir() const;
    QString render_dir() const;                   // the Deliver tab's render folder
    int render_start() const;                     // its start frame
    // What Render sends the learned engine now (empty with the reason when it cannot).
    QJsonObject aces_deliver_request(QString* why = nullptr) const;
    // The export sheet (the Pro boards): format, frames, destination, then Master
    // EXR, or for a movie an HDR10, HLG or ProRes export as a queue job.
    void open_export_sheet();
    // Phase 4 step 11: a movie as a shot, and its exports as queue jobs.
    bool shot_is_video() const { return shot_video_.has_value(); }
    // 1.3: the shot's size as decoded (what the Source panel shows); {0, 0} before a frame is shown.
    std::pair<int, int> shot_source_size() const;
    const std::optional<FrameSequence>& shot_video() const { return shot_video_; }
    QString shot_title() const;                  // the movie, the folder or the still
    std::string frame_name(std::size_t i) const; // what the Frames rail and a master call frame i
    // HDR10, HLG or ProRes 422 HQ of the movie on screen, to the Deliver tab's
    // folder and name: checked against this ffmpeg, written as a queue file
    // (rudra/batch.py's format) and run; false with the reason logged when it cannot be.
    bool queue_video_export(const QString& format);
    // A folder of frames to a movie (16 Oct 2026): the frames mastered as a
    // linear Rec.2020 EXR sequence into <name>_frames beside the movie, then
    // encoded as `rudra-native deliver` encodes them (hdr10, hlg, prores422hq
    // or prores4444; PQ, no audio, the Deliver tab's fps). False with the reason
    // shown when it cannot start.
    bool shot_is_frame_folder() const { return shot_kind_ == "folder" && frames_.size() > 1; }
    bool export_frames_to_movie(const QString& format, double fps = 24.0);
    // The movie's name, without its suffix: the Deliver tab's name (else the
    // folder's) and the format, in the characters a render name may use.
    QString frames_movie_base(const QString& format) const;
    bool encoding_movie() const { return encoding_movie_; }
    void open_queue_window();
    VideoQueues& video_queues() { return *queues_; }
    void resume_queue(const std::filesystem::path& queue);
    void forget_queue(const std::filesystem::path& queue);
    void open_first_run();
    // Check this computer (system_check.hpp, 16 Nov 2026): the window (the welcome opens it with
    // first_run, and closing it then shows the tips), the toolbar Check button's dot, and the start's
    // own opening of it: after an update, or when this computer cannot run RUDRA, or when a retired
    // Beta 2 model was found.
    void open_system_check(bool first_run = false);
    // Help > Install the OFX plug-in for Resolve and Nuke (ofx_install_ui.cpp, 26 Nov 2026): what happened, also
    // logged; `interactive` asks first and shows it. Public for the tests.
    QString install_ofx(bool interactive = true);
    // Help > Install the After Effects and Premiere Pro plug-in (ofx_install_ui.cpp, 20 Dec 2026): what happened, also
    // logged; `interactive` asks first and shows it. Public for the tests.
    QString install_adobe(bool interactive = true);
    void maybe_open_system_check();
    void refresh_check_attention();
    // The Beta 2 packages found and no longer opened (drop_beta2, at every rescan).
    const std::vector<std::filesystem::path>& retired_packages() const { return retired_; }
    // "Use the model" was turned off this session because nothing could load (release_unloadable_model).
    bool use_model_released() const { return use_model_released_; }
    bool package_model_on() const { return use_model_; }   // 1.5 final: a legacy package model renders the shot
    // A still, or a folder of frames: both are a sequence to the engine.
    void open_source(const QString& preset = {}, bool folder = false);
    // The page's addFiles (Open, a drop of images): appended to the frames,
    // the first of them shown ("added N frames").
    void add_files(const std::vector<std::filesystem::path>& files);
    // What a drop brings (step 11): a model package folder is used, a folder
    // is opened as a shot, image files are added.
    void open_paths(const QStringList& paths);
    // 29 Nov 2026: a numbered image sequence as one shot, as a Nuke Read opens it: from any one of its frames, its
    // range, with a missing frame holding the nearest one (said in the log and the status bar).
    void open_image_sequence(const NumberedSequence& seq, const QString& picked);
    // A folder holding several sequences: which one (asked when the window is up; the longest otherwise). False when
    // the folder holds one sequence or none, so the caller opens it as before.
    bool open_folder_sequences(const QString& folder);
    // The shot's EXR colourspace: what its first EXR says, for a new shot (not while a project is restored).
    void pick_exr_input(const std::vector<std::filesystem::path>& frames);
    void set_exr_input(ExrInput e);
    bool shot_has_exr() const;   // 1.3.3: any EXR among the frames (the Source panel's EXR row)
    // Open recent: the shots opened last, newest first, kept between runs.
    QStringList recent_sources() const;
    void forget_source(const QString& path);   // off the list on the left; nothing on disk touched
    void fill_recent();
    // Settings kept between runs: the window's place and size, the workspace,
    // the rails, the inspector tab, the container and the Render fields.
    void save_settings() const;
    void restore_settings();
    // The view a start opens on (9 Nov 2026 feedback): a wipe, the SDR original
    // left and RUDRA right, at a 1 000-nit view peak. main.cpp calls it before a
    // project opens, so a project's own view peak replaces it; the tests keep the
    // page's defaults (no wipe, 203 nits).
    void open_compare_view();
    // The sheet on screen (show_keyboard), if any.
    QDialog* sheet() const { return sheet_; }
    // What Deliver > Copy writes (deliveryRecord()).
    std::string delivery_text() const;

    // The QAction for an action id (engine/actions), or nullptr.
    QAction* action(std::string_view id) const;
    // Run an action by id, as a menu item or its key does.
    void run(std::string_view id);
    // Enable each action as the page's refreshMenu() does, for the state now.
    void refresh_enabled();

    // Why an action is off in this build or at this step ("" when it is live).
    QString pending_reason(std::string_view id) const;

    // The page's shell (shell.js): the workspace and the inspector tab.
    void set_workspace(const QString& mode);     // "full" or "simple"
    QString workspace() const { return workspace_; }
    void apply_studio_style();
    void show_tab(const QString& tab);           // "rec", "grade", "check" (Simple), "deliver"
    QString tab() const { return tab_; }
    // The tab on screen: Simple has Look (rec), Check and Deliver; Full has Reconstruct (rec), Grade and Deliver.
    QString shown_tab() const;
    // Simple's Deliver (29 Oct 2026): "master" (ACES 2065-1 EXR), "hdr10" (HEVC 10-bit PQ 1000 nits),
    // "hlg" (ProRes 422 HQ HLG) or "custom" (the full What to write card).
    void apply_deliver_preset(const QString& key);
    QString deliver_preset() const;
    // A line in the Log, as the page's log() writes it.
    void log(const QString& line);
    LogPanel* log_panel() const { return log_panel_; }
    // The scopes of the frame on screen (drawScopes, drawVector); cleared
    // when there is none.
    void show_scopes(const ScopeData& s, std::optional<double> maxcll, const std::vector<std::uint8_t>& vector_rgba);
    void clear_scopes();
    // 1.5 final (6 Dec 2026, approved mockup p18): Picture only hides the panels beside the picture (Tab); Panels
    // brings them back. The scopes float over the picture as one nits waveform while it is on, and on Simple's Look.
    void set_picture_only(bool on);
    bool picture_only() const { return picture_only_; }
    // 1.5 final (6 Dec 2026, approved canvas "Picture only with floating widgets"): in Picture only a glass rail of
    // icons on the picture's left edge opens the panels as floating, see-through widgets: look, health, highlights,
    // scope (the floating waveform), ai (the AI fill prompt). Ctrl+1-5 do the same; Esc closes them.
    void toggle_picture_widget(const QString& id);
    bool picture_widget_open(const QString& id) const;

    // A frame to show and measure (the engine's, or a test's): the viewer
    // gets it now, the measurements follow on their own thread.
    // `own_shadow_weight`: the frame's own when `scalars` carries a held one (playing).
    // `pixel`: the static hold's step for the viewer (playing held; off otherwise).
    // 1.5 row 45: the Source card's Try curves strip from the frame on screen (empty with none), at `ev` stops.
    void refresh_curve_strip(double ev);
    void present_frame(SdrImage sdr, Fields fields, FrameScalars scalars, ModelConstants model, FrameHeader header,
                       std::optional<float> own_shadow_weight = std::nullopt, PlaybackHold::PixelStep pixel = {});
    // Measure the frame on screen now, on this thread (the tests).
    void measure_now();
    const FrameMeasure* measurement() const { return measure_.get(); }
    // 1.5 row 72: how the open shot's highlights end, once read (start_shot_highlights); empty before.
    const std::optional<HighlightEnd>& shot_highlights() const { return shot_highlights_; }
    // The probe at a frame pixel, as a hover with Probe on shows it; nullopt
    // clears it. `global` places the floating box.
    void probe_pixel(std::optional<std::pair<double, double>> px, QPoint global = {});
    // Calibrate (3.2): arm a slot (-1 disarms) so the next click on the
    // picture reads the SDR code there (a 5x5 mean of R, G and B) into it.
    void arm_calibration(int slot);
    void calibration_picked(double x, double y);
    // The clip fill (12 Oct 2026): arm a peak so the next click on the
    // picture picks a clipped region and asks for its nits; the options the
    // frame engine was started with, to start it again when they change.
    void arm_clip_peak(bool on);
    // 1.5: Reconstruct › Limit to a luminance region › Pick from the picture (region_from_pick)
    void arm_region_pick(bool on);
    void region_picked(double x, double y);
    void clip_peak_picked(double x, double y);
    ClipFillOptions session_clip_options() const;
    // 18 Nov 2026 (1.2.6): the shot's frames are a lossy codec's (JPEG, WebP, ...):
    // the clip fill then smooths the compression noise near white (core/clip_fill.hpp).
    bool source_is_lossy() const;
    bool movie_is_lossy(const QString& path) const;   // 1.2.6: an 8-bit H.264/HEVC/… movie (ffprobe, cached)
    mutable std::map<QString, bool> lossy_movies_;
    // 1.2.6: the window's screen is at least 1700 px wide (logical): the scopes start open there.
    bool wide_screen() const;
    // Reference (3.4): asks for the graded HDR of the current frame (or takes
    // `path`), fits it and hands the fit to the session; the message of a
    // refused file goes to the Source card's line. False when refused.
    bool load_reference(const std::filesystem::path& path);
    // Painted masks (3.3): arms a band for painting (-1 none), which puts the
    // viewer in paint mode; strokes come back through paint_stroke.
    void arm_mask(int band);
    void paint_stroke(double x0, double y0, double x1, double y1, bool erase);
    // The SDR code at a frame pixel, as the pick reads it; nullopt without a frame.
    std::optional<int> sdr_code_at(double x, double y) const;
    // 1.5 (PR #109 review): the Rec.709 luma (0..1) of the SDR on screen, a 5x5 mean, as the luminance region reads
    // it: the learned route's own SDR when it renders, else the analytic frame's.
    const SdrImage* region_sdr() const;
    std::optional<float> region_luma_at(double x, double y) const;
    QWidget* probe_box() const { return probe_box_; }

    // The Deliver tab's Master EXR (the page's master()): the render plan from
    // the Render fields, then a background job over the frames. `prepare` and
    // `count` stand in for the opened frames and the network (the tests).
    void master(PrepareMasterFrame prepare = {}, std::size_t count = 0);
    // Each source decoded and reconstructed as Master EXR does (the analytic fields, or the loaded
    // model's); empty in a build without still decode. The AI fill preview uses it too (7 Nov 2026).
    PrepareMasterFrame master_prepare(std::vector<std::filesystem::path> sources, const MasterRequest& q) const;
    bool mastering() const { return master_job_ && master_job_->running(); }
    // What a master renders with now (the session, the Deliver checks, the model).
    MasterRequest master_request() const;
    const SdrImage* frame_sdr() const;
    const std::vector<std::filesystem::path>& frames() const { return frames_; }
    ViewerWindow* viewer() const { return viewer_; }
    // The preview's long side (the Studio's 1600; 0 for full size). Applies to frames opened after it.
    void set_preview_max_side(int side) { preview_max_side_ = side; }
    int preview_max_side() const { return preview_max_side_; }
    // The frame on screen (the tests): its fields and which frame it is.
    const Fields* frame_fields() const;
    const FrameScalars* frame_scalars() const;   // as shown (held while playing)
    int current_index() const { return current_; }
    // Requested and delivered indices differ during asynchronous scrubbing.
    int presented_index() const;
    std::size_t frame_count() const { return frames_.size(); }

    // Projects (engine/project.hpp): the shot, the model and the grade in a
    // .rudra file. Open applies the grade, switches to the project's model
    // when it is another one and opens the shot; what is missing is logged and
    // the rest still opens. `adopt` makes the file the window's project (Save
    // writes it); the autosaved session is opened without.
    Project current_project() const;
    bool save_project_to(const std::filesystem::path& path);   // false, with the reason logged
    bool open_project(const std::filesystem::path& path, bool adopt = true);
    const std::filesystem::path& project_path() const { return project_path_; }
    bool project_dirty() const { return dirty_; }
    // Autosave: the session to `file` `delay_ms` after it last changed, and on
    // close. The file a previous run left becomes the one File > Reopen last
    // session opens (previous-session.rudra beside it).
    void set_autosave_path(const std::filesystem::path& file, int delay_ms = 4000);
    const std::filesystem::path& autosave_path() const { return autosave_path_; }
    const std::filesystem::path& reopen_path() const { return reopen_path_; }
    bool autosave_now();

    // Updates: the releases feed (GitHub's API; a file:// URL in the tests),
    // read without blocking. `interactive` answers in a dialog; otherwise a
    // newer release is logged and shown in the status bar. `done` gets the line logged.
    static QString default_updates_feed();
    void set_updates_feed(const QString& url) { updates_feed_ = url; }
    void check_for_updates(bool interactive, std::function<void(QString)> done = {});
    // At start: once a day unless turned off (QSettings updates/auto, or RUDRA_NO_UPDATE_CHECK).
    void maybe_check_for_updates();
    QString update_url() const { return update_url_; }   // the newer release's page, empty for none

    // The reconstruction (the 10 Oct 2026 review): the analytic inverse by
    // default, with no model run for the view or a master; the model's
    // reconstruction (AI-assisted) only when turned on (Reconstruct > Use the
    // model, kept in the settings and in a project). A package may still be
    // loaded in the background so turning it on is quick; it runs only when on.
    bool using_model() const { return use_model_; }
    void set_use_model(bool on, bool remember = true);   // remember: the default for the next start
    // The constants frames are composed with: the package's when the model
    // is on, kAnalyticConstants otherwise.
    ModelConstants frame_constants() const;

    // Playback with the model (10 Oct 2026): inference runs ahead of the
    // playhead (FrameEngine::set_playing), at `side` pixels on the long side
    // while playing (0: full size) with full size where it stops; a movie is
    // decoded in order by one ffmpeg (MovieFeeder); `realtime` keeps time by
    // skipping frames the model has not reached.
    bool playing() const { return play_.isActive() || headroom_playing_ || aces_playing_; }
    void set_playback_side(int side);
    int playback_side() const { return play_state_->side.load(); }
    void set_playback_realtime(bool on);
    // Temporal consistency (10 Oct 2026): hold the shadow weight and the
    // anchor's hold steady within a shot while playing, and in movie exports
    // (--temporal-smoothing); on by default (QSettings video/steady).
    void set_steady_shots(bool on);
    bool steady_shots() const { return steady_; }
    double shown_anchor_hold() const { return shown_hold_; }   // the hold the viewer was given
    struct PlaybackStats {
        int shown = 0, skipped = 0;
        double seconds = 0.0;
    };
    PlaybackStats playback_stats() const;
    bool scopes_wanted() const;
    int live_scope_updates() const { return live_scope_updates_; }
    int scope_lag_max() const { return scope_lag_max_; }
    bool frame_proxy() const { return frame_proxy_; }   // the frame on screen is a playback proxy

    // Help: the five steps, the user guide's address.
    static QString user_guide_url();
    void show_getting_started();
    void show_getting_started_once();   // once per edition of the steps (QSettings help/gettingStarted)
    // The first-run tips (29 Oct 2026): the welcome card, then four coach marks
    // the first time a shot is on screen (QSettings help/tipsWelcomed, help/tipsDone).
    void show_tips_once();
    void show_welcome_tips();
    void start_tips();                  // the four tips now (Help > Show tips); switches to Simple
    class CoachMarks* coach_marks() const { return coach_; }
    bool tips_pending() const { return tips_pending_; }

    // The page's state: grade, undo, peak, wipe, container (engine/session).
    Session& session() { return session_; }
    const Session& session() const { return session_; }
    CompositeParams composite() const { return session_.composite_params(); }
    const std::string& container() const { return session_.container; }

    // ---- Headroom preview (E1, 17 Oct 2026; experimental, capability-gated) ----
    // When the window is capable, the grade's policy is bt1886-headroom-v1 and
    // the shot is a movie, frames come from HeadroomPreviewDriver instead of the
    // legacy SDR engine: paused frames, playback, grade changes, undo/redo and
    // project restore all route through it. A refused grade or a failure is
    // shown as such; legacy pixels are never substituted. Exports refuse the
    // policy until they support it (E2). See archive/docs/HEADROOM_APP_INTEGRATION_2026-10-17.md.
    bool headroom_capable() const { return headroom_capable_; }
    bool headroom_routed() const;                       // frames come from the headroom driver
    Result<void> set_headroom_preview(bool on);         // the grade's policy: one undo step
    // Reconstruct > Keep super-whites: checks the shot, says what it turns off
    // (asked first when the window is visible), opens the window's headroom
    // support if needed (remembered for the next start) and sets the policy;
    // on again, back to the usual reading. Refusals are in problem().
    void toggle_super_whites();
    // 1.3 (24 Nov 2026): Reconstruct > Clean compression (clean_compression.cpp): a cleaned copy of a JPEG or MP4
    // shot opens as the shot; on a cleaned copy it goes back to the original.
    void clean_compression();
    // 5 Dec 2026: stops a running clean (Stop on the Source card's Compression row, Stop cleaning on the pixel check's
    // card): its ffmpeg (or the motion clean) ends, the unfinished copy is removed and the shot stays the original.
    void stop_clean_compression();
    bool cleaning_compression() const { return cleaning_; }
    // 1.5 (4 Dec 2026): Check compression shows the pixel check on the frame on screen first (pixel_scan.hpp); its card
    // goes on to clean_compression. A cleaned copy on screen, a running clean or no frame: straight to clean_compression.
    void check_compression_visual();
    void close_pixel_scan();
    // 1.5 final, board A (live_scan.hpp): Check compression plays through the whole shot; after a clean the original
    // and the cleaned copy play again in step, Before | After.
    void open_live_scan();
    bool open_live_scan_compare();       // false: the cleaned copy is not the shot (or its original is gone)
    void close_live_scan();
    // 1.5 final (design audit): after a clean asked from the pixel check, the check comes back on the same frame of the
    // cleaned copy, Before | After clean (pixel_scan.hpp show_compare).
    void maybe_show_clean_compare();
    // 1.5 final (design audit): the dead pixel fixer (dead_pixels_view.hpp, rudra/core/dead_pixels.hpp). Open shows the
    // page and reads frames if the shot was not read yet; the finder runs off the window's thread. The fix is kept per
    // shot (deadPixels/fix/<file>) and applied to every frame the app decodes for that shot.
    void open_dead_pixels();
    void maybe_find_dead_pixels();                // deadPixels/watch: once a shot, in the background
    void find_dead_pixels(bool show);
    void set_dead_pixel_fix(bool on);
    void close_dead_pixels();
    void load_dead_pixel_fix();                   // the shot's kept fix, for the decode threads (start_engine)
    QString dead_pixel_shot() const;              // the shot's own file (a cleaned copy's original)
    void sync_dead_pixel_status();                // the Picture health card's line
    const std::vector<DeadPixel>& dead_pixels_found() const { return dead_found_; }
    bool dead_pixel_fix_on() const;
    std::optional<CleanSidecar> shot_clean_sidecar() const;
    // 1.5 (3 Dec 2026, Ahmed): with Clean skies on (Step 15's frozen "deblock auto"), a compressed shot is checked
    // once as it opens, on the analytic route: a block grid gets the cleaned copy, a clean picture stays as it is.
    // Once a shot per session: going back to the original is not undone.
    void maybe_auto_clean_compression();
    // 1.3 (24 Nov 2026, Ahmed): the Source card's Check compression line: what the check found for this shot, kept
    // while the shot is the same one (a cleaned copy says so itself); a new shot starts unchecked.
    void compression_status(const QString& text, const QString& state, const QString& button = {});
    void sync_compression_status();
    QString problem() const { return problem_; }
    const HeadroomShown* headroom_frame() const { return headroom_shown_ ? &*headroom_shown_ : nullptr; }
    QString headroom_problem() const { return headroom_problem_; }   // why nothing is shown, or empty
    HeadroomPreviewStats headroom_stats() const;
    using HeadroomPortFactory = std::function<Result<std::unique_ptr<HeadroomPreviewPort>>()>;
    void set_headroom_port_factory(HeadroomPortFactory f) { headroom_factory_ = std::move(f); }   // tests
    // E2: with the policy on, a movie export (HDR10, HLG, ProRes) runs the
    // transactional headroom export (engine/headroom_export.hpp) off the UI
    // thread instead of the legacy queue; asking again while it runs cancels it.
    bool exporting_headroom() const { return headroom_export_running_; }
    QString headroom_export_result() const { return headroom_export_result_; }   // the published file, or why not

protected:
    // The keys the page's keydown takes before its map: the wipe nudge,
    // Escape, and B held to flip (the viewer takes them itself when it has
    // the focus).
    void keyPressEvent(class QKeyEvent* e) override;
    void keyReleaseEvent(class QKeyEvent* e) override;
    void dragEnterEvent(class QDragEnterEvent* e) override;
    void dragLeaveEvent(class QDragLeaveEvent* e) override;
    void dropEvent(class QDropEvent* e) override;
    void closeEvent(class QCloseEvent* e) override;
    // title_bar.cpp: the merged title bar on Windows (the system's frame events, taken over).
    void showEvent(class QShowEvent* e) override;
    bool nativeEvent(const QByteArray& type, void* message, qintptr* result) override;
public:
    // Windows: the toolbar becomes the window's title bar, dark, with the menus behind one button
    // (11 Nov 2026). Asked for by main.cpp before the window shows; a no-op elsewhere, with
    // window/mergedTitleBar = false, or with RUDRA_NATIVE_TITLE_BAR set.
    void use_merged_title_bar();
    bool merged_title_bar() const { return merged_title_; }
    // What would be stopped by quitting now ("the Deliver render", "the batch", ...).
    QStringList running_work() const;
    // Asks each to stop after the frame in hand (written whole); the owners wait on destruction.
    void stop_running_work();
    // Tests answer the quit question here (true = stop and quit); else a dialog.
    std::function<bool(const QString&)> quit_question;
protected:
    bool eventFilter(QObject* o, QEvent* e) override;   // a shot row in the sidebar reopens its shot

private:
    void build_menus();
    void apply_tooltips();
    void mark_dirty();
    void update_title();
    // The shot as a project names it: "folder", "movie" or "files", and its paths.
    std::string shot_kind_;
    std::vector<std::filesystem::path> shot_sources_;
    void open_shot(const std::string& kind, const std::vector<std::filesystem::path>& sources, int frame);
    struct PendingShot {
        std::string kind;
        std::vector<std::filesystem::path> sources;
        int frame = 0;
    };
    std::optional<PendingShot> pending_shot_;   // a project's shot, opened when its model is in
    // The project's model while it is not yet the one in use (loading, or
    // queued behind another load): what the project still names.
    struct ProjectModel {
        std::filesystem::path package;
        std::string backend;
    };
    std::optional<ProjectModel> project_model_;
    bool from_project_ = false;   // use_model called for project_model_ (any other call replaces it)
    void use_project_model();
    void model_settled();   // a load finished either way: a queued project model goes next
    // Before the session is replaced: false when the user cancels. Asks only
    // in a window on screen with unsaved work worth asking about.
    bool confirm_replace(bool closing);
    bool save_interactive();   // Save, or Save as for an untitled session
    std::filesystem::path project_path_, autosave_path_, reopen_path_;
    bool dirty_ = false, restoring_ = false;
    bool use_model_ = false;
    bool use_model_released_ = false;   // 1.2.5: said in Check this computer
    std::vector<std::filesystem::path> retired_;   // 1.2.5: Beta 2 packages found and not opened
    bool retired_logged_ = false;
    std::optional<bool> machine_blocked_;   // judged once a run (system_check.hpp)
    bool clip_pick_armed_ = false;
    bool region_pick_armed_ = false;   // 1.5: the next click on the picture sets the luminance region
    ClipFillOptions engine_clip_;   // what start_engine gave the frames
    // 29 Nov 2026 (user feedback: "like Nuke"): the shot's EXR colourspace, a Read's colorspace knob. A new shot takes
    // what its first EXR's chromaticities say (Linear Rec.709 when they say nothing); a project brings its own.
    ExrInput exr_input_ = ExrInput::LinearRec709;
    mutable std::size_t exr_frames_for_ = 0;   // shot_has_exr's cache: the frame list it was counted on
    mutable std::filesystem::path exr_frames_first_;
    mutable bool has_exr_ = false;
    // 1.3.3 (PR review): a numbered sequence opened as one shot is one clip, its first file (MediaLibrary::clean); empty
    // for anything else. Stills opened together stay a clip each.
    QString sequence_clip_;
    bool frame_proxy_ = false;
    struct PlayState {
        std::atomic<bool> playing{false};
        std::atomic<int> side{960};
    };
    std::shared_ptr<PlayState> play_state_ = std::make_shared<PlayState>();
    struct FeederSlot;
    std::shared_ptr<FeederSlot> feeder_slot_;
    bool realtime_ = true;
    bool steady_ = true;
    PlaybackHold play_hold_;
    double shown_hold_ = 1.0;
    std::chrono::steady_clock::time_point play_t0_;
    int play_from_ = 0, play_shown_ = 0, play_skipped_ = 0, play_shown_window_ = 0;
    QTimer play_status_;
    void play_tick();
    double play_fps() const;
    void start_feeder(int at);
    void stop_playback();
    void halt_playback();   // stop without the summary or the refine (a new engine, a close, a render)
    bool needs_model() const { return use_model_ && !backend_; }   // frames wait for a package
    // 16 Nov 2026 (1.2.4 feedback): "Use the model" on with nothing that could ever load held every
    // Open back for good. Loadable: a package loaded or loading, the one remembered, or one in the catalog.
    bool model_loadable() const;
    bool release_unloadable_model(bool remember);   // on with nothing loadable: turned off (true if it was)
    bool waits_for_model();   // the frames wait for a package: said in the log and the status bar
    class QLabel* mode_label_ = nullptr;   // the status bar's "Analytic" / "AI-assisted: <model>"
    void show_mode();
    QString problem_;   // why the last open or save failed, for its dialog
    QTimer autosave_timer_;
    QString updates_feed_ = default_updates_feed(), update_url_;
    QNetworkAccessManager* net_ = nullptr;
    std::unique_ptr<ModelDownloads> downloads_;
    std::optional<bool> have_aces_package_;   // cached: reset by a rescan and a download
    QString update_state_;
    void bind_handlers();
    // Help > Keyboard (?): the shortcuts on a card over the dimmed window (24 Nov 2026, the approved mockup).
    void show_keyboard();
    void sync_checks();
    void sync_ui();
    void sync_playhead();   // playing: the timecode and the scrub bar only
    // Simple (29 Oct 2026): Look, Check, Deliver; what Full adds is hidden here.
    void build_simple_parts();
    void sync_simple();
    void sync_preview_inspector();
    bool studio_preview_ = false;
    Seg* preview_tools_ = nullptr;
    QWidget* preview_scopes_ = nullptr;
    QWidget* preview_brand_ = nullptr;
    void fill_empty_recent();
    void sync_check_summary();   // Check's four numbers, from the HDR on screen
    class CoachMarks* coach_ = nullptr;
    bool tips_pending_ = false;
    bool deliver_custom_ = false;                // Simple's Deliver: Custom… picked
    std::optional<bool> simple_scopes_;          // Simple: the Scopes button's choice on this tab
    QStringList empty_recent_;                   // the recent shots the empty viewer lists
    QPushButton* view_menu_btn_ = nullptr;
    QLabel* hold_hint_ = nullptr;
    bool merged_title_ = false, merged_title_styled_ = false;
    QWidget* title_bar_ = nullptr;   // the toolbar, when it is the window's caption (title_bar.cpp)
    void session_changed(std::uint32_t what);
    void build_ui(bool with_viewer);
    QWidget* build_left_rail();
    // 1.2.6: the Media panel (media_library.hpp): bins of every shot, dragged onto the viewer to open.
    std::unique_ptr<MediaLibrary> library_;
    MediaPanel* media_panel_ = nullptr;
    QStringList media_drag_;   // the clips being dragged out of the panel, while they are
    void build_media_panel(QVBoxLayout* rail, int at);
    QString current_media_path() const;   // the clip the shot on screen came from; "" for none
    void save_library() const;
    void note_media(const QString& path);   // a shot was opened: in the library, the newest first
    void note_media_delivered();            // a render of the shot on screen finished: Delivered
    // 1.2.6: each clip keeps its own settings, in versions (MediaClip::versions).
    void store_clip_settings(const QString& path) const;     // into the clip's version in use
    void restore_clip_settings(const QString& path);         // the clip's version in use, when it has one
    void fill_settings_menu(QMenu* menu, const QStringList& paths);
    std::optional<QJsonObject> settings_clipboard_;
public:
    void open_media(const QString& path);   // as a shot of its own, replacing the one on screen
    void open_media_clip(const QString& path);   // 1.3.3: a Media clip as a drop opens it (a sequence whole)
    bool drop_media(const QStringList& clips, QPoint at);   // dropped at `at` (window coordinates): opens over the picture
    bool apply_clip_settings(const QJsonObject& settings);   // 1.2.6: a clip's settings to the session (one undo step)
    QJsonObject clip_settings_now() const;                  // the grade, view peak and Deliver settings of the moment
    void paste_clip_settings(const QStringList& paths, const QJsonObject& settings);   // into each clip's version in use
    int new_clip_version(const QString& path);               // the open clip's settings as a new version; its index
    bool use_clip_version(const QString& path, int version);
    // Several clips: stills open together as one shot (step through them); with a folder or a
    // movie among them, the first opens and the rest stay selected in Media (Add to batch queue).
    void open_media_list(const QStringList& paths);
    // Each clip to the batch queue with the Deliver tab's settings, without opening it. The count added.
    int batch_add_media(const QStringList& paths, QString* why = nullptr);
    MediaLibrary& library() { return *library_; }
    MediaPanel* media_panel() const { return media_panel_; }
    // 1.2.6 (user feedback: the smart bins did nothing): each clip not scanned yet is looked at in the
    // background (media_scan.hpp), one at a time; its clipped / crushed shares set the smart bins and
    // a movie gets its thumbnail. scanning(): clips still to do.
    void scan_media(const QStringList& paths);
    int media_scans_pending() const { return int(scan_queue_.size()) + (scan_running_ ? 1 : 0); }
private:
    QStringList scan_queue_;
    bool scan_running_ = false;
    QString scan_current_;           // 1.5: the clip being looked at (the panel's busy card)
    int scan_total_ = 0, scan_done_ = 0;   // 1.5: the import's progress
    void show_scan_progress();
public:
    // 1.5: Media's relink: one clip to `to`; every offline clip found by name under `folder`. How many.
    bool relink_media(const QString& from, const QString& to);
    int relink_offline_in(const QString& folder);
private:
    void run_next_scan();
    void apply_media_scan(const MediaScan& s);
    QWidget* build_centre(bool with_viewer);
    QWidget* build_right_rail();
    QWidget* build_pipe();
    QWidget* build_toolbar();
    // The Pro chrome: the toolbar's shot title, the sidebar's shot rows and
    // collections, the viewer's badges, the filmstrip and its clipping lane.
    void refresh_library();
    void update_badges();
    void note_frame_in_strip(int index);
    int delivered_ = 0;
    std::optional<std::pair<QString, bool>> pending_source_;   // a shot asked for while the model loads
    QImage first_thumb_;
    QImage thumb_of_first() const;
    QPointer<QDialog> export_sheet_, queue_window_;
    std::optional<FrameSequence> shot_video_;
    std::unique_ptr<VideoQueues> queues_ = std::make_unique<VideoQueues>();
    VideoQueueOptions queue_options() const;
    void save_queues() const;

    void start_engine(std::vector<std::filesystem::path> frames, int at = 0);
    void inspect_source();
    struct LoadedModel;
    void adopt_model(std::shared_ptr<LoadedModel> loaded, const std::function<void(bool, QString)>& done);
    void set_model_pills();
    void close_frames();
    void clear_auto_note();   // PR #109 review: Auto's line goes with its shot
    void step_to(int i);
    void toggle_play();
    void frame_ready(const ReadyFrame& f, const ModelConstants& model);
    void show_status();
    void schedule_stats();
    void run_stats();
    // `index`: the frame it measured (-1: the one on screen, not held).
    void apply_measure(std::shared_ptr<const FrameMeasure> m, int index = -1, int hold_shot = -1);
    void show_own_values();
    void update_pipe();
    // The compare line under the Compare bar: what RUDRA changed and how much
    // of it the view peak shows (core/readouts compare_text).
    void update_compare();
    // The viewer toolbar (view revision 6, viewer_toolbar.cpp).
    void build_viewer_toolbar(QVBoxLayout* v, QWidget* parent);
    // 1.2.6 (user feedback: a cleaner viewer, no function lost): the overlays, the colour
    // management and the exposure extras each behind one button that opens a panel.
    void build_viewer_popovers(class FlowLayout* row);
    void sync_viewer_popover_buttons();
    void sync_viewer_toolbar();
    bool viewer_has_sdr() const;
    QString range_readout_text() const;
    // Revision 7 (17 Nov 2026): the colour-managed viewer (colour_view.cpp): an OpenColorIO
    // display and view, the working space, the original's input transform, and the range
    // checks; View > Colour management… picks the config.
    void build_colour_controls(class FlowLayout* row);
    void sync_colour_controls();
    void load_colour_settings();
    void open_colour_config();          // the config from the settings; the controls refilled
    void make_colour_transforms();      // the view and input transforms for the controls' state
    void apply_colour(ViewParams& v) const;   // into the viewer's view
    void refresh_colour();              // apply_colour on the viewer now
    void show_colour_status(const ViewerStatus& s);
    QString colour_check_text() const;  // the frame's out-of-gamut and invalid share, for the range line
    // The probe's rows for a pixel of the shown picture: working-space values, the view's
    // codes, the checks (key, value, "warn" or "").
    std::vector<std::array<QString, 3>> colour_probe_rows(const float rgb[3]) const;

public:
    void open_colour_dialog();          // View > Colour management…
    // The OCIO view ("" "" for RUDRA's own view); the learned route's monitor goes to Scene light.
    void set_colour_view(const QString& display, const QString& view);
    QString colour_display() const { return ocio_display_; }
    QString colour_view() const { return ocio_view_; }

private:
    void fill_rows(QWidget* ms, const std::vector<MetricRow>& rows);

    std::map<std::string, QAction*, std::less<>> actions_;
    std::map<std::string, std::function<void()>, std::less<>> handlers_;
    std::map<std::string, QString, std::less<>> pending_;

    ViewerWindow* viewer_ = nullptr;
    QString workspace_ = "full", tab_ = "rec";
    bool details_ = true;        // set_details
    QString src_info_full_ = QStringLiteral("\u2014");   // the frame's line in full (the page's dash until a frame); srcInfo shows its start when details are off
    void show_src_info();
    bool guides_on_ = false;
    // The widgets the state is drawn into (the page's ids).
    QWidget *rail_left_ = nullptr, *rail_right_ = nullptr, *scopes_ = nullptr, *scopes_dock_ = nullptr;
    QPushButton* scopes_btn_ = nullptr;
    QStackedWidget* viewer_stack_ = nullptr;
    PixelScanView* pixel_scan_ = nullptr;   // a page of viewer_stack_
    LiveScanView* live_scan_ = nullptr;     // 1.5 final: the live check, a page of viewer_stack_ too
    bool live_compare_pending_ = false;     // a clean asked from the live check: Before | After when it lands
    int pixel_scan_back_ = 1;              // the page to go back to
    QImage clean_before_frame_;            // the frame the pixel check read before its clean (maybe_show_clean_compare)
    int clean_before_index_ = -1;
    bool clean_compare_pending_ = false;
    DeadPixelView* dead_view_ = nullptr;   // a page of viewer_stack_
    QLabel* health_dead_line_ = nullptr;   // Picture health's dead pixel line and button (sync_dead_pixel_status)
    QPushButton* health_dead_btn_ = nullptr;
    QString dead_status_key_;
    QString dead_watch_tried_;            // the shot maybe_find_dead_pixels last looked at
    // 1.5 final: Clean compression's measuring, off the window's thread (clean_compression).
    struct CleanMeasure {
        QString source;
        int w = 0, h = 0, measured = 0;
        std::vector<double> sum;
        double shadow_sum = 0.0;
        QString last_error;
        bool no_spp = false;
    };
    std::optional<CleanMeasure> clean_measure_;
    bool clean_measuring_ = false;
    struct DeadFix {                       // read by the decode threads (start_engine, master_prepare)
        std::mutex mu;
        std::vector<DeadPixel> pixels;
        int w = 0, h = 0;                  // the frame size the pixels are in
    };
    std::shared_ptr<DeadFix> dead_fix_ = std::make_shared<DeadFix>();
    QByteArray dead_revision_;
    QString dead_read_shot_;               // the shot dead_found_ is of
    std::vector<DeadPixel> dead_found_;
    int dead_frames_read_ = 0, dead_src_w_ = 0, dead_src_h_ = 0;
    bool dead_crowded_ = false;            // 5 Dec 2026: the last read could not tell (too many spots stay put: a still shot)
    // 10 Dec 2026 (the Dead pixels page, approved design): each found spot in each frame read (aligned with dead_found_)
    // and, per pixel, in how many frames read it stood out (dead_src_w_ x dead_src_h_), for the page's evidence.
    std::vector<DeadPixelTrace> dead_traces_;
    std::vector<std::uint8_t> dead_stood_;
    bool dead_busy_ = false, dead_show_when_done_ = false;
    std::shared_ptr<bool> dead_alive_ = std::make_shared<bool>(true);   // the finder's thread posts back only while true
    QWidget* panels_ = nullptr;          // the inspector's tab page (#ipanels)
    std::vector<QWidget*> pages_;        // Reconstruct, Grade, Deliver
    SourcePanel* source_panel_ = nullptr;
    MaskPanel* mask_panel_ = nullptr;
    QSlider* anchor_knee_ = nullptr;
    QLabel* anchor_knee_val_ = nullptr;
    Seg *view_mode_ = nullptr, *view_layer_ = nullptr, *zoom_seg_ = nullptr, *mode_seg_ = nullptr, *tabs_ = nullptr,
        *ws_ = nullptr;
    CheckRow *preserve_ = nullptr, *anchor_ = nullptr, *carry_chroma_ = nullptr;
    // Spec rev 2 (RUDRA 1.1): the reconstruction region's switch, kind and sliders.
    CheckRow* region_on_ = nullptr;
    // 1.5 final (second design audit): the inspector's Highlights card and its Render button
    CheckRow *hl_clean_skies_ = nullptr, *hl_super_whites_ = nullptr, *hl_ai_fill_ = nullptr;
    QPushButton* insp_render_ = nullptr;
    void sync_inspector_card();
    CheckRow* region_show_ = nullptr;                 // tint it on the viewer
    class RegionHistogramView* region_hist_ = nullptr;
    const void* region_hist_frame_ = nullptr;         // the frame and region the histogram was made for
    ReconstructionRegion region_hist_region_;
    RegionOverlayGate region_hist_gate_;
    Seg* region_kind_ = nullptr;
    QWidget* region_box_ = nullptr;
    struct RegionSlider {
        QWidget* row = nullptr;
        QSlider* slider = nullptr;
        QLabel* value = nullptr;
        float ReconstructionRegion::*field = nullptr;
        double scale = 100.0;   // slider steps per unit
        int kind = 0;           // 0 both kinds, 1 highlights + shadows only, 2 band only
    };
    std::vector<RegionSlider> region_sliders_;
    QSlider *strength_ = nullptr, *peak_ = nullptr, *exposure_ = nullptr, *highlight_detail_ = nullptr;
    QLabel *exposure_val_ = nullptr, *highlight_detail_val_ = nullptr;
    QTimer* clip_restart_timer_ = nullptr;   // the frames composed again once a Highlight detail drag settles
    QLabel *strength_val_ = nullptr, *peak_val_ = nullptr, *shot_count_ = nullptr, *frames_empty_ = nullptr,
           *tc_ = nullptr, *src_info_ = nullptr, *zoom_val_ = nullptr, *container_field_ = nullptr,
           *primaries_field_ = nullptr, *ckpt_ = nullptr, *device_ = nullptr, *lamp_ = nullptr,
           *region_count_ = nullptr, *view_transform_ = nullptr, *compare_line_ = nullptr;
    QWidget* compare_bar_ = nullptr;
    QPushButton *changes_btn_ = nullptr, *invented_btn_ = nullptr, *compare_fit_ = nullptr;
    double compare_fit_ev_ = 0.0;
    QPushButton *guide_btn_ = nullptr, *probe_btn_ = nullptr, *btn_master_ = nullptr, *btn_reprocess_ = nullptr;
    IconButton *i_media_ = nullptr, *i_scopes_ = nullptr, *i_inspector_ = nullptr, *btn_prev_ = nullptr,
               *btn_play_ = nullptr, *btn_next_ = nullptr;
    ScrubBar* scrub_ = nullptr;
    // 1.5 (4 Dec 2026): the editor-style timeline (timeline.cpp, timeline_ctl.cpp).
    ShuttleMeter* tl_shuttle_ = nullptr;
    QLabel *tl_inout_ = nullptr, *tl_pos_ = nullptr, *tl_marker_count_ = nullptr;
    QPushButton* tl_cache_ = nullptr;   // RAM · disk, opens the cache settings
    QPushButton *tl_loop_ = nullptr, *tl_in_btn_ = nullptr, *tl_out_btn_ = nullptr;
    QSlider* tl_zoom_ = nullptr;
    bool tl_zoom_syncing_ = false;
    int tl_play_speed_ = 1;           // what Play and L start at
    int shuttle_ = 0;                 // -3..3: 4x, 2x, 1x backward, stopped, 1x, 2x, 4x forward
    QTimer* tl_reverse_ = nullptr;    // J: steps backward as frames come
    QTimer* tl_flags_timer_ = nullptr;   // the cache and AI fill lanes, kept current
    QString tl_shot_;                 // the shot the in/out and markers belong to
public:
    static constexpr int kTimelineHeight = 68;
    // The timeline's actions (also the tests').
    void tl_mark_in(int frame);
    void tl_mark_out(int frame);
    void tl_set_in_out(int in, int out);
    void tl_add_marker(int frame, bool ask_note);
    void tl_edit_marker(int index);
    void tl_remove_marker(int index);
    void tl_recolour_marker(int index, QColor c);
    void tl_shuttle(int dir);         // J -1, K 0, L +1
    int tl_shuttle_speed() const;     // frames per tick, signed (0 stopped)
    bool tl_loop() const;
    ScrubBar* timeline() const { return scrub_; }
private:
    bool tl_key(QKeyEvent* e);
    void tl_stop_reverse();
    void tl_reverse_tick();
    void tl_save();
    void tl_load();
    void tl_refresh_flags();
    void tl_sync_cache_button();
public:
    QJsonObject tl_json() const;                 // 1.5: in, out and markers, for the project ({} for none)
    std::pair<int, int> deliver_range() const;   // 1.5: the frames a sequence render takes (in to out, or all)
    bool deliver_ranged() const;
private:
    QJsonObject tl_pending_;            // a project's timeline, for its shot when it opens
    bool tl_pending_set_ = false;
    void tl_sync_markers();         // the markers' count under the timeline
    void tl_sync_position();        // / duration · frame N of M, beside the timecode
    void sync_timeline_bar();
    QString tl_shot_key() const;
    ScopePlot *wave_ = nullptr, *hist_ = nullptr;
    // 1.5 final (approved mockup p18): the floating "WAVEFORM · NITS" card over the picture (a tool window: the native
    // viewer covers any widget over it), the toolbar's Panels | Picture only, the transport's key hints.
    QWidget* scope_float_ = nullptr;
    ScopePlot* float_wave_ = nullptr;
    QPoint scope_float_at_{-1, -1};              // its top-left in the viewer's coordinates (-1: the top-right corner)
    Seg* panels_seg_ = nullptr;
    QLabel* tl_hints_ = nullptr;
    bool picture_only_ = false;
    QWidget* fullscreen_hud_ = nullptr;
    void fullscreen_transport(bool on);
    bool restore_log_ = false, restore_status_ = false, restore_menu_ = false;
    bool picture_only_was_max_ = false;   // 15 Dec 2026: Picture only is full screen; the window comes back as it was
    bool scopes_float() const;                   // shown as the floating card, not the column
    void place_scope_float();
    struct FloatPanel {
        QWidget* win = nullptr;
        QVBoxLayout* body = nullptr;
        QPoint at{-1, -1};           // dragged top-left in the picture's coordinates (-1: its default place)
        bool open = false;
        struct Home {
            QPointer<QWidget> w, parent;
            int index = -1;
            bool hidden = false;
        };
        std::vector<Home> homes;     // the panel cards it holds while Picture only is on, and where they came from
    };
    std::map<QString, FloatPanel> floats_;
    QWidget* widget_rail_ = nullptr;
    std::map<QString, QPushButton*> rail_btns_;
    QLineEdit* float_prompt_ = nullptr;
    void build_picture_widgets();
    void place_picture_widgets();
    void dock_picture_widgets(bool into_floats);
    class ParadeView* parade_ = nullptr;
    // The learned route's playback cache (28 Oct 2026 review): the first play renders
    // and keeps each frame (at the playback size); once every frame of the shot is in,
    // play runs in real time at the shot's rate, for judging flicker.
    std::vector<std::shared_ptr<const NetworkLinearImage>> aces_cache_;
    // Beside each cached model frame (view revision 6): what playback compares it with.
    struct AcesCachedSide {
        std::shared_ptr<const NetworkLinearImage> base;
        std::shared_ptr<const SdrImage> sdr;
        std::vector<float> codes;
    };
    std::vector<AcesCachedSide> aces_cache_side_;
    QString aces_cache_key_;
    QString sequence_identity() const;   // 11 Dec 2026 (audit M1): every frame's size and time, for the disk cache
    QString aces_disk_id_for(const QString& key, const QString& seq, const QString& suffix) const;   // the disk cache folder's name
    QString aces_seq_id_;                // its value at the last cache refresh
    QString aces_disk_id_;            // 1.5: the disk cache's folder for aces_cache_key_ and the shot
    int aces_rt_waits_ = 0;           // ticks the disk was late
    std::size_t aces_cache_bytes_ = 0;
    QTimer* aces_rt_timer_ = nullptr;
    bool aces_rt_playing_ = false;
    RegionEditor* regions_ = nullptr;
    VectorscopeView* vector_ = nullptr;
    QLineEdit* seq_path_ = nullptr;
    LogPanel* log_panel_ = nullptr;   // 1.5: the Log along the bottom (log_panel.hpp)
    std::vector<QWidget*> notes_;
    // The frame on screen and its measurements (computeStats).
    void present_shared_frame(std::shared_ptr<const SdrImage> source, std::shared_ptr<const Fields> inputs,
                              FrameScalars scalars, ModelConstants model, FrameHeader header,
                              std::optional<float> own_shadow_weight, PlaybackHold::PixelStep pixel);
    struct Current {
        // A copy retains the same immutable planes, including when the
        // playback hold is replaced with the paused frame's own scalars.
        Current(std::shared_ptr<const SdrImage> rgb, std::shared_ptr<const Fields> data)
            : source(std::move(rgb)), inputs(std::move(data)), sdr(*source), fields(*inputs) {}
        const std::shared_ptr<const SdrImage> source;
        const std::shared_ptr<const Fields> inputs;
        const SdrImage& sdr;
        const Fields& fields;
        FrameScalars scalars;
        ModelConstants model;
        std::shared_ptr<const NetworkLinearImage> baseline;
        SourceCurve baseline_source = SourceCurve::Unknown;   // the source the baseline was built with (3.1)
        std::vector<CalibrationPoint> baseline_calibration;    // and the anchors (3.2)
        ReferenceFit baseline_reference;                        // and the reference (3.4)
        FrameHeader header;
        int index = -1;   // the frame's index in the shot
        float own_shadow_weight = 1.0f;   // before the playback hold
        int hold_shot = -1;               // PlaybackHold::shot() when it was shown
    };
    std::shared_ptr<const Current> current_frame_;
    // UI thread only. The exact CPU measurement remains available to QC and the probe.
    std::optional<ScopeData> live_scopes_;
    int live_scope_updates_ = 0, scope_epoch_ = 0, last_scope_index_ = -1;
    int scope_lag_max_ = 0;
    std::shared_ptr<const FrameMeasure> measure_;
    // View revision 6 (viewer_toolbar.cpp).
    QWidget* vtool_ = nullptr;
    // 1.5 final (second design audit, 5 Dec 2026): one pill under the picture: Wipe, SDR, HDR only and the view
    // exposure. Every other viewer control (the bar over the picture, the A | B row) one click away (the pill's ⋯,
    // View > All viewer controls).
    QWidget* viewer_pill_ = nullptr;
    QLabel* tl_count_ = nullptr;   // "175 / 754", the strip's frame count
    QPushButton *pill_wipe_ = nullptr, *pill_sdr_ = nullptr, *pill_hdr_ = nullptr, *pill_more_ = nullptr;
    QPushButton *pill_reset_ = nullptr, *pill_scopes_ = nullptr;   // 1.5 final: Exposure back to 0; the scopes
    QSlider* pill_ev_ = nullptr;
    QLabel* pill_ev_val_ = nullptr;
    bool viewer_all_controls_ = false;
    void set_viewer_all_controls(bool on);
    void sync_viewer_pill();
    QPushButton *vt_stop_ = nullptr, *vt_reset_ = nullptr, *vt_flip_ = nullptr, *vt_clamp_ = nullptr,
                *vt_clip_ = nullptr, *vt_range_ = nullptr;
    std::vector<QPushButton*> vt_brackets_;
    QPushButton *vt_overlays_ = nullptr, *vt_colour_btn_ = nullptr, *vt_more_ = nullptr;   // 1.2.6
    QSlider* vt_ev_slider_ = nullptr;
    QDoubleSpinBox *vt_ev_ = nullptr, *vt_gamma_ = nullptr;
    QComboBox *vt_a_ = nullptr, *vt_b_ = nullptr;
    QLabel *vt_badge_ = nullptr, *range_line_ = nullptr;
    // Revision 7 (colour_view.cpp).
    std::shared_ptr<const ocio_viewer::Config> ocio_cfg_;
    QString ocio_cfg_error_;                // why the config could not be opened ("" it is open)
    QString ocio_transform_error_;          // why the view or input transform could not be made
    QString ocio_display_, ocio_view_;      // "" "": RUDRA's own view
    int ocio_working_ = 0;                  // WorkingSpace: 0 ACEScg, 1 ACES2065-1
    QString ocio_input_;                    // the original's way in (ocio_viewer InputChoice id); "": the Source picker
    bool gamut_check_ = false, invalid_check_ = false;
    int gamut_of_ = 0;                      // 0 AP1, 1 Rec.2020, 2 P3-D65, 3 Rec.709
    std::shared_ptr<const OcioViewTransform> ocio_view_tf_;
    std::shared_ptr<const OcioInputTransform> ocio_input_tf_;
    QComboBox *vt_ocio_ = nullptr, *vt_working_ = nullptr, *vt_original_ = nullptr, *vt_gamut_of_ = nullptr;
    QPushButton *vt_gamut_ = nullptr, *vt_invalid_ = nullptr;
    QLabel* vt_colour_ = nullptr;           // what the picture goes through
    const void* colour_filled_ = nullptr;   // the config the view and original boxes were filled from
    bool colour_filled_once_ = false;
    mutable const void* check_cache_key_ = nullptr;
    mutable int check_cache_gamut_ = -1, check_cache_working_ = -1;
    mutable QString check_cache_text_;
    QTimer stats_timer_;
    int stats_gen_ = 0;
    bool stats_running_ = false, stats_again_ = false;
    class ClipBar* clip_bar_ = nullptr;
    QWidget* probe_box_ = nullptr;
    std::unique_ptr<MasterJob> master_job_;
    std::shared_ptr<MasterJob> batch_master_;   // 1.5 final: the batch's analytic EXR render in hand
    std::thread batch_encode_worker_;   // 10 Dec 2026 (A2): a Batch MOV of an image sequence, encoded from its frames
    std::shared_ptr<std::mutex> backend_mutex_ = std::make_shared<std::mutex>();   // the engine and the master share it
    void master_finished(const MasterOutcome& o, const QString& folder);
    // 1.2.6: the QC report (qc_report.hpp) of the render that just finished; its path, or "" (off, or nothing to say).
    std::vector<std::filesystem::path> last_master_targets_;
public:
    // Code review, 19 Nov 2026: what the QC report says about a render (its title, source, Deliver
    // choice, request) is taken when the render starts, not when it ends: a grade changed or another
    // clip opened while it runs no longer ends up in its report. One render runs at a time.
    struct QcContext {
        QString title, source, source_kind, curve_mismatch;
        bool lossy = false;
        DeliverChoice deliver;
        QJsonObject request;
    };
    QcContext qc_context_now(const QString& route, const QJsonObject& request) const;
    std::optional<QcContext> render_qc_context_;
    QString write_render_qc(const QString& folder, const std::vector<std::filesystem::path>& masters, const QString& route,
                            const QJsonObject& learned = {});
    // 1.3 (23 Nov 2026): the last render's QC report as written, so the AI fill made over it can be added
    // (rewrite_qc_with_fill, as <title>_aifill.qc.html) once the fill is in.
    std::shared_ptr<QcReport> last_qc_;
    int last_qc_peak_ = 1000;
    QString rewrite_qc_with_fill(const QString& master_dir, const QString& disclosure_json);
private:
    struct FramesMovie {
        QString format;                      // hdr10, hlg, prores422hq, prores4444
        std::filesystem::path frames_dir, output;
        std::string name;
        double fps = 24.0;
    };
    std::optional<FramesMovie> frames_movie_;   // set while its frames are being mastered
    void encode_frames_movie(FramesMovie job);
    std::thread encode_worker_;
    std::atomic<bool> encode_cancel_{false};
    bool encoding_movie_ = false;
    bool scrubbing_ = false;       // 1.3.2: the timeline is being dragged: only the playhead follows
    QElapsedTimer render_clock_;   // 1.3.2: renderProgress's, from the stage's start
    QElapsedTimer render_total_clock_;   // and from the render's start (the time Done says)
    QString render_stage_;
    bool probe_on_ = false;
    Session session_;
    QTimer play_;
    int current_ = 0;
    bool waiting_ = false;
    bool play_tick_missed_ = false;   // a tick came while waiting_: step when the frame is shown
    bool played_scaled_ = false;      // a MovieFeeder made preview-size frames: the cache goes at the stop
    bool frame_ready_ok_ = false;
    QString frame_info_;
    QString runtimes_;
    Catalog catalog_;
    std::optional<std::vector<std::filesystem::path>> roots_override_;
    ModelHooks hooks_;
    bool loading_model_ = false;
    std::thread model_worker_;
    std::thread stats_worker_;   // the measurement off the UI thread; joined, never left running
    // 1.3 (23 Nov 2026): what a limited-range movie holds above white (probe_source_whites), measured once
    // per movie off the UI thread; the Source panel says whether anything is lost at decode.
    std::optional<SourceWhiteProbe> source_whites_;
    std::filesystem::path source_whites_for_;
    std::thread source_whites_worker_;
    rudra::stop_source source_whites_stop_;
    void start_source_whites_probe();
    // 1.5 row 72 (9 Dec 2026): how the shot's highlights end (core/highlight_end.hpp), read once a shot off the UI
    // thread from up to 12 frames spread over it; the Source card's suggestion and Auto choose the shoulder or
    // Reinhard by it (configs/experiments/row72_auto_source_softroll_1_5.json).
    std::optional<HighlightEnd> shot_highlights_;
    QString shot_highlights_for_;
    QString shot_highlights_key() const;
    // 1.5.2: this reader and the Media scan are waited for when the window goes; one still decoding while the program
    // ended crashed it.
    struct ShotRead {
        std::atomic<bool> stop{false};
        std::atomic<int> live{0};
        struct Done {
            ShotRead* r;
            ~Done() { --r->live; }
        };
    };
    std::shared_ptr<ShotRead> shot_read_ = std::make_shared<ShotRead>();
    void start_shot_highlights();
    std::optional<BackendChoice> backend_choice_;
    QPointer<QDialog> manager_, first_run_, sheet_, aces_master_, system_check_;
    std::shared_ptr<AcesEngine> aces_engine_;   // shared_ptr: the type stays incomplete here
    QMenu* recent_menu_ = nullptr;
    void remember_source(const QString& path);
    void copy_text(const QString& label, const std::string& text);
    void set_drop_hot(bool hot);
    std::unique_ptr<ModelManifest> manifest_;
    std::unique_ptr<InferenceBackend> backend_;   // used only from the engine's worker
    std::vector<std::filesystem::path> frames_;
    bool cleaning_ = false;   // 1.3: Clean compression is making a copy
    // 5 Dec 2026: the running clean's stop, read by its jobs (the QProcess and the motion clean's worker); its copy.
    std::shared_ptr<std::atomic<bool>> clean_stop_;
    QPointer<QProcess> clean_process_;
    QString compression_status_shot_;   // the shot the Source card's compression line speaks of
    QStringList auto_clean_checked_;    // 1.5: the shots Clean skies has checked for compression this session
    std::unique_ptr<FrameEngine> engine_;         // declared after the backend: destroyed first
    int engine_gen_ = 0;                          // which engine a delivered frame came from
    // Each frame's size as decoded, before the preview downscale (the header's source_resolution).
    struct SourceSizes {
        std::mutex mu;
        std::vector<std::pair<int, int>> size;
        std::vector<std::optional<StillColour>> colour;
        std::vector<int> bits;                    // 10 Dec 2026: each decoded frame's bits (DecodedSdr::bits), 0 until decoded
        int last_bits = 0;                        // the last frame's, for the movie feeder's frames (one source, one depth)
    };
    std::shared_ptr<SourceSizes> source_sizes_;
    int preview_max_side_ = 1600;                 // media/still.hpp kPreviewMaxSide
    // 10 Dec 2026: the viewer cleans an 8-bit frame as the master does (Step 15, deliver clean_skies_frame): whether
    // the engine running now was started with it (analytic and Clean skies on), so a change decodes the frames again.
    bool engine_clean_skies_ = false;
    QString clean_skies_hint() const;             // the Clean skies row's words: what it does to this shot, in this route

    // Headroom preview (E1). The driver is destroyed before the engine.
    bool headroom_capable_ = false;
    bool headroom_playing_ = false;
    // The learned ACES 2.0 route of the main viewer.
    bool aces_view_ = true;
    // 1.5.2 (Ahmed, 27 Dec 2026): a shot whose Source curve is not ACES (Rec.709, sRGB) starts on the analytic route, on
    // screen and in Deliver, whatever the last shot used. Learned runs on it only when chosen for that shot.
    bool clip_analytic_ = false;    // the open shot is on the analytic route by that rule: the viewer shows it too
    bool route_by_hand_ = false;    // Deliver > Source was chosen for the open shot
    bool route_mismatch_ = false;   // aces_curve_mismatch() when the rule last ran
    void start_clip_route();
    void set_model_card_text();
public:
    bool new_clip_learned() const;  // what a shot not opened yet starts on, with the Source curve now
    void route_queued_clips(const std::vector<QString>& ids);   // the same rule for shots added to the queue unopened
private:
    bool aces_busy_ = false, aces_playing_ = false;
    bool aces_live_buffering_ = false;
    bool aces_from_disk_ = false;
    int aces_next_ = -1;            // a frame asked for while one was running
    int aces_shown_ = -1;
    std::unique_ptr<QTemporaryDir> aces_tmp_;
    void aces_request(int index);
    DeliverChoice deliver_;
    // 21 Nov 2026 (user feedback): Reconstruct > AI generation is on. The AI fill's settings live in
    // deliver_.ai (unchanged keys); deliver_.ai_fill is Deliver's one checkbox, which counts only while
    // this is on (deliver_effective, deliver_for_batch).
    bool ai_generation_ = false;
    // 24 Nov 2026 (Ahmed): read at launch (aifill_here): ai_generation_ starts as aifill_runs_here_; aifill_why_ is
    // what stops the fill here (empty when it runs), for the viewer button's tooltip and the note when it is turned on.
    bool aifill_runs_here_ = false;
    QString aifill_why_;
    aces_v2::AcesTrims aces_trims_;
    QString aces_monitor_ = "scene";
    QString aces_source_display_ = "bt1886";
    std::optional<aces_v2::AcesTrims> trims_clipboard_;
    QString trims_shot_;   // the shot whose trims are in hand
    std::vector<float> aces_codes_;
    struct RefStill {
        QString label;
        std::shared_ptr<const NetworkLinearImage> image;
    };
    std::vector<RefStill> ref_stills_;
    int ref_index_ = -1;
    bool ref_compare_ = false, aces_ref_shown_ = false;
    void sync_reference_ui();
    QTimer* aces_trim_timer_ = nullptr;   // a slider drag asks for the frame again, once it settles
    void sync_aces_trims();

public:
    // 9 Nov 2026: the learned route on a source whose curve (Source panel) is not ACES: the
    // exact ACES 2.0 inverse over-reaches on it. The Learned ACES 2.0 card and the Deliver
    // page say so and point at the analytic route.
    bool aces_curve_mismatch() const;
    QString aces_curve_note() const;

private:
    // The ACES route's frame for the readouts and scopes (the viewer's convention).
    std::shared_ptr<const NetworkLinearImage> aces_model_img_, aces_base_img_;
    std::shared_ptr<const SdrImage> aces_sdr_img_;   // view revision 6
    std::unique_ptr<BatchQueue> batch_;
    std::unique_ptr<BatchRunner> batch_runner_;
    BatchPage* batch_page_ = nullptr;             // 1.3: the Batch tab (batch_page.hpp)
    QStackedWidget* body_stack_ = nullptr;        // the rails and viewer (0) or the Batch tab (1)
    QString render_name_for_fill_;
    // 6 Nov 2026: a learned movie with the AI fill is three steps: the EXR masters, their
    // AI fill, then this "encode" request (aces-v2-serve) makes the movie from the filled
    // frames. Empty when the render in hand is not one.
    QJsonObject aifill_movie_req_;
    // 1.2.8 (review of PR #100): whether the render running now ends with the AI fill, as it was when it
    // started. Reconstruct > AI generation (or Deliver's checkbox) changed mid-render no longer drops the
    // fill, or a movie's encode that waits for it, after the masters are written.
    bool render_with_fill_ = false;
    // The reconstruction region as the learned engine takes it ({} when off), and the one
    // the last learned frame was asked with (a change asks for the frame again).
    QJsonObject aces_region_field() const;
    ReconstructionRegion aces_region_sent_;
    void encode_aifill_movie(const QString& master_dir, const QString& fill_dir);
    QString analytic_fill_glob_;   // RUDRA 1.1: the last analytic render's frames, for its AI fill
    // The Render card's Nuke-style path (29 Oct 2026): its padding and separator.
    int render_padding_ = 4;
    QString render_separator_ = ".";
    bool syncing_render_file_ = false;
    void render_file_edited();      // the path typed: the folder, name, padding follow
    void browse_render_file();
    void sync_render_file();        // the folder, name or file type changed: the path follows   // the Deliver render's name when it wrote into a shared folder
    void batch_changed();
    int aces_deliver_id_ = 0;       // the engine's master request running for the Deliver tab
    std::shared_ptr<GenFillJob> genfill_;   // shared_ptr: the type stays incomplete here
    struct GenFillPreviewFrame {
        int index = -1;
        GenFillOptions options;   // what it was filled with: changed since, the preview is stale
        std::shared_ptr<const NetworkLinearImage> master, fill, mask;
        double changed = 0;       // share of the frame's pixels the fill invented
        int first = -1, last = -1;   // 4 Nov 2026: every frame the preview filled, for the viewer's AI fill
        QString fill_dir;
    };
    // The viewer's AI fill (4 Nov 2026): while on, each learned frame that has a fill (the
    // preview's frames, or every frame of the last finished fill) is shown filled, stepping and
    // playing. Fills are read once, at the playback size, so real time holds.
    bool fill_view_on_ = false;
    // 21 Nov 2026: the wipe the AI fill button took off to show the fill (its position), put back when
    // the button goes off. Every start opens SDR | RUDRA as a wipe at the middle, and a fill on the
    // left half of the frame (testwindow.mp4's sky) was under the SDR side: "we cannot see it".
    // 1.3 (23 Nov 2026): on an SDR screen RUDRA's own view does no tone mapping, so a fill above SDR white
    // showed as plain white (09V's door, 21 Nov: the clouds only showed through ACES 2.0 SDR at -2 EV).
    // The AI fill button picks a tone-mapped view and -2 EV for as long as it is on; these are what it set,
    // put back when it goes off unless the user changed them meanwhile. Setting viewer/fillToneMapped.
    std::optional<std::pair<QString, QString>> fill_view_set_colour_;
    std::optional<double> fill_view_set_ev_;
    QStringList tone_map_for_fill();
    void untone_map_for_fill();
    std::map<int, std::shared_ptr<const NetworkLinearImage>> fill_view_cache_;
    QStringList fill_view_files_;   // the last finished fill's frames, in order
    // A review/export path may outlive the shot. Viewer images must not.
    std::uint64_t shot_revision_ = 0;
    std::uint64_t fill_render_revision_ = 0;
    QString fill_view_out_;
    void invalidate_shot_previews();
    void cache_fill_frame(int index, std::shared_ptr<const NetworkLinearImage> image);
    friend struct FillViewTestAccess;
    QString genfill_last_master_;   // the master folder the last fill was for (its frames are the fill once moved in place)
    QString fill_view_key_;
    std::shared_ptr<const NetworkLinearImage> fill_view_frame(int index);
    // An ACEScg EXR of the preview through the learned route's monitor (the engine's "monitor"
    // op) when one is on; else read as it is. ACEScg planes, 1.0 = 203 nits, or why not.
    void monitor_preview_planes(const QString& exr, int w, int h,
                                std::function<void(std::optional<PlanarBuffer>, QString)> done);
    // The viewer's AI fill, or the preview's pinned Master / Invented picture, over
    // whatever the route just showed (any route: 6 Nov 2026). quiet: no status message
    // when this frame has no fill. False when nothing was applied.
    bool apply_fill_view(bool quiet = false);
    // 1.5 (5 Dec 2026): Reflection in a drawn window (app/reflection_panel.cpp).
    void build_reflection_card(QWidget* parent, QVBoxLayout* into);
    void sync_reflection_card();
    MasterRequest with_reflection(MasterRequest q) const;
    void apply_reflection_view();
    QWidget* refl_card_ = nullptr;
    QCheckBox *refl_on_ = nullptr, *refl_full_ = nullptr, *refl_glass_ = nullptr;
    QComboBox *refl_shape_ = nullptr, *refl_view_ = nullptr;
    QPushButton* refl_draw_ = nullptr;
    QSlider* refl_amount_ = nullptr;
    QLabel *refl_amount_val_ = nullptr, *refl_status_ = nullptr;
    QDoubleSpinBox *refl_falloff_ = nullptr, *refl_cx_ = nullptr, *refl_cy_ = nullptr, *refl_w_ = nullptr, *refl_h_ = nullptr,
                   *refl_angle_ = nullptr, *refl_feather_ = nullptr;
    bool refl_syncing_ = false, refl_drawing_ = false, refl_shown_ = false, refl_running_ = false, refl_again_ = false;
    std::optional<QPointF> refl_drag_from_;
    bool refl_drag_moved_ = false;   // 1.5 row 59: the pointer has moved far enough to be a drag, not a click
    int refl_gen_ = 0;
    std::thread refl_worker_;   // the reflection preview off the UI thread; joined, never left running
    // 6 Dec 2026 (Ahmed: "Draw does not work"): the window drawn on the picture, outlined over the viewer in a see-through
    // window that lets every click through (a widget over the native viewer would be covered by it).
    QWidget* refl_overlay_ = nullptr;
    QTimer* refl_overlay_timer_ = nullptr;
    void place_reflection_overlay();
    QPushButton* refl_route_ = nullptr;   // 6 Dec: switch the viewer to the analytic picture, where Reflection shows
    QSize reflection_frame_size() const;  // the shot's frame size on any route (the learned ACES route keeps no legacy frame)
    // 1.5 (10 Dec 2026): Reflection keys. The frame keys are set at (the shot's frame on screen), the state with the keys'
    // window and amount there, and an edit of the window or amount there: into the key at this frame when the shot has
    // keys (made if there is none), otherwise into the one window as before.
    QPushButton *refl_key_ = nullptr, *refl_prev_key_ = nullptr, *refl_next_key_ = nullptr, *refl_clear_keys_ = nullptr;
    // 10 Dec 2026 (Ahmed): a free shape drawn point by point or freehand, its points edited on the viewer, and Autokey
    // as in Nuke (on: a change keys the frame; off: a change on a key frame edits that key, between keys it moves every
    // key by the same amount, so the motion is kept).
    QCheckBox *refl_smooth_ = nullptr, *refl_autokey_ = nullptr;
    QPushButton* refl_edit_ = nullptr;
    QWidget* refl_free_row_ = nullptr;
    bool refl_editing_ = false;
    std::vector<QPointF> refl_pending_;   // frame pixels: the points clicked so far for a free shape
    std::vector<QPointF> refl_stroke_;    // frame pixels: a freehand line being drawn
    int refl_edit_point_ = -1;            // the point being dragged (-1: none)
    bool refl_edit_shape_ = false;        // the whole shape being dragged
    QPointF refl_edit_last_;
    void reflection_commit_free(const std::vector<QPointF>& px);
    void reflection_points_all(const std::function<void(std::vector<std::array<float, 2>>&)>& change);
    double reflection_px_per_screen() const;   // frame pixels per screen pixel on the viewer (hit tolerances)
    bool reflection_autokey() const;
    QLabel* refl_keys_note_ = nullptr;
    int reflection_key_frame() const;
    void track_reflection(int direction);
    QPushButton *refl_track_back_ = nullptr, *refl_track_forward_ = nullptr;
    ReflectionState reflection_here() const;
    void edit_reflection_here(bool undo_step, const std::function<void(ReflectionWindow&, double&)>& edit);
    bool reflection_keys_usable() const;   // a shot of more than one frame
public:
    // 1.5 (10 Dec 2026): the Key button (add a key here, or take away the one here), and the keys' frames.
    void reflection_toggle_key();
    void reflection_clear_keys();
private:
public:
    void set_fill_view(bool on);
    bool fill_view_on() const { return fill_view_on_; }
    // 7 Dec 2026 (review row 56): the Reflection preview, for the tests: on screen, and still being worked out.
    bool reflection_preview_shown() const { return refl_shown_; }
    bool reflection_preview_running() const { return refl_running_; }
    // Draw: the next drag on the picture draws the Reflection window (frame pixels), one undo step; a click without a
    // drag leaves it as it was (1.5 row 59). Draw is one pointer mode among Calibrate, the mask brush, the region and
    // clip-peak picks: arming one turns the others off.
    void set_reflection_drawing(bool on);
    bool reflection_drawing() const { return refl_drawing_; }
    void set_reflection_editing(bool on);   // 10 Dec 2026: Edit points on a free shape
    bool reflection_editing() const { return refl_editing_; }
    bool viewer_cleans_skies() const { return engine_clean_skies_; }   // 10 Dec 2026: the running engine applies Clean skies
    // false: not drawing or editing a window. alt: Alt held (Edit points: Alt-click takes a point away).
    bool reflection_drag(double x0, double y0, double x1, double y1, bool alt = false);
    bool reflection_drag_end();
private:
    // Real-time playback by the clock (4 Nov 2026): the frame shown is the one due now.
    std::chrono::steady_clock::time_point aces_rt_t0_{};
    int aces_rt_from_ = 0, aces_rt_shown_ = 0, aces_rt_dropped_ = 0;
    double aces_rt_timer_fps_ = 24.0;
    std::shared_ptr<GenFillServer> genfill_server_;
    std::optional<GenFillPreviewFrame> genfill_preview_;
    std::unique_ptr<QTemporaryDir> genfill_preview_tmp_;
    QString genfill_preview_show_ = "fill";
    // 6 Nov 2026: Master / Invented stay on the previewed frame when the route re-renders it.
    bool genfill_preview_pinned_ = false;
    bool ai_region_view_ = false;
    double ai_progress_ = -2.0;     // 1.2.6: set_ai_progress's share; -2 = hidden   // 1.2.6: the viewer shows where the AI fill acts (set_ai_region_view)
    struct AiFrameInfoKey {
        const void* frame = nullptr;
        int tau_high = 0, tau_low = 0, index = -1;
        bool operator==(const AiFrameInfoKey&) const = default;
    } ai_frame_info_key_;
    std::optional<AiFillRegion> ai_frame_info_;
    QTimer* genfill_preview_ticker_ = nullptr;                // 1.2.6: the preview's seconds, so it never looks stuck
    std::chrono::steady_clock::time_point genfill_preview_t0_{};
    std::optional<PromptSuggestions> prompt_suggestions_;   // the last suggestion run's
    int prompt_suggest_frame_ = -1;                          // ... and the frame it looked at
    bool prompt_suggest_running_ = false;
    int genfill_preview_master_id_ = 0;   // the engine's master request while the preview's master renders
    std::unique_ptr<MasterJob> genfill_preview_job_;   // ... or the analytic route's (7 Nov 2026)
    bool genfill_ready_ = false;   // the AI fill was set up at the last refresh of its card
    bool genfill_preview_busy_ = false;
    QString genfill_last_out_;
    void sync_deliver();            // the Deliver tab's controls and Signal card from deliver_
    void load_deliver_settings();
    void aces_deliver();
    void aces_deliver_finished(const QJsonObject& o, const QString& out);
    void aces_after_frame(const QJsonObject& o, int index, const QString& model_path, const QString& base_path);
    HeadroomPortFactory headroom_factory_;
    std::unique_ptr<HeadroomPreviewDriver> headroom_;
    std::optional<HeadroomShown> headroom_shown_;
    QString headroom_problem_;
    void route_headroom();                       // after anything that decides or feeds the route
    void headroom_request(int index, bool play);
    void headroom_present(const HeadroomShown& f);   // inside the bridge's present: no driver calls
    void headroom_after_present();
    void headroom_failed(const Error& e);
    void headroom_finished();
    void stop_headroom();
    void clear_legacy_frame();
    bool refuse_under_super_whites(const QString& control);   // 1.5: true (and says why) while Keep super-whites is on
    bool refuse_headroom_export(const QString& what);
    bool start_headroom_export(const QString& format);
    std::thread headroom_export_worker_;
    std::atomic<bool> headroom_export_cancel_{false};
    bool headroom_export_running_ = false;
    QString headroom_export_result_;
};

// 1.5 row 59: the window a drag from `from` to `to` (frame pixels) draws on a frame of `frame` pixels, upright, the shape
// and the edge kept from `old`; nullopt for a click (the pointer moved less than 0.5 % of the frame's longer side, at
// least 3 pixels), which leaves the window as it was.
std::optional<ReflectionWindow> reflection_drawn_window(QPointF from, QPointF to, QSize frame, const ReflectionWindow& old);

}  // namespace rudra::app
