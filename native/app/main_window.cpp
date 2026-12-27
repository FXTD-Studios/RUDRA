#include "main_window.hpp"
#include "live_scan.hpp"
#include "pixel_scan.hpp"
#include "dead_pixels_view.hpp"
#include "log_panel.hpp"
#include "batch_queue.hpp"
#include "rudra/deliver/video_encode.hpp"
#include "rudra/deliver/exr.hpp"
#include "paths.hpp"
#include "aces_master.hpp"   // find_aces_packages: a dropped learned ACES 2.0 package
#include "media_library.hpp"   // 1.2.6: the Media panel
#include "qc_report.hpp"      // 1.2.6: the QC report
#include "system_check.hpp"   // 1.2.5: the retired Beta 2 models, Check this computer
#include "aces_engine.hpp"
#include "genfill_preview.hpp"
#include "rudra/engine/headroom_export.hpp"
#include "rudra/video/headroom_render.hpp"
#include "startup.hpp"
#include "getting_started.hpp"
#include "updates.hpp"
#include "playback.hpp"

#include "rudra/video/ffmpeg_check.hpp"
#include "rudra/deliver/sequence_encode.hpp"

#include <QRegularExpression>
#include <QActionGroup>
#include <QApplication>
#include <QCheckBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QProcess>
#include <QInputDialog>
#include <QDir>
#include <QCryptographicHash>
#include <QFileInfo>
#include <QGuiApplication>
#include <QScreen>
#include <QGridLayout>
#include <QKeySequence>
#include <QLabel>
#include <QCursor>
#include <QMenuBar>
#include <QMessageBox>
#include <QDirIterator>
#include <map>
#include <QPointer>
#include <QStatusBar>
#include <QFrame>
#include <QKeyEvent>
#include <QClipboard>
#include <QCoreApplication>
#include <QDateTime>
#include <QDesktopServices>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QCloseEvent>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QMimeData>
#include <QUrl>
#include <QLayout>
#include <QComboBox>
#include <QLineEdit>
#include <QLocale>
#include <QSpinBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSlider>
#include <QMouseEvent>
#include <QStyleOptionSlider>
#include <QToolButton>
#include <QMenu>
#include <QTimer>
#include <QSettings>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QStyle>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QMouseEvent>
#include <QPaintEvent>
#include <QPainter>

#include "export_sheet.hpp"
#include "model_dialogs.hpp"
#include "region_editor.hpp"
#include "scope_widgets.hpp"
#include "source_panel.hpp"
#include "widgets.hpp"
#include "theme.hpp"   // 24 Nov 2026: the Keyboard sheet's dim (theme_colour)

#include <algorithm>
#include <fstream>
#include <cctype>
#include <array>
#include <cmath>
#include <limits>
#include <optional>
#include <thread>

#include "rudra/core/baseline.hpp"
#include "rudra/core/curve_strip.hpp"
#include "rudra/core/clip_fill.hpp"
#include "rudra/deliver/master.hpp"
#include "rudra/core/video_predict.hpp"
#include "rudra/core/reference_fit.hpp"
#include "rudra/engine/reference_image.hpp"
#include "rudra/core/copy_texts.hpp"
#include "rudra/core/readouts.hpp"
#include "rudra/engine/actions.hpp"
#include "rudra/engine/frame_engine.hpp"
#include "rudra/infer/backend.hpp"
#include "rudra/infer/tiler.hpp"
#include "rudra/media/sequence.hpp"

#ifdef RUDRA_APP_VIEWER
#include "rudra/render/viewer_window.hpp"
#endif
#ifdef RUDRA_HAVE_STILL_DECODE
#ifdef RUDRA_HAVE_STILL_DECODE
#include "rudra/media/still.hpp"
#endif
#endif

namespace rudra::app {

#ifdef RUDRA_HAVE_STILL_DECODE
static void prepare_movie_frame(SdrImage& image, const auto& dead, const auto& sizes, bool clean) {
    {
        std::lock_guard lock(dead->mu);
        if (!dead->pixels.empty()) fix_dead_pixels(image.buffer(), dead->pixels, dead->w, dead->h);
    }
    if (!clean) return;
    int bits;
    {
        std::lock_guard lock(sizes->mu);
        bits = sizes->last_bits;
    }
    if (bits == 8) clean_skies_sdr(image.buffer());
}
#endif

struct MainWindow::FeederSlot {
    std::mutex mu;
    std::shared_ptr<MovieFeeder> feeder;
    std::atomic<bool> analytic_proxy{false};
};

namespace {

QString qs(std::string_view s) { return QString::fromUtf8(s.data(), qsizetype(s.size())); }


QString describe(const ModelManifest& m) {
    return QStringLiteral("%1  ·  contract %2  ·  residual gate %3  ·  shadow gate %4  ·  curve %5  ·  corpus EV %6")
        .arg(QString::fromStdString(m.name), QString::fromStdString(m.contract), m.has_residual_gate ? "yes" : "no",
             m.has_shadow_gate ? "yes" : "no", m.has_curve ? "yes" : "no")
        .arg(m.corpus_ev, 0, 'f', 1);
}

// The page's key (KeyboardEvent.key) as a Qt shortcut. Letters without
// Shift: the page maps both cases to one action.
QKeySequence key_sequence(std::string_view k) {
    if (k == " ") return QKeySequence(Qt::Key_Space);
    if (k == ",") return QKeySequence(Qt::Key_Comma);
    if (k == ".") return QKeySequence(Qt::Key_Period);
    if (k == "?") return QKeySequence(Qt::Key_Question);
    if (k == "[") return QKeySequence(Qt::Key_BracketLeft);
    if (k == "]") return QKeySequence(Qt::Key_BracketRight);
    if (k == "Home") return QKeySequence(Qt::Key_Home);
    if (k == "End") return QKeySequence(Qt::Key_End);
    if (k.size() == 1) return QKeySequence(qs(k).toUpper());
    return QKeySequence(qs(k));
}

// Which actions are one choice among several: the part of data-check before
// the colon ("mode:all" is in the "mode" group).
QString check_group(std::string_view check) {
    const auto colon = check.find(':');
    return colon == std::string_view::npos ? QString() : qs(check.substr(0, colon));
}

}  // namespace

MainWindow::MainWindow(bool with_viewer, bool headroom_capable)
    : session_(headroom_capable ? Session::SourceSupport::HeadroomV1 : Session::SourceSupport::LegacyOnly),
      headroom_capable_(headroom_capable) {
    setWindowTitle("RUDRA");
    resize(1600, 1000);
    // 24 Nov 2026: the app holds every shot's own codes (a still as decoded; a movie's frame through ffmpeg to PNG),
    // so BT.1886 reads them as the video codes they are: code^2.4 (core/source_curve.hpp source_curve_params).
    session_.set_own_codes(true);
    aces_view_ = QSettings().value("aces/viewer", true).toBool();
    load_deliver_settings();
    {
        QSettings st;
        aces_trims_.strength = st.value("aces/trimStrength", 1.0).toDouble();
        aces_trims_.saturation = st.value("aces/trimSaturation", 1.0).toDouble();
        aces_trims_.peak_nits = st.value("aces/trimPeakNits", 0.0).toDouble();
        aces_trims_.exposure_ev = st.value("aces/trimExposure", 0.0).toDouble();
        aces_trims_.contrast = st.value("aces/trimContrast", 1.0).toDouble();
        // 9 Nov 2026: the learned route opens on the ACES 2.0 HDR 1000 output, a deliverable's
        // picture. Scene (the unbounded master through exposure and clip) is a colorist's view
        // and read as broken on first sight (an open door as a cyan wall).
        aces_monitor_ = st.value("aces/monitor", "hdr1000").toString();
        // Once, for installs that saved SDR 100 or Scene before HDR 1000 became the default.
        if (!st.value("aces/monitorHdr1000Default", false).toBool()) {
            st.setValue("aces/monitorHdr1000Default", true);
            aces_monitor_ = "hdr1000";
            st.setValue("aces/monitor", aces_monitor_);   // saved: the next start must not restore the old one
        }
        aces_source_display_ = st.value("aces/sourceDisplay", "bt1886").toString();
        // HDR10's mastering display: P3-D65 unless the colorist chose Rec.2020 (Deliver > Export).
        set_mastering_display_primaries(st.value("deliver/masteringDisplay", "p3d65").toString().toStdString());
        if (aces_source_display_ != "srgb" && aces_source_display_ != "gamma22") aces_source_display_ = "bt1886";
        render_padding_ = std::clamp(st.value("deliver/renderPadding", 4).toInt(), 1, 10);
        render_separator_ = st.value("deliver/renderSeparator", ".").toString();
        if (render_separator_ != "." && render_separator_ != "_" && !render_separator_.isEmpty()) render_separator_ = ".";
        // 1.2.6: SDR 100 is gone from the monitor (Scene and HDR 1000); a saved one opens on HDR 1000.
        if (aces_monitor_ == "sdr100") aces_monitor_ = "hdr1000";
        if (aces_monitor_ != "hdr1000") aces_monitor_ = "scene";
    }
    session_.on_change([this](std::uint32_t what) { session_changed(what); });
    // 9 Dec 2026 (row 71): a queue that cannot even start (its lock, its file, its state) used to end without a word:
    // run_queue's error reached no one and the queue read "pending" for ever. Now the Log says why. Posted through the
    // application with a guarded pointer: the export thread may finish after the window is gone.
    queues_->finished = [self = QPointer<MainWindow>(this)](const std::filesystem::path& q, const Result<int>& r) {
        if (r) return;
        const QString m = QStringLiteral("The export queue ") + QString::fromStdWString(q.filename().wstring()) +
                          QStringLiteral(" stopped: ") + QString::fromStdString(r.error().message);
        QMetaObject::invokeMethod(qApp, [self, m] { if (self) self->log(m); }, Qt::QueuedConnection);
    };
    build_ui(with_viewer);
    {   // 1.5: Qt's own warnings and errors in the Log panel too, from any thread, on the window's
        QPointer<LogPanel> panel(log_panel_);
        set_app_log_sink([panel](bool error, const QString& message) {
            // Messages a platform plugin repeats for nothing (the offscreen grabs, a window moved between screens).
            if (message.contains(QLatin1String("propagateSizeHints")) || message.contains(QLatin1String("does not support raise")) ||
                message.contains(QLatin1String("QWindowsWindow::setGeometry")))
                return;
            QMetaObject::invokeMethod(qApp, [panel, error, message] {
                if (panel) panel->add(message, error ? LogPanel::Level::Error : LogPanel::Level::Warning, QStringLiteral("qt"));
            }, Qt::QueuedConnection);
        });
    }
    setAcceptDrops(true);   // a drop anywhere opens (the page's window drop)
#ifdef RUDRA_APP_VIEWER
    if (viewer_) {
        viewer_->on_status([this](const ViewerStatus&) {
            // A wipe dragged or dropped on the plate itself: the session follows.
            const double w = viewer_->view().wipe;
            const std::optional<double> now = w >= 0.0 ? std::optional<double>(w) : std::nullopt;
            if (now != session_.wipe) {
                session_.wipe = now;
                sync_checks();
            }
            show_status();
        });
    }
#endif
    bind_handlers();
    build_menus();
    build_simple_parts();
    apply_tooltips();
    // Autosave (set_autosave_path): the trailing edge of the last change.
    autosave_timer_.setSingleShot(true);
    connect(&autosave_timer_, &QTimer::timeout, this, [this] { autosave_now(); });
    pending_["reopen-session"] = "No earlier session was saved.";
    use_model_ = QSettings().value("model/use", false).toBool();
    mode_label_ = new QLabel(this);
    mode_label_->setObjectName("reconstructionMode");
    statusBar()->addPermanentWidget(mode_label_);
    show_mode();
    sync_checks();
    sync_ui();
    refresh_enabled();
    update_pipe();

    // The trailing edge of the page's scheduleStats: measure 90 ms after the
    // grade last moved, on another thread; the picture never waits for it.
    stats_timer_.setSingleShot(true);
    stats_timer_.setInterval(90);
    connect(&stats_timer_, &QTimer::timeout, this, [this] { run_stats(); });
    // 24 fps, the Studio's default; a frame that is not ready is held, not skipped.
    // Connected once here: Qt::UniqueConnection does not apply to a lambda, so
    // connecting on every Play added a handler each time and playback ran fast.
    play_.setInterval(1000 / 24);
    connect(&play_, &QTimer::timeout, this, [this] { play_tick(); });
    feeder_slot_ = std::make_shared<FeederSlot>();
    {
        QSettings st;
        play_state_->side = st.value("playback/side", 960).toInt();
        realtime_ = st.value("playback/realtime", true).toBool();
        steady_ = st.value("video/steady", true).toBool();
    }
    // While playing: the rate reached, once a second, in the status bar.
    play_status_.setInterval(1000);
    connect(&play_status_, &QTimer::timeout, this, [this] {
        const int side = play_state_->side.load();
        statusBar()->showMessage(
            QStringLiteral("Playing %1 fps of %2").arg(play_shown_window_).arg(play_fps(), 0, 'f', 3) +
            (use_model_ ? (side > 0 ? QStringLiteral(" \u00b7 model at %1 px").arg(side) : QStringLiteral(" \u00b7 model at full size"))
                        : (frame_proxy_ ? QStringLiteral(" \u00b7 analytic proxy") : QStringLiteral(" \u00b7 analytic"))) +
            (play_skipped_ ? QStringLiteral(" \u00b7 %1 skipped").arg(play_skipped_) : QString()));
        play_shown_window_ = 0;
    });

    // The floating probe box (#probeBox): it follows the cursor over the viewer,
    // a window of its own so it can sit over the viewer's swapchain.
    probe_box_ = new QFrame(this, Qt::ToolTip | Qt::FramelessWindowHint);
    probe_box_->setObjectName("probeBox");
    probe_box_->setAttribute(Qt::WA_ShowWithoutActivating);
    probe_box_->setAttribute(Qt::WA_TransparentForMouseEvents);
    auto* pbl = new QGridLayout(probe_box_);
    pbl->setContentsMargins(8, 6, 8, 6);
    pbl->setHorizontalSpacing(10);
    pbl->setVerticalSpacing(1);
    probe_box_->hide();
#ifdef RUDRA_APP_VIEWER
    if (viewer_) {
        viewer_->on_drop([this](const QStringList& paths) {
            // 1.2.6: a clip dragged from the Media panel opens as a shot of its own (a still is not
            // added to the shot on screen, as a file dropped from the computer is)
            if (!media_drag_.isEmpty()) open_media_list(media_drag_);
            else open_paths(paths);
        });
        // Calibrate (3.2): the armed anchor takes the next click on the picture.
        viewer_->on_pick([this](double x, double y) {
            if (clip_pick_armed_) clip_peak_picked(x, y);
            else if (region_pick_armed_) region_picked(x, y);
            else calibration_picked(x, y);
        });
        // Painted masks (3.3): strokes while a band is armed, the wheel sizes the brush.
        viewer_->on_paint([this](double x0, double y0, double x1, double y1, bool erase) {
            if (reflection_drag(x0, y0, x1, y1, erase)) return;   // 1.5: drawing the Reflection window (10 Dec: or its points)
            paint_stroke(x0, y0, x1, y1, erase);
        });
        viewer_->on_paint_end([this] {
            if (reflection_drag_end()) return;
            session_.stroke_end();
        });
        viewer_->on_brush_wheel([this](double notches) {
            Brush b = session_.brush();
            b.size_px = std::clamp(b.size_px * std::pow(1.15, notches), 2.0, 600.0);
            session_.set_brush(b);
        });
        viewer_->on_hover([this](const ViewerWindow::Hover& h) {
            if (!(probe_on_ || h.alt) || !h.x) {
                probe_pixel(std::nullopt);
                return;
            }
            QWidget* host = findChild<QWidget*>("viewerHost");
            probe_pixel(std::pair{*h.x, *h.y}, host ? host->mapToGlobal(h.window.toPoint()) : QPoint());
        });
    }
#endif

    QStringList runtimes;
    for (auto r : compiled_runtimes()) runtimes << to_string(r);
    runtimes_ = runtimes.isEmpty() ? "no inference runtime" : runtimes.join(", ");
    log("runtimes: " + runtimes_);
    log(QString("container: ") + container_field_->text());
}

MainWindow::~MainWindow() {
    // 1.5 final (6 Dec 2026): the floating widgets follow the viewer's and the body's stacks; those stacks lose their
    // pages while the window's children are deleted, after this object's members (floats_, rail_btns_) are gone, so
    // their signals must not reach place_scope_float any more (it crashed every test's teardown on Windows).
    if (viewer_stack_) disconnect(viewer_stack_, nullptr, this, nullptr);
    if (body_stack_) disconnect(body_stack_, nullptr, this, nullptr);
    if (auto* vb = findChild<QWidget*>("viewer")) vb->removeEventFilter(this);
    removeEventFilter(this);
    for (auto& [id, f] : floats_) {
        for (auto& h : f.homes)   // cards still in a widget go home first, so each is deleted once, by its own parent
            if (h.w && h.parent) h.w->setParent(h.parent);
        f.homes.clear();
    }
    set_app_log_sink({});   // 1.5: the Log panel goes with the window
    headroom_export_cancel_ = true;   // a headroom export publishes nothing once cancelled
    if (headroom_export_worker_.joinable()) headroom_export_worker_.join();
    headroom_.reset();   // cancels its decoder and joins its worker; queued frames become no-ops
    if (feeder_slot_) {   // its decoder thread first: the engine's loader reads from it
        std::lock_guard lock(feeder_slot_->mu);
        if (feeder_slot_->feeder) feeder_slot_->feeder->stop();   // releases a loader waiting in take()
        feeder_slot_->feeder.reset();
    }
    // queues_->finished stays: it only posts, guarded, so an export thread ending later is harmless (row 71).
    queues_->stop();      // a running export is left interrupted, as Ctrl+C leaves it; one held for the GPU
    queues_->gpu_lane_busy = false;   // lane leaves through the cancel path, never starts (PR #109 review)
    queues_.reset();
    if (model_worker_.joinable()) model_worker_.join();   // a package still loading
    if (stats_worker_.joinable()) stats_worker_.join();   // a measurement in flight uses the frame
    if (refl_worker_.joinable()) refl_worker_.join();     // 1.5: a reflection preview in flight uses the frame
    shot_read_->stop = true;   // 1.5.2: the shot's highlight reader and the Media scan, after the frame in hand
    for (int waited = 0; shot_read_->live > 0 && waited < 10000; waited += 5) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    source_whites_stop_.request_stop();   // ends its ffmpeg
    if (source_whites_worker_.joinable()) source_whites_worker_.join();
    master_job_.reset();   // cancels and waits: it uses the backend
    encode_cancel_ = true;
    if (encode_worker_.joinable()) encode_worker_.join();   // a movie being encoded from mastered frames
    if (batch_encode_worker_.joinable()) batch_encode_worker_.join();   // A2: Batch's MOV of an image sequence
    play_.stop();
    engine_.reset();   // joins the worker before the backend goes
}

QAction* MainWindow::action(std::string_view id) const {
    const auto it = actions_.find(id);
    return it == actions_.end() ? nullptr : it->second;
}

QString MainWindow::pending_reason(std::string_view id) const {
    const auto it = pending_.find(id);
    return it == pending_.end() ? QString() : it->second;
}

void MainWindow::run(std::string_view id) {
    QAction* a = action(id);
    if (a && !a->isEnabled()) return;
    const auto it = handlers_.find(id);
    if (it != handlers_.end()) it->second();
    sync_checks();
}

void MainWindow::bind_handlers() {
    auto& h = handlers_;
    h["open"] = [this] {
        // Stills (several at once, added to the frames) or a movie (a shot of its own), as a drop opens them.
        const QStringList files = QFileDialog::getOpenFileNames(this, "Open SDR stills or a movie", {}, open_file_filter());
        if (!files.isEmpty()) open_paths(files);
    };
    h["open-folder"] = [this] {
        // 1.3.3: a folder holding several image sequences asks which one, as a dropped folder does.
        const QString d = QFileDialog::getExistingDirectory(this, "Open a folder of SDR frames");
        if (d.isEmpty()) return;
        if (!open_folder_sequences(d)) open_source(d, true);
    };
    // 1.3.2 (user feedback): an image sequence (EXR, PNG, JPG, TIFF ...) from one of its frames: the numbered frames
    // beside it, in order, open as one shot.
    h["import-sequence"] = [this] {
        if (waits_for_model()) return;
        const QString f = QFileDialog::getOpenFileName(
            this, "Import an image sequence: choose one of its frames", {},
            QStringLiteral("Image sequences (*.exr *.dpx *.png *.jpg *.jpeg *.tif *.tiff *.bmp *.webp);;All files (*)"));
        if (f.isEmpty()) return;
        // 29 Nov 2026: its range, gaps held (as a drop); asked for, so two numbered frames are a sequence too
        open_image_sequence(numbered_sequence(to_path(f), true), f);
    };
    h["open-package"] = [this] { open_package(); };
    h["models"] = [this] { open_model_manager(); };
    h["aces-master"] = [this] { open_aces_master(); };
    h["batch-queue"] = [this] { open_batch(); };
    h["monitor-scene"] = [this] { set_aces_monitor("scene"); };
    h["colour-management"] = [this] { open_colour_dialog(); };
    h["monitor-hdr1000"] = [this] { set_aces_monitor("hdr1000"); };
    h["still-grab"] = [this] {
        if (grab_reference_still() < 0) log("Reference still: only the learned ACES 2.0 frame on screen can be kept");
    };
    h["still-compare"] = [this] { set_reference_compare(!ref_compare_); };
    h["batch-add"] = [this] {
        QString why;
        const bool ok = batch_add_current(&why);
        if (!ok) {
            log("Queue: " + why);
            if (statusBar()) statusBar()->showMessage(QStringLiteral("Not added to Queue: ") + why, 8000);
        }
        // 1.5 final (every render starts in Batch): the button says so for a moment, the Batch tab counts it.
        if (auto* tb = findChild<QPushButton*>("tbRender"); tb && ok) {
            tb->setText(QStringLiteral("Added \u2713"));
            QTimer::singleShot(1600, tb, [tb] { tb->setText(QStringLiteral("Add to Queue")); });
        }
        sync_batch_count();
    };
    h["first-run"] = [this] { open_first_run(); };
    // Through close(), so unsaved work is asked about and the settings and the autosave are written.
    h["quit"] = [this] {
        if (close()) QApplication::quit();
    };
    h["open-project"] = [this] {
        if (!confirm_replace(false)) return;
        const QString f = QFileDialog::getOpenFileName(this, "Open project", {}, "RUDRA projects (*.rudra)");
        if (!f.isEmpty() && !open_project(to_path(f)))
            QMessageBox::warning(this, "RUDRA", problem_);
    };
    auto save_as = [this] {
        QString suggest = from_path(project_path_);
        if (suggest.isEmpty()) {
            const QString title = frames_.empty() ? QStringLiteral("untitled") : QFileInfo(shot_title()).completeBaseName();
            const QString dir = shot_sources_.empty()
                                    ? QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)
                                    : QFileInfo(from_path(shot_sources_.front())).absolutePath();
            suggest = QDir(dir).filePath((title.isEmpty() ? QStringLiteral("untitled") : title) + ".rudra");
        }
        const QString f = QFileDialog::getSaveFileName(this, "Save project", suggest, "RUDRA projects (*.rudra)");
        if (!f.isEmpty() && !save_project_to(to_path(f)))
            QMessageBox::warning(this, "RUDRA", problem_);
    };
    h["save-project-as"] = [save_as] { save_as(); };
    h["save-project"] = [this] { save_interactive(); };
    h["reopen-session"] = [this] {
        if (reopen_path_.empty() || !confirm_replace(false)) return;
        if (!open_project(reopen_path_, false) && isVisible()) QMessageBox::warning(this, "RUDRA", problem_);
    };
    h["getting-started"] = [this] { show_getting_started(); };
    // 1.5: what Keep super-whites turned off cannot be turned back on under it (the preview and the exports refused
    // it later, with an engine error); the controls are greyed and say why (sync_checks).
    h["use-model"] = [this] {
        if (!use_model_ && refuse_under_super_whites(QStringLiteral("Use the model"))) return;
        set_use_model(!use_model_);
    };
    h["clip-fill"] = [this] {
        if (!session_.grade.clip_fill && refuse_under_super_whites(QStringLiteral("Fill clipped highlights"))) return;
        session_.toggle_clip_fill();
    };
    h["clean-skies"] = [this] { session_.toggle_clean_skies(); };   // 1.5 Step 15
    h["clip-peak"] = [this] { arm_clip_peak(!clip_pick_armed_); };
    h["clip-peaks-clear"] = [this] { session_.clear_clip_peaks(); };
    h["playback-side-0"] = [this] { set_playback_side(0); };
    h["playback-side-960"] = [this] { set_playback_side(960); };
    h["playback-side-640"] = [this] { set_playback_side(640); };
    h["playback-side-256"] = [this] { set_playback_side(256); };
    h["playback-realtime"] = [this] { set_playback_realtime(!realtime_); };
    h["steady-shots"] = [this] {
        if (!steady_ && refuse_under_super_whites(QStringLiteral("Hold steady within a shot"))) return;
        set_steady_shots(!steady_);
    };
    h["keep-super-whites"] = [this] { toggle_super_whites(); };
    h["clean-compression"] = [this] { clean_compression(); };   // 1.3
    h["user-guide"] = [this] {
        log("user guide: " + user_guide_url());
        QDesktopServices::openUrl(QUrl(user_guide_url()));
    };
    h["check-updates"] = [this] { check_for_updates(true); };
    // 16 Nov 2026 (1.2.5): the once-a-day check, on or off (docs/PRIVACY.md; the installer asks too).
    h["system-check"] = [this] { open_system_check(false); };   // 1.2.5: Help and the toolbar's Check
    h["install-ofx"] = [this] { install_ofx(true); };   // 26 Nov 2026: Help > Install the OFX plug-in
    h["install-adobe"] = [this] { install_adobe(true); };   // 20 Dec 2026: Help > Install the Adobe plug-in
    h["auto-updates"] = [this] {
        QSettings st;
        const bool on = !st.value("updates/auto", true).toBool();
        st.setValue("updates/auto", on);
        log(on ? QStringLiteral("updates: RUDRA looks for a newer version once a day (Help > Check for updates automatically)")
               : QStringLiteral("updates: RUDRA looks for a newer version only when you ask (Help > Check for updates\u2026)"));
        sync_checks();
    };
    h["open-log-folder"] = [this] {
        const QString f = app_log_path();
        if (f.isEmpty()) {
            log("no log file: this run keeps its log in the window only");
            return;
        }
        QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(f).absolutePath()));
    };
    h["close"] = [this] { close_frames(); };
    h["first"] = [this] { step_to(0); };
    h["prev"] = [this] { step_to(current_ - 1); };
    h["next"] = [this] { step_to(current_ + 1); };
    h["last"] = [this] { step_to(int(frames_.size()) - 1); };
    h["play"] = [this] { toggle_play(); };
    // The page's grading state and its undo: engine/session.
    for (const auto& spec : action_specs())
        if (Session::owns(spec.id)) h[std::string(spec.id)] = [this, id = std::string(spec.id)] { session_.run(id); };
    h["shortcuts"] = [this] { show_keyboard(); };
    h["about"] = [this] { open_about(); };

    h["view-image"] = [this] { session_.set_view_layer(0); };
    h["view-false-colour"] = [this] { session_.set_view_layer(1); };
    h["view-difference"] = [this] { session_.set_view_layer(2); };

    // Waiting on later steps of Phase 3: off, and they say why.
    // copy(): JSON.stringify(value, null, 2) to the clipboard (core/copy_texts).
    h["copy-metrics"] = [this] {
        if (measure_) copy_text("measurements", metrics_value(measure_->measured.metrics, measure_->compose_ms).stringify());
    };
    h["copy-scopes"] = [this] {
        if (!measure_) return;
        const auto& m = measure_->measured;
        if (m.scopes.histogram.empty()) {
            // Even during GPU playback, Copy reports the measured CPU frame.
            const auto grid = sample_grid(measure_->width, measure_->height);
            copy_text("scope data", scopes_value(build_scopes(m.luma, grid.width, grid.height)).stringify());
        } else {
            copy_text("scope data", scopes_value(m.scopes).stringify());
        }
    };
    h["copy-delivery"] = [this] { copy_text("delivery metadata", delivery_text()); };
    h["recent-clear"] = [this] {
        QSettings().remove("recent/sources");
        fill_recent();
        refresh_library();   // 4 Nov 2026: the rows on the left emptied too
    };
    h["remeasure"] = [this] {
        measure_now();
        log("re-measured");
    };
    h["master"] = [this] {
        if (mastering()) {   // while it renders, the button stops it after this frame
            master_job_->cancel();
            findChild<QLabel*>("renderStatus")->setText("Stopping after this frame\u2026");
            return;
        }
        if (encoding_movie_) {
            encode_cancel_ = true;
            findChild<QLabel*>("renderStatus")->setText("Stopping the movie\u2026");
            return;
        }
        deliver_render();   // the Deliver tab's choice: learned ACES 2.0 or analytic; still, sequence or MOV
    };

#ifdef RUDRA_APP_VIEWER
    {
        auto guides = [this](auto&& edit) {
            return [this, edit] {
                if (!viewer_) return;
                auto g = viewer_->guides();
                edit(g);
                viewer_->set_guides(g);
            };
        };
        h["zoom-fit"] = [this] { if (viewer_) viewer_->zoom_fit(); };
        h["zoom-actual"] = [this] { if (viewer_) viewer_->zoom_actual(); };
        h["guides-action"] = guides([](GuideOptions& g) { g.action_safe = !g.action_safe; });
        h["guides-title"] = guides([](GuideOptions& g) { g.title_safe = !g.title_safe; });
        h["guides-centre"] = guides([](GuideOptions& g) { g.centre = !g.centre; });
        const std::pair<const char*, double> aspects[] = {{"aspect-none", 0.0}, {"aspect-2.39", 2.39},
                                                          {"aspect-1.85", 1.85}, {"aspect-16:9", 16.0 / 9.0},
                                                          {"aspect-4:3", 4.0 / 3.0}, {"aspect-1:1", 1.0}};
        for (const auto& [id, r] : aspects) h[id] = guides([aspect = r](GuideOptions& g) { g.aspect = aspect; });
    }
#endif
    for (const auto& a : action_specs()) {
        const std::string id(a.id);
        if (!handlers_.count(id) && !pending_.count(id)) pending_[id] = "This build has no viewer.";
    }
}

void MainWindow::build_menus() {
    std::map<QString, QActionGroup*> groups;
    for (const auto& spec : action_specs()) {
        auto* a = new QAction(qs(spec.label), this);
        a->setObjectName(QStringLiteral("act:") + qs(spec.id));
        QList<QKeySequence> keys;
        for (auto k : mapped_keys()) {
            if (action_for_key(k) != spec.id) continue;
            const QKeySequence seq = key_sequence(k);
            if (!keys.contains(seq)) keys << seq;
            // The page maps "z" and "Z" alike: a letter works with Shift (or
            // Caps Lock) too.
            if (k.size() == 1 && std::isalpha(static_cast<unsigned char>(k[0]))) {
                const QKeySequence shifted(QStringLiteral("Shift+") + seq.toString(QKeySequence::PortableText));
                if (!keys.contains(shifted)) keys << shifted;
            }
        }
        if (!spec.native_key.empty()) keys << QKeySequence(qs(spec.native_key));
        // The hint the page prints comes first, so the menu shows it.
        if (!spec.hint.empty()) {
            const QKeySequence hint = key_sequence(spec.hint == "Space" ? " " : spec.hint);
            keys.removeAll(hint);
            keys.prepend(hint);
        }
        if (spec.id == "zoom-fit") keys.prepend(QKeySequence(Qt::Key_F));
        a->setShortcuts(keys);
        a->setShortcutContext(Qt::WindowShortcut);
        if (!spec.check.empty()) {
            a->setCheckable(true);
            const QString g = check_group(spec.check);
            if (!g.isEmpty()) {
                auto*& group = groups[g];
                if (!group) group = new QActionGroup(this);
                group->addAction(a);
            }
        }
        const std::string id(spec.id);
        connect(a, &QAction::triggered, this, [this, id] {
            // 1.5 final (Ahmed, 5 Dec 2026: every render starts in Batch): in Full, M and Deliver > Master EXR add the
            // shot to Batch; Simple's Deliver step still renders it here. run("master") itself still renders.
            if (id == "master" && workspace_ != "simple") return run("batch-add");
            run(id);
        });
        actions_[id] = a;
        addAction(a);   // shortcuts work with the menubar hidden too
    }
    for (const auto& m : menu_specs()) {
        QMenu* menu = menuBar()->addMenu(qs(m.title));
        std::vector<QMenu*> stack{menu};
        for (auto e : m.entries) {
            if (e == "-") stack.back()->addSeparator();
            else if (e == "<") stack.pop_back();
            else if (e.substr(0, 1) == ">") {
                QMenu* sub = stack.back()->addMenu(qs(e.substr(1)));
                if (e == ">Open recent") {
                    recent_menu_ = sub;
                    connect(sub, &QMenu::aboutToShow, this, [this] { fill_recent(); });
                }
                stack.push_back(sub);
            }
            else stack.back()->addAction(actions_.at(std::string(e)));
        }
        connect(menu, &QMenu::aboutToShow, this, [this] {
            sync_checks();
            refresh_enabled();
        });
        // shell.js TAB_FOR_ACT: a menu item that changes something on a tab
        // that is not showing brings that tab forward (menus only, not keys).
        connect(menu, &QMenu::triggered, this, [this](QAction* a) {
            static const std::map<QString, QString> tab_for = {
                {"act:reset-regions", "grade"},  {"act:container-aces", "deliver"}, {"act:container-linear", "deliver"},
                {"act:copy-delivery", "deliver"}, {"act:mode-all", "rec"},         {"act:mode-highlights", "rec"},
                {"act:mode-shadows", "rec"},      {"act:mode-off", "rec"},         {"act:preserve", "rec"},
                {"act:source-unknown", "rec"},    {"act:source-bt1886", "rec"},   {"act:source-aces", "rec"},
                {"act:source-bt1886_shadows", "rec"},   {"act:source-bt1886_shoulder", "rec"},
                {"act:source-hable", "rec"},        {"act:source-reinhard", "rec"},
                {"act:source-aces2_sdr", "rec"},
                {"act:source-agx", "rec"},        {"act:source-camera_log", "rec"}, {"act:source-clip", "rec"},
                {"act:exposure-up", "rec"},      {"act:exposure-down", "rec"},  {"act:exposure-reset", "rec"},
                {"act:strength-up", "rec"},       {"act:strength-down", "rec"},    {"act:reset-recon", "rec"}};
            const auto it = tab_for.find(a->objectName());
            if (it != tab_for.end()) show_tab(it->second);
        });
    }
}

void MainWindow::refresh_enabled() {
    const bool any = !frames_.empty(), many = frames_.size() > 1;
    for (const auto& spec : action_specs()) {
        QAction* a = action(spec.id);
        QString why = pending_reason(spec.id);
        // 1.5: what Keep super-whites turned off stays off while it is on (the handlers refuse too)
        if (why.isEmpty() && session_.grade.headroom_policy != HeadroomPolicy::Disabled &&
            ((spec.id == "use-model" && !use_model_) || (spec.id == "clip-fill" && !session_.grade.clip_fill) ||
             (spec.id == "steady-shots" && !steady_)))
            why = QStringLiteral("Off while Keep super-whites is on (Reconstruct > Keep super-whites)");
        bool on = true;
        switch (spec.enable) {
            case EnableRule::Always: break;
            case EnableRule::AnyFrames: on = any; break;
            case EnableRule::ManyFrames: on = many; break;
            case EnableRule::CanMaster:
                on = (any && (deliver_aces() || !needs_model())) || mastering() || aces_delivering();
                break;
            case EnableRule::CanUndo: on = session_.undo_depth() > 0; break;
            case EnableRule::CanRedo: on = session_.redo_depth() > 0; break;
            case EnableRule::HasMetrics:
            case EnableRule::HasScopes: on = measure_ != nullptr; break;
        }
        a->setEnabled(on && why.isEmpty());
        a->setToolTip(why);
        a->setStatusTip(why);
    }
}

void MainWindow::sync_checks() {
    if (live_scan_ && live_scan_->cleaning() && !cleaning_ && !clean_measuring_) live_scan_->set_cleaning(false);
    auto set = [this](std::string_view id, bool on) {
        if (QAction* a = action(id)) a->setChecked(on);
    };
    const auto& grade = session_.grade;
    set("mode-all", grade.mode == "all");
    set("mode-highlights", grade.mode == "highlights");
    set("mode-shadows", grade.mode == "shadows");
    set("mode-off", grade.mode == "off");
    set("preserve", grade.preserve);
    set("use-model", use_model_);
    set("clip-fill", session_.grade.clip_fill);
    set("clean-skies", session_.grade.clean_skies);
    set("playback-side-0", play_state_->side.load() == 0);
    set("playback-side-960", play_state_->side.load() == 960);
    set("playback-side-640", play_state_->side.load() == 640);
    set("playback-side-256", play_state_->side.load() == 256);
    set("playback-realtime", realtime_);
    set("steady-shots", steady_);
    set("auto-updates", QSettings().value("updates/auto", true).toBool());
    set("keep-super-whites", session_.grade.headroom_policy != HeadroomPolicy::Disabled);
    {   // 1.5: the controls Keep super-whites turns off are greyed while it is on, and say why
        const bool sw = session_.grade.headroom_policy != HeadroomPolicy::Disabled;
        const QString why = sw ? QStringLiteral("Off while Keep super-whites is on (Reconstruct > Keep super-whites)") : QString();
        // The menu's three (refresh_enabled has the same rule, for when it next runs). Not refresh_enabled itself:
        // it would undo actions with rules of their own (recent-clear).
        const std::pair<std::string_view, bool> menu[] = {
            {"use-model", use_model_}, {"clip-fill", session_.grade.clip_fill}, {"steady-shots", steady_}};
        for (const auto& [id, on] : menu)
            if (QAction* a = action(id)) {
                if (sw && !on) {
                    a->setEnabled(false);
                    a->setToolTip(why);
                    a->setStatusTip(why);
                    a->setProperty("rudraSuperWhitesOff", true);
                } else if (a->property("rudraSuperWhitesOff").toBool()) {
                    a->setProperty("rudraSuperWhitesOff", false);
                    const QString pending = pending_reason(id);
                    a->setEnabled(pending.isEmpty());
                    a->setToolTip(pending);
                    a->setStatusTip(pending);
                }
            }
        for (CheckRow* r : {anchor_, carry_chroma_})
            if (r) {
                if (sw) r->setEnabled(false);
                else if (r->property("rudraSuperWhitesOff").toBool()) r->setEnabled(true);
                r->setProperty("rudraSuperWhitesOff", sw);
                if (sw) r->setToolTip(why);
            }
    }
    set("clean-compression", shot_clean_sidecar().has_value());   // 1.3: a cleaned copy is the shot
    sync_compression_status();                                       // and the Source card's line says so
    sync_dead_pixel_status();                                        // 1.5 final: Picture health's dead pixel line
    maybe_auto_clean_compression();                                  // 1.5: Clean skies checks a compressed shot once
    for (SourceCurve c : all_source_curves())
        set("source-" + std::string(source_curve_id(c)), grade.source == source_curve_id(c));
    set("container-aces", session_.container == "aces");
    set("container-linear", session_.container == "linear");
    set("wipe", session_.wipe.has_value());
    set("monitor-scene", aces_monitor_ == "scene");
    set("monitor-hdr1000", aces_monitor_ == "hdr1000");
    set("still-compare", ref_compare_);
    set("view-image", session_.view_layer == 0);
    set("view-false-colour", session_.view_layer == 1);
    set("view-difference", session_.view_layer == 2);
    set("rail-left", session_.rail_left);
    set("rail-right", session_.rail_right);
    set("scopes", session_.scopes_open);
#ifdef RUDRA_APP_VIEWER
    if (viewer_) {
        const auto g = viewer_->guides();
        const bool fit = viewer_->viewport().scale <= 0.0;
        set("zoom-fit", fit);
        set("zoom-actual", !fit);
        set("guides-action", g.action_safe);
        set("guides-title", g.title_safe);
        set("guides-centre", g.centre);
        set("aspect-none", g.aspect <= 0.0);
        set("aspect-2.39", std::abs(g.aspect - 2.39) < 1e-9);
        set("aspect-1.85", std::abs(g.aspect - 1.85) < 1e-9);
        set("aspect-16:9", std::abs(g.aspect - 16.0 / 9.0) < 1e-9);
        set("aspect-4:3", std::abs(g.aspect - 4.0 / 3.0) < 1e-9);
        set("aspect-1:1", std::abs(g.aspect - 1.0) < 1e-9);
        return;
    }
#endif
    set("zoom-fit", true);
}

namespace {

// The page's overlay sheet: Esc, or a click anywhere, closes it. 24 Nov 2026 (Ahmed, the approved mockup): a
// card over the dimmed window, as the welcome tips' card is (coach_marks.cpp), not a window with a title bar.
// A window of its own over the main window's client area: the viewer is a native swapchain that a child
// widget cannot paint over on every platform.
class Sheet : public QDialog {
public:
    explicit Sheet(QWidget* host) : QDialog(host, Qt::Dialog | Qt::FramelessWindowHint), host_(host) {
        setAttribute(Qt::WA_TranslucentBackground, true);
        setAttribute(Qt::WA_NoSystemBackground, true);
        if (host) host->installEventFilter(this);
    }
    // Over the host's client area, and again when it moves or changes size.
    void place() {
        if (host_) setGeometry(QRect(host_->mapToGlobal(QPoint(0, 0)), host_->size()));
    }

protected:
    void mousePressEvent(QMouseEvent*) override { accept(); }
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        QColor dim = theme_colour(QStringLiteral("line"));   // black, dimmed as the welcome tips dim the window
        dim.setAlpha(170);
        p.fillRect(rect(), dim);
    }
    bool eventFilter(QObject* o, QEvent* e) override {
        if (o == host_ && isVisible() &&
            (e->type() == QEvent::Resize || e->type() == QEvent::Move || e->type() == QEvent::WindowStateChange))
            place();
        return QDialog::eventFilter(o, e);
    }

private:
    QPointer<QWidget> host_;
};

using KeyRows = std::vector<std::pair<QString, QString>>;   // keys, what they do

// The rows by what they are about (the approved mockup's groups). A row no group names goes under More,
// so a key the page's sheet gains is never lost.
std::vector<std::pair<QString, KeyRows>> keyboard_groups(const KeyRows& rows) {
    const std::vector<std::pair<QString, QStringList>> groups = {
        {QStringLiteral("Viewer"),
         {QStringLiteral("B (hold)"), QStringLiteral("W"), QStringLiteral("\u2190 \u2192"), QStringLiteral("F")}},
        {QStringLiteral("Playback"), {QStringLiteral(", / ."), QStringLiteral("Home / End"), QStringLiteral("Space")}},
        {QStringLiteral("Timeline"), {QStringLiteral("J K L"), QStringLiteral("I"), QStringLiteral("O / M"), QStringLiteral("\u2191 \u2193")}},
        {QStringLiteral("Shot"), {QStringLiteral("O"), QStringLiteral("M")}},
        {QStringLiteral("Grade"), {QStringLiteral("[ / ]"), QStringLiteral("1 2 3 4"), QStringLiteral("P")}},
        {QStringLiteral("Edit"), {QStringLiteral("Z / Y"), QStringLiteral("?")}},
    };
    std::vector<std::pair<QString, KeyRows>> out;
    std::vector<bool> used(rows.size(), false);
    for (const auto& [title, keys] : groups) {
        KeyRows in;
        for (const QString& k : keys)
            for (std::size_t i = 0; i < rows.size(); ++i)
                if (!used[i] && rows[i].first == k) {
                    in.push_back(rows[i]);
                    used[i] = true;
                }
        if (!in.empty()) out.emplace_back(title, std::move(in));
    }
    KeyRows more;
    for (std::size_t i = 0; i < rows.size(); ++i)
        if (!used[i]) more.push_back(rows[i]);
    if (!more.empty()) out.emplace_back(QStringLiteral("More"), std::move(more));
    return out;
}

// Each key a keycap: "Home / End" is two with a slash between, "1 2 3 4" four, "B (hold)" one and "hold".
void add_keycaps(QHBoxLayout* into, QWidget* parent, QString keys) {
    auto small = [parent](const QString& text) {
        auto* l = new QLabel(text, parent);
        l->setProperty("role", "kbd-sep");
        return l;
    };
    QString after;
    if (keys.endsWith(QStringLiteral(" (hold)"))) {
        keys.chop(7);
        after = QStringLiteral("hold");
    }
    const QStringList alternatives = keys.split(QStringLiteral(" / "));
    for (qsizetype a = 0; a < alternatives.size(); ++a) {
        if (a) into->addWidget(small(QStringLiteral("/")));
        for (const QString& k : alternatives[a].split(QLatin1Char(' '), Qt::SkipEmptyParts)) {
            auto* cap = new QLabel(k, parent);
            cap->setProperty("role", "kbd");
            cap->setAlignment(Qt::AlignCenter);
            cap->setMinimumWidth(24);
            cap->setFixedHeight(22);
            into->addWidget(cap);
        }
    }
    if (!after.isEmpty()) into->addWidget(small(after));
}

}  // namespace

void MainWindow::show_keyboard() {
    if (sheet_) sheet_->close();
    KeyRows rows;
    for (const auto& r : shortcut_sheet()) rows.emplace_back(qs(r.keys), qs(r.what));
    rows.emplace_back(QStringLiteral("F"), QStringLiteral("Fit image to window"));   // native (Window > Fit)
    // 1.5: the timeline's keys (native). O and M stay Open and Master: they mean out and marker once the timeline
    // has been clicked, as in an editor whose timeline has focus.
    rows.emplace_back(QStringLiteral("J K L"), QStringLiteral("Shuttle back, stop, forward (again: 2\u00d7, 4\u00d7)"));
    rows.emplace_back(QStringLiteral("I"), QStringLiteral("Mark in at the playhead"));
    rows.emplace_back(QStringLiteral("O / M"), QStringLiteral("Timeline clicked: mark out / add a marker (Shift: no note)"));
    rows.emplace_back(QStringLiteral("\u2191 \u2193"), QStringLiteral("Timeline clicked: previous / next marker"));
    auto* d = new Sheet(this);
    d->setAttribute(Qt::WA_DeleteOnClose);
    d->setObjectName("sheet");
    d->setWindowTitle(QStringLiteral("Keyboard"));
    auto* outer = new QVBoxLayout(d);
    outer->setContentsMargins(20, 20, 20, 20);
    auto* card = new QFrame(d);
    card->setObjectName("sheetCard");
    card->setAttribute(Qt::WA_StyledBackground, true);
    card->setFixedWidth(std::clamp(width() - 48, 460, 700));
    outer->addStretch(1);
    outer->addWidget(card, 0, Qt::AlignHCenter);
    outer->addStretch(1);
    auto* v = new QVBoxLayout(card);
    v->setContentsMargins(24, 20, 24, 16);
    v->setSpacing(16);
    auto* head = new QHBoxLayout;
    head->setSpacing(16);
    auto* title = new QLabel(QStringLiteral("Keyboard shortcuts"), card);
    title->setObjectName("sheetTitle");
    head->addWidget(title, 1);
    auto* x = new QPushButton(QStringLiteral("\u00d7"), card);
    x->setObjectName("sheetCloseBtn");
    x->setToolTip(QStringLiteral("Close (Esc)"));
    x->setAccessibleName(QStringLiteral("Close"));
    x->setFocusPolicy(Qt::NoFocus);
    x->setFixedSize(28, 28);
    connect(x, &QPushButton::clicked, d, &QDialog::accept);
    head->addWidget(x, 0, Qt::AlignTop);
    v->addLayout(head);
    // Two columns: the viewer and playback on the left; the shot, the grade and editing on the right.
    auto* cols = new QHBoxLayout;
    cols->setSpacing(36);
    QVBoxLayout* col[2] = {new QVBoxLayout, new QVBoxLayout};
    for (auto* c : col) c->setSpacing(14);
    for (const auto& [group, in] : keyboard_groups(rows)) {
        auto* sec = new QVBoxLayout;
        sec->setSpacing(0);
        auto* name = new QLabel(group.toUpper(), card);
        name->setProperty("role", "sheet-head");
        sec->addWidget(name);
        sec->addSpacing(2);
        for (const auto& [keys, what] : in) {
            auto* row = new QWidget(card);
            row->setMinimumHeight(32);
            auto* rh = new QHBoxLayout(row);
            rh->setContentsMargins(0, 0, 0, 0);
            rh->setSpacing(14);
            auto* words = new QLabel(what, row);
            words->setProperty("role", "kbd-what");
            words->setWordWrap(true);
            rh->addWidget(words, 1);
            auto* caps = new QHBoxLayout;
            caps->setSpacing(5);
            add_keycaps(caps, row, keys);
            rh->addLayout(caps);
            sec->addWidget(row);
        }
        const bool left = group == QLatin1String("Viewer") || group == QLatin1String("Playback") || group == QLatin1String("Timeline");
        col[left ? 0 : 1]->addLayout(sec);
    }
    for (auto* c : col) {
        c->addStretch(1);
        cols->addLayout(c, 1);
    }
    v->addLayout(cols);
    auto* rule = new QWidget(card);
    rule->setObjectName("sheetRule");
    rule->setAttribute(Qt::WA_StyledBackground, true);
    rule->setFixedHeight(1);
    v->addWidget(rule);
    auto* close = new QLabel(QStringLiteral("Esc, or click anywhere, to close"), card);
    close->setObjectName("sheetClose");
    v->addWidget(close);
    sheet_ = d;
    d->place();
    d->show();
    d->raise();
    d->activateWindow();
}

void MainWindow::session_changed(std::uint32_t what) {
    if (what & (Session::Grade | Session::Peak | Session::Delivery)) mark_dirty();   // what a project keeps
    // 10 Dec 2026: Clean skies is in the frames the viewer decodes (start_engine): a change, or its undo, decodes
    // them again. With the model it does nothing (the master's clean is analytic only).
    if ((what & Session::Grade) && !frames_.empty() && !headroom_routed() &&
        engine_clean_skies_ != (session_.grade.clean_skies && !use_model_))
        start_engine(frames_, current_);
    // The clip fill is in the fields, not the composite: a change (or its
    // undo) composes the frames again. With the model it does nothing.
    if ((what & Session::Grade) && !use_model_ && !frames_.empty() && !headroom_routed()) {
        const ClipFillOptions now = session_clip_options();
        const bool same = now.enabled == engine_clip_.enabled && now.detail_gain == engine_clip_.detail_gain &&
                          now.smooth_px == engine_clip_.smooth_px && now.hue_order == engine_clip_.hue_order &&
                          now.overrides.size() == engine_clip_.overrides.size() &&
                          std::equal(now.overrides.begin(), now.overrides.end(), engine_clip_.overrides.begin(),
                                     [](const ClipOverride& a, const ClipOverride& b) {
                                         return a.x == b.x && a.y == b.y && a.nits == b.nits;
                                     });
        if (!same) {
            // A slider drag (Highlight detail) changes the options many times a second; the
            // frames compose again once it settles (9 Nov 2026).
            if (highlight_detail_ && highlight_detail_->isSliderDown()) {
                if (!clip_restart_timer_) {
                    clip_restart_timer_ = new QTimer(this);
                    clip_restart_timer_->setSingleShot(true);
                    clip_restart_timer_->setInterval(200);
                    connect(clip_restart_timer_, &QTimer::timeout, this, [this] {
                        if (!use_model_ && !frames_.empty() && !headroom_routed() &&
                            session_clip_options().detail_gain != engine_clip_.detail_gain)
                            start_engine(frames_, current_);
                    });
                }
                clip_restart_timer_->start();
            } else {
                start_engine(frames_, current_);
            }
        }
    }
    // 1.5.2: the Source curve now says ACES, or no longer does: the route follows, unless it was chosen by hand.
    if ((what & Session::Grade) && !frames_.empty() && !route_by_hand_ && aces_curve_mismatch() != route_mismatch_) {
        start_clip_route();
        step_to(current_);
        sync_deliver();
    }
    // 6 Nov 2026: the learned route takes the reconstruction region too: a change shows again.
    if ((what & Session::Grade) && aces_routed() && !(session_.grade.region == aces_region_sent_)) aces_request(current_);
    if (what & (Session::Grade | Session::Delivery)) {
        // The headroom route snapshots the grade after every change, undo and
        // restore included, and takes the frame on screen again (or switches
        // back to the legacy engine when the policy was turned off).
        if (headroom_capable_ && (headroom_ || headroom_routed())) route_headroom();
        schedule_stats();   // Delivery: the anchor knee moves the hold (3.3)
    }
    if (what & (Session::Peak | Session::Delivery)) update_pipe();
    if (what & (Session::Peak | Session::View)) update_compare();
    // 6 Dec 2026: the Reflection card follows the grade with or without a viewer (it stayed "Off" after the tick)
    if (what & Session::Grade) sync_reflection_card();
#ifdef RUDRA_APP_VIEWER
    if (viewer_) {
        if (what & Session::Grade) {
            ++scope_epoch_;
            last_scope_index_ = -1;
            live_scopes_.reset();
            viewer_->set_composite(session_.composite_params());
        }
        if (what & Session::Grade) apply_reflection_view();   // 1.5 (5 Dec 2026): the frame through Reflection
        if (what & (Session::Peak | Session::Wipe | Session::View | Session::Delivery | Session::Grade)) {
            auto v = viewer_->view();
            v.display_nits = session_.display_nits();
            // The SDR's reading (1 Nov 2026): the anchor and the Sdr source read each
            // code as the masters do, through the Source picker's curve
            // (composite.hpp anchor_target_knots); the app left these empty, so the
            // viewer read every code as sRGB. The learned ACES route's server feeds
            // the model BT.1886 codes: that curve there.
            if (aces_routed()) {
                CompositeParams bt;
                bt.source = SourceCurve::Bt1886;
                bt.own_codes = session_.own_codes();   // 24 Nov 2026: the codes the server reads, as video codes
                v.anchor_knots = anchor_target_knots(bt);
                v.anchor_hue = {};
            } else {
                v.anchor_knots = anchor_target_knots(session_.composite_params());
                v.anchor_hue = shoulder_hue_keep_of(session_.composite_params());   // 1.5.2: as the masters read it
            }
            // The anchor (3.3): the Deliver setting, live, with the hold the
            // last measure computed for this knee (a stale hold until the
            // measure after a knee move lands; the per-pixel part is current).
            v.anchor = session_.anchor;
            v.anchor_knee = session_.anchor_knee;
            v.anchor_hold = measure_ ? shown_hold_ : 1.0;
            v.wipe = session_.wipe ? *session_.wipe : -1.0;
            v.mode = session_.view_layer == 1   ? ViewMode::FalseColour
                     : session_.view_layer == 2 ? ViewMode::Difference
                     : session_.view_layer == 3 ? ViewMode::Invented
                     : session_.view_layer == 4 ? ViewMode::Range
                                                : ViewMode::Image;
            auto source = [](const std::string& s) {
                return s == "baseline"                    ? ViewSource::Baseline
                       : (s == "sdr" || s == "sdr_graded" || s == "sdr_203") ? ViewSource::Sdr
                                                            : ViewSource::Model;
            };
            v.show = source(session_.show);
            // Revision 6: the viewer's own controls (viewer_toolbar.cpp).
            v.view_ev = session_.view_ev;
            v.view_gamma = session_.view_gamma;
            v.wipe_left = source(session_.wipe_left);
            v.wipe_right = source(session_.wipe_right);
            // Keep the single-reading path for ordinary views. Mixed SDR wipes override it per side.
            auto shows = [&](const char* src) {
                // A hidden single-view selection must not override either visible wipe source.
                return session_.wipe ? session_.wipe_left == src || session_.wipe_right == src
                                     : session_.show == src;
            };
            v.sdr_as_graded = shows("sdr_graded") || shows("sdr_203");
            v.sdr_graded_nits = shows("sdr_203") ? kSdrPlacedNits : kSdrGradedNits;
            const auto reading = [](const auto& key) {
                return key == "sdr_203" ? SdrReading::Placed203 :
                       key == "sdr_graded" ? SdrReading::Graded100 : SdrReading::Curve;
            };
            v.sdr_readings = {reading(session_.wipe_left), reading(session_.wipe_right)};
            if (!v.mixed_sdr()) v.sdr_readings = {};
            v.clamp_zebra = session_.clamp_zebra;
            v.clip_zebra = session_.clip_zebra;
            v.show_changes = session_.show_changes;
            // The mask being painted (3.3), tinted in its band's colour.
            static const std::array<float, 3> kBandTints[kMaxMaskBands] = {
                {1.0f, 0.70f, 0.25f}, {0.75f, 0.35f, 0.95f}, {0.04f, 0.52f, 1.0f}, {0.19f, 0.82f, 0.35f}};
            const int band = session_.show_masks ? session_.painted_band() : -1;
            v.paint_band = band;
            if (band >= 0) v.paint_tint = kBandTints[band];
            // RUDRA 1.1: the reconstruction region, tinted where the composite lets it act.
            v.region_overlay = session_.show_region && session_.grade.region.enabled;
            v.overlay_region = session_.grade.region;
            v.overlay_gate = region_overlay_gate();
            // Revision 7: the OCIO view, the working space, the original's way in, the checks.
            apply_colour(v);
            viewer_->set_view(v);
        }
    }
#endif
    sync_checks();
    sync_ui();
    refresh_enabled();
}

void MainWindow::open_package(const QString& preset) {
    const QString dir = preset.isEmpty() ? QFileDialog::getExistingDirectory(this, "Open model package") : preset;
    if (dir.isEmpty()) return;
    use_model(dir.toStdString(), backend_choice_);
}

// ---------------------------------------------------------------------------
// The checkpoint manager (step 10)
// ---------------------------------------------------------------------------

struct MainWindow::LoadedModel {
    ModelManifest manifest;
    OpenedBackend opened;
    std::optional<SelfTestReport> report;   // nullopt: this package passed on this backend before
    std::optional<Error> error;
};

namespace {

// The package's bytes (the checkpoint's and every file's hash) and the backend.
QString verified_key(const ModelManifest& m, const BackendChoice& c) {
    std::string k = m.source_sha256;
    for (const auto& [file, sha] : m.file_sha256) k += "|" + sha;
    return QString::fromStdString(k + "|" + c.key());
}

}  // namespace

void MainWindow::set_model_roots(std::vector<std::filesystem::path> roots) {
    roots_override_ = std::move(roots);
    rescan_models();
}

std::vector<std::filesystem::path> MainWindow::model_roots() const {
    if (roots_override_) return *roots_override_;
    QSettings st;
    std::vector<std::filesystem::path> extra;
    for (const auto& r : st.value("model/roots").toStringList()) extra.emplace_back(r.toStdString());
    // The packages shipped with the app: beside the executable, or in a macOS
    // bundle's Resources (RUDRA.app/Contents/MacOS/../Resources/models).
    auto app_models = to_path(QCoreApplication::applicationDirPath()) / "models";
#ifdef __APPLE__
    if (const auto res = app_models.parent_path().parent_path() / "Resources" / "models"; std::filesystem::is_directory(res))
        app_models = res;
#endif
    const QString user = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    return package_roots(extra, app_models,
                         user.isEmpty() ? std::filesystem::path() : to_path(user) / "models");
}

void MainWindow::add_model_root(const std::filesystem::path& root) {
    if (roots_override_) {
        if (std::find(roots_override_->begin(), roots_override_->end(), root) == roots_override_->end())
            roots_override_->push_back(root);
    } else {
        QSettings st;
        QStringList r = st.value("model/roots").toStringList();
        const QString q = from_path(root);
        if (!r.contains(q)) r << q;
        st.setValue("model/roots", r);
    }
    rescan_models();
}

void MainWindow::rescan_models() {
    catalog_ = scan_packages(model_roots());
    // 16 Nov 2026 (1.2.5): the retired Beta 2 models are never opened by themselves. A tester's start
    // opened sdr2hdr_image_v8, which 1.0.0 to 1.0.2 had put beside the app (an update installed over
    // it left it there) and the catalog then picked. They leave the catalog, so no pick, no first-run
    // load and no "last package" can be one; Check this computer lists them and moves them aside.
    retired_ = drop_beta2(catalog_);
    {
        QSettings st;
        const QString last = st.value("model/package").toString();
        if (!last.isEmpty() && is_beta2_package(to_path(last))) st.remove("model/package");
    }
    if (!retired_.empty() && !retired_logged_) {
        retired_logged_ = true;
        log(QStringLiteral("not opening the retired Beta 2 model%1 found here (%2): non-commercial, replaced by the learned "
                           "ACES 2.0 model. Help > Check this computer can move them aside.")
                .arg(retired_.size() == 1 ? "" : "s")
                .arg(from_path(retired_.front().filename())));
    }
    have_aces_package_.reset();
}

void MainWindow::use_model(const std::filesystem::path& package, std::optional<BackendChoice> choice,
                           std::function<void(bool, QString)> done) {
    auto refuse = [&](const QString& why) {
        log(why);
        if (done) done(false, why);
    };
    // A model the user asks for replaces a project's model still waiting its turn.
    if (!from_project_) project_model_.reset();
    if (mastering()) return refuse("A render is running: stop it before switching models.");
    if (loading_model_) return refuse("A model is still loading.");
    auto m = read_manifest(package);
    if (!m) return refuse(QString::fromStdString(m.error().message + " " + m.error().detail));
    // Which pairs of this package and a backend have passed before.
    QSettings st;
    const QStringList verified = st.value("model/verified").toStringList();
    loading_model_ = true;
    ckpt_->setText(QStringLiteral("loading %1…").arg(QString::fromStdString(m->name)));
    log("loading " + describe(*m));
    refresh_enabled();
    if (model_worker_.joinable()) model_worker_.join();
    QPointer<MainWindow> self(this);
    auto hooks = hooks_;
    model_worker_ = std::thread([self, man = *m, choice, verified, hooks, done]() mutable {
        auto loaded = std::make_shared<LoadedModel>();
        loaded->manifest = man;
        auto run = [&]() -> std::optional<Error> {
            if (hooks.verify_files)
                if (auto v = verify_package_files(man); !v) return v.error();
            auto o = hooks.open ? hooks.open(man, choice) : open_backend(man, choice);
            if (!o) return o.error();
            loaded->opened = std::move(*o);
            if (!verified.contains(verified_key(man, loaded->opened.choice))) {
                auto r = hooks.test ? hooks.test(man, *loaded->opened.backend) : self_test(man, *loaded->opened.backend);
                if (!r) return r.error();
                loaded->report = std::move(*r);
            }
            return std::nullopt;
        };
        loaded->error = run();
        QMetaObject::invokeMethod(qApp, [self, loaded, done] {
            if (self) self->adopt_model(loaded, done);
        });
    });
}

void MainWindow::adopt_model(std::shared_ptr<LoadedModel> loaded, const std::function<void(bool, QString)>& done) {
    if (model_worker_.joinable()) model_worker_.join();
    loading_model_ = false;
    const ModelManifest& m = loaded->manifest;
    QString why;
    if (loaded->error) {
        why = describe(m) + "  ·  " + QString::fromStdString(loaded->error->message) +
              (loaded->error->detail.empty() ? "" : " " + QString::fromStdString(loaded->error->detail));
    } else if (loaded->report && !loaded->report->pass()) {
        why = QStringLiteral("model %1 refused on %2: self-test %3")
                  .arg(QString::fromStdString(m.name), QString::fromStdString(loaded->opened.choice.label()),
                       QString::fromStdString(loaded->report->summary()));
    }
    if (!why.isEmpty()) {
        log(why);
        set_model_pills();   // the model in use, if any, is still in use
        refresh_enabled();
        if (done) done(false, why);
        model_settled();
        return;
    }
    if (loaded->report) {
        log("self-test " + QString::fromStdString(loaded->report->summary()));
        QSettings st;
        QStringList v = st.value("model/verified").toStringList();
        v << verified_key(m, loaded->opened.choice);
        st.setValue("model/verified", v);
    }
    // The engine's worker uses the backend: it goes first. The session and
    // the frames stay; the frame on screen is asked for again.
    const bool had_frames = !frames_.empty();
    halt_playback();
    btn_play_->set_glyph(IconButton::Glyph::Play);
    {
        std::lock_guard lock(*backend_mutex_);
        engine_.reset();
        manifest_ = std::make_unique<ModelManifest>(m);
        backend_ = std::move(loaded->opened.backend);
        backend_choice_ = loaded->opened.choice;
    }
    QSettings st;
    st.setValue("model/package", from_path(m.root));
    st.setValue("model/backend", QString::fromStdString(backend_choice_->key()));
    // Whether the package in use is the catalog's default. A bare start
    // follows the default when it moves (shadow_v1 -> v8 on 9 Oct 2026);
    // a package picked over the default stays picked.
    {
        const auto in_use = catalog_.find(m.root);
        st.setValue("model/followsDefault", bool(in_use && catalog_.chosen && *in_use == *catalog_.chosen));
    }
    set_model_pills();
    log("model " + describe(m));
    log("device " + device_->text());
    if (had_frames) start_engine(frames_, current_);   // the engine was stopped above, whichever reconstruction
    else if (!pending_source_) log("drop frames — the network runs once each, then the grade is local");
    if (pending_source_) {
        // Copies, not a structured binding: the lambda captures them.
        const QString path = pending_source_->first;
        const bool folder = pending_source_->second;
        pending_source_.reset();
        QTimer::singleShot(0, this, [this, path, folder] { open_source(path, folder); });
    }
    if (pending_shot_) {
        auto shot = std::move(*pending_shot_);
        pending_shot_.reset();
        QTimer::singleShot(0, this, [this, shot] {
            restoring_ = true;
            open_shot(shot.kind, shot.sources, shot.frame);
            restoring_ = false;
        });
    }
    sync_ui();
    refresh_enabled();
    if (done) done(true, {});
    model_settled();
}

const Fields* MainWindow::frame_fields() const { return current_frame_ ? &current_frame_->fields : nullptr; }
int MainWindow::presented_index() const {
    if (headroom_routed()) return headroom_shown_ ? headroom_shown_->index : -1;
    return current_frame_ && frame_ready_ok_ ? current_frame_->index : -1;
}
const FrameScalars* MainWindow::frame_scalars() const { return current_frame_ ? &current_frame_->scalars : nullptr; }

void MainWindow::set_model_pills() {
    show_mode();
    const bool on = backend_ != nullptr && manifest_ != nullptr;
    ckpt_->setText(on ? QString::fromStdString(manifest_->name) : QStringLiteral("no model"));
    if (on) {
        const auto info = backend_->info();
        device_->setText(QString::fromStdString(device_pill(info)));
        device_->setToolTip(QString::fromStdString(backend_choice_ ? backend_choice_->label() : std::string()) + " " +
                            QString::fromStdString(info.version) + (info.detail.empty() ? "" : " (" + QString::fromStdString(info.detail) + ")"));
    } else {
        device_->setText("—");
    }
    if (auto* st = findChild<QLabel*>("modelCardState")) {
        st->setText(on ? QStringLiteral("Verified \u00b7 ") + QString::fromStdString(backend_choice_ ? backend_choice_->label() : "")
                       : QStringLiteral("File > Model packages\u2026"));
        st->setProperty("state", on ? "ok" : "");
        st->style()->unpolish(st);
        st->style()->polish(st);
    }
    lamp_->setProperty("state", on ? "on" : "off");
    lamp_->style()->unpolish(lamp_);
    lamp_->style()->polish(lamp_);
}

void MainWindow::boot() {
    rescan_models();
    release_unloadable_model(true);   // an older version's "Use the model" with no package left to run
    refresh_check_attention();        // the toolbar's Check: a dot when something wants a look
    QSettings st;
    if (!st.value("firstRun/done", false).toBool()) {
        open_first_run();
        return;
    }
    const std::filesystem::path last = st.value("model/package").toString().toStdString();
    const auto choice = BackendChoice::from_key(st.value("model/backend").toString().toStdString());
    std::error_code ec;
    if (!last.empty() && std::filesystem::is_regular_file(last / "manifest.json", ec) && !is_beta2_package(last)) {
        // The last package wins, unless it was only ever the default and the
        // default has moved on. Settings from before this flag existed say
        // nothing either way: there a package outside every folder this
        // install searches (an older beta's own models) gives way to the
        // default, and one inside them is taken as picked. Before this, a
        // beta 1 user upgraded to beta 3 kept opening beta 1's retired
        // shadow_v1 with v8 sitting unused beside the app.
        const QVariant follows = st.value("model/followsDefault");
        const auto known = catalog_.find(last);
        const bool moved = catalog_.chosen && known != catalog_.chosen &&
                           (follows.isValid() ? follows.toBool() : !known.has_value());
        if (moved) {
            const CatalogEntry& def = catalog_.entries[*catalog_.chosen];
            log("the default model is now " + QString::fromStdString(def.label()) + "; opening it instead of " +
                from_path(last.filename()) +
                " (File > Model packages… switches back)");
            use_model(def.package, choice);
            return;
        }
        use_model(last, choice);
        return;
    }
    if (const auto i = catalog_.pick()) {
        use_model(catalog_.entries[*i].package, choice);
        return;
    }
    ckpt_->setText("no model package found");
    // 12 Nov 2026: said as what it is. This is the optional reconstruction model's slot; "no model loaded"
    // at every start read as a fault while the learned ACES 2.0 model loaded on the next line.
    log("no reconstruction model package in " + QString::number(catalog_.roots.size()) +
        " folder(s): optional, the analytic reconstruction and the learned ACES 2.0 model run without one "
        "(File > Model packages… adds one)");
}

void MainWindow::open_source(const QString& preset, bool folder) {
    if (region_pick_armed_) arm_region_pick(false);
// The still decode is all a shot needs (the frames go to the engine); a
// window without the viewer opens them as well, for the tests.
#ifdef RUDRA_HAVE_STILL_DECODE
    if (needs_model() && loading_model_ && !preset.isEmpty()) {
        pending_source_ = {preset, folder};   // opened when the model is in
        return;
    }
    if (waits_for_model()) return;
    QString path = preset;
    if (path.isEmpty())
        path = folder ? QFileDialog::getExistingDirectory(this, "Open a folder of SDR frames")
                      : QFileDialog::getOpenFileName(this, "Open an SDR still or movie", {}, open_file_filter());
    if (path.isEmpty()) return;
    std::vector<std::filesystem::path> frames;
    std::optional<FrameSequence> video;
    const std::string suffix = QFileInfo(path).suffix().toLower().prepend('.').toStdString();
    const bool movie = QFileInfo(path).isFile() &&
                       std::find(video_suffixes().begin(), video_suffixes().end(), suffix) != video_suffixes().end();
    if (QFileInfo(path).isDir() || movie) {
        // A folder of frames, or a movie read a frame at a time as the Studio reads it.
        auto seq = open_sequence(path.toStdString());
        if (!seq) {
            // 29 Nov 2026 (user report: a dropped .mov/.mp4 "does not show"): why a movie or folder did not
            // open was only in the Log panel, so a drop looked like it did nothing. Said where it is seen.
            const QString why = QStringLiteral("%1 was not opened: %2")
                                    .arg(QFileInfo(path).fileName(), QString::fromStdString(seq.error().message));
            log(why);
            if (statusBar()) statusBar()->showMessage(why, 15000);
            if (isVisible()) QMessageBox::warning(this, "RUDRA", why);
            return;
        }
        frames = seq->frames;
        if (seq->kind == "video") video = std::move(*seq);
    } else {
        frames = {to_path(path)};
    }
    clear_auto_note();   // PR #109 review: a movie or folder opened over a shot replaces it without close_frames
    remember_source(path);
    if (!restoring_) restore_clip_settings(path);   // 1.2.6: a clip with its own settings brings them back
    sequence_clip_.clear();   // a movie or a folder is a clip by its own path
    if (!video) pick_exr_input(frames);   // 29 Nov 2026: the shot's EXR colourspace, from its first EXR
    shot_kind_ = video ? "movie" : QFileInfo(path).isDir() ? "folder" : "files";
    shot_sources_ = {to_path(QFileInfo(path).absoluteFilePath())};
    shot_video_ = std::move(video);
    invalidate_shot_previews();
    start_clip_route();
    start_engine(std::move(frames));
    sync_deliver();
    mark_dirty();
    if (shot_video_)
        log(QStringLiteral("opened %1: %2 frames at %3 fps").arg(shot_title()).arg(frame_count()).arg(*shot_video_->fps, 0, 'g', 6));
#else
    (void)preset;
    (void)folder;
    QMessageBox::information(this, "RUDRA", "This build has no still decoder (RUDRA_WITH_OPENCV).");
#endif
}

// Auto's one line under its button is about the shot it ran on: hidden and emptied when that shot goes, by any path
// (closing it, or a movie, folder or sequence opened over it). Auto sets and shows it again for the new shot.
void MainWindow::clear_auto_note() {
    if (auto* n = findChild<QLabel*>("deliverAutoNote")) {
        n->clear();
        n->setToolTip({});
        n->hide();
    }
}

void MainWindow::close_frames() {
    // The clip being closed keeps what is on screen, while it is still known which one it is (code
    // review, 19 Nov 2026: remember_source ran after this, found no clip open, and the grade was lost).
    if (!restoring_) store_clip_settings(current_media_path());
    sequence_clip_.clear();
    halt_playback();
    stop_headroom();
    clear_auto_note();   // Auto's reason was for that shot (PR #109 review)
    engine_.reset();
    ++engine_gen_;
    invalidate_shot_previews();
    frames_.clear();
    shot_video_.reset();
    if (!shot_kind_.empty()) {
        shot_kind_.clear();
        shot_sources_.clear();
        mark_dirty();
    }
    current_ = 0;
    frame_info_.clear();
    current_frame_.reset();
    measure_.reset();
    ++stats_gen_;
    clear_scopes();
    clip_bar_->hide();
    scrub_->set_count(0);
    tl_stop_reverse();
    tl_load();   // 1.5: no shot, no in/out or markers
    refresh_library();
    probe_pixel(std::nullopt);
    update_pipe();
#ifdef RUDRA_APP_VIEWER
    if (viewer_) viewer_->clear_frame();
#endif
    refresh_enabled();
    sync_ui();
    show_status();
}

void MainWindow::start_engine(std::vector<std::filesystem::path> frames, int at) {
    // 1.3.2: another shot: the last render's bar goes, unless that render is still going.
    if (!render_busy())
        if (auto* row = findChild<QWidget*>("renderProgressRow")) row->hide();
    play_hold_.reset();   // another model or shot: nothing of the last one is held
    halt_playback();
    engine_.reset();   // joins the old worker before the new one starts
    frames_ = std::move(frames);
    // Per-shot trims: a shot opened again gets its own back; a new one keeps those in hand.
    if (const QString key = shot_trim_key(); !key.isEmpty() && key != trims_shot_) {
        trims_shot_ = key;
        if (auto t = remembered_trims(key); t && !(*t == aces_trims_)) {
            set_aces_trims(*t);
            log(QString::fromStdString("trims of this shot: " + aces_v2::trims_text(*t)));
        }
    }
    load_dead_pixel_fix();   // 1.5 final: the shot's kept dead pixel fix, applied below as each frame decodes
    auto* backend = use_model_ ? backend_.get() : nullptr;
    const ModelConstants model = frame_constants();
    engine_clip_ = session_clip_options();
    if (engine_clip_.enabled && engine_clip_.smooth_px > 0.0 && !use_model_)
        log("compressed source (JPEG): the highlight fill smooths its block noise near white and keeps the hue of the "
            "flame or lamp around it");
    auto files = frames_;
    source_sizes_ = std::make_shared<SourceSizes>();
    source_sizes_->size.assign(files.size(), {0, 0});
    source_sizes_->colour.resize(files.size());
    source_sizes_->bits.assign(files.size(), 0);
    // 10 Dec 2026: the viewer shows Clean skies where the master applies it (deliver clean_skies_applies: the analytic
    // route, the switch on, an 8-bit source), so an artifact the master does not have is not judged on screen.
    engine_clean_skies_ = session_.grade.clean_skies && !use_model_;
    EngineOptions playback_options;
    // Full-resolution analytic lookahead can hold the worker for longer than
    // the whole playback budget. The sequential feeder takes over on Play.
    if (shot_video_ && !backend && engine_clip_.enabled) {
        playback_options.read_ahead = 0;
        playback_options.play_ahead = 5;
        playback_options.wrap_read_ahead = false;
    }
    engine_ = std::make_unique<FrameEngine>(
        [files, sizes = source_sizes_, side = preview_max_side_, slot = feeder_slot_, exr = exr_input_,
         dead = dead_fix_, clean = engine_clean_skies_](int i) -> Result<SdrImage> {
#ifdef RUDRA_HAVE_STILL_DECODE
            // Playing a movie: the decoder that runs in order (MovieFeeder).
            std::shared_ptr<MovieFeeder> feeder;
            {
                std::lock_guard lock(slot->mu);
                feeder = slot->feeder;
            }
            if (feeder && feeder->covers(i))
                if (auto img = feeder->take(i)) {
                    if (!feeder->prepared()) prepare_movie_frame(*img, dead, sizes, clean);
                    return std::move(*img);
                }
            auto file = ensure_frame_file(files[std::size_t(i)]);   // a movie's frame is extracted on first use
            if (!file) return file.error();
            auto d = decode_sdr_file(*file, exr);
            if (!d) return d.error();
            {
                std::lock_guard lock(dead->mu);   // 1.5 final: the dead pixel fix, at the frame's own size
                if (!dead->pixels.empty()) fix_dead_pixels(d->rgb.buffer(), dead->pixels, dead->w, dead->h);
            }
            {
                std::lock_guard lock(sizes->mu);
                sizes->size[std::size_t(i)] = {d->rgb.width(), d->rgb.height()};
                sizes->colour[std::size_t(i)] = d->colour;
                sizes->bits[std::size_t(i)] = d->bits;
                sizes->last_bits = d->bits;
            }
            // 10 Dec 2026: Clean skies as the master runs it (deliver clean_skies_frame, no temporal pass on a single
            // frame): at the frame's own size, before the preview's fit, so the viewer shows the master's SDR.
            if (clean && d->bits == 8) clean_skies_sdr(d->rgb.buffer());
            // The Studio's preview: 1600 on the long side (ui/server.py _fit);
            // masters decode again at full size.
            return fit_max_side(d->rgb, side);
#else
            // A build without media's still decode (no OpenCV) opens no
            // frames; the viewer and the rest of the shell still work.
            (void)files;
            (void)i;
            return make_error(ErrorCode::Unsupported, "This build has no still decode (RUDRA_WITH_OPENCV=OFF).");
#endif
        },
        [backend, mu = backend_mutex_, play = play_state_, slot = feeder_slot_, clip = engine_clip_](const SdrImage& sdr) -> Result<FrameResult> {
            // The analytic reconstruction runs no network: its fields are the
            // clip fill's (core/clip_fill.hpp), or none when that is off.
            if (!backend && slot->analytic_proxy && play->playing.load()) {
                const int h = sdr.height(), w = sdr.width();
                const double scale = std::min(1.0, 160.0 / std::max(h, w));
                auto small = area_resize(sdr.buffer(), std::max(1, int(std::lround(h * scale))),
                                               std::max(1, int(std::lround(w * scale))));
                auto fields = clip_fill_fields(SdrImage(std::move(small)), kAnalyticConstants, clip);
                return FrameResult{FrameScalars{}, resize_fields(fields, h, w), false, true};
            }
            if (!backend)
                return FrameResult{FrameScalars{}, clip.enabled ? clip_fill_fields(sdr, kAnalyticConstants, clip)
                                                                : analytic_fields(sdr.height(), sdr.width()),
                                   false, false};
            // Playing: the model on a smaller copy, its fields brought back to
            // the frame's size (a proxy, inferred again where the playhead stops).
            const int side = play->side.load();
            const int h = sdr.height(), w = sdr.width();
            if (play->playing.load() && side > 0 && std::max(h, w) > side) {
                const double k = double(side) / double(std::max(h, w));
                const int sh = std::max(1, int(std::lround(h * k))), sw = std::max(1, int(std::lround(w * k)));
                const SdrImage small(area_resize(sdr.buffer(), sh, sw));
                std::lock_guard lock(*mu);
                auto fr = infer_frame(*backend, small, TileConfig{0, 0});
                if (!fr) return fr.error();
                fr->fields = resize_fields(fr->fields, h, w);
                fr->proxy = true;
                return fr;
            }
            // One untiled pass, as the Studio's preview; the master job shares the backend.
            std::lock_guard lock(*mu);
            return infer_frame(*backend, sdr, TileConfig{0, 0});
        }, playback_options);
    QPointer<MainWindow> self(this);
    // A frame the engine before this one finished (another model's, or
    // frames since closed) is not shown.
    const int gen = ++engine_gen_;
    engine_->on_ready([self, model, gen](const ReadyFrame& f) {
        QMetaObject::invokeMethod(qApp, [self, f, model, gen] {
            if (self && self->engine_gen_ == gen) self->frame_ready(f, model);
        });
    });
    engine_->set_sequence(int(frames_.size()));
    scrub_->set_count(int(frames_.size()));
    tl_load();   // 1.5: the shot's in/out and markers, its rate for the ruler
    first_thumb_ = QImage();
    refresh_library();
    refresh_enabled();
    sync_ui();
    step_to(at);
}

void MainWindow::step_to(int i) {
    // Stills opened together are a clip each (code review, 19 Nov 2026): the one being left keeps its
    // settings and the one coming up brings its own back (one with none keeps the grade on screen).
    if (shot_kind_ == "files" && sequence_clip_.isEmpty() && frames_.size() > 1 && !restoring_) {
        const int n = int(frames_.size()), to = ((i % n) + n) % n;
        if (to != current_) {
            store_clip_settings(current_media_path());
            restore_clip_settings(from_path(frames_[std::size_t(to)]));
        }
    }
    if (headroom_routed()) {
        headroom_request(i, headroom_playing_);
        return;
    }
    if (headroom_) stop_headroom();   // another shot or policy: the legacy engine again
    if (aces_routed()) {
        // The learned ACES 2.0 model kept loaded shows the frame (aces_master.cpp).
        const int n = int(frames_.size());
        current_ = ((i % n) + n) % n;
        waiting_ = true;
        aces_request(current_);
        if (scrubbing_) sync_playhead();   // 1.3.2: dragging the timeline: the panels follow on release
        else sync_ui();
        return;
    }
    if (!engine_ || frames_.empty()) return;
    const int n = int(frames_.size());
    current_ = ((i % n) + n) % n;
    waiting_ = true;
    frame_ready_ok_ = false;
    engine_->show(current_);
    // Playing: only the playhead moves, so only it is drawn again. sync_ui()
    // rebuilt every panel for every frame (4 Nov 2026); the stop calls it.
    if (play_.isActive() || scrubbing_) sync_playhead();
    else sync_ui();
}

void MainWindow::toggle_play() {
    if (aces_routed() && !headroom_routed()) {
        if (aces_rt_playing_) {
            aces_rt_stop();
            return;
        }
        if (aces_playing_) {
            aces_playing_ = false;
            btn_play_->set_glyph(IconButton::Glyph::Play);
            aces_request(current_);   // replace the proxy with the paused full-resolution frame
            return;
        }
        if (frames_.size() < 2) return;
        // Play a prepared prefix immediately, even if the rest is still cold.
        aces_cache_fresh();
        const bool live = shot_video_ && playback_side() == 256 && realtime_;
        if (live || aces_frame_ready((current_ + 1) % int(frames_.size()))) {
            aces_live_buffering_ = live && !aces_frame_ready((current_ + 1) % int(frames_.size()));
            const double fps = shot_video_ && shot_video_->fps && *shot_video_->fps > 0 ? *shot_video_->fps : deliver_.fps;
            if (!aces_rt_timer_) {
                aces_rt_timer_ = new QTimer(this);
                aces_rt_timer_->setObjectName("learnedPlaybackClock");
                aces_rt_timer_->setTimerType(Qt::PreciseTimer);
                connect(aces_rt_timer_, &QTimer::timeout, this,
                        [this, last_present = std::chrono::steady_clock::time_point{}]() mutable {
                    if (!aces_routed() || frames_.empty() || aces_cache_.size() != frames_.size()) {
                        aces_rt_stop();
                        return;
                    }
                    const bool streaming = playback_side() == 256 && realtime_ && shot_video_;
                    if (streaming && aces_live_buffering_) {
                        if (aces_cache_key_ != aces_cache_key()) { aces_rt_stop(); return; }
                        aces_prefetch_next();
                        // Prime a short queue once. On a later miss, resume
                        // with the very next frame without repeating startup.
                        const int count = int(frames_.size());
                        const int prime = aces_rt_shown_ ? 1 : 6;
                        for (int k = 1; k <= std::min(prime, count - 1); ++k)
                            if (!aces_frame_ready((current_ + k) % count)) return;
                        aces_live_buffering_ = false;
                        aces_rt_from_ = current_;
                        aces_rt_t0_ = std::chrono::steady_clock::now() -
                            std::chrono::duration_cast<std::chrono::steady_clock::duration>(
                                std::chrono::duration<double>(1.0 / aces_rt_timer_fps_));
                    }
                    // By the clock (4 Nov 2026): the frame due now, so playback keeps the shot's speed;
                    // a late tick drops frames (counted) instead of slowing down.
                    const double el = std::chrono::duration<double>(std::chrono::steady_clock::now() - aces_rt_t0_).count();
                    const int n = int(frames_.size());
                    int due = (aces_rt_from_ + int(el * aces_rt_timer_fps_)) % n;
                    if (due == current_) return;
                    if (aces_cache_key_ != aces_cache_key()) { aces_rt_stop(); return; }
                    if (streaming) {
                        // After a late callback, avoid submitting two frames in
                        // one refresh. Recover time over subsequent ticks.
                        if (aces_rt_shown_ > 0 && std::chrono::steady_clock::now() - last_present <
                                std::chrono::duration<double>(0.65 / aces_rt_timer_fps_)) return;
                        due = (current_ + 1) % n;
                        aces_prefetch_next();
                    }
                    aces_stream_ahead(due);   // from disk into RAM, ahead of the playhead
                    // A late timer may skip a frame on a warm pass. Never skip over
                    // an unprepared gap, or the cache could stay incomplete forever.
                    int missing = -1;
                    const int distance = (due - current_ + n) % n;
                    for (int d = 1; d <= distance; ++d) {
                        const int candidate = (current_ + d) % n;
                        if (!aces_frame_ready(candidate)) { missing = candidate; break; }
                    }
                    if (missing >= 0) {
                        if (streaming) {
                            ++aces_rt_waits_;
                            aces_live_buffering_ = true;
                            return;
                        }
                        // The prepared run ended. Resume inference at the first missing frame.
                        aces_rt_timer_->stop();
                        aces_rt_playing_ = false;
                        aces_playing_ = true;
                        ++scope_epoch_;
                        aces_request(missing);
                        return;
                    }
                    if (!aces_cache_[std::size_t(due)]) {   // still on its way from disk: hold here, the clock from it
                        ++aces_rt_waits_;
                        aces_rt_from_ = due;
                        aces_rt_t0_ = std::chrono::steady_clock::now();
                        return;
                    }
                    if (due != current_ + 1) {
                        ++scope_epoch_;
                        last_scope_index_ = -1;
                    }
                    aces_rt_dropped_ += ((due - current_ + n) % n) - 1;
                    ++aces_rt_shown_;
                    current_ = due;
                    aces_shown_ = current_;
                    aces_model_img_ = aces_cache_[std::size_t(current_)];
                    // View revision 6: the cached baseline and SDR, so A | B, the
                    // zebras and Range work while playing (it showed the model twice).
                    const AcesCachedSide side = current_ < int(aces_cache_side_.size()) ? aces_cache_side_[std::size_t(current_)]
                                                                                        : AcesCachedSide{};
                    if (side.base) aces_base_img_ = side.base;
                    aces_sdr_img_ = side.sdr;
                    aces_codes_ = side.codes;
#ifdef RUDRA_APP_VIEWER
                    if (viewer_) {
                        viewer_->set_composited(*aces_model_img_, side.base ? *side.base : *aces_model_img_, side.codes);
                        if (side.sdr) viewer_->set_source_sdr(*side.sdr);
                        static const bool gpu_scopes = qEnvironmentVariableIntValue("RUDRA_GPU_SCOPES") == 1;
                        if (gpu_scopes && scopes_wanted()) {
                            QPointer<MainWindow> self(this);
                            const int epoch = scope_epoch_;
                            viewer_->request_scopes([self, due, epoch](ScopeData data, auto image, ViewerParade p) {
                                if (!self || !self->aces_rt_playing_ || !self->aces_routed() ||
                                    !self->scopes_wanted() || self->scope_epoch_ != epoch ||
                                    due <= self->last_scope_index_) return;
                                const int lag = self->aces_shown_ - due;
                                if (lag < 0 || lag > 2) return;
                                self->last_scope_index_ = due;
                                self->scope_lag_max_ = std::max(self->scope_lag_max_, lag);
                                ++self->live_scope_updates_;
                                self->show_scopes(data, std::nullopt, image);
                                if (self->parade_) {
                                    QcScope q;
                                    q.parade = parade_density(p.bins, 100, 120);
                                    q.out_p3 = p.out_p3;
                                    q.out_2020 = p.out_2020;
                                    q.peak_nits = p.peak_nits;
                                    q.avg_nits = p.avg_nits;
                                    q.above_white = p.above_white;
                                    self->parade_->set_scope(std::move(q));
                                }
                            }, true, true);
                        }
                    }
#endif
                    apply_fill_view();
                    if (streaming) {
                        sync_playhead();
                        last_present = std::chrono::steady_clock::now();
                    } else if (aces_rt_shown_ % 6 == 0) sync_ui();   // the whole UI 4 times a second, not every frame
                });
            }
            aces_rt_timer_fps_ = std::max(1.0, fps);
            aces_rt_timer_->setInterval(std::max(1, int(std::lround(500.0 / aces_rt_timer_fps_))));   // ticks twice a frame
            aces_rt_t0_ = std::chrono::steady_clock::now();
            aces_rt_from_ = current_;
            ++scope_epoch_;
            last_scope_index_ = -1;
            aces_rt_shown_ = aces_rt_dropped_ = aces_rt_waits_ = 0;
            aces_stream_ahead(current_);
            fill_view_cache_.clear();   // fills at the playback size while playing
            aces_rt_playing_ = true;
            btn_play_->set_glyph(IconButton::Glyph::Pause);
            log((live ? QStringLiteral("Live proxy at %1 fps") : QStringLiteral("playing the cached learned frames in real time (%1 fps)")).arg(fps, 0, 'f', 3));
            if (live) {
                aces_rt_timer_->setInterval(4);
                aces_prefetch_next();
            }
            aces_rt_timer_->start();
            return;
        }
        aces_playing_ = true;
        btn_play_->set_glyph(IconButton::Glyph::Pause);
        statusBar()->showMessage(tr("Preparing learned playback"), 3000);
        log(QStringLiteral("playing through the learned ACES model as frames render, caching them: play again for real time"));
        aces_request(current_ + 1 < int(frames_.size()) ? current_ + 1 : 0);
        return;
    }
    if (headroom_routed()) {
        // The headroom preview plays as fast as its frames render (no clock,
        // no skipping, no temporal hold): an inspection mode, not real time.
        if (headroom_playing_) {
            stop_playback();
            return;
        }
        if (frames_.size() < 2) return;
        headroom_playing_ = true;
        btn_play_->set_glyph(IconButton::Glyph::Pause);
        log(QStringLiteral("playing the headroom preview as frames render (not real time)"));
        headroom_request(current_, true);
        return;
    }
    if (play_.isActive()) {
        stop_playback();
        return;
    }
    if (frames_.size() < 2 || !engine_) return;
    tl_stop_reverse();
    if (shuttle_ <= 0) shuttle_ = tl_play_speed_ >= 4 ? 3 : std::max(1, tl_play_speed_);
    // 1.5: play starts inside in/out: from the in point when the playhead is outside them or at the out.
    if (scrub_) {
        const int n = int(frames_.size());
        const int lo = std::max(0, scrub_->in_point()), hi = scrub_->out_point() >= 0 ? scrub_->out_point() : n - 1;
        if ((scrub_->in_point() >= 0 || scrub_->out_point() >= 0) && (current_ < lo || current_ >= hi)) step_to(lo);
    }
    btn_play_->set_glyph(IconButton::Glyph::Pause);
    play_.setTimerType(Qt::PreciseTimer);
    play_.setInterval(std::max(1, int(std::lround(1000.0 / play_fps()))));
    play_tick_missed_ = false;
    play_state_->playing = true;
    engine_->set_playing(true);
    play_t0_ = std::chrono::steady_clock::now();
    play_from_ = current_;
    play_shown_ = play_skipped_ = play_shown_window_ = 0;
    play_hold_.configure(play_fps(), steady_ ? kShotHoldSeconds : 0.0);
    start_feeder(current_ + 1);
    const int side = play_state_->side.load();
    log(QStringLiteral("playing at %1 fps").arg(play_fps(), 0, 'f', 3) +
        (use_model_ ? (side > 0 ? QStringLiteral("; the model at %1 px while playing, full size where you stop").arg(side)
                                : QStringLiteral("; the model at full size"))
                    : QStringLiteral("; analytic")));
    play_.start();
    play_status_.start();
    sync_timeline_bar();
}

double MainWindow::play_fps() const {
    return shot_video_ && shot_video_->fps ? std::clamp(*shot_video_->fps, 1.0, 120.0) : 24.0;
}

void MainWindow::start_feeder(int at) {
    std::lock_guard lock(feeder_slot_->mu);
    if (feeder_slot_->feeder) feeder_slot_->feeder->stop();
    feeder_slot_->feeder.reset();
    feeder_slot_->analytic_proxy = false;
#ifdef RUDRA_HAVE_STILL_DECODE
    if (!shot_video_ || at >= int(frames_.size())) return;
    // 11 Dec 2026 (audit C3): a movie whose frames are not evenly spaced plays through the per-frame path, which fetches
    // each frame at its own time; this decoder starts at index / rate and would repeat or skip frames.
    if (shot_video_->variable_rate) {
        log("playback decodes frame by frame: the movie's frames are not evenly spaced (variable frame rate)");
        return;
    }
    // 11 Dec 2026: the stream the shot read when it opened, so starting the decoder reads nothing of the movie here (the
    // UI thread, at every Play and every turn of the loop); an untagged movie plays through it too (playback.cpp).
    int side = preview_max_side_;
    const bool proxy = realtime_ && !use_model_ && engine_clip_.enabled && playback_side() > 0;
    if (proxy) {
        side = std::min(playback_side(), 512);
        if (preview_max_side_ > 0) side = std::min(side, preview_max_side_);
    }
    // At high rates the analytic engine needs its full frame budget for
    // reconstruction. Apply the same SDR corrections in decoder order.
    std::function<void(SdrImage&)> prepare;
    if (proxy && play_fps() > 30 && source_sizes_) {
        prepare = [dead = dead_fix_, sizes = source_sizes_, clean = engine_clean_skies_](SdrImage& frame) {
            prepare_movie_frame(frame, dead, sizes, clean);
        };
    }
    auto f = MovieFeeder::start(shot_video_->path, play_fps(), at, int(frames_.size()), side, 8,
                                shot_video_->stream, std::move(prepare));
    if (f) {
        if (proxy || (*f)->scaled()) {
            played_scaled_ = true;
            if (engine_ && !waiting_) engine_->set_sequence(int(frames_.size()));
        }
        feeder_slot_->analytic_proxy = proxy;
        feeder_slot_->feeder = std::move(*f);
    }
    else log("playback decodes frame by frame: " + qs(f.error().message).replace(QRegularExpression(QStringLiteral("; specify --input-\\w+")), QStringLiteral(": the movie does not say it")));
#else
    (void)at;
#endif
}

void MainWindow::halt_playback() {
    ++scope_epoch_;
    last_scope_index_ = -1;
    live_scopes_.reset();
    aces_playing_ = false;
    if (aces_rt_timer_) aces_rt_timer_->stop();
    aces_rt_playing_ = false;
    if (headroom_playing_) {
        headroom_playing_ = false;
        if (headroom_) headroom_->pause();   // the frame on screen stays
    }
    const bool was = play_.isActive();
    play_.stop();
    play_status_.stop();
    if (btn_play_) btn_play_->set_glyph(IconButton::Glyph::Play);
    play_state_->playing = false;
    if (engine_) engine_->set_playing(false);
    if (feeder_slot_) {
        feeder_slot_->analytic_proxy = false;
        std::lock_guard lock(feeder_slot_->mu);
        if (feeder_slot_->feeder) feeder_slot_->feeder->stop();   // releases a loader waiting in take()
        feeder_slot_->feeder.reset();
    }
    if (played_scaled_ && engine_) {
        // Discard both scaled pixels and playback-only analytic fields.
        engine_->set_sequence(int(frames_.size()));
        played_scaled_ = false;
    }
    if (was) {
        statusBar()->clearMessage();
        show_own_values();
    }
    if (shuttle_ > 0) shuttle_ = 0;
    sync_timeline_bar();
}

void MainWindow::show_own_values() {
    // Stopped: the frame on screen with its own shadow weight and anchor hold,
    // not the ones held while playing (a stop that does not step to the frame,
    // as a master render's, would otherwise keep them).
    shown_hold_ = measure_ ? measure_->anchor_hold : 1.0;
    if (!current_frame_ || current_frame_->scalars.shadow_weight == current_frame_->own_shadow_weight) return;
    auto cur = std::make_shared<Current>(*current_frame_);
    cur->scalars.shadow_weight = cur->own_shadow_weight;
#ifdef RUDRA_APP_VIEWER
    if (viewer_) viewer_->set_frame({cur->sdr, cur->fields, cur->scalars, cur->model});
#endif
    apply_fill_view(/*quiet=*/true);
    refl_shown_ = false;   // 7 Dec 2026 (review row 56): the frame was set again, and a preview being worked out is
    ++refl_gen_;           // for the frame object it replaces
    current_frame_ = std::move(cur);
    apply_reflection_view();   // 1.5: the frame through Reflection when it changes anything
    // Disabled reflection controls have no frame-dependent keys or outline.
    if (!play_.isActive() || !frame_proxy_ || session_.grade.reflection.enabled || play_shown_ <= 1)
        sync_reflection_card();
    run_stats();
}

void MainWindow::stop_playback() {
    halt_playback();
    const auto st = playback_stats();
    if (st.seconds > 0.0)
        log(QStringLiteral("played %1 frames in %2 s: %3 fps of %4%5")
                .arg(st.shown)
                .arg(st.seconds, 0, 'f', 1)
                .arg(st.shown / st.seconds, 0, 'f', 1)
                .arg(play_fps(), 0, 'f', 3)
                .arg(st.skipped ? QStringLiteral(", %1 skipped to keep time").arg(st.skipped) : QString()));
    // Where it stopped: the frame again, at full size if it was a playback proxy.
    step_to(current_);
}

MainWindow::PlaybackStats MainWindow::playback_stats() const {
    PlaybackStats s;
    s.shown = play_shown_;
    s.skipped = play_skipped_;
    s.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - play_t0_).count();
    return s;
}

void MainWindow::play_tick() {
    if (frames_.empty()) return;
    if (waiting_) {   // the frame asked for is not here yet: held, and stepped as soon as it is shown
        play_tick_missed_ = true;
        return;
    }
    play_tick_missed_ = false;
    const int n = int(frames_.size());
    // 1.5: the shuttle's speed (L again: 2x, 4x) and the in/out range.
    const int speed = std::max(1, tl_shuttle_speed());
    int next = current_ + speed;
    const int lo = scrub_ ? std::max(0, scrub_->in_point()) : 0;
    const int hi = scrub_ && scrub_->out_point() >= 0 ? scrub_->out_point() : n - 1;
    if (realtime_ && play_shown_ > 0) {
        // Keep time: the frame the clock has reached, skipping those the model has not.
        const double t = std::chrono::duration<double>(std::chrono::steady_clock::now() - play_t0_).count();
        // Allow a brief scheduling stall to recover on the next tick. At high
        // rates cap the extra tolerance at one frame (16.7 ms at 60 fps).
        // Schedule against the media clock so rounded timer intervals
        // (42 ms at 24 fps, 33 ms at 30 fps) cannot accumulate drift.
        const bool proxy = feeder_slot_->analytic_proxy && speed == 1;
        const double position = t * play_fps() * speed;
        const bool high_rate = proxy && play_fps() > 30;
        const double slack = high_rate ? 1.5 : (proxy ? 0.5 : 0.0);
        const int due = play_from_ + int(position - slack);
        if (due > next) {
            play_skipped_ += std::max(0, std::min(due, hi + 1) - next);
            next = due;
        }
        if (proxy) {
            // A cached frame still needs packing and GPU submission. Start
            // that work half a frame early at high rates, but keep the last
            // frame on screen until the original end time.
            const double lead = high_rate && next < hi ? 0.5 : 0.0;
            const double remaining = std::clamp(next + 1 - play_from_ - position - lead, high_rate ? 0.0 : 0.25, 1.25);
            play_.start(std::max(1, int(std::lround(remaining * 1000.0 / play_fps()))));
        }
    }
    if (next > hi) {
        if (!tl_loop()) {   // 1.5: Loop off: it stops at the out point (or the last frame)
            current_ = hi;   // stop_playback requests the paused frame once
            stop_playback();
            shuttle_ = 0;
            sync_timeline_bar();
            return;
        }
        // the loop: from the in point (the top without one), the clock and the decoder again
        next = lo;
        play_t0_ = std::chrono::steady_clock::now();
        play_from_ = next;
        start_feeder(next);
    }
    step_to(next);
}

void MainWindow::set_playback_side(int side) {
    const bool restart = play_.isActive() && shot_video_ && !use_model_ && engine_clip_.enabled &&
                         realtime_ && (side > 0) != (playback_side() > 0);
    if (restart) stop_playback();
    play_state_->side = std::max(0, side);
    if (restart) toggle_play();
    QSettings().setValue("playback/side", play_state_->side.load());
    sync_checks();
}

void MainWindow::set_playback_realtime(bool on) {
    const bool restart = play_.isActive() && shot_video_ && !use_model_ && engine_clip_.enabled &&
                         playback_side() > 0 && on != realtime_;
    if (restart) stop_playback();
    realtime_ = on;
    if (restart) toggle_play();
    QSettings().setValue("playback/realtime", on);
    sync_checks();
}

void MainWindow::set_steady_shots(bool on) {
    steady_ = on;
    QSettings().setValue("video/steady", on);
    if (play_.isActive()) play_hold_.configure(play_fps(), on ? kShotHoldSeconds : 0.0);
    log(on ? QStringLiteral("held steady within a shot while playing and in movie exports")
           : QStringLiteral("each frame's own values while playing and in movie exports"));
    if (headroom_ || headroom_routed()) route_headroom();   // the preview requires the hold off
    sync_checks();
}

void MainWindow::frame_ready(const ReadyFrame& f, const ModelConstants& model) {
    if (headroom_routed()) return;   // legacy pixels never stand in for the headroom preview
    if (f.index != current_) return;
    if (!use_model_ && f.fields && f.fields->proxy && !play_.isActive()) return;
    waiting_ = false;
    const QString name = QString::fromStdString(frame_name(std::size_t(f.index)));
    if (f.error) {
        log(name + ": " + QString::fromStdString(f.error->message));
        inspect_source();
        return;
    }
    const bool first = play_.isActive() && !play_shown_ && realtime_;
    if (play_.isActive()) {
        ++play_shown_;
        ++play_shown_window_;
    }
    FrameHeader header;
    header.resolution = QStringLiteral("%1x%2").arg(f.sdr->width()).arg(f.sdr->height()).toStdString();
    header.source_resolution = header.resolution;
    if (source_sizes_) {
        std::lock_guard lock(source_sizes_->mu);
        const auto [sw, sh] = source_sizes_->size[std::size_t(f.index)];
        if (sw > 0) header.source_resolution = QStringLiteral("%1x%2").arg(sw).arg(sh).toStdString();
    }
    header.tiled = false;   // the preview is one untiled pass, as the Studio's
    if (!f.from_cache) header.elapsed_s = f.infer_ms / 1000.0;
    else if (current_frame_ && current_frame_->header.elapsed_s) header.elapsed_s = current_frame_->header.elapsed_s;
    frame_proxy_ = f.fields->proxy;
    FrameScalars scalars = f.fields->scalars;
    const float own = scalars.shadow_weight;
    // Playing: the shadow weight held across the shot, as the export holds it.
    // And the static hold: the viewer holds still pixels' gain across the shot.
    PlaybackHold::PixelStep pixel;
    if (play_.isActive()) {
        scalars.shadow_weight = static_cast<float>(play_hold_.weight(f.index, *f.sdr, scalars.shadow_weight));
        pixel = play_hold_.pixel_step();
    }
    present_shared_frame(f.sdr, std::shared_ptr<const Fields>(f.fields, &f.fields->fields),
                         std::move(scalars), model, std::move(header), own, pixel);
    if (first && play_.isActive()) {
        play_t0_ = std::chrono::steady_clock::now();
        play_from_ = current_;
        play_tick_missed_ = false;
        if (feeder_slot_->analytic_proxy && play_fps() > 30 && tl_shuttle_speed() <= 1 &&
            current_ < (scrub_ && scrub_->out_point() >= 0 ? scrub_->out_point() : int(frames_.size()) - 1))
            play_.start(std::max(1, int(std::lround(500.0 / play_fps()))));
        else
            play_.start();
    }
    if (!play_.isActive() && !f.from_cache) sync_inspector_card();   // 10 Dec 2026: the frame's depth is known now
    // A tick came while this frame was on its way: the next step now, not a
    // whole tick later (that halved the rate whenever a frame ran a little long).
    // Windows can leave the timer behind paint events while a GPU submission
    // finishes. Queue an already-due proxy request alongside frame completion.
    // If the timer wins, its next request (or a restart) supersedes this one.
    const bool overdue = play_.isActive() && realtime_ && feeder_slot_->analytic_proxy &&
                         play_fps() > 30 && play_.remainingTime() == 0;
    if (play_.isActive() && (play_tick_missed_ || overdue)) {
        play_tick_missed_ = false;
        QPointer<MainWindow> self(this);
        QMetaObject::invokeMethod(this, [self, shown = play_shown_, start = play_t0_] {
            if (self && self->play_.isActive() && !self->waiting_ &&
                self->play_shown_ == shown && self->play_t0_ == start)
                self->play_tick();
        }, Qt::QueuedConnection);
    }
    // Playing: the source panel and the status line every few frames, not every frame.
    if (play_.isActive() && (play_shown_ % 6) != 1) return;
    // Movie metadata is constant. Background probe completions and settings
    // changes already refresh the source panel themselves.
    if (!play_.isActive() || !shot_video_ || play_shown_ <= 1) inspect_source();
    const auto st = engine_->stats();
    frame_info_ = QStringLiteral("%1  %2/%3  ·  %4")
                      .arg(name)
                      .arg(f.index + 1)
                      .arg(frames_.size())
                      .arg(f.from_cache ? QStringLiteral("cached")
                                        : QStringLiteral("decode %1 ms, infer %2 ms")
                                              .arg(f.decode_ms, 0, 'f', 0)
                                              .arg(f.infer_ms, 0, 'f', 0));
    frame_info_ += QStringLiteral("  ·  %1 in cache").arg(st.cached);
    show_status();
}

void MainWindow::show_status() {
#ifdef RUDRA_APP_VIEWER
    if (viewer_) {
        const ViewerStatus s = viewer_->status();
        zoom_val_->setText(QStringLiteral("%1%").arg(s.zoom_percent));
        zoom_seg_->set_on(viewer_->viewport().scale <= 0.0 ? "fit" : (s.zoom_percent == 100 ? "actual" : ""));
        const bool hdr = s.target.path != OutputPath::SdrPqSimulation;
        findChild<QLabel*>("statusTime")->setText(QString::fromStdString(s.backend) + " · " +
                                                  QString::fromStdString(s.swapchain) +
                                                  (hdr ? QStringLiteral(" · peak %1 nits").arg(std::lround(s.target.peak_nits))
                                                       : QString()));
        show_colour_status(s);
    }
#endif
    src_info_full_ = frame_info_.isEmpty() ? QStringLiteral("—") : frame_info_;
    show_src_info();
    update_badges();
}

// The page's timecode(): non-drop, from 01:00:00:00.
static QString timecode(int frame, double fps) {
    const int rate = std::max(1, int(std::floor(fps + 0.5)));
    const long long f = frame + static_cast<long long>(rate) * 3600;
    auto pad = [](long long v) { return QString::number(v).rightJustified(2, '0'); };
    return pad((f / (rate * 3600LL)) % 24) + ":" + pad((f / (rate * 60LL)) % 60) + ":" + pad((f / rate) % 60) + ":" +
           pad(f % rate);
}

void MainWindow::sync_playhead() {
    const int n = int(frames_.size());
    tc_->setText(timecode(n ? current_ : 0, 24.0));
    tl_sync_position();   // 1.5: / duration · frame N of M
    scrub_->set_position(n > 1 ? double(current_) / double(n - 1) : 0.0);
}

void MainWindow::inspect_source() {
    std::optional<StillColour> still;
    if (!shot_video_ && source_sizes_) {
        std::lock_guard lock(source_sizes_->mu);
        if (current_ >= 0 && std::size_t(current_) < source_sizes_->colour.size())
            still = source_sizes_->colour[std::size_t(current_)];
    }
    if (shot_video_ && shot_video_->stream && shot_video_->path != source_whites_for_) start_source_whites_probe();
    const QString highlights_key = shot_highlights_key();   // 1.5 row 72: how the highlights end, read once a shot
    if (!highlights_key.isEmpty() && highlights_key != shot_highlights_for_) start_shot_highlights();
    source_panel_->inspect_source(!frames_.empty(), shot_video_.has_value(),
                                  shot_video_ ? shot_video_->stream : std::nullopt, still,
                                  shot_video_ && shot_video_->path == source_whites_for_ ? source_whites_ : std::nullopt,
                                  highlights_key == shot_highlights_for_ ? shot_highlights_ : std::nullopt);
    // 29 Nov 2026: the EXR colourspace row, with a shot that has EXR frames.
    source_panel_->set_exr_input(shot_has_exr(), exr_input_);
}

void MainWindow::start_source_whites_probe() {
    source_whites_stop_.request_stop();
    if (source_whites_worker_.joinable()) source_whites_worker_.join();
    source_whites_stop_ = rudra::stop_source{};
    source_whites_.reset();
    source_whites_for_ = shot_video_->path;
    const QPointer<MainWindow> self(this);
    source_whites_worker_ = std::thread([self, path = shot_video_->path, stream = *shot_video_->stream, n = shot_video_->count(),
                                         fps = shot_video_->fps.value_or(0.0), stop = source_whites_stop_.get_token(), play = play_state_] {
        auto r = probe_source_whites(path, stream, n, fps, 8, stop, [&] {
            while (play->playing.load() && !stop.stop_requested())
                std::this_thread::sleep_for(std::chrono::milliseconds(25));
        });
        if (stop.stop_requested()) return;
        std::optional<SourceWhiteProbe> found;
        if (r) found = *r;
        QMetaObject::invokeMethod(qApp, [self, path, found] {
            if (!self || self->source_whites_for_ != path) return;
            self->source_whites_ = found;
            if (found && found->measured)
                self->log(found->present()
                              ? QStringLiteral("source: %1 % of the sampled pixels are above white (super-whites), up to code %2")
                                    .arg(100.0 * found->above_share(), 0, 'f', 3).arg(found->max_code)
                              : QStringLiteral("source: no detail above white on %1 sampled frames").arg(found->frames));
            self->inspect_source();
        });
    });
}

RegionOverlayGate MainWindow::region_overlay_gate() const {
    RegionOverlayGate g;
    if (aces_routed()) return g;   // the learned route applies the region's own weight (aces_region_blend)
    const CompositeParams p = session_.composite_params();
    g.analytic = true;
    g.mode = p.mode;
    g.strength = p.strength;
    g.shadow_weight = current_frame_ ? current_frame_->scalars.shadow_weight : 1.0f;
    return g;
}

void MainWindow::refresh_view_region() {
    const ReconstructionRegion& rg = session_.grade.region;
    const RegionOverlayGate gate = region_overlay_gate();
    if (region_hist_) {
        // The SDR on screen: the learned route's own (aces_sdr_img_) when it renders, else the analytic
        // frame's. 8 Nov 2026: on the learned route the histogram said "Open a shot" with a shot open.
        const SdrImage* sdr = aces_routed() ? aces_sdr_img_.get() : current_frame_ ? &current_frame_->sdr : nullptr;
        if (!rg.enabled || !sdr) {
            region_hist_->clear();
            region_hist_frame_ = nullptr;
        } else if (region_hist_frame_ != sdr || !(region_hist_region_ == rg) || !(region_hist_gate_ == gate)) {
            region_hist_->set(region_histogram(*sdr, rg, 64, gate), ViewParams{}.region_tint, gate.analytic,
                              ViewParams{}.region_shadow_tint);
            region_hist_frame_ = sdr;
            region_hist_region_ = rg;
            region_hist_gate_ = gate;
        }
    }
#ifdef RUDRA_APP_VIEWER
    if (viewer_) {
        ViewParams v = viewer_->view();
        const bool on = session_.show_region && rg.enabled;
        if (v.region_overlay != on || !(v.overlay_region == rg) || !(v.overlay_gate == gate)) {
            v.region_overlay = on;
            v.overlay_region = rg;
            v.overlay_gate = gate;
            viewer_->set_view(v);
        }
    }
#endif
}

void MainWindow::sync_inspector_card() {
    if (!hl_clean_skies_) return;
    if (!batch_) batch_queue();   // 1.5 final: the queue file, once, so the Batch tab counts what waits
    if (auto* rule = findChild<QWidget*>(QStringLiteral("healthRule")))   // the line between two rows, only when both are there
        if (auto* comp = findChild<QWidget*>(QStringLiteral("sourceCompression"))) rule->setVisible(!comp->isHidden());
    const auto& g = session_.grade;
    const bool sw = g.headroom_policy != HeadroomPolicy::Disabled;
    hl_clean_skies_->set_on(g.clean_skies);
    hl_clean_skies_->set_hint(clean_skies_hint());   // 10 Dec 2026: what it does to this shot, not only the switch
    hl_super_whites_->set_on(sw);
    hl_super_whites_->set_hint(sw ? QStringLiteral("on: detail above white kept") : QStringLiteral("off: rebuilt"));
    hl_ai_fill_->set_on(ai_generation_);
    const bool nothing = measure_ && measure_->range && measure_->range->clamped_pixels == 0;
    hl_ai_fill_->set_hint(ai_generation_ ? QStringLiteral("on") : nothing ? QStringLiteral("off \u00b7 nothing to fill") : QStringLiteral("off"));
    if (insp_render_) {   // 1.5 final: "Add to Queue · HDR10 · 1,000 nits": what the shot will become there
        const QString p = deliver_preset();
        QString t = QStringLiteral("Add to Queue");
        if (p == QLatin1String("hdr10")) t += QStringLiteral(" \u00b7 HDR10 \u00b7 %1 nits").arg(QLocale(QLocale::English).toString(deliver_.pq_peak));
        else if (p == QLatin1String("hlg")) t += QStringLiteral(" \u00b7 HLG");
        else if (p == QLatin1String("master")) t += QStringLiteral(" \u00b7 ACES master");
        insp_render_->setText(t);
        insp_render_->setEnabled(!frames_.empty());
        // Deliver has its own Add to Batch in its Render card: one button per page
        if (QWidget* foot = insp_render_->parentWidget()) foot->setVisible(workspace_ != "simple" && shown_tab() != "deliver");
    }
}

QString MainWindow::clean_skies_hint() const {
    // 10 Dec 2026: "on: banding smoothed" was shown on every shot, also where the master does nothing (a 10-bit
    // movie decodes to 16-bit frames; the learned routes): the words now say what the master gets.
    if (!session_.grade.clean_skies) return QStringLiteral("off");
    if (use_model_ || aces_routed()) return QStringLiteral("on: does nothing in the learned route");
    int bits = 0;
    if (source_sizes_) {
        std::lock_guard lock(source_sizes_->mu);
        if (current_ >= 0 && std::size_t(current_) < source_sizes_->bits.size()) bits = source_sizes_->bits[std::size_t(current_)];
        if (!bits) bits = source_sizes_->last_bits;
    }
    if (bits > 8) return QStringLiteral("on: nothing to do, the source is deeper than 8 bits");
    if (bits == 8) return QStringLiteral("on: banding smoothed");
    return QStringLiteral("on");
}

void MainWindow::sync_ui() {
    sync_inspector_card();
    const auto& g = session_.grade;
    mode_seg_->set_on(QString::fromStdString(g.mode));
    // The exposure the frames and masters are composed at (analytic or the package's).
    source_panel_->sync(session_.source_curve(), g.calibration, frame_constants().corpus_ev, g.reference);
    inspect_source();
    {
        const QSignalBlocker b1(strength_), b2(peak_), b3(exposure_), b4(highlight_detail_);
        exposure_->setValue(int(std::lround(g.exposure_ev * 20.0)));
        strength_->setValue(int(std::lround(g.strength * 20.0)));
        highlight_detail_->setValue(int(std::lround(g.highlight_detail * 20.0)));
        peak_->setValue(int(std::lround(session_.peak_ev * 2.0)));
    }
    strength_val_->setText(QString::number(g.strength, 'f', 2));
    highlight_detail_val_->setText(QString::number(g.highlight_detail, 'f', 2));
    // The detail is a stage of the clip fill: nothing without it, or with the model (its own residual fills).
    highlight_detail_->setEnabled(g.clip_fill && !use_model_ && !aces_routed());
    exposure_val_->setText((g.exposure_ev > 0.0 ? QStringLiteral("+") : QString()) + QString::number(g.exposure_ev, 'f', 2));
    peak_val_->setText(QLocale(QLocale::English).toString(qlonglong(std::floor(session_.display_nits() + 0.5))));
    preserve_->set_on(g.preserve);
    preserve_->set_hint(g.preserve ? "do-no-harm" : "raw prediction");
    {   // the reconstruction region (spec rev 2)
        const ReconstructionRegion& rg = g.region;
        if (!rg.enabled && region_pick_armed_) arm_region_pick(false);
        region_hist_->set_range(rg);
        region_on_->set_on(rg.enabled);
        region_on_->set_hint(!rg.enabled ? "off" : rg.band ? "band" : "highlights + shadows");
        region_box_->setVisible(rg.enabled);
        region_show_->set_on(session_.show_region);
        region_show_->set_hint(session_.show_region ? "tinted" : "off");
        refresh_view_region();
        region_kind_->set_on(rg.band ? "band" : "tones");
        for (const auto& rs : region_sliders_) {
            const QSignalBlocker b(rs.slider);
            const double v = double(rg.*(rs.field));
            rs.slider->setValue(int(std::lround(v * rs.scale)));
            rs.value->setText(QString::number(v, 'f', 2));
            rs.row->setVisible(rs.kind == 0 || (rs.kind == 2) == rg.band);
        }
    }
    anchor_->set_on(session_.anchor);
    anchor_->set_hint(session_.anchor ? "conform" : "raw ITM level");
    {
        const QSignalBlocker b(anchor_knee_);
        anchor_knee_->setValue(int(std::lround(session_.anchor_knee * 100.0)));
    }
    anchor_knee_val_->setText(QString::number(session_.anchor_knee, 'f', 2));
    anchor_knee_->setEnabled(session_.anchor);
    carry_chroma_->set_on(session_.carry_chroma);
    carry_chroma_->set_hint(session_.carry_chroma ? "below the clip" : "per-channel");
    {   // RUDRA 1.1: four analytic containers
        const std::string& k = session_.container;
        container_field_->setText(k == "linear"   ? "OpenEXR — linear Rec.2020"
                                  : k == "acescg" ? "OpenEXR — ACEScg"
                                  : k == "rec709" ? "OpenEXR — linear Rec.709"
                                                  : "OpenEXR — ACES 2065-1");
        primaries_field_->setText(k == "linear" ? "Rec.2020" : k == "acescg" ? "AP1 (ACEScg)" : k == "rec709" ? "Rec.709" : "AP0 (ST 2065-4)");
    }
    region_count_->setText(QString::number(g.regions.size()));
    regions_->sync();
    mask_panel_->sync();
    view_mode_->set_on(session_.wipe ? "#wipeBtn" : QString::fromStdString(session_.show));
    // Which side is which while the wipe is up: the original on the left, RUDRA on the right.
    hold_hint_->setText(session_.wipe ? QStringLiteral("Wipe: SDR left | RUDRA right") : QStringLiteral("Hold B for the original SDR"));
    if (auto* ab = findChild<QWidget*>("viewerAbRow")) ab->setVisible(session_.wipe.has_value());   // 1.5 final: A and B with the wipe
    view_layer_->set_on(QString::number(session_.view_layer));
    guide_btn_->setChecked(guides_on_);
    changes_btn_->setChecked(session_.show_changes);
    invented_btn_->setChecked(session_.view_layer == 3);
    sync_viewer_toolbar();
    // Window
    rail_left_->setVisible(session_.rail_left && !picture_only_);
    rail_right_->setVisible(session_.rail_right && !picture_only_);
    if (panels_seg_) panels_seg_->set_on(picture_only_ ? QStringLiteral("picture") : QStringLiteral("panels"));
    // Simple (29 Oct 2026): the scopes show while Check is on, unless the Scopes button says otherwise.
    // 1.5 final (approved mockup p18): on Simple's Look, and with Picture only, they float over the picture.
    const QString shown = shown_tab();
    const bool dock = scopes_wanted();
    scopes_dock_->setVisible(!studio_preview_ && dock && !scopes_float());
    if (preview_scopes_) preview_scopes_->setVisible(studio_preview_ && dock && !scopes_float());
    place_scope_float();
    if (scopes_btn_) scopes_btn_->setChecked(dock);
    i_media_->set_on(session_.rail_left);
    i_inspector_->set_on(session_.rail_right);
    i_scopes_->set_on(dock);
    ws_->set_on(workspace_);
    tabs_->set_on(shown);
    const int page = shown == "grade" ? 1 : shown == "deliver" ? 2 : shown == "check" ? 3 : 0;
    for (int i = 0; i < int(pages_.size()); ++i) pages_[std::size_t(i)]->setVisible(i == page);
    if (body_stack_) body_stack_->setCurrentIndex(shown == "batch" && batch_page_ ? 1 : 0);
    // 1.2.6: the long notes are their cards' tooltips; the one-line ones ("keep") stay in Full
    for (auto* n : notes_) n->setVisible(workspace_ != "simple" && n->property("keep").toBool());
    // Frames (drawFrames)
    const int n = int(frames_.size());
    {
        auto* title = findChild<QLabel*>("shotTitle");
        auto* sub = findChild<QLabel*>("shotSub");
        if (n == 0) {
            title->setText("No shot open");
            sub->setText("Drop or import a video, image or sequence");
        } else {
            title->setText(shot_title());
            QString res;
            if (current_frame_ && current_frame_->header.source_resolution)
                res = QString::fromStdString(*current_frame_->header.source_resolution).replace('x', QChar(0xd7)) +
                      QStringLiteral(" \u00b7 ");
            const double fps = shot_video_ ? shot_video_->fps.value_or(24.0) : 24.0;
            sub->setText(res + QStringLiteral("%1 frame%2 \u00b7 %3 fps \u00b7 Rec.709")
                                   .arg(n)
                                   .arg(n == 1 ? "" : "s")
                                   .arg(QString::number(fps, 'g', 5)));
        }
    }
    shot_count_->setText(QString::number(n));
    frames_empty_->setVisible(n == 0);
    if (auto* dz = findChild<QWidget*>("dropzone")) dz->setVisible(n == 0);   // shell.js: tucked once frames open
    tc_->setText(timecode(n ? current_ : 0, 24.0));
    scrub_->set_position(n > 1 ? double(current_) / double(n - 1) : 0.0);
    for (auto* b : {btn_prev_, btn_play_, btn_next_}) b->setEnabled(n > 1);
    // 1.2.6: the analytic reconstruction needs no model; a first run without one rendered nothing (18 Nov 2026).
    const bool ready = n > 0 && !needs_model();
    btn_master_->setEnabled((ready && pending_reason("master").isEmpty()) || mastering());
    btn_reprocess_->setEnabled(ready);
    btn_reprocess_->setVisible(ready && workspace_ != "simple");   // 1.2.6: offered once there is a frame to reprocess
    if (pixel_scan_ && pixel_scan_->active() && n == 0) close_pixel_scan();   // the shot went: the check with it
    const bool has_view = viewer_stack_->count() > 1 && viewer_stack_->widget(1) != pixel_scan_;   // no viewer in tests
    if (dead_view_ && dead_view_->active() && n == 0) close_dead_pixels();
    if (live_scan_ && live_scan_->active() && n == 0) close_live_scan();
    if (!(pixel_scan_ && pixel_scan_->active()) && !(dead_view_ && dead_view_->active()) && !(live_scan_ && live_scan_->active()))
        viewer_stack_->setCurrentIndex(n > 0 && has_view ? 1 : 0);
    sync_deliver();
    sync_aces_trims();
    sync_simple();
    sync_ai_generation();
}

void MainWindow::keyPressEvent(QKeyEvent* e) {
    if (region_pick_armed_ && e->key()==Qt::Key_Escape) { arm_region_pick(false); return; }
    // 1.5 final (6 Dec 2026): in Picture only, Esc closes the open widgets first (the rail stays).
    if (picture_only_ && e->key() == Qt::Key_Escape && !(e->modifiers() & (Qt::ControlModifier | Qt::AltModifier))) {
        bool any = false;
        for (auto& [id, f] : floats_)
            if (f.open) {
                f.open = false;
                QSettings().setValue(QStringLiteral("pictureWidgets/%1/open").arg(id), false);
                any = true;
            }
        if (any) {
            place_picture_widgets();
            return;
        }
        set_picture_only(false);   // 15 Dec 2026: nothing open, so Esc leaves full screen
        return;
    }
    const bool modified = e->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier);
    const bool shift = e->modifiers() & Qt::ShiftModifier;
    std::string key;
    switch (e->key()) {
        case Qt::Key_Left: key = "ArrowLeft"; break;
        case Qt::Key_Right: key = "ArrowRight"; break;
        case Qt::Key_Escape: key = "Escape"; break;
        case Qt::Key_B: key = "b"; break;
        default: break;
    }
    if (key.empty() || modified) {
        QMainWindow::keyPressEvent(e);
        return;
    }
    session_.key_down(key, shift, false, e->isAutoRepeat());
}

void MainWindow::keyReleaseEvent(QKeyEvent* e) {
    if (e->key() == Qt::Key_B && !e->isAutoRepeat()) session_.key_up("b");
    QMainWindow::keyReleaseEvent(e);
}

void MainWindow::set_workspace(const QString& mode) {
    if (region_pick_armed_) arm_region_pick(false);
    workspace_ = mode == "simple" ? "simple" : "full";
    simple_scopes_.reset();
    sync_ui();
}

void MainWindow::show_tab(const QString& tab) {
    if (region_pick_armed_ && tab!="rec") arm_region_pick(false);
    // 1.2.6: Grade is gone; its Region EV is a fold in Reconstruct, opened when "grade" is asked for.
    if (tab == "grade") {
        if (studio_preview_ && preview_tools_) { preview_tools_->set_on("light"); sync_preview_inspector(); }
        if (auto* f = findChild<QPushButton*>("recRegionEv"); f && !f->isChecked()) f->setChecked(true);
        return show_tab(QStringLiteral("rec"));
    }
    if (tab != tab_) simple_scopes_.reset();
    if (tab == "batch") batch_page();   // made the first time it is shown
    tab_ = tab;
    sync_ui();
}

void MainWindow::show_scopes(const ScopeData& s, std::optional<double> maxcll,
                             const std::vector<std::uint8_t>& vector_rgba) {
    wave_->set_data(s, maxcll);
    if (float_wave_) float_wave_->set_data(s, maxcll);
    hist_->set_data(s, maxcll);
    vector_->set_image(vector_rgba);
}

void MainWindow::clear_scopes() {
    wave_->clear();
    if (float_wave_) float_wave_->clear();
    hist_->clear();
    vector_->clear();
}

void MainWindow::present_frame(SdrImage sdr, Fields fields, FrameScalars scalars, ModelConstants model,
                               FrameHeader header, std::optional<float> own_shadow_weight,
                               [[maybe_unused]] PlaybackHold::PixelStep pixel) {
    present_shared_frame(std::make_shared<const SdrImage>(std::move(sdr)),
                         std::make_shared<const Fields>(std::move(fields)),
                         std::move(scalars), model, std::move(header), own_shadow_weight, pixel);
}

void MainWindow::present_shared_frame(std::shared_ptr<const SdrImage> source, std::shared_ptr<const Fields> inputs,
                                      FrameScalars scalars, ModelConstants model, FrameHeader header,
                                      std::optional<float> own_shadow_weight, [[maybe_unused]] PlaybackHold::PixelStep pixel) {
    auto cur = std::make_shared<Current>(std::move(source), std::move(inputs));
    cur->baseline_source = session_.source_curve();
    cur->baseline_calibration = session_.grade.calibration;
    cur->baseline_reference = session_.grade.reference;
    // Not while playing: the UI thread has a frame's time, and the measure
    // builds the baseline on its own thread when this one is missing.
    if (!play_.isActive())
        cur->baseline = std::make_shared<const NetworkLinearImage>(corrected_baseline(
            cur->sdr, model.corpus_ev, baseline_curve_params(scalars, session_.composite_params(), model.corpus_ev),
            shoulder_hue_keep_of(session_.composite_params())));
    cur->scalars = std::move(scalars);
    cur->model = model;
#ifdef RUDRA_APP_VIEWER
    if (viewer_) {
        ViewerHold hold;
        hold.on = pixel.on;
        hold.strength = pixel.strength;
        hold.reset = pixel.reset;
        hold.frame = current_;
        if (play_.isActive() && frame_proxy_ && play_fps() > 30) {
            // The viewer and stats worker can safely retain the same immutable
            // input planes through presentation, pause and comparison.
            ViewerFrame proxy{{}, {}, cur->scalars, model, hold, true, true};
            proxy.shared_sdr = cur->source;
            proxy.shared_fields = cur->inputs;
            viewer_->set_frame(std::move(proxy));
        } else {
            viewer_->set_frame({cur->sdr, cur->fields, cur->scalars, model, hold, false, play_.isActive()});
        }
        viewer_->set_composite(session_.composite_params());
    }
#endif
    // 6 Nov 2026: the AI fill stays on the viewer on this route too (a new frame replaced it).
    const bool filled = apply_fill_view(/*quiet=*/true);
    (void)filled;
    refl_shown_ = false;   // 1.5: a new frame replaced any reflection preview
    ++refl_gen_;           // 7 Dec 2026 (review row 56): and one still being worked out is for the old frame
    cur->header = std::move(header);
    cur->index = current_;
    frame_ready_ok_ = true;
    cur->own_shadow_weight = own_shadow_weight.value_or(cur->scalars.shadow_weight);
    cur->hold_shot = play_hold_.shot();
    if (!current_frame_ || current_frame_->index + 1 != cur->index || current_frame_->hold_shot != cur->hold_shot) {
        ++scope_epoch_;
        last_scope_index_ = -1;
    }
    current_frame_ = std::move(cur);
    apply_reflection_view();   // 1.5: the frame through Reflection when it changes anything
    // Disabled reflection controls have no frame-dependent keys or outline.
    if (!play_.isActive() || !frame_proxy_ || session_.grade.reflection.enabled || play_shown_ <= 1)
        sync_reflection_card();
    if (ai_generation_ || !play_.isActive() || !frame_proxy_ || play_shown_ % 6 == 1)
        sync_ai_frame_info();
    note_frame_in_strip(current_);
    live_scopes_.reset();
#ifdef RUDRA_APP_VIEWER
    static const bool gpu_scopes = qEnvironmentVariableIntValue("RUDRA_GPU_SCOPES") == 1;
    if (gpu_scopes && viewer_ && play_.isActive() && scopes_wanted() && !refl_shown_) {
        QPointer<MainWindow> self(this);
        const int index = current_frame_->index, epoch = scope_epoch_;
        viewer_->request_scopes([self, index, epoch](ScopeData data, auto image, ViewerParade) {
            if (!self || !self->current_frame_ || !self->play_.isActive() || epoch != self->scope_epoch_ ||
                !self->scopes_wanted() || self->aces_routed() || self->headroom_routed() || self->refl_shown_) return;
            const int lag = self->current_frame_->index - index;
            if (lag < 0 || lag > 2 || index <= self->last_scope_index_) return;
            self->last_scope_index_ = index;
            self->scope_lag_max_ = std::max(self->scope_lag_max_, lag);
            self->live_scopes_ = std::move(data);
            ++self->live_scope_updates_;
            // Do not carry a different frame's MaxCLL marker onto this waveform.
            const auto& s = *self->live_scopes_;
            self->wave_->set_data(s, std::nullopt);
            if (self->float_wave_) self->float_wave_->set_data(s, std::nullopt);
            self->hist_->set_data(s, std::nullopt);
            self->vector_->set_image(image);
        }, true);
    }
    // Present before deciding whether CPU scope binning is needed. D3D12
    // retires readbacks at beginFrame. Checking first saw a healthy two-frame
    // stream as three frames late and rebuilt its scopes on the CPU.
    if (viewer_ && play_.isActive() && feeder_slot_->analytic_proxy) viewer_->submit_playback_frame();
#endif
    run_stats();   // adopt(): computeStats at once for a new frame
    maybe_auto_clean_compression();   // 1.5: the shot's size is known now
    maybe_show_clean_compare();       // 1.5 final: a clean asked from the pixel check shows before and after
    maybe_find_dead_pixels();         // 1.5 final: the dead pixel finder, once a shot (deadPixels/watch)
    if (!play_.isActive() || !shot_video_ || play_shown_ % 6 == 1) sync_dead_pixel_status();
    if (source_panel_ && source_panel_->curve_strip_open() && !play_.isActive())
        refresh_curve_strip(source_panel_->curve_strip_ev());   // 1.5 row 45: the strip follows the frame
}

void MainWindow::refresh_curve_strip(double ev) {
    if (!source_panel_) return;
    const auto cur = current_frame_;
    if (!cur || cur->sdr.height() <= 0 || cur->sdr.width() <= 0) {
        source_panel_->set_curve_strip({});
        return;
    }
    // A thumbnail of the frame (about 192 pixels across) through each curve: a few milliseconds a curve.
    const std::vector<SourceCurve> curves(all_source_curves().begin(), all_source_curves().end());
    const SdrImage small = curve_strip_thumbnail(cur->sdr);
    source_panel_->set_curve_strip(
        curve_strip(small, cur->scalars, cur->model.corpus_ev, session_.composite_params(), curves, ev));
}

void MainWindow::schedule_stats() {
    if (current_frame_ || (headroom_routed() && headroom_shown_) || (aces_routed() && aces_model_img_)) stats_timer_.start();
}

void MainWindow::run_stats() {
    if (aces_routed()) {
        // The learned ACES 2.0 frame's readouts and scopes (28 Oct 2026): the
        // master and the plain ACES inverse in the viewer's convention, measured
        // as the headroom route's are (no network mask on this path).
        if (!aces_model_img_ || !aces_base_img_) return;
        if (stats_running_) {
            stats_again_ = true;
            return;
        }
        stats_running_ = true;
        const int gen = ++stats_gen_;
        auto model = aces_model_img_, baseline = aces_base_img_;
        auto sdr = aces_sdr_img_;   // view revision 6: the range readout
        const int index = aces_shown_;
        QPointer<MainWindow> self(this);
        if (stats_worker_.joinable()) stats_worker_.join();
        stats_worker_ = std::thread([self, model, baseline, sdr, gen, index] {
            auto m = std::make_shared<const FrameMeasure>(measure_headroom(*model, *baseline, sdr.get()));
            QMetaObject::invokeMethod(qApp, [self, m, gen, index] {
                if (!self) return;
                self->stats_running_ = false;
                if (gen == self->stats_gen_ && self->aces_routed() && self->aces_shown_ == index)
                    self->apply_measure(m, -1, -1);
                if (self->stats_again_) {
                    self->stats_again_ = false;
                    self->run_stats();
                }
            });
        });
        return;
    }
    if (headroom_routed()) {
        // E2: the headroom frame's own readouts and scopes, off the UI thread.
        if (!headroom_shown_) return;
        if (stats_running_) {
            stats_again_ = true;
            return;
        }
        stats_running_ = true;
        const int gen = ++stats_gen_;
        auto model = headroom_shown_->model, baseline = headroom_shown_->baseline;
        const int index = headroom_shown_->index;
        QPointer<MainWindow> self(this);
        if (stats_worker_.joinable()) stats_worker_.join();
        stats_worker_ = std::thread([self, model, baseline, gen, index] {
            auto m = std::make_shared<const FrameMeasure>(measure_headroom(*model, *baseline));
            QMetaObject::invokeMethod(qApp, [self, m, gen, index] {
                if (!self) return;
                self->stats_running_ = false;
                if (gen == self->stats_gen_ && self->headroom_routed() && self->headroom_shown_ &&
                    self->headroom_shown_->index == index)
                    self->apply_measure(m, -1, -1);
                if (self->stats_again_) {
                    self->stats_again_ = false;
                    self->run_stats();
                }
            });
        });
        return;
    }
    if (!current_frame_) return;
    if (stats_running_) {   // the page's statsPending: once more when this one is done
        stats_again_ = true;
        return;
    }
    stats_running_ = true;
    const int gen = ++stats_gen_;
    auto frame = current_frame_;
    const CompositeParams params = session_.composite_params();
    QPointer<MainWindow> self(this);
    // Joined, not detached: a detached measurement outlived its window and, at
    // exit, the libraries it uses (a destroyed mutex aborts on macOS).
    if (stats_worker_.joinable()) stats_worker_.join();   // done: stats_running_ was cleared after it posted
    // The cached baseline is the one of the source it was built with; after a
    // source change the measure rebuilds it from the params (3.1).
    const NetworkLinearImage* cached = frame->baseline_source == params.source &&
                                               frame->baseline_calibration == params.calibration &&
                                               frame->baseline_reference == params.reference
                                           ? frame->baseline.get() : nullptr;
    const double knee = session_.anchor_knee;
    // Skip duplicate binning only after a successful readback. Fall back
    // automatically when the stream stalls or a new shot begins.
    const bool cpu_scopes = !play_.isActive() || !scopes_wanted() || refl_shown_ ||
        last_scope_index_ < 0 || frame->index < last_scope_index_ || frame->index - last_scope_index_ > 2;
    stats_worker_ = std::thread([self, frame, params, gen, cached, knee, cpu_scopes] {
        auto m = std::make_shared<const FrameMeasure>(
            measure_frame(frame->sdr, frame->fields, frame->scalars, frame->model, params, cached, knee, cpu_scopes));
        const int index = frame->index, shot = frame->hold_shot;
        QMetaObject::invokeMethod(qApp, [self, m, gen, index, shot] {
            if (!self) return;
            self->stats_running_ = false;
            if (gen == self->stats_gen_) self->apply_measure(m, index, shot);
            if (self->stats_again_) {
                self->stats_again_ = false;
                self->run_stats();
            }
        });
    });
}

void MainWindow::measure_now() {
    if (headroom_routed()) {
        if (!headroom_shown_) return;
        ++stats_gen_;
        apply_measure(std::make_shared<const FrameMeasure>(measure_headroom(*headroom_shown_->model, *headroom_shown_->baseline)));
        return;
    }
    if (!current_frame_) return;
    const auto& f = *current_frame_;
    ++stats_gen_;   // anything in flight is now stale
    const CompositeParams params = session_.composite_params();
    apply_measure(std::make_shared<const FrameMeasure>(measure_frame(
        f.sdr, f.fields, f.scalars, f.model, params,
        f.baseline_source == params.source && f.baseline_calibration == params.calibration &&
                f.baseline_reference == params.reference
            ? f.baseline.get() : nullptr,
        session_.anchor_knee)), play_.isActive() ? f.index : -1, f.hold_shot);
}

void MainWindow::fill_rows(QWidget* ms, const std::vector<MetricRow>& rows) {
    auto* v = ms->layout();
    while (QLayoutItem* it = v->takeAt(0)) {
        delete it->widget();
        delete it;
    }
    for (const auto& r : rows) {
        auto* row = new QWidget(ms);
        row->setProperty("role", "ro");
        auto* h = new QHBoxLayout(row);
        h->setContentsMargins(0, 2, 0, 2);
        h->setSpacing(3);
        auto* k = new QLabel(QString::fromStdString(r.k), row);
        k->setProperty("role", "key");
        auto* val = new QLabel(QString::fromStdString(r.v), row);
        val->setProperty("role", "value");
        if (r.warn) val->setProperty("state", "warn");
        val->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        auto* u = new QLabel(QString::fromStdString(r.u), row);
        u->setProperty("role", "unit");
        h->addWidget(k);
        h->addStretch(1);
        h->addWidget(val);
        h->addWidget(u);
        v->addWidget(row);
    }
}

void MainWindow::apply_measure(std::shared_ptr<const FrameMeasure> m, int index, int hold_shot) {
    measure_ = std::move(m);
    const auto& f = *measure_;
    // Playing: the anchor's hold held across the shot, as the export holds it.
    shown_hold_ = index >= 0 && play_.isActive() ? play_hold_.anchor(index, f.anchor_hold, hold_shot) : f.anchor_hold;
#ifdef RUDRA_APP_VIEWER
    if (viewer_ && session_.anchor) {
        auto v = viewer_->view();
        if (v.anchor_hold != shown_hold_ || v.anchor_knee != f.anchor_knee) {
            v.anchor = true;
            v.anchor_knee = f.anchor_knee;
            v.anchor_hold = shown_hold_;
            viewer_->set_view(v);
        }
    }
#endif
    // Text panels follow the status line on high-rate proxies. Keep the
    // per-frame scopes, anchor, clip bar and timeline measurements live.
    const bool refresh_text = !play_.isActive() || !feeder_slot_->analytic_proxy ||
                              play_fps() <= 30 || play_shown_ % 6 == 1;
    if (refresh_text) {
        const MetricsText t = metrics_text(f.frame_metrics(), current_frame_ ? std::optional(current_frame_->header)
                                                                              : std::nullopt,
                                           f.coverage.clipped_pct);
        fill_rows(findChild<QWidget*>("measA"), t.a);
        fill_rows(findChild<QWidget*>("measB"), t.b);
        if (auto* sum = findChild<QLabel*>("frameSummary")) {   // 1.2.6: the folded card's one line
            QStringList parts;
            for (const auto* rows : {&t.a, &t.b})
                for (const auto& r : *rows)
                    if (r.k == "MaxCLL" || r.k == "Above diffuse white" || r.k == "Clipped in source")
                        parts << QString::fromStdString(r.k + " " + r.v + (r.u.empty() ? "" : " " + r.u));
            sum->setText(parts.isEmpty() ? QStringLiteral("\u2014") : parts.join(QStringLiteral(" \u00b7 ")));
        }
        sync_check_summary();
        findChild<QLabel*>("statusMask")->setText(QString::fromStdString(t.status_mask));
        findChild<QLabel*>("statusTime")->setText(QString::fromStdString(t.status_time));
        src_info_full_ = QString::fromStdString(t.src_info);
        show_src_info();
    }
    // The headroom path has no SDR clip measure: no clip bar or lane rather than a false 0 %.
    if (headroom_routed()) {
        clip_bar_->hide();
    } else {
        clip_bar_->set(f.coverage.clipped_pct, f.coverage.highlight_pct);
        clip_bar_->show();
    }
    const bool live = live_scopes_ && play_.isActive() && current_frame_;
    if (!live && !f.measured.scopes.histogram.empty()) {
        show_scopes(f.measured.scopes, f.measured.metrics.maxcll, f.vector_rgba);
    } else if (live && index == last_scope_index_) {
        wave_->set_data(*live_scopes_, f.measured.metrics.maxcll);
        if (float_wave_) float_wave_->set_data(*live_scopes_, f.measured.metrics.maxcll);
    }
    // The clipping lane: gold where the SDR clipped, violet where the network
    // found crushed shadows (its shadow mask over 1 % of the frame).
    if (!frames_.empty() && !headroom_routed()) {
        const auto lane = f.coverage.clipped_pct > 0.01 ? ScrubBar::Lane::Highlights
                          : f.coverage.shadow_pct > 1.0 ? ScrubBar::Lane::Shadows
                                                        : ScrubBar::Lane::None;
        const int measured_index = index >= 0 ? index : current_;
        scrub_->set_lane(measured_index, lane);
        scrub_->set_measure(measured_index, f.coverage.clipped_pct, f.coverage.shadow_pct);   // 1.5: the timeline's graph
        if (refresh_text) {
            int hi = 0, sh = 0;
            for (int i = 0; i < scrub_->count(); ++i) {
                hi += scrub_->lane(i) == ScrubBar::Lane::Highlights;
                sh += scrub_->lane(i) == ScrubBar::Lane::Shadows;
            }
            findChild<QLabel*>("colHighlights")->setText(QString::number(hi));
            findChild<QLabel*>("colShadows")->setText(QString::number(sh));
        }
        // 1.2.6: the Media panel's smart bins, and the clip's size and length
        if (library_)
            if (MediaClip* c = library_->find(current_media_path())) {
                const bool was_clipped = c->clipped, was_crushed = c->crushed;
                const QString was_info = c->info, was_length = c->length;
                c->clipped = c->clipped || f.coverage.clipped_pct > 0.01;
                c->crushed = c->crushed || f.coverage.shadow_pct > 1.0;
                QString res;
                if (current_frame_ && current_frame_->header.source_resolution)
                    res = QString::fromStdString(*current_frame_->header.source_resolution).replace('x', QChar(0xd7));
                const bool many = shot_kind_ != "files" && frames_.size() > 1;
                // 1.5: the size on the card's line, the length on its picture (a movie's time, from the scan, stays)
                c->info = res.isEmpty() ? c->info : res;
                if (many && (c->length.isEmpty() || c->length.endsWith(QLatin1String(" f"))))
                    c->length = QStringLiteral("%1 f").arg(frames_.size());
                if (c->clipped != was_clipped || c->crushed != was_crushed || c->info != was_info || c->length != was_length) {
                    save_library();
                    if (media_panel_) media_panel_->refresh();
                }
            }
    }
    if (refresh_text) {
        update_pipe();
        update_compare();
        update_badges();
        refresh_enabled();
    }
}

void MainWindow::update_compare() {
    if (!measure_) {
        compare_bar_->hide();
        if (pill_wipe_) pill_wipe_->setToolTip(tr("Compare with a wipe"));
        compare_line_->setText(" ");
        compare_fit_->hide();
        return;
    }
    // The SDR view exposes to the view peak; an HDR swapchain clips at the panel.
    double panel = std::numeric_limits<double>::infinity();
#ifdef RUDRA_APP_VIEWER
    if (viewer_ && viewer_->view().target.path != OutputPath::SdrPqSimulation) panel = viewer_->view().target.peak_nits;
#endif
    CompareText t = compare_text(measure_->compare, session_.display_nits(), panel, peak_->minimum() / 2.0,
                                 peak_->maximum() / 2.0);
    if (session_.view_layer == 3) {   // the Invented layer: the line is its legend
        t = CompareText{};
        t.line = support_text(measure_->support);
    }
    compare_line_->setText(QString::fromStdString(t.line));
    const char* state = t.warn ? "warn" : "";
    if (compare_line_->property("state").toString() != state) {
        compare_line_->setProperty("state", state);
        compare_line_->style()->unpolish(compare_line_);
        compare_line_->style()->polish(compare_line_);
    }
    compare_fit_ev_ = t.fit_peak_ev;
    compare_fit_->setText(QString::fromStdString(t.fit_label));
    compare_fit_->setVisible(t.fit_shown);
    if (pill_wipe_) pill_wipe_->setToolTip(compare_line_->text());
    compare_line_->setVisible(session_.view_layer == 3);
    compare_bar_->setVisible(!picture_only_ && workspace_ != "simple" && (t.fit_shown || session_.view_layer == 3));
}

void MainWindow::update_pipe() {
    std::optional<double> maxcll;
    if (measure_) maxcll = measure_->measured.metrics.maxcll;
    const PipeText t = pipe_text(session_.container, session_.display_nits(), maxcll,
                                 current_frame_ ? std::optional(current_frame_->header) : std::nullopt);
    QString in = QString::fromStdString(t.in);
    // What the input is read as (28 Oct 2026 review): the learned model's contract, or the source curve.
    if (aces_routed()) {
        in.replace(QStringLiteral("sRGB · Rec.709"),
                   aces_source_display_ == "srgb"      ? QStringLiteral("sRGB display → BT.1886 · ACES 2.0 SDR 100")
                   : aces_source_display_ == "gamma22" ? QStringLiteral("gamma 2.2 → BT.1886 · ACES 2.0 SDR 100")
                                                       : QStringLiteral("Rec.709 · BT.1886 2.4 · ACES 2.0 SDR 100"));
    } else {
        const auto id = source_curve_label(session_.source_curve());
        in.replace(QStringLiteral("sRGB · Rec.709"), QStringLiteral("Rec.709 · ") + QString::fromUtf8(id.data(), qsizetype(id.size())));
    }
    findChild<QLabel*>("pipeIn")->setText(in);
    findChild<QLabel*>("pipeWorking")->setText(QString::fromStdString(t.working));
    view_transform_->setText(QString::fromStdString(t.view));
    if (auto* ds = findChild<QLabel*>("pipeDisplay")) {   // RUDRA 1.1: the signal on the glass
        DisplayTarget target = DisplayTarget::sdr();
#ifdef RUDRA_APP_VIEWER
        if (viewer_) target = viewer_->view().target;
#endif
        ds->setText(QString::fromStdString(display_signal_text(target, session_.display_nits())));
    }
    findChild<QLabel*>("pipeMaster")->setText(QString::fromStdString(t.master).replace("EXR, half", "EXR, float32"));
    if (const QString pipe = deliver_pipe_label(deliver_effective(), deliver_aces()); !pipe.isEmpty())
        findChild<QLabel*>("pipeMaster")->setText(pipe);   // the Deliver tab's learned master or movie
    auto* warn = findChild<QLabel*>("pipeWarn");
    warn->setText(QString::fromStdString(t.warn));
    warn->setVisible(t.warn_shown);
}

void MainWindow::probe_pixel(std::optional<std::pair<double, double>> px, QPoint global) {
    std::optional<ProbeInput> p;
    if (px && measure_) p = measure_->probe_at(px->first, px->second);
    const ProbePanelText t = probe_panel(p);
    // 1.2.6: the Probe card is there while Probe is on or a pixel is being read (Alt over the picture)
    if (auto* card = findChild<QWidget*>("probePanelWrap"))
        card->setVisible(workspace_ != "simple" && (probe_on_ || p.has_value()));
    auto set = [this](const char* id, const std::string& text, const char* state) {
        auto* l = findChild<QLabel*>(id);
        l->setText(QString::fromStdString(text));
        if (l->property("state").toString() != state) {
            l->setProperty("state", state);
            l->style()->unpolish(l);
            l->style()->polish(l);
        }
    };
    set("probeXY", t.xy, "");
    set("probeNits", t.nits, t.idle ? "idle" : "");
    findChild<QLabel*>("probeNitsUnit")->setVisible(!t.idle);
    set("probeDelta", t.delta, t.delta_class.find("idle") != std::string::npos ? "idle" : "");
    set("probeSrc", t.src, t.src_class.c_str());
    set("probeBase", t.base, "");
    set("probeModel", t.model, t.model_class.c_str());
    set("probeMask", t.mask, "");
    // The floating box.
    if (!p) {
        probe_box_->hide();
        return;
    }
    auto* grid = static_cast<QGridLayout*>(probe_box_->layout());
    while (QLayoutItem* it = grid->takeAt(0)) {
        delete it->widget();
        delete it;
    }
    int r = 0;
    for (const auto& row : rudra::probe_box(*p)) {
        auto* k = new QLabel(QString::fromStdString(row.k), probe_box_);
        k->setProperty("role", "key");
        auto* v = new QLabel(QString::fromStdString(row.v), probe_box_);
        v->setProperty("role", "value");
        if (!row.cls.empty()) v->setProperty("state", QString::fromStdString(row.cls));
        grid->addWidget(k, r, 0);
        grid->addWidget(v, r, 1);
        ++r;
    }
    // View revision 6: the original's codes, which are clamped, and how far
    // the result goes over the SDR white here.
    {
        std::optional<std::array<int, 3>> codes = p->sdr;
        if (!codes && aces_routed() && aces_sdr_img_ && p->x < aces_sdr_img_->width() && p->y < aces_sdr_img_->height()) {
            std::array<int, 3> c{};
            for (int k = 0; k < 3; ++k) c[std::size_t(k)] = int(std::lround(aces_sdr_img_->buffer().at(k, p->y, p->x) * 255.0f));
            codes = c;
        }
        auto add = [&](const QString& k, const QString& val, const char* state) {
            auto* kl = new QLabel(k, probe_box_);
            kl->setProperty("role", "key");
            auto* vl = new QLabel(val, probe_box_);
            vl->setProperty("role", "value");
            if (*state) vl->setProperty("state", state);
            grid->addWidget(kl, r, 0);
            grid->addWidget(vl, r, 1);
            ++r;
        };
        if (codes) {
            QString clamped;
            const char* names[3] = {"R", "G", "B"};
            for (int k = 0; k < 3; ++k)
                if ((*codes)[std::size_t(k)] >= 254) clamped += (clamped.isEmpty() ? "" : " ") + QString(names[k]);
            const bool crushed = std::max({(*codes)[0], (*codes)[1], (*codes)[2]}) <= 1;
            add("Original", QStringLiteral("%1 %2 %3").arg((*codes)[0]).arg((*codes)[1]).arg((*codes)[2]), "");
            add("Clamped", clamped.isEmpty() ? (crushed ? QStringLiteral("crushed") : QStringLiteral("no")) : clamped,
                clamped.isEmpty() && !crushed ? "" : "warn");
        }
        const NetworkLinearImage* shown = aces_routed() ? aces_model_img_.get() : (measure_ ? &measure_->model : nullptr);
        if (shown && p->x < shown->width() && p->y < shown->height()) {
            const auto& b = shown->buffer();
            const double mx = std::max({b.at(0, p->y, p->x), b.at(1, p->y, p->x), b.at(2, p->y, p->x)}) * 10000.0;
            add("Over SDR white", mx > 0.0 ? QString::number(std::log2(mx / 203.0), 'f', 2) + QStringLiteral(" st")
                                           : QStringLiteral("black"), "");
            // Revision 7: the working space's values, the OCIO view's codes, the checks.
            const float px3[3] = {b.at(0, p->y, p->x), b.at(1, p->y, p->x), b.at(2, p->y, p->x)};
            for (const auto& row : colour_probe_rows(px3)) add(row[0], row[1], row[2].isEmpty() ? "" : "warn");
        }
    }
    probe_box_->adjustSize();
    // showProbe's placing: 16 px right of and below the cursor, flipped to the
    // other side at the viewer's edges, at least 4 px in.
    QWidget* area = viewer_stack_;
    const QPoint origin = area->mapToGlobal(QPoint(0, 0));
    const int bw = std::max(196, probe_box_->width()), bh = probe_box_->height();
    int lx = global.x() - origin.x() + 16, ly = global.y() - origin.y() + 16;
    if (lx + bw > area->width()) lx = global.x() - origin.x() - bw - 16;
    if (ly + bh > area->height()) ly = global.y() - origin.y() - bh - 16;
    probe_box_->move(origin + QPoint(std::max(4, lx), std::max(4, ly)));
    probe_box_->show();
}

MasterRequest MainWindow::master_request() const {
    // The settings of the moment: params(), the Deliver checks, the container.
    MasterRequest q;
    q.analytic = !use_model_;
    q.checkpoint = use_model_ && manifest_ ? manifest_->name : std::string();
    q.checkpoint_sha256 = use_model_ && manifest_ ? manifest_->source_sha256 : std::string();
    q.clip_fill = session_.grade.clip_fill;
    q.clip_peaks = session_.grade.clip_peaks;
    q.highlight_detail = session_.grade.highlight_detail;
    q.lossy_source = source_is_lossy();   // the same fill the viewer shows (1.2.6)
    q.clean_skies = session_.grade.clean_skies;   // 1.5 Step 15
    q.preserve_outside = session_.grade.preserve;
    q.recovery_mode = session_.grade.mode;
    q.strength = session_.grade.strength;
    q.region = session_.grade.region;   // spec rev 2
    q.exposure_ev = session_.grade.exposure_ev;
    for (const auto& r : session_.grade.regions) q.regions.push_back({r.label, r.low_nits, r.high_nits, r.ev});
    q.anchor = session_.anchor;
    q.anchor_knee = session_.anchor_knee;
    q.carry_chroma = session_.carry_chroma;
    q.container = session_.container;
    q.exr_half = false;  // Grading masters retain float32 precision and range.
    // 1.2.6 (checklist item 8): lossless ZIP for ACEScg and linear; 1.3: Deliver's EXR compression (ZIP, ZIPS or
    // none); 1.3.2: every OpenEXR compression, ACES 2065-1 included (deliver/exr.hpp).
    {
        const rudra::ExrCompression ec =
            rudra::parse_exr_compression(deliver_.exr_compression.toStdString()).value_or(rudra::ExrCompression::Zip);
        q.exr_zip = ec == rudra::ExrCompression::Zip || ec == rudra::ExrCompression::Zips;
        q.exr_zip_lines = ec == rudra::ExrCompression::Zips ? 1 : 16;
        q.exr_compression = q.exr_zip || ec == rudra::ExrCompression::None ? std::string() : rudra::exr_compression_id(ec);
    }
    q.source_curve = session_.grade.source;
    q.own_codes = session_.own_codes();   // 24 Nov 2026: the app's frames are the source's own codes
    q.calibration = session_.calibration_points();
    q.reference = session_.grade.reference;
    q.masks = session_.composite_params().masks;
    {   // 5 Dec 2026: the shot's dead pixel fix travels with the request: the movie export and Batch decode the source
        // themselves, and brought the fixed pixels back.
        std::lock_guard lock(dead_fix_->mu);
        q.dead_pixels = dead_fix_->pixels;
        q.dead_pixels_width = dead_fix_->w, q.dead_pixels_height = dead_fix_->h;
    }
    return with_reflection(std::move(q));   // 1.5 (5 Dec 2026): Reflection in the drawn window
}

const SdrImage* MainWindow::frame_sdr() const { return current_frame_ ? &current_frame_->sdr : nullptr; }

PrepareMasterFrame MainWindow::master_prepare(std::vector<std::filesystem::path> sources, const MasterRequest& q) const {
#ifdef RUDRA_HAVE_STILL_DECODE
    return [sources = std::move(sources), backend = use_model_ ? backend_.get() : nullptr, mu = backend_mutex_,
            q, exr = exr_input_](std::size_t i) -> Result<MasterFrame> {
        auto file = ensure_frame_file(sources[i]);
        if (!file) return file.error();
        auto d = decode_sdr_file(*file, exr);
        if (!d) return d.error();
        apply_dead_pixel_fix(d->rgb.buffer(), q);   // 1.5 final: the dead pixel fix goes into the master (5 Dec: the request's)
        if (!backend) {   // the analytic reconstruction: no network, the clip fill unless it is off
            SdrImage sdr = clean_skies_frame(d->rgb, q, d->bits);   // Step 15 (1.5): an 8-bit still, debanded
            Fields fields = analytic_fields_for(sdr, q);
            return MasterFrame{std::move(sdr), d->bits, std::move(fields), FrameScalars{}, *file, false,
                               primaries_id(d->colour.primaries), std::move(d->alpha)};
        }
        std::lock_guard lock(*mu);
        auto fr = infer_frame(*backend, d->rgb, TileConfig{0, 0});   // full resolution, untiled
        if (!fr) return fr.error();
        return MasterFrame{std::move(d->rgb), d->bits, std::move(fr->fields), std::move(fr->scalars), *file, fr->tiled,
                           primaries_id(d->colour.primaries), std::move(d->alpha)};
    };
#else
    (void)sources;
    (void)q;
    return {};
#endif
}

void MainWindow::master(PrepareMasterFrame prepare, std::size_t count) {
    auto* status = findChild<QLabel*>("renderStatus");
    auto say = [status](const QString& t) {
        status->setText(t);
        status->setVisible(!t.isEmpty());
    };
    const bool injected = bool(prepare);
    // 1.5: Keep super-whites writes its own EXR still or frames (export_headroom_frames), not this path's.
    if (!injected && session_.grade.headroom_policy != HeadroomPolicy::Disabled) {
        (void)start_headroom_export(findChild<QComboBox*>("renderMode")->currentData().toString() == "sequence"
                                        ? QStringLiteral("exr")
                                        : QStringLiteral("exr-still"));
        return;
    }
    if (refuse_headroom_export(QStringLiteral("Master EXR"))) return;
    if (!injected && (needs_model() || frames_.empty())) return;   // !state.live || !current()
    if (mastering()) return;                                    // state.busy
    auto* dir = findChild<QLineEdit*>("renderDir");
    const bool to_movie = !injected && frames_movie_.has_value();   // export_frames_to_movie's frames
    const QString folder = to_movie ? from_path(frames_movie_->frames_dir) : dir->text().trimmed();
    if (folder.isEmpty()) {
        say("Choose a render folder first.");
        dir->setFocus();
        return;
    }
    const bool sequence = to_movie || findChild<QComboBox*>("renderMode")->currentData().toString() == "sequence";
    std::vector<std::filesystem::path> sources;
    // 1.5: a sequence takes in to out when Deliver's Frames says so; the numbers stay the shot's own
    const auto [range_a, range_b] = deliver_range();
    const bool ranged = !injected && sequence && deliver_ranged();
    if (!injected)
        sources = !sequence ? std::vector<std::filesystem::path>{frames_[std::size_t(current_)]}
                  : ranged  ? std::vector<std::filesystem::path>(frames_.begin() + range_a, frames_.begin() + range_b + 1)
                            : frames_;
    const std::size_t n = injected ? (sequence ? count : 1) : sources.size();
    RenderPlan plan;
    plan.render_dir = folder.toStdString();
    plan.render_name = to_movie ? frames_movie_->name : findChild<QLineEdit*>("renderName")->text().trimmed().toStdString();
    // RUDRA 1.1: the AI fill after an analytic render picks this render's frames in the folder.
    analytic_fill_glob_ = to_movie ? QString()
                                   : QString::fromStdString(plan.render_name) +
                                         (sequence ? QStringLiteral(".[0-9][0-9][0-9][0-9][0-9][0-9].exr") : QStringLiteral(".exr"));
    plan.render_count = int(n);
    plan.frame_start = to_movie ? 0 : findChild<QSpinBox*>("renderStart")->value() + (ranged ? range_a : 0);
    plan.sequence = sequence;
    auto targets = master_targets(plan);
    if (targets) last_master_targets_ = *targets;   // 1.2.6: the QC report reads their sidecars
    if (!targets) {
        say(QStringLiteral("Stopped after 0 / %1: %2").arg(n).arg(QString::fromStdString(targets.error().message)));
        log("Render stopped: " + QString::fromStdString(targets.error().message));
        return;
    }
    log("Render destination: " + from_path(targets->front()) +
        (targets->size() > 1 ? " \u2026 " + from_path(targets->back()) : QString()));

    MasterRequest q = master_request();
    if (to_movie) q.container = "linear";   // Rec.2020 scene linear, what deliver reads
    q.reflection.fill_mask = q.reflection.full_removal && !to_movie && deliver_effective().ai_fill;
    q.mattes = deliver_effective().mattes;   // RUDRA 1.1: the masters' mattes
    if (to_movie && q.mattes) {   // a movie: per frame, in <name>_mattes beside its frames folder (frames only there)
        q.mattes_dir = frames_movie_->frames_dir.parent_path() / (frames_movie_->name + "_mattes");
        std::error_code mec;
        if (std::filesystem::exists(q.mattes_dir, mec) && !std::filesystem::is_empty(q.mattes_dir, mec)) {
            const QString t = from_path(q.mattes_dir.filename()) + " already holds mattes; move it or pick another name";
            say("Stopped: " + t);
            log("Render stopped: " + t);
            frames_movie_.reset();
            return;
        }
    }
    q.brackets = !to_movie && deliver_effective().brackets;   // RUDRA 1.1: -2 / 0 / +2 EV and the export check
    q.output_size = deliver_effective().size.toStdString();   // 1.3: Output size
    const ModelConstants model = frame_constants();
    if (!prepare) {
        prepare = master_prepare(sources, q);
        if (!prepare) {
            say("This build has no still decode (RUDRA_WITH_OPENCV=OFF).");
            return;
        }
    }
    halt_playback();   // stopPlay()
    btn_master_->setText("Rendering\u2026");
    btn_master_->setToolTip("Click to stop after the frame being written");
    QPointer<MainWindow> self(this);
    // The QC report's context: this render's own request and what is on screen as it starts.
    fill_render_revision_ = shot_revision_;
    render_with_fill_ = deliver_effective().ai_fill;   // 1.2.8: the fill is decided at the start
    render_qc_context_ = qc_context_now(QStringLiteral("Analytic reconstruction"),
                                        QJsonDocument::fromJson(QByteArray::fromStdString(master_request_json(q))).object());
    master_job_ = std::make_unique<MasterJob>(model, q, *targets, std::move(prepare));
    // 7 Dec 2026 (review row 55): each frame's grain seed is its frame number in the shot (a still: the frame on screen)
    master_job_->set_reflection_seed_from(std::uint32_t(injected ? 0 : !sequence ? std::max(current_, 0) : ranged ? range_a : 0));
    // 1.3.2: the Render card's progress bar (render_progress): what is written, and for a MOV its first step.
    const QString ext = QString::fromStdString(targets->front().extension().string()).mid(1).toUpper();
    const QString stage = to_movie ? QStringLiteral("MOV 1 of 2: its frames")
                                   : QStringLiteral("%1 %2").arg(ext.isEmpty() ? QStringLiteral("Master") : ext,
                                                                 sequence ? QStringLiteral("sequence") : QStringLiteral("still"));
    render_progress(stage, 0, qint64(n));
    master_job_->start(
        [self, n, stage](std::size_t i) {
            QMetaObject::invokeMethod(qApp, [self, i, n, stage] {
                if (self) self->findChild<QLabel*>("renderStatus")->setText(QStringLiteral("Rendering %1 / %2").arg(i + 1).arg(n));
                if (self) self->findChild<QLabel*>("renderStatus")->show();
                if (self) self->render_progress(stage, qint64(i), qint64(n));
            });
        },
        [self](const MasterProgress& p) {
            const QString line = "Saved " + from_path(p.last.exr) +
                                 QStringLiteral(" \u00b7 %1x%2").arg(p.last.width).arg(p.last.height);
            QMetaObject::invokeMethod(qApp, [self, line] {
                if (self) self->log(line);
            });
        },
        [self, folder](const MasterOutcome& o) {
            QMetaObject::invokeMethod(qApp, [self, o, folder] {
                if (self) self->master_finished(o, folder);
            });
        });
    refresh_enabled();
    sync_ui();   // the button stays live: a click stops the render
}

void MainWindow::master_finished(const MasterOutcome& o, const QString& folder) {
    auto* status = findChild<QLabel*>("renderStatus");
    if (o.error || o.cancelled) {
        const QString why = o.error ? QString::fromStdString(o.error->message) : QStringLiteral("cancelled");
        status->setText(QStringLiteral("Stopped after %1 / %2: %3").arg(o.completed).arg(o.total).arg(why));
        log("Render stopped: " + why);
    } else {
        status->setText(QStringLiteral("Rendered %1 frame(s) to %2").arg(o.completed).arg(folder));
    }
    if (o.completed > 0) {   // 1.2.6: the QC report of what was written (a stopped render's frames too)
        std::vector<std::filesystem::path> done(last_master_targets_.begin(),
                                                last_master_targets_.begin() + std::min(o.completed, last_master_targets_.size()));
        if (const QString qc = write_render_qc(folder, done, QStringLiteral("Analytic reconstruction")); !qc.isEmpty())
            status->setText(status->text() + QStringLiteral(" \u00b7 QC: ") + QFileInfo(qc).fileName());
    }
    status->show();
    std::optional<FramesMovie> movie;
    if (frames_movie_) {
        if (!o.error && !o.cancelled) movie = std::move(*frames_movie_);
        frames_movie_.reset();
    }
    // 1.3.2: the bar ends here, unless the movie's encode carries it on.
    if (!movie) render_progress_end(!o.error, o.cancelled, qint64(o.completed), folder);
    delivered_ += int(o.completed);
    findChild<QLabel*>("colDelivered")->setText(QString::number(delivered_));
    if (o.completed > 0) note_media_delivered();
    btn_master_->setText("Master EXR");   // busy(false)
    btn_master_->setToolTip({});
    refresh_enabled();
    sync_ui();
    // RUDRA 1.1: the AI fill of an analytic EXR render (ACES 2065-1), as the learned route does.
    if (!movie && !o.error && !o.cancelled && o.completed > 0 && !deliver_aces() && render_with_fill_ &&
        fill_render_revision_ != shot_revision_) {
        status->setText(status->text() + tr(" · AI fill stopped because the source changed."));
        render_with_fill_ = false;
    }
    if (!movie && !o.error && !o.cancelled && o.completed > 0 && !deliver_aces() && render_with_fill_) {
        QString why;
        GenFillOptions go = deliver_effective().ai;
        go.glob = analytic_fill_glob_;   // this render's frames only (master_targets' names)
        QString name = analytic_fill_glob_;   // the render name: the glob without its frame part
        name = name.contains('[') ? name.left(name.indexOf(QStringLiteral(".[0-9]"))) : name.left(name.size() - 4);
        const QString base = QDir(folder).filePath(name);
        if (analytic_fill_glob_.isEmpty() || !start_genfill_with(folder, go, base, {}, &why)) {
            status->setText(status->text() + QStringLiteral(" \u00b7 AI fill not run: ") + why);
            log("AI fill not run: " + why);
        }
    }
    // The movie's encode goes last, so its "Encoding…" button (a click stops
    // the movie) is what shows while it runs, not "Master EXR".
    if (movie) encode_frames_movie(std::move(*movie));
}

// ---------------------------------------------------------------------------
// Step 11: copies, drop to open, recent shots, settings
// ---------------------------------------------------------------------------

void MainWindow::copy_text(const QString& label, const std::string& text) {
    QGuiApplication::clipboard()->setText(QString::fromStdString(text));
    log("copied " + label + " to the clipboard");
}

std::string MainWindow::delivery_text() const {
    DeliveryRecord d;
    if (current_frame_) {
        // state.header: what came back with the frame on screen.
        if (manifest_) d.checkpoint = manifest_->name;
        d.resolution = current_frame_->header.resolution;
    }
    if (!frames_.empty()) d.frame = frame_name(std::size_t(current_));
    d.aces = session_.container == "aces";
    d.mode = session_.grade.mode;
    d.strength = session_.grade.strength;
    d.preserve = session_.grade.preserve;
    for (const auto& r : session_.grade.regions) d.regions.push_back({r.label, r.low_nits, r.high_nits, r.ev});
    if (measure_) d.metrics = std::pair{measure_->measured.metrics, measure_->compose_ms};
    return delivery_value(d).stringify();
}

void MainWindow::add_files(const std::vector<std::filesystem::path>& files) {
    if (files.empty()) return;
    if (waits_for_model()) return;
    // The shot's EXR colourspace: a new shot's, or the first EXR added to a shot that had none (1.3.3, PR review: an
    // Alt-dropped EXR on a PNG shot kept Linear Rec.709 whatever its file said). An EXR shot keeps its choice.
    if (!shot_has_exr()) pick_exr_input(files);
    auto all = frames_;
    const std::size_t start = all.size();
    all.insert(all.end(), files.begin(), files.end());
    log(QStringLiteral("added %1 frame%2").arg(files.size()).arg(files.size() == 1 ? "" : "s"));
    for (const auto& f : files) remember_source(from_path(f));
    sequence_clip_.clear();   // stills added: the frames are stills now, each its own clip
    // The project's shot: stills are kept by name. A movie stays the shot
    // (stills added to one are not saved with it); a folder becomes its frames.
    if (shot_kind_ != "movie") {
        if (shot_kind_ != "files") shot_sources_ = frames_;
        shot_kind_ = "files";
        for (const auto& f : files) shot_sources_.push_back(std::filesystem::absolute(f));
    }
    mark_dirty();
    // select(state.frames.length === files.length ? 0 : start)
    invalidate_shot_previews();
    if (start == 0) start_clip_route();
    start_engine(std::move(all), all.size() == files.size() ? 0 : int(start));
    if (start == 0) sync_deliver();
}

QString open_file_filter() {
    // Every movie the reader opens (video_suffixes) beside the stills; the movies first, so a .mov or .mp4 is never hidden.
    QStringList movies;
    for (const auto& s : video_suffixes()) movies << "*" + QString::fromStdString(s);
    const QString stills = QStringLiteral("*.png *.jpg *.jpeg *.tif *.tiff *.bmp *.webp *.exr *.dpx");   // .exr: 1.3.2, .dpx: 1.3.3
    return QStringLiteral("Stills and movies (%1 %2);;Movies (%2);;Stills (%1);;RUDRA projects (*.rudra);;All files (*)")
        .arg(stills, movies.join(' '));
}

// 1.5: Media's Import: videos and images, no projects (a project opens with File > Open project).
QString media_import_filter() {
    QStringList movies;
    for (const auto& s : video_suffixes()) movies << "*" + QString::fromStdString(s);
    const QString stills = QStringLiteral("*.png *.jpg *.jpeg *.tif *.tiff *.bmp *.webp *.exr *.dpx");
    return QStringLiteral("Videos and images (%1 %2);;Videos (%2);;Images and image sequences (%1);;All files (*)")
        .arg(stills, movies.join(' '));
}

void MainWindow::open_paths(const QStringList& paths) {
    if (region_pick_armed_) arm_region_pick(false);
    // 16 Nov 2026 (1.2.5): what a drop cannot open is said (log and status bar), not passed on as
    // a frame that fails later; and what a one-shot drop leaves out is said too.
    auto say = [this](const QString& s) {
        log(s);
        statusBar()->showMessage(s, 10000);
    };
    auto rest_not_opened = [&](const QString& what) {
        const int rest = int(paths.size()) - 1;
        if (rest > 0)
            say(QStringLiteral("%1 is a shot of its own: the %2 other item%3 dropped with it %4 not opened")
                    .arg(what).arg(rest).arg(rest == 1 ? "" : "s").arg(rest == 1 ? "was" : "were"));
    };
    auto listed = [](const std::vector<std::string>& list, const std::string& suf) {
        return std::find(list.begin(), list.end(), suf) != list.end();
    };
    std::vector<std::filesystem::path> files;
    QStringList skipped;
    for (const auto& p : paths) {
        const QFileInfo fi(p);
        if (fi.isDir()) {
            const auto dir = to_path(p);
            const auto aces = find_aces_packages({dir});
            if (!aces.empty() && aces.front().root == dir) {
                // The learned ACES 2.0 model's package (File > Model packages' Use, by a drop).
                QString why;
                if (!use_aces_package(dir, &why)) say(why);
            } else if (QFileInfo(QDir(p).filePath("manifest.json")).isFile()) {
                use_model(dir, backend_choice_);
            } else if (!open_folder_sequences(p)) {   // 29 Nov 2026: several sequences in it: which one
                open_source(p, true);
            }
            rest_not_opened(QStringLiteral("A folder"));
            return;   // one folder is one shot, or one model
        }
        if (!fi.isFile()) continue;
        if (fi.suffix().compare("rudra", Qt::CaseInsensitive) == 0) {
            // A project is a session of its own.
            if (confirm_replace(false) && !open_project(to_path(p)) && isVisible())
                QMessageBox::warning(this, "RUDRA", problem_);
            rest_not_opened(QStringLiteral("A project"));
            return;
        }
        const std::string suf = fi.suffix().toLower().prepend('.').toStdString();
        if (listed(video_suffixes(), suf)) {
            open_source(p);   // a movie is a shot of its own
            rest_not_opened(QStringLiteral("A movie"));
            return;
        }
        if (listed(frame_suffixes(), suf)) files.push_back(to_path(p));
        else skipped << fi.fileName();
    }
    // 29 Nov 2026 (user feedback: "like Nuke"): a frame of a numbered sequence (SH010.1001.exr), or several frames of
    // the same one, opens the whole sequence as a shot, as a drop makes one Read in Nuke. Alt while dropping adds only
    // the files dropped, as before.
    if (!files.empty() && !(QGuiApplication::keyboardModifiers() & Qt::AltModifier)) {
        const NumberedSequence seq = numbered_sequence(files.front());
        // Every sibling counts, a duplicate of a number too (frame01 and frame001: one frame, one of them opened).
        const std::vector<std::filesystem::path> siblings = numbered_sequence_of(files.front());
        const auto in_seq = [&siblings](const std::filesystem::path& f) {
            const auto n = f.lexically_normal();
            return std::any_of(siblings.begin(), siblings.end(), [&n](const auto& s) { return s.lexically_normal() == n; });
        };
        if (seq.numbered() && std::all_of(files.begin(), files.end(), in_seq)) {
            open_image_sequence(seq, from_path(files.front()));
            files.clear();
        }
    }
    if (!skipped.isEmpty()) {
        QStringList movies;
        for (const auto& s : video_suffixes()) movies << QString::fromStdString(s.substr(1)).toUpper();
        say(QStringLiteral("RUDRA does not open %1 (stills: PNG, JPEG, TIFF, BMP, WebP, EXR; movies: %2)")
                .arg(skipped.join(QStringLiteral(", ")), movies.join(QStringLiteral(", "))));
    }
    add_files(files);
}

void MainWindow::set_drop_hot(bool hot) {
    if (auto* dz = findChild<QWidget*>("dropzone")) {
        dz->setProperty("state", hot ? "hot" : "");
        dz->style()->unpolish(dz);
        dz->style()->polish(dz);
        for (auto* c : dz->findChildren<QWidget*>()) {
            c->style()->unpolish(c);
            c->style()->polish(c);
        }
    }
}

void MainWindow::dragEnterEvent(QDragEnterEvent* e) {
    if (e->mimeData()->hasFormat(ClipList::kMime)) {   // 1.2.6: a clip from the Media panel
        e->acceptProposedAction();
        return;
    }
    if (!e->mimeData()->hasUrls()) return;
    // Files and folders on this computer only: a link dragged from a browser is not offered a drop.
    const auto urls = e->mimeData()->urls();
    if (std::none_of(urls.begin(), urls.end(), [](const QUrl& u) { return u.isLocalFile(); })) return;
    e->acceptProposedAction();
    set_drop_hot(true);
}

void MainWindow::dragLeaveEvent(QDragLeaveEvent*) { set_drop_hot(false); }

void MainWindow::dropEvent(QDropEvent* e) {
    set_drop_hot(false);
    if (e->mimeData()->hasFormat(ClipList::kMime)) {   // 1.2.6: a clip from the Media panel
        if (drop_media(QString::fromUtf8(e->mimeData()->data(ClipList::kMime)).split('\n', Qt::SkipEmptyParts),
                       e->position().toPoint()))
            e->acceptProposedAction();
        return;
    }
    QStringList paths;
    for (const auto& u : e->mimeData()->urls())
        if (u.isLocalFile()) paths << u.toLocalFile();
    if (paths.isEmpty()) return;
    e->acceptProposedAction();
    open_paths(paths);
}

void MainWindow::open_image_sequence(const NumberedSequence& seq, const QString& picked) {
    if (seq.frames.empty() || waits_for_model()) return;
    auto say = [this](const QString& s) {
        log(s);
        statusBar()->showMessage(s, 15000);
    };
    const QString name = QString::fromStdString(seq.pattern);
    QString line = seq.numbered()
                       ? QStringLiteral("%1: frames %2-%3, %4 frame%5").arg(name).arg(seq.first).arg(seq.last)
                             .arg(seq.frames.size()).arg(seq.frames.size() == 1 ? "" : "s")
                       : QStringLiteral("%1: one frame").arg(name);
    if (!seq.missing.empty())
        line += QStringLiteral("; %1 missing (%2): the nearest frame is held there")
                    .arg(seq.missing.size()).arg(QString::fromStdString(missing_frames_text(seq.missing)));
    line += seq.numbered() && seq.missing.empty() ? QStringLiteral(" (Alt while dropping adds only the files dropped)") : QString();
    // A shot of its own, as open_source opens one: these frames, kept by name in the project. The sequence is one clip
    // (1.3.3, PR review): its first file stands for it in the Media panel and its settings, whichever frame was
    // dropped, and stepping through it never swaps the grade frame by frame as stills opened together do.
    const QString clip = seq.numbered() ? from_path(seq.files.front()) : picked;
    clear_auto_note();   // a shot of its own: the last shot's Auto reason goes (PR #109 review)
    remember_source(clip);
    if (!restoring_) restore_clip_settings(clip);
    sequence_clip_ = seq.numbered() ? MediaLibrary::clean(clip) : QString();
    shot_kind_ = "files";
    shot_sources_.clear();
    for (const auto& p : seq.frames) shot_sources_.push_back(std::filesystem::absolute(p));
    shot_video_.reset();
    pick_exr_input(seq.frames);
    invalidate_shot_previews();
    start_clip_route();
    start_engine(seq.frames);
    sync_deliver();
    mark_dirty();
    say(line);   // after start_engine: stopping a shot that played clears the status bar (PR review)
}

bool MainWindow::open_folder_sequences(const QString& folder) {
    const auto all = numbered_sequences_in(to_path(folder));
    std::vector<const NumberedSequence*> seqs;
    for (const auto& s : all)
        if (s.numbered()) seqs.push_back(&s);
    if (seqs.empty()) return false;   // stills only: the folder, as before
    const std::size_t others = all.size() - seqs.size();
    // One sequence and nothing else, without gaps or a duplicated number: the folder, as before (the project keeps the
    // folder). frame01 and frame001 are one frame: the folder would show it twice (1.3.3, PR review).
    if (seqs.size() == 1 && others == 0 && seqs.front()->missing.empty() &&
        seqs.front()->files.size() == numbered_sequence_of(seqs.front()->files.front()).size())
        return false;
    const NumberedSequence* pick = seqs.front();
    for (const auto* s : seqs)
        if (s->frames.size() > pick->frames.size()) pick = s;
    if (seqs.size() > 1) {
        QStringList items;
        int longest = 0;
        for (std::size_t i = 0; i < seqs.size(); ++i) {
            items << QStringLiteral("%1   %2-%3 (%4 frames%5)")
                         .arg(QString::fromStdString(seqs[i]->pattern)).arg(seqs[i]->first).arg(seqs[i]->last)
                         .arg(seqs[i]->frames.size())
                         .arg(seqs[i]->missing.empty() ? QString() : QStringLiteral(", %1 missing").arg(seqs[i]->missing.size()));
            if (seqs[i] == pick) longest = int(i);
        }
        if (isVisible()) {
            bool ok = false;
            const QString chosen = QInputDialog::getItem(
                this, "RUDRA", QStringLiteral("%1 holds %2 image sequences. Open which one?")
                                   .arg(QDir::toNativeSeparators(folder)).arg(seqs.size()),
                items, longest, false, &ok);
            if (!ok) return true;   // nothing opened: the choice was the user's
            pick = seqs[std::size_t(std::max<qsizetype>(0, items.indexOf(chosen)))];
        }
    }
    if (others > 0 || seqs.size() > 1) {
        const std::size_t left = others + seqs.size() - 1;
        log(QStringLiteral("%1: %2 other sequence%3 or still%3 in the folder %4 not opened (drop one of their frames to "
                           "open it)")
                .arg(QString::fromStdString(pick->pattern)).arg(left).arg(left == 1 ? "" : "s")
                .arg(left == 1 ? "was" : "were"));
    }
    open_image_sequence(*pick, from_path(pick->files.front()));
    return true;
}

void MainWindow::pick_exr_input(const std::vector<std::filesystem::path>& frames) {
    if (restoring_) return;   // a project brings its own
    ExrInput e = ExrInput::LinearRec709;
    for (const auto& f : frames) {
        QString suf = QFileInfo(from_path(f)).suffix().toLower();
        if (suf != QStringLiteral("exr")) continue;
#ifdef RUDRA_HAVE_STILL_DECODE
        if (auto s = exr_suggested_input(f)) e = *s;
#endif
        if (e != ExrInput::LinearRec709)
            log(QStringLiteral("EXR colourspace: %1, from the file's chromaticities (Source panel to change it)")
                    .arg(QString::fromUtf8(exr_input_label(e).data(), qsizetype(exr_input_label(e).size()))));
        break;
    }
    exr_input_ = e;
}

bool MainWindow::shot_has_exr() const {
    // Any EXR frame, counted once per frame list (1.3.3, PR review: a.png b.exr c.png hid the row when only the first
    // and last frames were looked at). inspect_source asks with every frame shown.
    if (exr_frames_for_ != frames_.size() || exr_frames_first_ != (frames_.empty() ? std::filesystem::path() : frames_.front())) {
        exr_frames_for_ = frames_.size();
        exr_frames_first_ = frames_.empty() ? std::filesystem::path() : frames_.front();
        has_exr_ = !shot_video_ && std::any_of(frames_.begin(), frames_.end(), [](const std::filesystem::path& f) {
            auto e = f.extension().string();
            std::transform(e.begin(), e.end(), e.begin(), [](unsigned char c) { return char(std::tolower(c)); });
            return e == ".exr";
        });
    }
    return has_exr_;
}

void MainWindow::set_exr_input(ExrInput e) {
    if (e == exr_input_) return;
    exr_input_ = e;
    log(QStringLiteral("EXR colourspace: %1").arg(QString::fromUtf8(exr_input_label(e).data(), qsizetype(exr_input_label(e).size()))));
    mark_dirty();
    if (!frames_.empty() && !needs_model()) start_engine(frames_, current_);   // the frames decode again
    inspect_source();
}

namespace {
constexpr int kRecentMax = 10;
}

QStringList MainWindow::recent_sources() const { return QSettings().value("recent/sources").toStringList(); }

// 4 Nov 2026: one shot off the list on the left (and Open recent). The file or
// folder itself is never touched.
void MainWindow::forget_source(const QString& path) {
    QSettings st;
    QStringList r = st.value("recent/sources").toStringList();
    r.removeAll(QDir::cleanPath(QFileInfo(path).absoluteFilePath()));
    r.removeAll(QDir::cleanPath(path));
    st.setValue("recent/sources", r);
    fill_recent();
    refresh_library();
}

void MainWindow::remember_source(const QString& path) {
    if (!restoring_) store_clip_settings(current_media_path());   // 1.2.6: the clip being left keeps its settings
    note_media(path);   // 1.2.6: and in the Media panel
    QSettings st;
    QStringList r = st.value("recent/sources").toStringList();
    const QString p = QDir::cleanPath(QFileInfo(path).absoluteFilePath());
    r.removeAll(p);
    r.prepend(p);
    while (r.size() > kRecentMax) r.removeLast();
    st.setValue("recent/sources", r);
}

void MainWindow::fill_recent() {
    if (!recent_menu_) return;
    for (QAction* a : recent_menu_->actions())
        if (a->objectName().startsWith("recent:")) {
            recent_menu_->removeAction(a);
            a->deleteLater();
        }
    QAction* clear = action("recent-clear");
    const QStringList r = recent_sources();
    int i = 0;
    for (const auto& p : r) {
        const QFileInfo fi(p);
        auto* a = new QAction(QStringLiteral("%1  ·  %2").arg(fi.fileName(), fi.absolutePath()), recent_menu_);
        a->setObjectName(QStringLiteral("recent:%1").arg(i++));
        a->setData(p);
        // A project brings its own model; frames need one open.
        a->setEnabled(fi.exists() && (!needs_model() || fi.suffix().compare("rudra", Qt::CaseInsensitive) == 0));
        // As a drop: a folder or a movie opens as a shot, a still is added, a project opens.
        connect(a, &QAction::triggered, this, [this, p] { open_paths({p}); });
        recent_menu_->insertAction(clear, a);
    }
    if (clear) clear->setEnabled(!r.isEmpty());
}

void MainWindow::save_settings() const {
    store_clip_settings(current_media_path());   // 1.2.6: the open clip's settings, for next time
    save_library();
    QSettings st;
    st.setValue("window/geometry", saveGeometry());
    st.setValue("window/workspace", workspace_);
    st.setValue("window/tab", tab_);
    st.setValue("window/railLeft", session_.rail_left);
    st.setValue("window/railRight", session_.rail_right);
    st.setValue("window/scopes", session_.scopes_open);
    st.setValue("deliver/container", QString::fromStdString(session_.container));
    if (auto* e = findChild<QLineEdit*>("renderDir")) st.setValue("deliver/renderDir", e->text());
    if (auto* e = findChild<QLineEdit*>("renderName")) st.setValue("deliver/renderName", e->text());
    if (auto* c = findChild<QComboBox*>("renderMode")) st.setValue("deliver/renderMode", c->currentIndex());
    if (auto* sb = findChild<QSpinBox*>("renderStart")) st.setValue("deliver/renderStart", sb->value());
    save_queues();
}

void MainWindow::save_queues() const {
    QStringList q;
    for (const auto& e : queues_->entries())
        q << from_path(e.queue) + "\t" + QString::fromStdString(e.title);
    QSettings().setValue("queue/entries", q);
}

void MainWindow::open_compare_view() {
    // 1.2.6 (user feedback): every start is the same comparison, whatever the last run or a project
    // left: the SDR as it is on the left, RUDRA on the ACES 2.0 HDR 1000 output on the right.
    set_aces_monitor(QStringLiteral("hdr1000"));
    session_.peak_input(std::log2(1000.0 / 203.0));
    session_.show = "model";
    session_.set_wipe_sources("sdr_203", "model");   // turns the wipe on, at the middle; 10 Dec 2026: the plain SDR at 203 nits
    sync_checks();
    sync_ui();
}

void MainWindow::restore_settings() {
    QSettings st;
    if (st.contains("window/geometry")) restoreGeometry(st.value("window/geometry").toByteArray());
    if (st.contains("window/workspace")) set_workspace(st.value("window/workspace").toString());
    if (st.contains("window/tab")) show_tab(st.value("window/tab").toString());
    const bool l = st.value("window/railLeft", session_.rail_left).toBool(),
               r = st.value("window/railRight", session_.rail_right).toBool(),
               // 1.2.6: never chosen yet, the scopes start closed on a screen under 1700 px wide
               // (1920 x 1080 at 125 % and up), so the picture has the room; the Scopes button opens them.
               sc = st.value("window/scopes", session_.scopes_open && wide_screen()).toBool();
    if (l != session_.rail_left) run("rail-left");
    if (r != session_.rail_right) run("rail-right");
    if (sc != session_.scopes_open) run("scopes");
    const QString c = st.value("deliver/container").toString();
    if (c == "aces" || c == "linear") session_.set_container(c.toStdString());
    if (auto* e = findChild<QLineEdit*>("renderDir"); e && st.contains("deliver/renderDir"))
        e->setText(st.value("deliver/renderDir").toString());
    if (auto* e = findChild<QLineEdit*>("renderName"); e && st.contains("deliver/renderName"))
        e->setText(st.value("deliver/renderName").toString());
    if (auto* cb = findChild<QComboBox*>("renderMode"); cb && st.contains("deliver/renderMode"))
        cb->setCurrentIndex(st.value("deliver/renderMode").toInt());
    if (auto* sb = findChild<QSpinBox*>("renderStart"); sb && st.contains("deliver/renderStart"))
        sb->setValue(st.value("deliver/renderStart").toInt());
    {   // the exports queued before: listed again, their state read from their files
        // 1.5: one whose queue file is gone is said in the log, not dropped silently.
        QStringList gone;
        queues_->set_entries(batch_export_entries(st.value("queue/entries").toStringList(), &gone));
        if (!gone.isEmpty())
            log(QStringLiteral("Queue: %1 export(s) queued before are no longer on disk and were taken off the list: %2")
                    .arg(gone.size()).arg(gone.join(QStringLiteral("; "))));
    }
    sync_checks();
    sync_ui();
}

QStringList MainWindow::running_work() const {
    QStringList w;
    if (aces_delivering()) w << QStringLiteral("the Deliver render");
    if (batch_running()) w << QStringLiteral("the queue");
    if (genfill_running()) w << QStringLiteral("the AI fill");
    if (mastering()) w << QStringLiteral("the master");
    if (queues_ && queues_->running()) w << QStringLiteral("the export");
    return w;
}

void MainWindow::stop_running_work() {
    if (batch_running()) batch_runner_->stop_now();
    if (aces_engine_ && aces_deliver_id_ > 0) aces_engine_->cancel_master(aces_deliver_id_);
    if (genfill_running()) genfill_->cancel();
    if (mastering()) master_job_->cancel();
    if (queues_ && queues_->running()) queues_->stop();
}

void MainWindow::closeEvent(QCloseEvent* e) {
    // A render running is never dropped without asking (28 Oct 2026 review).
    if (const QStringList work = running_work(); !work.isEmpty()) {
        const QString text = QStringLiteral("Still running: %1.\n\nQuitting stops it after the frame in hand. Finished frames "
                                            "stay; nothing half-written is left under a finished name.").arg(work.join(", "));
        bool quit = true;
        if (quit_question) quit = quit_question(text);
        else if (isVisible()) {
            QMessageBox box(QMessageBox::Warning, "RUDRA", text, QMessageBox::NoButton, this);
            QPushButton* stop = box.addButton("Stop and quit", QMessageBox::DestructiveRole);
            box.addButton("Keep working", QMessageBox::RejectRole);
            box.exec();
            quit = box.clickedButton() == stop;
        }
        if (!quit) {
            e->ignore();
            return;
        }
    }
    if (!confirm_replace(true)) {
        e->ignore();
        return;
    }
    stop_running_work();
    save_settings();
    if (autosave_timer_.isActive()) autosave_now();
    QMainWindow::closeEvent(e);
}


// ---------------------------------------------------------------------------
// The Pro chrome
// ---------------------------------------------------------------------------

namespace {

// A small picture of an SDR frame: its display-encoded codes as they are.
QImage sdr_thumb(const SdrImage& sdr, int height) {
    const auto& b = sdr.buffer();
    if (b.width() <= 0 || b.height() <= 0) return {};
    const int h = std::max(1, std::min(height, b.height()));
    const int w = std::max(1, int(std::lround(double(b.width()) * h / b.height())));
    QImage img(w, h, QImage::Format_RGB888);
    for (int y = 0; y < h; ++y) {
        uchar* row = img.scanLine(y);
        const int sy = std::min(b.height() - 1, int((y + 0.5) * b.height() / h));
        for (int x = 0; x < w; ++x) {
            const int sx = std::min(b.width() - 1, int((x + 0.5) * b.width() / w));
            for (int c = 0; c < 3; ++c)
                row[x * 3 + c] = uchar(std::clamp(int(std::lround(b.at(c, sy, sx) * 255.0f)), 0, 255));
        }
    }
    return img;
}

}  // namespace

void MainWindow::note_frame_in_strip(int index) {
    if (!current_frame_ || index < 0 || index >= scrub_->count()) return;
    if (index == 0 || first_thumb_.isNull()) first_thumb_ = sdr_thumb(current_frame_->sdr, 88);
    // 1.2.6: the Media panel's picture: the first frame of a folder or movie, each still its own
    if (media_panel_ && (index == 0 || shot_kind_ == "files")) media_panel_->set_thumb(current_media_path(), sdr_thumb(current_frame_->sdr, 176));
    if (index == 0 || scrub_->count() == 1) refresh_library();   // the shot row's picture
}

void MainWindow::refresh_library() {
    auto* shots = findChild<QWidget*>("shots");
    if (!shots) return;
    for (auto* c : shots->findChildren<QWidget*>(Qt::FindDirectChildrenOnly)) c->deleteLater();
    auto* v = static_cast<QVBoxLayout*>(shots->layout());
    QString current;   // the open shot's path (set below, before its row)
    auto add_row = [&](const QString& name, const QString& sub, const QImage& thumb, bool sel, bool hdr,
                       const QString& open) {
        auto* r = new QWidget(shots);
        r->setProperty("role", "shot");
        r->setProperty("sel", sel);
        r->setAttribute(Qt::WA_StyledBackground, true);
        auto* h = new QHBoxLayout(r);
        h->setContentsMargins(8, 6, 8, 6);
        h->setSpacing(10);
        auto* pic = new QLabel(r);
        pic->setFixedSize(46, 30);
        if (!thumb.isNull())
            pic->setPixmap(QPixmap::fromImage(thumb.scaled(46, 30, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation)
                                                  .copy(0, 0, 46, 30)));
        else pic->setStyleSheet({});
        h->addWidget(pic);
        auto* text = new QWidget(r);
        auto* tv = new QVBoxLayout(text);
        tv->setContentsMargins(0, 0, 0, 0);
        tv->setSpacing(0);
        auto* n = new QLabel(name, text);
        n->setProperty("role", "shot-name");
        auto* s = new QLabel(sub, text);
        s->setProperty("role", "shot-sub");
        tv->addWidget(n);
        tv->addWidget(s);
        h->addWidget(text, 1);
        if (hdr) {
            auto* tag = new QLabel("HDR", r);
            tag->setProperty("role", "hdr-tag");
            h->addWidget(tag);
        }
        if (!open.isEmpty()) {
            r->setCursor(Qt::PointingHandCursor);
            r->setToolTip(open);
            r->installEventFilter(this);
            r->setProperty("open", open);
        }
        // 4 Nov 2026: off the list, from the x or a right click. The open shot is
        // closed; nothing on disk is touched. Deferred: the row is rebuilt.
        const QString path = open.isEmpty() ? current : open;
        const bool is_current = open.isEmpty();
        auto remove = [this, path, is_current] {
            QTimer::singleShot(0, this, [this, path, is_current] {
                if (is_current) close_frames();
                forget_source(path);
            });
        };
        const QString what = is_current ? QStringLiteral("Close this shot and remove it from the list (the files stay on disk)")
                                        : QStringLiteral("Remove from the list (the file stays on disk)");
        auto* x = new QToolButton(r);
        x->setText(QStringLiteral("\u00d7"));
        x->setProperty("role", "shot-remove");
        x->setObjectName(is_current ? "shotRemoveCurrent" : "shotRemove");
        x->setToolTip(what);
        x->setAutoRaise(true);
        x->setFocusPolicy(Qt::NoFocus);
        connect(x, &QToolButton::clicked, this, remove);
        h->addWidget(x);
        r->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(r, &QWidget::customContextMenuRequested, this, [this, r, remove, is_current](const QPoint& at) {
            QMenu m(this);
            m.addAction(is_current ? QStringLiteral("Close and remove from list") : QStringLiteral("Remove from list"), remove);
            m.exec(r->mapToGlobal(at));
        });
        v->addWidget(r);
    };
    int rows = 0;
    if (!frames_.empty()) {
        const bool folder = frames_.size() > 1;
        const auto& first = frames_.front();
        current = from_path(shot_video_ ? shot_video_->path : (folder ? first.parent_path() : first));
        QString res;
        if (current_frame_ && current_frame_->header.source_resolution)
            res = QString::fromStdString(*current_frame_->header.source_resolution).replace('x', QChar(0xd7)) + " · ";
        const bool hdr = measure_ && measure_->measured.metrics.maxcll > 203.0;
        add_row(shot_title(),
                res + QStringLiteral("%1 f").arg(frames_.size()), scrub_->count() ? thumb_of_first() : QImage(), true,
                hdr, {});
        ++rows;
    }
    // Then the shots opened before (Open recent), to reopen with a click.
    for (const auto& p : recent_sources()) {
        if (rows >= 6) break;
        if (QDir::cleanPath(p) == QDir::cleanPath(current)) continue;
        const QFileInfo fi(p);
        if (!fi.exists()) continue;
        add_row(fi.fileName(), fi.isDir() ? QStringLiteral("folder") : fi.suffix().toUpper(), {}, false, false, p);
        ++rows;
    }
    shots->setVisible(rows > 0);
    if (media_panel_) media_panel_->set_open_path(current_media_path());   // 1.2.6: the gold frame
}

QImage MainWindow::thumb_of_first() const {
    return first_thumb_;
}

void MainWindow::update_badges() {
    auto* text = findChild<QLabel*>("hdrBadgeText");
    auto* sub = findChild<QLabel*>("hdrBadgeSub");
    auto* dot = findChild<QLabel*>("hdrDot");
    bool hdr = false;
    QString what = "display not measured";
#ifdef RUDRA_APP_VIEWER
    if (viewer_) {
        const ViewerStatus s = viewer_->status();
        hdr = s.target.path != OutputPath::SdrPqSimulation;
        what = hdr ? QLocale(QLocale::English).toString(qlonglong(std::lround(s.target.peak_nits))) + " nits headroom"
                   : QStringLiteral("simulated at 203 nits");
    }
#endif
    text->setText(hdr ? "HDR" : "SDR");
    sub->setText(what);
    if (dot->property("state").toString() != (hdr ? "hdr" : "sdr")) {
        dot->setProperty("state", hdr ? "hdr" : "sdr");
        dot->style()->unpolish(dot);
        dot->style()->polish(dot);
    }
    auto* cll = findChild<QLabel*>("cllBadge");
    if (measure_) {
        const double maxcll = measure_->measured.metrics.maxcll;
        const bool clipped = maxcll > session_.display_nits() + 0.5;
        // On the learned route's Scene monitor the frame is scene light x 203, not a
        // deliverable's display light: never called MaxCLL (28 Oct 2026 review).
        const bool scene = aces_routed() && aces_monitor_ == "scene";
        cll->setText((scene ? QStringLiteral("Scene peak ") : QStringLiteral("MaxCLL ")) +
                     QLocale(QLocale::English).toString(qlonglong(std::lround(maxcll))) +
                     (scene ? QStringLiteral(" nits") : clipped ? QStringLiteral(" · clipped") : QString()));
        cll->setToolTip(scene ? QStringLiteral("Scene-linear peak (diffuse white = 203 nits), before the HDR output transform. "
                                               "The render's HDR10 MaxCLL/MaxFALL is measured on its PQ output (Queue, provenance).")
                              : clipped ? tr("Clipped on screen. The frame peak exceeds the display setting.") : QString());
    } else {
        cll->setText(QStringLiteral("MaxCLL —"));
        cll->setToolTip({});
    }
}

bool MainWindow::scopes_wanted() const {
    return workspace_ == "simple" ? simple_scopes_.value_or(shown_tab() == "check") : session_.scopes_open;
}

bool MainWindow::scopes_float() const {
    return picture_only_ || (workspace_ == "simple" && shown_tab() == "rec");
}

// A separate tool surface sits over the native swapchain without changing its aspect or size.
void MainWindow::fullscreen_transport(bool on) {
    if (!on) {
        if (fullscreen_hud_) {
            if (scrubbing_ && scrub_->released) scrub_->released();
            fullscreen_hud_->hide();
            fullscreen_hud_->deleteLater();
            fullscreen_hud_ = nullptr;
        }
        return;
    }
    if (fullscreen_hud_) return;
    auto* hud = new QWidget(this, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowDoesNotAcceptFocus);
    fullscreen_hud_ = hud;
    hud->setObjectName("playbackHud");
    hud->setAttribute(Qt::WA_ShowWithoutActivating);
    hud->setAttribute(Qt::WA_TranslucentBackground);
    auto* wrap = new QVBoxLayout(hud);
    wrap->setContentsMargins(0,0,0,0);
    auto* card = new QWidget(hud);
    card->setObjectName("playbackGlass");
    card->setAttribute(Qt::WA_StyledBackground);
    wrap->addWidget(card);
    hud->setStyleSheet(QStringLiteral(R"QSS(
        QWidget#playbackGlass { background:rgba(32,33,37,232); border:1px solid rgba(255,255,255,49); border-radius:19px; }
        QWidget#playbackGlass QLabel { background:transparent; color:#e3e4e9; font-size:12px; }
        QWidget#playbackGlass QPushButton { background:transparent; border:none; border-radius:15px; color:white; font-family:"Segoe UI Symbol"; font-size:17px; padding:0; }
        QWidget#playbackGlass QPushButton:hover { background:rgba(255,255,255,36); }
        QWidget#playbackGlass QPushButton#hudPlay { font-size:22px; }
    )QSS"));
    auto* col = new QVBoxLayout(card);
    col->setContentsMargins(20,8,20,10);
    col->setSpacing(2);
    auto* buttons = new QHBoxLayout;
    col->addLayout(buttons);
    auto make = [&](const char* name, const QString& text, const QString& help) {
        auto* b=new QPushButton(text,card);
        b->setObjectName(name);
        b->setFixedSize(38,34);
        b->setFocusPolicy(Qt::NoFocus);
        b->setToolTip(help);
        b->setAccessibleName(help);
        buttons->addWidget(b);
        return b;
    };
    buttons->addSpacing(38);
    buttons->addStretch();
    auto* prev=make("hudPrev",QStringLiteral("\u2758\u25c0"),tr("Previous frame"));
    auto* play=make("hudPlay",QStringLiteral("\u25b6"),tr("Play"));
    auto* next=make("hudNext",QStringLiteral("\u25b6\u2758"),tr("Next frame"));
    buttons->addStretch();
    auto* leave=make("hudExit",QStringLiteral("\u2922"),tr("Exit full screen (Esc)"));
    connect(prev,&QPushButton::clicked,btn_prev_,&QAbstractButton::click);
    connect(play,&QPushButton::clicked,btn_play_,&QAbstractButton::click);
    connect(next,&QPushButton::clicked,btn_next_,&QAbstractButton::click);
    connect(leave,&QPushButton::clicked,this,[this]{set_picture_only(false);});
    auto* row=new QHBoxLayout;
    col->addLayout(row);
    auto* elapsed=new QLabel(card);
    auto* total=new QLabel(card);
    class MovieSeek final : public QSlider {
    public:
        explicit MovieSeek(QWidget* parent) : QSlider(Qt::Horizontal,parent) {}
    protected:
        void mousePressEvent(QMouseEvent* e) override {
            if (e->button()!=Qt::LeftButton) return;
            setSliderDown(true);
            seek_at(e);
        }
        void mouseMoveEvent(QMouseEvent* e) override { if(isSliderDown()) seek_at(e); }
        void mouseReleaseEvent(QMouseEvent* e) override {
            if (e->button()==Qt::LeftButton) { seek_at(e); setSliderDown(false); }
        }
    private:
        void seek_at(QMouseEvent* e) {
            QStyleOptionSlider opt;
            initStyleOption(&opt);
            const int handle=style()->subControlRect(QStyle::CC_Slider,&opt,QStyle::SC_SliderHandle,this).width();
            setValue(QStyle::sliderValueFromPosition(minimum(),maximum(),
                int(e->position().x())-handle/2,std::max(1,width()-handle),opt.upsideDown));
            e->accept();
        }
    };
    auto* seek=new MovieSeek(card);
    seek->setObjectName("hudSeek");
    seek->setAccessibleName(tr("Seek"));
    seek->setFocusPolicy(Qt::NoFocus);
    row->setSpacing(12);
    row->addWidget(elapsed);
    row->addWidget(seek,1);
    row->addWidget(total);
    connect(seek,&QSlider::valueChanged,hud,[this,seek](int i){
        if (seek->maximum()>0 && scrub_->seek) scrub_->seek(double(i)/seek->maximum());
        if (!seek->isSliderDown() && scrub_->released) scrub_->released();
    });
    connect(seek,&QSlider::sliderReleased,hud,[this]{if(scrub_->released) scrub_->released();});
    auto* timer=new QTimer(hud);
    auto tick=[this,hud,elapsed,total,seek,play,prev,next,last=QCursor::pos(),idle=0]() mutable {
        if (fullscreen_hud_!=hud || !picture_only_ || !isVisible() || isMinimized() ||
            !viewer_stack_->isVisible() || !QGuiApplication::focusWindow()) {
            hud->hide();
            return;
        }
        const QPoint pos=QCursor::pos();
        if (pos!=last || seek->isSliderDown() || (hud->isVisible() && hud->geometry().contains(pos))) idle=0;
        else idle=std::min(2400,idle+50);
        last=pos;
        if(idle>=2200) { if(hud->isVisible()) hud->hide(); return; }
        const int width=std::min(600,viewer_stack_->width()-36);
        if (width<300) {hud->hide(); return;}
        const QPoint at=viewer_stack_->mapToGlobal(QPoint((viewer_stack_->width()-width)/2,viewer_stack_->height()-116));
        hud->setGeometry(QRect(at,QSize(width,82)));
        const int end=std::max(0,int(frames_.size())-1);
        const int index=std::clamp(int(current_),0,end);
        const double rate=std::max(1.,double(play_fps()));
        auto clockText=[rate](int frame) {
            const int seconds=int(frame/rate);
            return QStringLiteral("%1:%2").arg(seconds/60,2,10,QChar('0')).arg(seconds%60,2,10,QChar('0'));
        };
        elapsed->setText(clockText(index));
        total->setText(clockText(int(frames_.size())));
        { QSignalBlocker block(seek); seek->setRange(0,end); if(!seek->isSliderDown()) seek->setValue(index); }
        const bool running=playing() || aces_realtime_playing();
        play->setText(running?QStringLiteral("\u2759\u2759"):QStringLiteral("\u25b6"));
        play->setAccessibleName(running?tr("Pause"):tr("Play"));
        play->setToolTip(play->accessibleName());
        prev->setEnabled(index>0);
        next->setEnabled(index<end);
        seek->setEnabled(end>0);
        play->setEnabled(end>0);
        hud->setWindowOpacity(std::min(1.,(2200-idle)/250.));
        if(!hud->isVisible()) {hud->show(); hud->raise();}
    };
    connect(timer,&QTimer::timeout,hud,tick);
    timer->start(50);
}

void MainWindow::set_picture_only(bool on) {
    if (region_pick_armed_) arm_region_pick(false);
    if (on == picture_only_) return;
    picture_only_ = on;
    // 15 Dec 2026 (approved Flame-style full screen): the picture fills the screen. The title bar and its controls
    // go; the timeline floats as a card (sync_simple). Tab, Esc or the rail's Panels button bring the window back.
    if (QWidget* bar = findChild<QWidget*>("toolbar")) bar->setVisible(!on);
    if (on) {
        restore_log_=!log_panel_->isHidden();
        restore_status_=!statusBar()->isHidden();
        restore_menu_=!menuBar()->isHidden();
        log_panel_->hide();
        statusBar()->hide();
        menuBar()->hide();
        picture_only_was_max_ = isMaximized();
        showFullScreen();
    } else if (isFullScreen()) {
        if (picture_only_was_max_) showMaximized();
        else showNormal();
    }
    if (!on) {
        log_panel_->setVisible(restore_log_);
        statusBar()->setVisible(restore_status_);
        menuBar()->setVisible(restore_menu_);
    }
    fullscreen_transport(on);
    sync_simple();
    dock_picture_widgets(on);   // the panels' cards into the floating widgets, or back home
    sync_ui();
}

void MainWindow::place_scope_float() {
    if (!scope_float_) return;
    QWidget* vb = findChild<QWidget*>("viewer");
    QWidget* page = viewer_stack_ ? viewer_stack_->currentWidget() : nullptr;
    const bool on_picture = page && page != pixel_scan_ && page != dead_view_ && page != live_scan_;
    const bool show = vb && isVisible() && !isMinimized() && body_stack_ && body_stack_->currentIndex() == 0 && on_picture &&
                      scopes_wanted() && scopes_float() && vb->isVisible();
    place_picture_widgets();   // the rail and the widgets follow the same picture
    place_reflection_overlay();   // and the Reflection window's outline
    if (!show) {
        scope_float_->hide();
        return;
    }
    // Inside the picture's area (under the viewer bar), 12 px from its top-right corner unless dragged elsewhere.
    QWidget* area = viewer_stack_ ? static_cast<QWidget*>(viewer_stack_) : vb;
    const QSize sz = scope_float_->size();
    const int max_x = std::max(0, area->width() - sz.width()), max_y = std::max(0, area->height() - sz.height());
    QPoint at = scope_float_at_.x() < 0 ? QPoint(max_x - 12, 12) : scope_float_at_;
    at = QPoint(std::clamp(at.x(), 0, max_x), std::clamp(at.y(), 0, max_y));
    scope_float_->move(area->mapToGlobal(at));
    if (!scope_float_->isVisible()) scope_float_->show();
    scope_float_->raise();
}

bool MainWindow::eventFilter(QObject* o, QEvent* e) {
    // 1.5 final (6 Dec 2026): a picture widget drags by its head; where it was left is kept.
    if (const QString fid = o->property("floatDrag").toString(); !fid.isEmpty()) {
        static QPoint grab;
        auto* me = static_cast<QMouseEvent*>(e);
        auto it = floats_.find(fid);
        if (it != floats_.end() && it->second.win) {
            QWidget* area = viewer_stack_ ? static_cast<QWidget*>(viewer_stack_) : this;
            if (e->type() == QEvent::MouseButtonPress && me->button() == Qt::LeftButton) {
                grab = me->globalPosition().toPoint() - it->second.win->pos();
                return true;
            }
            if (e->type() == QEvent::MouseMove && (me->buttons() & Qt::LeftButton)) {
                it->second.at = area->mapFromGlobal(me->globalPosition().toPoint() - grab);
                place_picture_widgets();
                return true;
            }
            if (e->type() == QEvent::MouseButtonRelease) {
                QSettings().setValue(QStringLiteral("pictureWidgets/%1/at").arg(fid), it->second.at);
                return true;
            }
        }
    }
    // 1.5 final: the floating waveform drags by its head and follows the window and the picture.
    if (scope_float_) {
        if (o->property("scopeDrag").toBool()) {
            static QPoint grab;
            auto* me = static_cast<QMouseEvent*>(e);
            if (e->type() == QEvent::MouseButtonPress && me->button() == Qt::LeftButton) {
                grab = me->globalPosition().toPoint() - scope_float_->pos();
                return true;
            }
            if (e->type() == QEvent::MouseMove && (me->buttons() & Qt::LeftButton)) {
                QWidget* area = viewer_stack_ ? static_cast<QWidget*>(viewer_stack_) : this;
                scope_float_at_ = area->mapFromGlobal(me->globalPosition().toPoint() - grab);
                place_scope_float();
                return true;
            }
            if (e->type() == QEvent::MouseButtonRelease) return true;
        }
        if ((o == this || o->objectName() == QLatin1String("viewer")) &&
            (e->type() == QEvent::Move || e->type() == QEvent::Resize || e->type() == QEvent::Show ||
             e->type() == QEvent::Hide || e->type() == QEvent::WindowStateChange)) {
            QTimer::singleShot(0, this, [this] { place_scope_float(); });
        }
    }
    if (o == exposure_ && e->type() == QEvent::MouseButtonDblClick) {   // the exposure back to 0
        session_.reset_exposure();
        return true;
    }
    if (e->type() == QEvent::MouseButtonRelease) {
        const QString p = o->property("open").toString();
        if (!p.isEmpty()) {
            QTimer::singleShot(0, this, [this, p] {
                // 12 Nov 2026: a movie in the list is a shot of its own, as a dropped one is (open_paths). It
                // was added as one more frame of the shot on screen: "No such frame in the video", and the
                // list seemed dead.
                const std::string suf = QFileInfo(p).suffix().toLower().prepend('.').toStdString();
                const bool movie = QFileInfo(p).isFile() &&
                                   std::find(video_suffixes().begin(), video_suffixes().end(), suf) != video_suffixes().end();
                if (QFileInfo(p).isDir()) open_source(p, true);
                else if (movie) open_source(p);
                else add_files({to_path(p)});
            });
            return true;
        }
    }
    return QMainWindow::eventFilter(o, e);
}

void MainWindow::log(const QString& line) {
    if (log_panel_) log_panel_->add(line);
    app_log_line(line);   // and the log file, when the app installed one (startup.hpp)
}

}  // namespace rudra::app

// ---- Calibrate (roadmap 3.2) ---------------------------------------------

namespace rudra::app {

void MainWindow::arm_calibration(int slot) {
    const bool on = slot >= 0 && current_frame_;
    if (on) {
        arm_mask(-1);   // one pointer mode at a time (3.3)
        if (region_pick_armed_) arm_region_pick(false);
        if (clip_pick_armed_) arm_clip_peak(false);
        set_reflection_drawing(false);   // 1.5 row 59: Reflection's Draw too
    }
    source_panel_->set_armed(on ? slot : -1);
#ifdef RUDRA_APP_VIEWER
    if (viewer_) viewer_->set_pick_mode(on);
#endif
}

std::optional<int> MainWindow::sdr_code_at(double x, double y) const {
    if (!current_frame_) return std::nullopt;
    const SdrImage& sdr = current_frame_->sdr;
    const int w = sdr.width(), h = sdr.height();
    const int cx = std::clamp(int(std::floor(x)), 0, w - 1), cy = std::clamp(int(std::floor(y)), 0, h - 1);
    // A 5x5 mean of the three channels: a neutral patch, not a single pixel's noise.
    double sum = 0.0;
    int n = 0;
    const auto& b = sdr.buffer();
    for (int yy = std::max(0, cy - 2); yy <= std::min(h - 1, cy + 2); ++yy)
        for (int xx = std::max(0, cx - 2); xx <= std::min(w - 1, cx + 2); ++xx) {
            const std::size_t i = std::size_t(yy) * std::size_t(w) + std::size_t(xx);
            for (int c = 0; c < 3; ++c) sum += b.plane(c)[i];
            n += 3;
        }
    return std::clamp(int(std::lround(sum / std::max(n, 1) * 255.0)), 0, 255);
}

bool MainWindow::load_reference(const std::filesystem::path& path) {
    if (!current_frame_) return false;
    std::filesystem::path file = path;
    if (file.empty()) {
        const QString chosen = QFileDialog::getOpenFileName(this, "Open the graded HDR of this frame", {},
                                                            "HDR frames (*.exr *.png *.tif *.tiff)");
        if (chosen.isEmpty()) return false;
        file = chosen.toStdString();
    }
    auto img = read_reference(file);
    if (!img) {
        QMessageBox::warning(this, "RUDRA", QString::fromStdString(img.error().message + "\n" + img.error().detail));
        return false;
    }
    // The frame on screen is the preview (fit_max_side); a full-size reference
    // is brought to it the same way, INTER_AREA in float, so the codes line up.
    const SdrImage& sdr = current_frame_->sdr;
    PlanarBuffer linear = std::move(img->linear709);
#ifdef RUDRA_HAVE_STILL_DECODE
    if ((linear.width() != sdr.width() || linear.height() != sdr.height()) && preview_max_side_ > 0 &&
        std::max(linear.width(), linear.height()) > preview_max_side_)
        linear = fit_max_side(SdrImage(std::move(linear)), preview_max_side_).buffer();
#endif
    auto fit = fit_reference(sdr, linear, file.filename().string());
    if (!fit) {
        QMessageBox::warning(this, "RUDRA", QString::fromStdString(fit.error().message + "\n" + fit.error().detail));
        return false;
    }
    session_.set_reference(std::move(*fit));
    return true;
}

// ---- painted masks (roadmap 3.3) -------------------------------------------

void MainWindow::arm_mask(int band) {
    const bool on = band >= 0 && current_frame_;
    session_.arm_mask(on ? band : -1);
    if (on) {
        arm_calibration(-1);   // one pointer mode at a time
        if (region_pick_armed_) arm_region_pick(false);   // PR #109 review: the region picker too
        if (clip_pick_armed_) arm_clip_peak(false);
        set_reflection_drawing(false);   // 1.5 row 59: Reflection's Draw too
    }
#ifdef RUDRA_APP_VIEWER
    if (viewer_) viewer_->set_paint_mode(on || refl_drawing_);   // Draw keeps the drags when the brush is put away
#endif
}

void MainWindow::paint_stroke(double x0, double y0, double x1, double y1, bool erase) {
    if (!current_frame_ || session_.painted_band() < 0) return;
    const SdrImage& sdr = current_frame_->sdr;
    session_.stroke(sdr.width(), sdr.height(), x0, y0, x1, y1, erase);
}

// ---- the clip fill (12 Oct 2026) -------------------------------------------

ClipFillOptions MainWindow::session_clip_options() const {
    ClipFillOptions o;
    o.enabled = session_.grade.clip_fill;
    o.overrides = session_.grade.clip_peaks;
    o.detail_gain = session_.grade.highlight_detail;
    return source_is_lossy() ? lossy_source_clip_options(std::move(o)) : o;
}

bool MainWindow::wide_screen() const {
    const QScreen* s = screen() ? screen() : QGuiApplication::primaryScreen();
    return !s || s->availableGeometry().width() >= 1700;
}

bool MainWindow::source_is_lossy() const {
    // 1.3: a cleaned copy (Reconstruct > Clean compression) is lossless itself, but what it shows came through a
    // lossy codec: its compression noise near white still wants the lossy source's fill.
    if (const auto side = shot_clean_sidecar()) return side->fill_lossy.value_or(side->original_lossy);
    if (shot_video_) return movie_is_lossy(from_path(shot_video_->path));   // 1.2.6: footage too
    return !frames_.empty() && is_lossy_still_path(from_path(frames_.front()).toStdString());
}

bool MainWindow::movie_is_lossy(const QString& path) const {
    // ffprobe's codec and pixel format of the first video stream, once per file (a second or less).
    const QString key = MediaLibrary::clean(path);
    if (const auto it = lossy_movies_.find(key); it != lossy_movies_.end()) return it->second;
    // 1.3 (24 Nov 2026, audit): ffprobe by its path on the PATH (the package puts its own first), never a
    // bare name: CreateProcess looks in the current folder before the PATH, so a folder holding its own
    // ffprobe.exe would have had it run (as edl.cpp and the native launcher already do).
    const QString ffprobe = QStandardPaths::findExecutable(QStringLiteral("ffprobe"));
    if (ffprobe.isEmpty()) return false;   // not cached: an ffprobe put on the PATH later is used
    QProcess p;
    p.start(ffprobe, {QStringLiteral("-v"), QStringLiteral("error"), QStringLiteral("-select_streams"),
                                        QStringLiteral("v:0"), QStringLiteral("-show_entries"),
                                        QStringLiteral("stream=codec_name,pix_fmt"), QStringLiteral("-of"), QStringLiteral("json"),
                                        path});
    bool lossy = false;
    if (p.waitForFinished(8000) && p.exitStatus() == QProcess::NormalExit && p.exitCode() == 0) {
        const QJsonArray streams = QJsonDocument::fromJson(p.readAllStandardOutput()).object().value("streams").toArray();
        if (!streams.isEmpty()) {
            const QJsonObject s = streams.first().toObject();
            lossy = is_lossy_video(s.value("codec_name").toString().toStdString(), s.value("pix_fmt").toString().toStdString());
        }
    } else {
        p.kill();
    }
    lossy_movies_[key] = lossy;
    return lossy;
}

void MainWindow::arm_clip_peak(bool on) {
    on = on && current_frame_ && !use_model_;
    if (on) {
        arm_mask(-1);          // one pointer mode at a time
        arm_calibration(-1);
        if (region_pick_armed_) arm_region_pick(false);
        set_reflection_drawing(false);   // 1.5 row 59
        log("click a clipped region (a lamp, the sun, a blown sky) to set its peak");
    }
    clip_pick_armed_ = on;
#ifdef RUDRA_APP_VIEWER
    if (viewer_) viewer_->set_pick_mode(on);
#endif
}

void MainWindow::clip_peak_picked(double x, double y) {
    arm_clip_peak(false);
    if (!current_frame_) return;
    const SdrImage& sdr = current_frame_->sdr;
    const int w = sdr.width(), h = sdr.height();
    const int cx = std::clamp(int(std::floor(x)), 0, w - 1), cy = std::clamp(int(std::floor(y)), 0, h - 1);
    const std::size_t i = std::size_t(cy) * std::size_t(w) + std::size_t(cx);
    const auto& b = sdr.buffer();
    const float top = std::max({b.plane(0)[i], b.plane(1)[i], b.plane(2)[i]});
    if (top < 0.97f) {
        log("that point is not clipped: pick inside a region at white");
        return;
    }
    bool ok = false;
    const double nits = QInputDialog::getDouble(this, "Clipped peak",
                                                "Peak of this clipped region, in nits (0 removes a peak set here):",
                                                2000.0, 0.0, 10000.0, 0, &ok);
    if (!ok) return;
    session_.set_clip_peak((cx + 0.5) / w, (cy + 0.5) / h, nits);
}

// 1.5 (29 Nov 2026): one click on the picture sets where the reconstruction, and AI fill with it, may act: the
// highlights from just under the level picked (or a band around it). Analytic and learned routes alike.
const SdrImage* MainWindow::region_sdr() const {
    return aces_routed() ? aces_sdr_img_.get() : current_frame_ ? &current_frame_->sdr : nullptr;
}

std::optional<float> MainWindow::region_luma_at(double x, double y) const {
    const SdrImage* sdr = region_sdr();
    if (!sdr || sdr->width() <= 0 || sdr->height() <= 0) return std::nullopt;
    const int w = sdr->width(), h = sdr->height();
    const int cx = std::clamp(int(std::floor(x)), 0, w - 1), cy = std::clamp(int(std::floor(y)), 0, h - 1);
    double sum = 0.0;
    int n = 0;
    const auto& b = sdr->buffer();
    for (int yy = std::max(0, cy - 2); yy <= std::min(h - 1, cy + 2); ++yy)
        for (int xx = std::max(0, cx - 2); xx <= std::min(w - 1, cx + 2); ++xx) {
            const std::size_t i = std::size_t(yy) * std::size_t(w) + std::size_t(xx);
            auto code=[&](int channel){ return std::clamp(b.plane(channel)[i],0.f,1.f); };
            sum += 0.2126f*code(0) + 0.7152f*code(1) + 0.0722f*code(2);
            ++n;
        }
    return float(std::clamp(sum / std::max(n, 1), 0.0, 1.0));
}

void MainWindow::arm_region_pick(bool on) {
    on = on && session_.grade.region.enabled && region_sdr();
    if (on) {
        arm_mask(-1);          // one pointer mode at a time
        arm_calibration(-1);
        if (clip_pick_armed_) arm_clip_peak(false);
        set_reflection_drawing(false);   // 1.5 row 59
        log("click the brightest area to keep (a lamp, a window, a sky): the region starts just under it");
    }
    region_pick_armed_ = on;
    if (auto* b = findChild<QPushButton*>("regionPick")) b->setText(on ? "Click the picture…" : "Pick from the picture");
#ifdef RUDRA_APP_VIEWER
    if (viewer_) viewer_->set_pick_mode(on);
#endif
}

void MainWindow::region_picked(double x, double y) {
    if (!region_pick_armed_ || !session_.grade.region.enabled) return;
    arm_region_pick(false);
    const auto luma = region_luma_at(x, y);   // Rec.709 luma, as the region reads it (PR #109 review)
    if (!luma) return;
    session_.region_press();
    session_.region_input(region_from_pick(session_.grade.region, *luma));
    log(QStringLiteral("luminance region from the picture: SDR luma %1").arg(double(*luma), 0, 'f', 3));
}

void MainWindow::calibration_picked(double x, double y) {
    const int slot = source_panel_->armed();
    source_panel_->set_armed(-1);
    if (slot < 0) return;
    if (const auto code = sdr_code_at(x, y)) source_panel_->set_picked(slot, *code);
}

// ---- The reconstruction: analytic, or with the model (10 Oct 2026 review) ----

ModelConstants MainWindow::frame_constants() const {
    if (use_model_ && manifest_) return ModelConstants{manifest_->log_scale, manifest_->max_hdr, manifest_->corpus_ev};
    return kAnalyticConstants;
}

void MainWindow::show_mode() {
    if (!mode_label_) return;
    if (aces_routed()) {   // the learned ACES 2.0 model shows and renders the frames (29 Oct 2026)
        mode_label_->setText(QStringLiteral("Learned ACES 2.0 (%1)").arg(QString::fromStdString(aces_engine_->config().device)));
        mode_label_->setToolTip("The learned ACES 2.0 model kept loaded shows the frames and renders the Deliver tab's "
                                "masters; its trims and monitor are on the Reconstruct tab.");
        return;
    }
    if (!use_model_) {
        mode_label_->setText("Analytic reconstruction");
        mode_label_->setToolTip("The inverse of the source curve, with your calibration, reference and grade. No model "
                                "runs, for the view or for a master. Reconstruct > Use the model turns it on.");
    } else {
        mode_label_->setText("AI-assisted: " + (manifest_ ? QString::fromStdString(manifest_->name)
                                                          : (loading_model_ ? QStringLiteral("loading…")
                                                                            : QStringLiteral("no model package"))));
        mode_label_->setToolTip("The model's reconstruction on top of the analytic inverse; its name is recorded in "
                                "every master's sidecar.");
    }
}

void MainWindow::set_use_model(bool on, bool remember) {
    // 16 Nov 2026: on with nothing that could load (no package loaded, loading, remembered or found),
    // it stays off and says so. Before, the frames waited for a package that never came.
    if (on && !backend_ && !loading_model_) {
        rescan_models();
        if (!model_loadable()) {
            const QString s = QStringLiteral("Use the model stays off: no reconstruction model package is installed "
                                             "(File > Model packages\u2026 adds one). The analytic reconstruction and "
                                             "the learned ACES 2.0 model run without one.");
            log(s);
            if (statusBar()) statusBar()->showMessage(s, 10000);
            if (remember) QSettings().setValue("model/use", false);
            on = false;
        }
    }
    if (on == use_model_) {
        show_mode();
        sync_checks();   // a click that was refused unticks the menu again
        return;
    }
    use_model_ = on;
    if (remember) QSettings().setValue("model/use", on);
    log(on ? QStringLiteral("reconstruction: the model's (AI-assisted)")
           : QStringLiteral("reconstruction: analytic, no model runs"));
    // On with nothing loaded: the package used last, or the catalog's pick.
    if (on && !backend_ && !loading_model_) {
        rescan_models();
        const std::filesystem::path last = QSettings().value("model/package").toString().toStdString();
        std::error_code ec;
        if (!last.empty() && std::filesystem::is_regular_file(last / "manifest.json", ec) && !is_beta2_package(last))
            use_model(last, backend_choice_);
        else if (const auto i = catalog_.pick()) use_model(catalog_.entries[*i].package, backend_choice_);
        else log("no model package found; File > Model packages… adds one");
    }
    // The frames on screen are composed again, with or without the network.
    if (!frames_.empty() && !needs_model()) start_engine(frames_, current_);
    // Off: a shot that was waiting for a model opens now.
    if (!needs_model()) {
        if (pending_source_) {
            const auto [path, folder] = *pending_source_;
            pending_source_.reset();
            QTimer::singleShot(0, this, [this, path = path, folder = folder] { open_source(path, folder); });
        }
        if (pending_shot_) {
            auto shot = std::move(*pending_shot_);
            pending_shot_.reset();
            QTimer::singleShot(0, this, [this, shot] {
                const bool was = restoring_;
                restoring_ = true;
                open_shot(shot.kind, shot.sources, shot.frame);
                restoring_ = was;
            });
        }
    }
    if (headroom_ || headroom_routed()) route_headroom();   // the preview requires the model off
    mark_dirty();
    show_mode();
    sync_checks();
    sync_ui();
    refresh_enabled();
}

bool MainWindow::model_loadable() const {
    if (backend_ || loading_model_) return true;
    const std::filesystem::path last = QSettings().value("model/package").toString().toStdString();
    std::error_code ec;
    if (!last.empty() && std::filesystem::is_regular_file(last / "manifest.json", ec) && !is_beta2_package(last)) return true;
    return catalog_.pick().has_value();
}

bool MainWindow::release_unloadable_model(bool remember) {
    if (!use_model_ || model_loadable()) return false;
    set_use_model(false, remember);
    use_model_released_ = true;
    const QString s = QStringLiteral("Reconstruct > Use the model was on with no reconstruction model package "
                                     "installed: turned off, so shots open. The analytic reconstruction and the "
                                     "learned ACES 2.0 model run without one.");
    log(s);
    if (statusBar()) statusBar()->showMessage(s, 10000);
    return true;
}

bool MainWindow::waits_for_model() {
    release_unloadable_model(true);
    if (!needs_model()) return false;
    const QString s = loading_model_
                          ? QStringLiteral("The model package is still loading: open the shot again when it is in.")
                          : QStringLiteral("Open a model package first, or turn off Reconstruct > Use the model.");
    log(s);
    if (statusBar()) statusBar()->showMessage(s, 10000);
    return true;
}

}  // namespace rudra::app

// ---- the Media panel (1.2.6, media_library.hpp) ------------------------------------------------

namespace rudra::app {

void MainWindow::build_media_panel(QVBoxLayout* v, int at) {
    if (!library_) library_ = std::make_unique<MediaLibrary>();
    {   // what this computer kept; the first time, the shots opened before (Open recent)
        const QByteArray j = QSettings().value(QStringLiteral("media/library")).toByteArray();
        if (!j.isEmpty()) {
            library_->from_json(QJsonDocument::fromJson(j).object());
        } else {
            const QStringList r = recent_sources();
            for (auto it = r.crbegin(); it != r.crend(); ++it)
                if (QFileInfo::exists(*it)) library_->add(*it);
        }
    }
    media_panel_ = new MediaPanel(library_.get());
    media_panel_->open = [this](const QStringList& p) { open_media_list(p); };
    media_panel_->batch = [this](const QStringList& p) {
        QString why;
        if (batch_add_media(p, &why) == 0 && !why.isEmpty()) {
            log(why);
            statusBar()->showMessage(why, 8000);
        }
    };
    auto import = [this](const QStringList& paths) {
        int n = 0;
        const QString bin = media_panel_->bin();
        for (const QString& p : paths) {
            const QFileInfo fi(p);
            const std::string suf = fi.suffix().toLower().prepend('.').toStdString();
            const bool media = fi.isDir() || std::find(frame_suffixes().begin(), frame_suffixes().end(), suf) != frame_suffixes().end() ||
                               std::find(video_suffixes().begin(), video_suffixes().end(), suf) != video_suffixes().end();
            if (!media || !library_->add(p)) continue;
            if (library_->bins().contains(bin)) library_->file(p, bin);   // into the bin on screen
            ++n;
        }
        if (n) {
            save_library();
            mark_dirty();
            media_panel_->refresh();
        }
        log(QStringLiteral("Media: %1 imported").arg(n));
        scan_media(paths);   // 1.2.6: the smart bins fill as each is looked at
    };
    // 1.5 (Ahmed, 3-4 Dec 2026): one Import, straight to the file picker (no dialog in front of it, no "folder of
    // frames" button): videos and images; with Detect image sequences on (the Media panel's ⋯ menu, on by default),
    // a numbered frame brings its sequence in as one clip (media_import_paths). Files dropped on the panel too.
    auto bring_in = [this, import](const QStringList& picked) {
        QStringList notes;
        import(media_import_paths(picked, MediaPanel::detect_sequences(), &notes));
        for (const QString& n : notes) log(QStringLiteral("Media: ") + n);
        if (!notes.isEmpty()) statusBar()->showMessage(notes.back(), 10000);
    };
    media_panel_->imported = bring_in;
    media_panel_->import_media = [this, bring_in] {
        const QString last = QSettings().value(QStringLiteral("media/importDir")).toString();
        const QStringList files = QFileDialog::getOpenFileNames(
            this, QStringLiteral("Import videos, images or image sequences"), last, media_import_filter());
        if (files.isEmpty()) return;
        QSettings().setValue(QStringLiteral("media/importDir"), QFileInfo(files.front()).absolutePath());
        bring_in(files);
    };
    media_panel_->import_files = media_panel_->import_media;
    {   // Ctrl+I, as an NLE's Import
        auto* a = new QAction(QStringLiteral("Import media"), this);
        a->setObjectName(QStringLiteral("mediaImportAction"));
        a->setShortcut(QKeySequence(QStringLiteral("Ctrl+I")));
        a->setShortcutContext(Qt::WindowShortcut);
        connect(a, &QAction::triggered, this, [this] {
            if (media_panel_ && media_panel_->import_media) media_panel_->import_media();
        });
        addAction(a);
    }
    // 1.5: relink, as an NLE's: one clip to where its file is now, or every offline clip found under a folder.
    media_panel_->relink_one = [this](const QString& from) {
        const MediaClip* c = library_->find(from);
        if (!c) return;
        const bool seq = c->kind == "folder";
        const QString start = QFileInfo(QFileInfo(from).absolutePath()).exists() ? QFileInfo(from).absolutePath()
                                                                                  : QSettings().value(QStringLiteral("media/importDir")).toString();
        const QString picked = QFileDialog::getOpenFileName(
            this, seq ? QStringLiteral("Relink %1: pick one frame of the sequence").arg(c->name())
                      : QStringLiteral("Relink %1").arg(c->name()),
            start, media_import_filter());
        if (picked.isEmpty()) return;
        const QString to = seq ? QFileInfo(picked).absolutePath() : picked;
        if (relink_media(from, to)) statusBar()->showMessage(QStringLiteral("Relinked %1").arg(QFileInfo(to).fileName()), 8000);
    };
    media_panel_->relink_offline = [this] {
        const QString dir = QFileDialog::getExistingDirectory(this, QStringLiteral("Find the offline clips in this folder (and the folders in it)"),
                                                              QSettings().value(QStringLiteral("media/importDir")).toString());
        if (dir.isEmpty()) return;
        const int n = relink_offline_in(dir);
        statusBar()->showMessage(QStringLiteral("Relinked %1 offline clip%2").arg(n).arg(n == 1 ? "" : "s"), 10000);
    };
    media_panel_->clear_vram = [this] {
        const QString s = clear_vram();
        statusBar()->showMessage(s, 12000);
    };
    media_panel_->settings_menu = [this](QMenu* m, const QStringList& paths) { fill_settings_menu(m, paths); };
    media_panel_->bin_settings_menu = [this](QMenu* m, const QString& bin) {
        QAction* a = m->addAction(QStringLiteral("Paste settings to every clip in this bin"), this, [this, bin] {
            QStringList all;
            for (const MediaClip* c : library_->in(bin)) all << c->path;
            if (settings_clipboard_) paste_clip_settings(all, *settings_clipboard_);
        });
        a->setEnabled(settings_clipboard_.has_value() && library_->count(bin) > 0);
    };
    media_panel_->changed = [this] {
        save_library();
        mark_dirty();   // the bins are the project's
    };
    // While a clip is dragged, the picture is marked as the place to drop it.
    media_panel_->list()->dragging = [this](const QStringList& paths) {
        media_drag_ = paths;
        if (auto* view = findChild<QWidget*>(QStringLiteral("viewer"))) {
            view->setProperty("drop", !paths.isEmpty());
            view->style()->unpolish(view);
            view->style()->polish(view);
        }
        if (paths.isEmpty()) statusBar()->clearMessage();
        else statusBar()->showMessage(QStringLiteral("Drop on the picture to open %1").arg(QFileInfo(paths.front()).fileName()));
    };
    v->insertWidget(at, media_panel_, 10);
    media_panel_->refresh();
    {   // 1.2.6: clips from before the scan existed get their smart bins too, once
        QStringList all;
        for (const MediaClip& c : library_->clips()) all << c.path;
        QTimer::singleShot(0, this, [this, all] { scan_media(all); });
    }
}

QString MainWindow::current_media_path() const {
    if (!sequence_clip_.isEmpty()) return sequence_clip_;   // 1.3.3: a numbered sequence is one clip
    if (shot_kind_ == "files" && !frames_.empty() && current_ >= 0 && current_ < int(frames_.size()))
        return from_path(frames_[std::size_t(current_)]);
    if (shot_sources_.size() == 1) return from_path(shot_sources_.front());
    return {};
}

void MainWindow::save_library() const {
    if (library_)
        QSettings().setValue(QStringLiteral("media/library"), QJsonDocument(library_->to_json()).toJson(QJsonDocument::Compact));
}

void MainWindow::note_media(const QString& path) {
    if (!library_ || !library_->add(path)) return;
    save_library();
    if (media_panel_) media_panel_->refresh();
    scan_media({path});   // 1.2.6: its smart bins, if it was not scanned yet
}

bool MainWindow::relink_media(const QString& from, const QString& to) {
    if (!library_) return false;
    const QString was = MediaLibrary::clean(from);
    if (!library_->relink(from, to)) {
        log(QStringLiteral("Media: could not relink %1 to %2 (not there, or already in Media)").arg(QFileInfo(from).fileName(), to));
        return false;
    }
    log(QStringLiteral("Media: relinked %1 to %2").arg(QFileInfo(was).fileName(), QDir::toNativeSeparators(to)));
    save_library();
    mark_dirty();
    if (media_panel_) media_panel_->refresh();
    scan_media({to});
    return true;
}

int MainWindow::relink_offline_in(const QString& folder) {
    if (!library_) return 0;
    std::vector<const MediaClip*> offline;
    for (const MediaClip& c : library_->clips())
        if (c.offline()) offline.push_back(&c);
    if (offline.empty()) return 0;
    // Every file and folder name under it, a bounded walk (a whole drive is not walked forever).
    std::map<QString, QString> files, dirs;
    QDirIterator it(folder, QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
    for (int n = 0; it.hasNext() && n < 200000; ++n) {
        const QString p = it.next();
        const QFileInfo fi = it.fileInfo();
        auto& m = fi.isDir() ? dirs : files;
        m.try_emplace(fi.fileName().toLower(), p);
    }
    QStringList pairs_from, pairs_to;
    for (const MediaClip* c : offline) {
        const auto& m = c->kind == "folder" ? dirs : files;
        if (const auto f = m.find(c->file_name().toLower()); f != m.end()) {
            pairs_from << c->path;
            pairs_to << f->second;
        }
    }
    int n = 0;
    for (qsizetype i = 0; i < pairs_from.size(); ++i) n += relink_media(pairs_from[i], pairs_to[i]) ? 1 : 0;
    log(QStringLiteral("Media: relinked %1 of %2 offline clips from %3").arg(n).arg(offline.size()).arg(QDir::toNativeSeparators(folder)));
    return n;
}

void MainWindow::scan_media(const QStringList& paths) {
    if (!library_) return;
    for (const QString& p : paths) {
        const MediaClip* c = library_->find(p);
        // 1.5: a clip from before the bin's columns (no metadata yet) is looked at again too.
        if (!c || (c->scanned() && !c->meta.isEmpty()) || scan_queue_.contains(c->path) || c->path == scan_current_ ||
            !QFileInfo::exists(c->path))
            continue;
        scan_queue_ << c->path;
        ++scan_total_;
    }
    if (!scan_running_) run_next_scan();
    show_scan_progress();
}

void MainWindow::show_scan_progress() {
    if (!media_panel_) return;
    QStringList busy = scan_queue_;
    if (!scan_current_.isEmpty()) busy.prepend(scan_current_);
    media_panel_->set_busy(busy);
    media_panel_->set_progress(scan_done_, scan_total_);
    if (scan_queue_.isEmpty() && scan_current_.isEmpty()) scan_total_ = scan_done_ = 0;
}

void MainWindow::run_next_scan() {
    if (scan_queue_.isEmpty()) {
        scan_running_ = false;
        scan_current_.clear();
        show_scan_progress();
        return;
    }
    scan_running_ = true;
    const QString path = scan_queue_.takeFirst();
    scan_current_ = path;
    show_scan_progress();
    const QPointer<MainWindow> self(this);
    // The smart bins and hover strip seek independently. Keep those decoders
    // off the playback path and resume at the next sample after pause.
    ++shot_read_->live;
    std::thread([path, self, run = shot_read_, state = std::weak_ptr<PlayState>(play_state_)] {
        const ShotRead::Done done{run.get()};
        MediaScan s = scan_media_file(path, QStringLiteral("ffmpeg"), QStringLiteral("ffprobe"), [&] {
            while (auto play = state.lock()) {
                if (run->stop) return false;
                if (!play->playing.load()) return true;
                play.reset();
                std::this_thread::sleep_for(std::chrono::milliseconds(25));
            }
            return false;
        });
        if (run->stop || state.expired()) return;
        QMetaObject::invokeMethod(qApp, [self, s = std::move(s)] {
            if (!self) return;
            ++self->scan_done_;
            self->apply_media_scan(s);
            self->run_next_scan();
        }, Qt::QueuedConnection);
    }).detach();
}

void MainWindow::apply_media_scan(const MediaScan& s) {
    MediaClip* c = library_ ? library_->find(s.path) : nullptr;
    if (!c) return;
    if (!s.ok) {
        log(QStringLiteral("Media: %1 could not be scanned (%2)").arg(QFileInfo(s.path).fileName(), s.error));
        c->clipped_pct = c->crushed_pct = 0.0;   // not again this session's library
    } else {
        c->clipped_pct = s.clipped_pct;
        c->crushed_pct = s.crushed_pct;
        c->clipped = c->clipped || s.clipped_pct >= kScanClippedPct;
        c->crushed = c->crushed || s.crushed_pct >= kScanCrushedPct;
        if (c->info.isEmpty()) c->info = s.info;
        if (c->length.isEmpty() || (c->kind == "movie" && !s.length.isEmpty())) c->length = s.length;
        if (!s.meta.isEmpty()) c->meta = s.meta;   // 1.5: the bin's columns and the inspector
        if (media_panel_ && media_panel_->thumb(c->path).isNull() && !s.thumb.isNull()) media_panel_->set_thumb(c->path, s.thumb);
        if (media_panel_ && !s.strip.empty()) media_panel_->set_strip(c->path, s.strip);   // 1.5: scrubbing on hover
    }
    save_library();
    if (media_panel_) media_panel_->refresh();
}

void MainWindow::note_media_delivered() {
    if (!library_) return;
    if (MediaClip* c = library_->find(current_media_path()); c && !c->delivered) {
        c->delivered = true;
        save_library();
        if (media_panel_) media_panel_->refresh();
    }
}

bool MainWindow::drop_media(const QStringList& clips, QPoint at) {
    // A clip from the Media panel opens where the picture is; let go anywhere else, nothing happens.
    QWidget* view = findChild<QWidget*>(QStringLiteral("viewer"));
    if (clips.isEmpty() || !view || !view->isVisible() || !QRect(view->mapTo(this, QPoint(0, 0)), view->size()).contains(at))
        return false;
    open_media_list(clips);
    return true;
}

void MainWindow::open_media_list(const QStringList& paths) {
    if (region_pick_armed_) arm_region_pick(false);
    QStringList there;
    for (const QString& p : paths)
        if (QFileInfo::exists(p)) there << p;
    if (there.isEmpty()) {
        if (!paths.isEmpty()) open_media(paths.front());   // says it is not there
        return;
    }
    const bool stills = std::all_of(there.begin(), there.end(), [](const QString& p) { return MediaLibrary::kind_of(p) == "still"; });
    if (there.size() > 1 && stills) {   // one shot of them, in the panel's order, replacing the one on screen
        if (waits_for_model()) return;
        close_frames();   // stores the clip on screen first
        std::vector<std::filesystem::path> files;
        for (const QString& p : there) files.push_back(to_path(p));
        add_files(files);
        restore_clip_settings(there.front());   // the first still opens with its own settings
        return;
    }
    open_media_clip(there.front());
    if (there.size() > 1 && media_panel_) {
        media_panel_->select(there);
        const QString s = QStringLiteral("Opened %1. A folder or a movie is a shot of its own: the other %2 stay selected in Media "
                                         "(right-click \u203a Add to queue renders them all)")
                              .arg(QFileInfo(there.front()).fileName())
                              .arg(there.size() - 1);
        log(s);
        statusBar()->showMessage(s, 12000);
    }
}

QString MainWindow::clear_vram() {
    QString s;
    if (render_busy() || genfill_running() || batch_running()) {
        s = QStringLiteral("Clear VRAM: not while a render, the queue or an AI fill runs (it uses that memory); stop it first.");
    } else {
        QStringList freed, kept;
        if (genfill_server_) {
            if (genfill_server_->busy()) {
                kept << QStringLiteral("the AI fill preview, which is drawing");
            } else {
                const bool was = genfill_server_->loaded();
                genfill_server_.reset();   // its process ends, and the model's memory with it
                if (was) freed << QStringLiteral("the AI fill preview's model (it loads again at the next preview)");
            }
        }
        if (aces_engine_ && aces_engine_->state() == AcesEngine::State::Ready && !aces_engine_->busy()) {
            aces_rt_stop();
            const AcesEngine::Config c = aces_engine_->config();
            if (aces_engine_->stop()) {
                aces_engine_->start(c);   // loads again with nothing cached
                freed << QStringLiteral("the learned ACES 2.0 engine's cache (the model is loading again)");
            }
        }
        s = freed.isEmpty() ? QStringLiteral("Clear VRAM: RUDRA held no GPU memory it could free.")
                            : QStringLiteral("Clear VRAM: freed ") + freed.join(QStringLiteral("; ")) + QLatin1Char('.');
        if (!kept.isEmpty()) s += QStringLiteral(" Kept ") + kept.join(QStringLiteral("; ")) + QLatin1Char('.');
    }
    log(s);
    return s;
}

int MainWindow::batch_add_media(const QStringList& paths, QString* why) {
    auto refuse = [why](const QString& w) {
        if (why) *why = w;
        return 0;
    };
    const QString folder = render_dir();
    if (folder.isEmpty()) return refuse(QStringLiteral("Choose a render folder first (Deliver tab)."));
    std::vector<BatchShot> stills, ranges;
    QStringList missing;
    for (const QString& p : paths) {
        const QFileInfo fi(p);
        if (!fi.exists()) {
            missing << fi.fileName();
            continue;
        }
        BatchShot shot;
        shot.title = fi.fileName();
        const QString kind = MediaLibrary::kind_of(p);
        if (kind == "movie") {
            shot.kind = "movie";
            shot.sources = {to_path(p)};
            ranges.push_back(shot);
        } else if (kind == "folder") {
            auto seq = open_sequence(p.toStdString());
            if (!seq || seq->frames.empty()) {
                missing << fi.fileName();
                continue;
            }
            shot.kind = "sequence";
            shot.sources = seq->frames;
            ranges.push_back(shot);
        } else if (const NumberedSequence seq = numbered_sequence(to_path(p)); seq.numbered()) {
            // 1.3.3 (PR #110 review): a sequence's Media clip is its first file; the batch renders the whole sequence,
            // its gaps holding the nearest frame, as the viewer opens it.
            shot.kind = "sequence";
            shot.title = QString::fromStdString(seq.pattern);
            shot.sources = seq.frames;
            ranges.push_back(shot);
        } else {
            shot.kind = "still";
            shot.sources = {to_path(p)};
            stills.push_back(shot);
        }
    }
    auto& q = batch_queue();
    const BatchTrims trims{aces_trims_.strength, aces_trims_.saturation, aces_trims_.peak_nits, aces_trims_.exposure_ev, aces_trims_.contrast};
    int added = 0;
    auto add = [&](const std::vector<BatchShot>& shots, DeliverChoice c) {
        if (shots.empty()) return;
        const auto ids = q.add(shots, c, folder, render_start(), trims);
        for (const QString& id : ids)
            if (BatchJob* j = q.find(id)) j->source_display = aces_source_display_;
        route_queued_clips(ids);
        added += int(shots.size());
    };
    add(stills, deliver_for_batch());   // 21 Nov 2026: no AI fill while Reconstruct's AI generation is off
    DeliverChoice whole = deliver_for_batch();   // a folder or a movie renders whole (as an EDL's shots), never one still
    if (whole.output == "still") whole.output = "sequence";
    add(ranges, whole);
    q.touch();
    QString s = QStringLiteral("Queue: added %1 clip%2 from Media (%3 in the queue)")
                    .arg(added).arg(added == 1 ? "" : "s").arg(q.jobs().size());
    if (!missing.isEmpty()) s += QStringLiteral("; not found: ") + missing.join(QStringLiteral(", "));
    log(s);
    statusBar()->showMessage(s, 8000);
    if (added == 0 && why) *why = s;
    return added;
}

MainWindow::QcContext MainWindow::qc_context_now(const QString& route, const QJsonObject& request) const {
    QcContext x;
    if (auto* n = findChild<QLineEdit*>(QStringLiteral("renderName"))) x.title = n->text().trimmed();
    x.source = current_media_path().isEmpty() && !shot_sources_.empty() ? from_path(shot_sources_.front()) : current_media_path();
    x.source_kind = shot_video_ ? QStringLiteral("movie") : frames_.size() > 1 ? QStringLiteral("sequence") : QStringLiteral("still");
    x.lossy = source_is_lossy();
    x.deliver = deliver_effective();
    if (route.startsWith(QStringLiteral("Learned")) && aces_curve_mismatch()) {   // 1.2.6: checklist item 4
        const auto label = source_curve_label(session_.source_curve());
        x.curve_mismatch = QString::fromUtf8(label.data(), int(label.size()));
    }
    x.request = request;
    return x;
}

QString MainWindow::rewrite_qc_with_fill(const QString& master_dir, const QString& disclosure_json) {
    if (!last_qc_ || disclosure_json.isEmpty() || QDir(last_qc_->output_folder) != QDir(master_dir)) return {};
    QFile f(disclosure_json);
    if (!f.open(QIODevice::ReadOnly)) return {};
    QcReport r = *last_qc_;
    r.ai_fill = QJsonDocument::fromJson(f.readAll()).object();
    if (r.ai_fill.isEmpty()) return {};
    r.title += QStringLiteral("_aifill");
    r.when = QDateTime::currentDateTime().toString(Qt::ISODate);
    r.files << QDir(master_dir).relativeFilePath(disclosure_json);
    const QString path = write_qc_report(r, last_qc_peak_);
    if (!path.isEmpty()) {
        const QcVerdict v = qc_verdict(r, last_qc_peak_);
        log(QStringLiteral("QC report with the AI fill: %1 (%2)").arg(QDir::toNativeSeparators(path), v.pass ? QStringLiteral("Pass") : QStringLiteral("Review")));
    }
    return path;
}

QString MainWindow::write_render_qc(const QString& folder, const std::vector<std::filesystem::path>& masters, const QString& route,
                                    const QJsonObject& learned) {
    // The render's own context, taken when it started; "now" only for a caller that took none.
    const QcContext x = render_qc_context_ ? *render_qc_context_
                                           : qc_context_now(route, QJsonDocument::fromJson(QByteArray::fromStdString(
                                                                       master_request_json(master_request()))).object());
    render_qc_context_.reset();
    if (!QSettings().value(QStringLiteral("deliver/qcReport"), true).toBool() || folder.isEmpty()) return {};
    QcReport r;
    QString name = x.title;
    if (name.isEmpty() && !masters.empty()) name = QFileInfo(from_path(masters.front())).completeBaseName().section('.', 0, 0);
    r.title = name.isEmpty() ? QStringLiteral("render") : name;
    r.when = QDateTime::currentDateTime().toString(Qt::ISODate);
    r.app_version = QApplication::applicationVersion();
    r.source = x.source;
    r.source_kind = x.source_kind;
    r.lossy_source = x.lossy;
    r.output_folder = folder;
    const DeliverChoice c = x.deliver;
    r.route = route;
    r.curve_mismatch = x.curve_mismatch;
    std::vector<std::filesystem::path> sidecars;
    for (auto m : masters) {
        r.files << from_path(m.filename());
        sidecars.push_back(m.replace_extension(".json"));
    }
    r.frames = qc_frames_from_sidecars(sidecars, &r.container, &r.transfer);
    {   // 1.2.6 (checklist item 5): the share outside P3-D65, from the EXR masters, up to 48 of them along the shot
        std::vector<std::filesystem::path> exrs;
        for (const auto& m : masters)
            if (QFileInfo(from_path(m)).suffix().compare(QStringLiteral("exr"), Qt::CaseInsensitive) == 0) exrs.push_back(m);
        const std::size_t n = exrs.size(), take = std::min<std::size_t>(n, 48);
        for (std::size_t k = 0; k < take; ++k) {
            const auto& m = exrs[take > 1 ? k * (n - 1) / (take - 1) : 0];
            const double pct = qc_out_of_p3_pct(m);
            const QString stem = QFileInfo(from_path(m)).completeBaseName();
            for (auto& f : r.frames)
                if (f.file == stem) f.out_of_p3_pct = pct;
        }
    }
    for (const auto& sc : sidecars)
        if (std::filesystem::exists(sc)) r.files << from_path(sc.filename());
    if (!learned.isEmpty()) {
        if (learned.contains("remaining_display_errors")) r.remaining_display_errors = learned.value("remaining_display_errors").toInt();
        if (learned.contains("appearance_pass")) r.appearance_pass = learned.value("appearance_pass").toBool();
        if (learned.contains("mean_reconstructed_fraction")) r.mean_reconstructed_fraction = learned.value("mean_reconstructed_fraction").toDouble();
        if (r.frames.empty() && learned.value("maxcll").toDouble() > 0) {   // a PQ movie: its HDR10 numbers
            QcFrame f;
            f.file = QFileInfo(learned.value("hdr10").toString()).fileName();
            f.maxcll = int(std::ceil(learned.value("maxcll").toDouble()));
            f.maxfall = int(std::ceil(learned.value("maxfall").toDouble()));
            r.frames.push_back(f);
        }
        if (r.transfer.isEmpty()) r.transfer = c.encoding == "pq" ? QStringLiteral("PQ (Rec.2100)") : c.encoding.toUpper();
    }
    // Every setting of the moment: the master's request as its sidecar records it, and the Deliver choice.
    r.settings = x.request;
    r.settings["deliver_output"] = c.output;
    r.settings["deliver_format"] = c.output == "movie" ? c.codec : c.image;
    r.settings["deliver_colour"] = c.gamut;
    if (!c.encoding.isEmpty() && (c.output == "movie" || c.encoded_image())) r.settings["deliver_encoding"] = c.encoding;   // only where it applies
    if (c.encoding == "pq") r.settings["pq_peak_nits"] = c.pq_peak;
    const QString path = write_qc_report(r, c.pq_peak > 0 ? c.pq_peak : 1000);
    last_qc_ = std::make_shared<QcReport>(r);   // 1.3: for the AI fill's own report
    last_qc_peak_ = c.pq_peak > 0 ? c.pq_peak : 1000;
    if (!path.isEmpty()) {
        const QcVerdict v = qc_verdict(r, c.pq_peak > 0 ? c.pq_peak : 1000);
        log(QStringLiteral("QC report: %1 (%2)").arg(QDir::toNativeSeparators(path), v.pass ? QStringLiteral("Pass") : QStringLiteral("Review")));
    }
    return path;
}

namespace {
// A version's painted masks (code review, 19 Nov 2026): the project JSON names only the masks PNG
// beside a .rudra, so a version kept the name and lost the paint. They are kept in the app's data
// folder by their content (identical masks share one file; a file is never rewritten) and the
// version names that file. Empty when there are none or they cannot be written.
QString store_version_masks(const MaskSet& masks) {
    if (masks.empty()) return {};
    QCryptographicHash h(QCryptographicHash::Sha256);
    const std::vector<std::uint8_t> rgba = masks.rgba8();
    h.addData(QByteArrayView(reinterpret_cast<const char*>(rgba.data()), qsizetype(rgba.size())));
    const int dims[2] = {masks.width, masks.height};
    h.addData(QByteArrayView(reinterpret_cast<const char*>(dims), qsizetype(sizeof dims)));
    const QString dir = QDir(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)).filePath("clip_masks");
    const QString file = QDir(dir).filePath(QString::fromLatin1(h.result().toHex().left(32)) + QStringLiteral(".masks.png"));
    if (QFileInfo::exists(file)) return file;
    QDir().mkpath(dir);
    if (!write_mask_set(to_path(file), masks)) return {};
    return file;
}
}  // namespace

QJsonObject MainWindow::clip_settings_now() const {
    // The project's own JSON for the session's part (grade, view peak, Deliver), without the shot or model.
    Project p = project_from_session(session_);
    QJsonObject o = QJsonDocument::fromJson(QByteArray::fromStdString(project_json(p, std::filesystem::path("x.rudra")))).object();
    for (const char* k : {"shot", "model", "media", "app_version"}) o.remove(QString::fromLatin1(k));
    // The masks themselves, not the name of a project's masks file.
    QJsonObject grade = o.value("grade").toObject();
    if (grade.contains("masks")) {
        const QString file = session_.grade.masks ? store_version_masks(*session_.grade.masks) : QString();
        grade["masks"] = file.isEmpty() ? QJsonValue() : QJsonValue(file);
        o["grade"] = grade;
    }
    return o;
}

void MainWindow::store_clip_settings(const QString& path) const {
    if (!library_ || path.isEmpty()) return;
    MediaClip* c = library_->find(path);
    if (!c) return;
    const QJsonObject now = clip_settings_now();
    if (c->settings() == now) return;
    c->set_settings(now);   // v1 the first time
    save_library();
    if (media_panel_) media_panel_->refresh();
}

bool MainWindow::apply_clip_settings(const QJsonObject& settings) {
    if (settings.isEmpty()) return false;
    QJsonObject doc = settings;
    if (!doc.contains("rudra_project")) doc["rudra_project"] = 1;
    auto p = parse_project(QJsonDocument(doc).toJson().toStdString(), std::filesystem::path("x.rudra"));
    if (!p) {
        log(QStringLiteral("Settings not applied: ") + QString::fromStdString(p.error().message));
        return false;
    }
    // The version's own masks (clip_settings_now keeps them in the app's data folder).
    if (!p->masks_file.empty() && !p->grade.masks) {
        const std::filesystem::path mf = to_path(QString::fromStdString(p->masks_file));
        if (mf.is_absolute()) {
            if (auto m = read_mask_set(mf); m && !m->empty()) p->grade.masks = std::make_shared<const MaskSet>(std::move(*m));
            else log(QStringLiteral("Settings: the painted masks %1 could not be read; the version opens without them")
                         .arg(QDir::toNativeSeparators(from_path(mf))));
        }
    }
    auto loaded = session_.load_state(p->grade, p->peak_ev, p->anchor, p->carry_chroma, p->anchor_knee, p->container);
    if (!loaded) {
        log(QStringLiteral("Settings not applied: ") + QString::fromStdString(loaded.error().message));
        return false;
    }
    return true;
}

void MainWindow::restore_clip_settings(const QString& path) {
    if (!library_) return;
    const MediaClip* c = library_->find(path);
    if (c && c->has_settings() && apply_clip_settings(c->settings()))
        log(QStringLiteral("%1: its own settings (%2)").arg(c->name(), c->version_name()));
}

void MainWindow::paste_clip_settings(const QStringList& paths, const QJsonObject& settings) {
    if (!library_ || settings.isEmpty()) return;
    const QString open = MediaLibrary::clean(current_media_path());
    for (const QString& p : paths)
        if (MediaClip* c = library_->find(p)) {
            c->set_settings(settings);
            if (c->path == open) apply_clip_settings(settings);   // the one on screen changes now
        }
    save_library();
    mark_dirty();
    if (media_panel_) media_panel_->refresh();
}

int MainWindow::new_clip_version(const QString& path) {
    MediaClip* c = library_ ? library_->find(path) : nullptr;
    if (!c) return -1;
    const bool open = c->path == MediaLibrary::clean(current_media_path());
    if (open) store_clip_settings(path);   // the version being left keeps what is on screen
    const int v = c->add_version(open ? clip_settings_now() : c->settings());
    save_library();
    mark_dirty();
    if (media_panel_) media_panel_->refresh();
    return v;
}

bool MainWindow::use_clip_version(const QString& path, int version) {
    MediaClip* c = library_ ? library_->find(path) : nullptr;
    if (!c || version < 0 || version >= c->versions.size()) return false;
    const bool open = c->path == MediaLibrary::clean(current_media_path());
    if (open) store_clip_settings(path);
    c->version = version;
    if (open) apply_clip_settings(c->settings());
    save_library();
    mark_dirty();
    if (media_panel_) media_panel_->refresh();
    return true;
}

void MainWindow::fill_settings_menu(QMenu* m, const QStringList& paths) {
    if (!library_ || paths.isEmpty()) return;
    const QString first = paths.front();
    MediaClip* c = library_->find(first);
    if (!c) return;
    const bool open = c->path == MediaLibrary::clean(current_media_path());
    if (paths.size() == 1) {
        // The versions: the one in use checked; a click switches (the open clip changes at once).
        for (int i = 0; i < c->versions.size(); ++i) {
            QAction* a = m->addAction(c->versions.at(i).toObject().value("name").toString(), this,
                                      [this, first, i] { use_clip_version(first, i); });
            a->setCheckable(true);
            a->setChecked(i == c->version);
        }
        if (!c->versions.isEmpty()) m->addSeparator();
        QAction* nv = m->addAction(QStringLiteral("Save as a new version"), this, [this, first] { new_clip_version(first); });
        nv->setEnabled(open || c->has_settings());
        nv->setToolTip(QStringLiteral("Keeps the settings on screen as v%1; the earlier versions stay one click away")
                           .arg(c->versions.size() + 1));
        m->addAction(QStringLiteral("Copy settings"), this, [this, first, open] {
            if (open) store_clip_settings(first);
            if (const MediaClip* cc = library_->find(first); cc && cc->has_settings()) settings_clipboard_ = cc->settings();
            else settings_clipboard_ = clip_settings_now();
        });
    }
    QAction* paste = m->addAction(paths.size() > 1 ? QStringLiteral("Paste settings to %1 clips").arg(paths.size())
                                                   : QStringLiteral("Paste settings"),
                                  this, [this, paths] {
                                      if (settings_clipboard_) paste_clip_settings(paths, *settings_clipboard_);
                                  });
    paste->setEnabled(settings_clipboard_.has_value());
    m->addAction(paths.size() > 1 ? QStringLiteral("Forget their settings") : QStringLiteral("Forget its settings"), this,
                 [this, paths] {
                     for (const QString& p : paths)
                         if (MediaClip* cc = library_->find(p)) {
                             cc->versions = QJsonArray();
                             cc->version = -1;
                         }
                     save_library();
                     mark_dirty();
                     if (media_panel_) media_panel_->refresh();
                 });
}

void MainWindow::open_media_clip(const QString& path) {
    // 1.3.3: a clip from the Media panel (double-click, or dragged to the picture) opens as a drop does: a frame of a
    // numbered sequence (the clip a dropped sequence leaves there is its first file) opens the whole sequence, and a
    // folder of several sequences asks which. open_media below stays as it was, for Clean compression's copies.
    const QFileInfo fi(path);
    if (fi.exists() && fi.isDir()) {
        if (!open_folder_sequences(path)) open_source(path, true);
        return;
    }
    if (fi.exists() && MediaLibrary::kind_of(path) == QStringLiteral("still")) {
        const NumberedSequence seq = numbered_sequence(to_path(path));
        if (seq.numbered()) {
            open_image_sequence(seq, path);
            return;
        }
    }
    open_media(path);
}

void MainWindow::open_media(const QString& path) {
    const QFileInfo fi(path);
    if (!fi.exists()) {
        log(QStringLiteral("Media: %1 is not there any more (moved or deleted?)").arg(QDir::toNativeSeparators(path)));
        return;
    }
    if (fi.isDir()) open_source(path, true);
    else open_source(path);   // a still or a movie, as a shot of its own
}

}  // namespace rudra::app
