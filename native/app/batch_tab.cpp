// The window's side of the batch queue (28 Oct 2026, batch_queue.hpp,
// batch_page.hpp, the Batch tab since 1.3): the queue file, the runner on the kept-loaded engine, and
// adding the shot on screen with the Deliver tab's choice.

#include <QCoreApplication>
#include <QApplication>
#include <QPointer>
#include <QThreadPool>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QLineEdit>
#include <QSettings>
#include <QSpinBox>
#include <QStandardPaths>
#include <QStackedWidget>
#include <QStorageInfo>
#include <QStatusBar>

#include <QDateTime>
#include <QJsonDocument>
#include <QTimer>

#include <algorithm>
#include <fstream>

#include "aces_engine.hpp"
#include "paths.hpp"
#include "batch_page.hpp"
#include "batch_preflight.hpp"
#include "genfill_job.hpp"
#include "edl.hpp"
#include "widgets.hpp"
#include <QPushButton>
#include "video_queues.hpp"
#include "export_confirmation.hpp"
#include "rudra/core/composite.hpp"
#include "rudra/deliver/master.hpp"
#include "rudra/engine/master_job.hpp"
#include "rudra/media/sequence.hpp"
#include "rudra/deliver/sequence_encode.hpp"
#include "rudra/video/ffmpeg_check.hpp"
#include <atomic>
#include <thread>
#include "rudra/core/masks.hpp"
#include "rudra/media/still_metadata.hpp"
#ifdef RUDRA_HAVE_STILL_DECODE
#include "rudra/media/still.hpp"
#endif

#include "main_window.hpp"

namespace fs = std::filesystem;

namespace rudra::app {

BatchQueue& MainWindow::batch_queue() {
    if (!batch_) {
        QString file = QSettings().value("batch/file").toString();
        if (file.isEmpty())
            file = QDir(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)).filePath("batch_queue.json");
        batch_ = std::make_unique<BatchQueue>(to_path(file));
        batch_->changed = [this] { batch_changed(); };
        if (!batch_->load_warning().isEmpty()) log("Queue: " + batch_->load_warning());
        sync_batch_count();
    }
    return *batch_;
}

BatchRunner& MainWindow::batch_runner() {
    if (!batch_runner_) {
        batch_runner_ = std::make_unique<BatchRunner>(batch_queue(), [this] { return aces_engine(); });
        batch_runner_->changed = [this] { batch_changed(); };
        batch_runner_->log = [this](const QString& line) { log("Queue: " + line); };
        // 1.5 (PLAN_1_4_BATCH step 2): the GPU lane waits while another program uses the GPU (RUDRA's own
        // process and engine left out; an engine on the CPU never waits), and each shot's disk need is checked.
        // 1.5 (#57): nvidia-smi (two runs, up to a few seconds) on a worker, never on the window's thread.
        batch_runner_->gpu_load_async = [this](std::function<void(std::pair<int, int>)> done) {
            AcesEngine* e = aces_engine();
            if (!e || e->config().device == "cpu") {
                done({-1, -1});
                return;
            }
            const std::vector<qint64> own{QCoreApplication::applicationPid(), e->pid()};
            const QPointer<MainWindow> self(this);
            QThreadPool::globalInstance()->start([self, own, done] {
                const auto v = gpu_load_of_others(own);
                QMetaObject::invokeMethod(qApp, [self, v, done] {
                    if (self) done(v);
                }, Qt::QueuedConnection);
            });
        };
        // 1.5 (PLAN_1_4_BATCH step 1): one GPU job at a time across the two lanes. The batch claims the lane
        // first, then looks at the running export (Dekker-style: the export's worker sets its current queue,
        // then reads the flag), so at least one of them sees the other; an export already waiting for the
        // lane (held) lets the shot go first.
        batch_runner_->gpu_lane = [this](bool claim) {
            if (!queues_) return true;
            queues_->gpu_lane_busy = claim;
            if (!claim) return true;
            if (const auto c = queues_->current(); c && !queues_->held() && export_queue_uses_model(*c)) {
                queues_->gpu_lane_busy = false;
                return false;
            }
            return true;
        };
        batch_runner_->free_bytes = [](const QString& dir) -> qint64 {
            QString probe = dir;
            while (!probe.isEmpty() && !QFileInfo(probe).isDir()) {
                const QString up = QFileInfo(probe).absolutePath();
                if (up == probe) break;
                probe = up;
            }
            const QStorageInfo si(probe);
            return !probe.isEmpty() && si.isValid() ? si.bytesAvailable() : -1;
        };
        // A shot's AI fill after its master (29 Oct 2026): the window's genfill job, into <out>_aifill.
        // 1.5 final: the analytic shots, rendered here (no model, no GPU lane).
        batch_runner_->analytic = [this](BatchJob& j, std::function<void(int, int)> progress,
                                         std::function<void(const QJsonObject&)> done, QString* why) {
            return batch_run_analytic(j, std::move(progress), std::move(done), why);
        };
        batch_runner_->fill = [this](const BatchJob& j, QString* why, std::function<void(bool, const QString&)> done) {
            // 7 Dec 2026: the fill reads the job's own shot (batch_fill_source), never the one open in the window.
            const auto from = batch_fill_source(j, why);
            if (!from) return false;
            GenFillOptions o = j.choice.ai;
            o.source = from->source;
            o.source_start = from->start;
            o.condition = from->condition;
            // 1.5 final (the VFX layout): the fill is a pass inside the shot's folder: <shot>/<shot>_aifill
            return start_genfill_with(j.out, o, QDir(j.out).filePath(QFileInfo(j.out).fileName()),
                                      [done](bool ok, const QString& text) { done(ok, text); }, why);
        };
    }
    return *batch_runner_;
}

void MainWindow::batch_changed() {
    if (batch_page_) batch_page_->refresh();
    sync_batch_count();
}

void MainWindow::sync_batch_count() {
    if (auto* t = findChild<QLabel*>(QStringLiteral("renderWhereText"))) {   // 1.5 final: Deliver says where Batch renders
        const QString root = queue_render_dir();
        const QString shot = batch_clean_name(shot_title()).isEmpty() ? QStringLiteral("<shot>") : batch_clean_name(shot_title());
        const QString text = root.isEmpty() ? QStringLiteral("Set the render folder on Queue")
                                            : QStringLiteral("Renders to %1").arg(QDir::toNativeSeparators(QDir(root).filePath(shot) + QLatin1Char('/')));
        t->setText(text);
        t->setToolTip(QStringLiteral("Every shot renders into a folder of its own: %1\\<shot>\\<shot>.1001.exr (or <shot>.mov); "
                                     "passes in folders inside it; a second render is <shot>_v002")
                          .arg(QDir::toNativeSeparators(root)));
    }
    if (!tabs_ || !batch_) return;
    int waiting = 0;
    for (const auto& j : batch_->jobs()) waiting += j.status == "pending" || j.status == "running" ? 1 : 0;
    if (QPushButton* b = tabs_->button("batch"))
        b->setText(waiting > 0 ? QStringLiteral("Queue \u00b7 %1").arg(waiting) : QStringLiteral("Queue"));
}

BatchPage* MainWindow::batch_page() {
    if (!batch_page_) {
        batch_runner();   // the queue and its runner
        batch_page_ = new BatchPage(this, body_stack_);
        if (body_stack_) body_stack_->addWidget(batch_page_);
    }
    return batch_page_;
}

void MainWindow::open_batch() {
    // 1.3: the Batch tab (batch_page.hpp) replaces the Batch queue dialog.
    batch_page()->refresh();
    show_tab(QStringLiteral("batch"));
}

QString MainWindow::queue_render_dir() const {
    const auto saved = QSettings().value("batch/renderDir").toString().trimmed();
    if (!saved.isEmpty()) return saved;
    const auto delivery = render_dir();
    if (!delivery.isEmpty()) return delivery;
    for (const auto location : {QStandardPaths::MoviesLocation, QStandardPaths::DocumentsLocation}) {
        const auto base = QStandardPaths::writableLocation(location);
        if (!base.isEmpty() && QDir::isAbsolutePath(base))
            return QDir(base).filePath(QStringLiteral("RUDRA/Renders"));
    }
    return {};
}

QString MainWindow::render_dir() const {
    auto* d = findChild<QLineEdit*>("renderDir");
    return d ? d->text().trimmed() : QString();
}

int MainWindow::render_start() const {
    auto* s = findChild<QSpinBox*>("renderStart");
    return s ? s->value() : 1001;
}

bool MainWindow::batch_add_current(QString* why, const QString& dir, const QString& export_format) {
    auto refuse = [why](const QString& w) {
        if (why) *why = w;
        return false;
    };
    if (frames_.empty()) return refuse(QStringLiteral("Open a shot first."));
    const QString folder = dir.trimmed().isEmpty() ? queue_render_dir() : dir.trimmed();
    if (folder.isEmpty()) return refuse(QStringLiteral("Choose a render folder in Queue."));
    BatchShot shot;
    shot.title = shot_title();
    if (shot_is_video() && !shot_sources_.empty()) {
        shot.kind = "movie";
        shot.sources = {shot_sources_.front()};
    } else {
        shot.kind = frames_.size() > 1 ? "sequence" : "still";
        shot.sources = frames_;
    }
    if (deliver_.output == "still" && shot.kind != "movie") {   // the frame on screen, as the Deliver tab renders it
        shot.kind = "still";
        shot.sources = {frames_[std::size_t(std::clamp(current_, 0, int(frames_.size()) - 1))]};
    }
    // 1.5 final (every render starts in Batch): the analytic route's shot takes its settings of this moment with it.
    const bool from_sheet = !export_format.isEmpty();
    if (from_sheet && export_format != QLatin1String("exr") && shot.kind != "movie")
        return refuse(QStringLiteral("A movie from a folder of frames renders from the Export sheet itself."));
    const bool analytic = from_sheet || !deliver_aces();
    DeliverChoice choice = deliver_;
    if (!from_sheet && choice.output == "movie") {
        if (shot.kind == "still") return refuse(QStringLiteral("A movie needs a movie or a folder of frames. Choose Still."));
        const auto effective = deliver_effective();
        if (!confirm_movie_transfer(this, choice, effective)) return refuse(QStringLiteral("Movie export cancelled."));
        choice = effective;
    }
    QJsonObject overrides;
    QString request;
    if (analytic) {
        if (!from_sheet && deliver_learned_wanted())
            return refuse(QStringLiteral("The learned ACES 2.0 model is not ready: load it, or choose Analytic on the Deliver tab."));
        if (session_.grade.headroom_policy != HeadroomPolicy::Disabled)
            return refuse(QStringLiteral("Keep super-whites renders on its own: turn it off to add this shot to the queue."));
        const bool movie = from_sheet ? export_format != "exr" : deliver_.output == "movie";
        if (movie && shot.kind == "movie" && shot_video_->stream) {
            VideoArgs input;
            if (!confirm_movie_input(this, *shot_video_->stream, input))
                return refuse(QStringLiteral("Export cancelled. No colour assumptions were saved."));
            if (input.input_transfer != "auto") overrides["transfer"] = QString::fromStdString(input.input_transfer);
            if (input.input_primaries != "auto") overrides["primaries"] = QString::fromStdString(input.input_primaries);
            if (input.input_matrix != "auto") overrides["matrix"] = QString::fromStdString(input.input_matrix);
            if (input.input_range != "auto") overrides["range"] = QString::fromStdString(input.input_range);
        }
        MasterRequest mq = master_request();
        mq.reflection.fill_mask = mq.reflection.full_removal && choice.ai_fill && !from_sheet;
        mq.mattes = deliver_effective().mattes;
        mq.brackets = deliver_effective().brackets;
        mq.output_size = deliver_effective().size.toStdString();
        if (mq.masks) {   // the painted masks go with it, in the batch's own folder
            const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + QStringLiteral("/batch_masks");
            QDir().mkpath(dir);
            const fs::path file = to_path(dir) / (std::to_string(QDateTime::currentMSecsSinceEpoch()) + ".masks.png");
            if (auto w = write_mask_set(file, *mq.masks); !w) return refuse(QString::fromStdString(w.error().message));
            mq.masks_file = file.string();
        }
        request = QString::fromStdString(shot.kind == "movie" ? video_grade_json(mq) : master_request_json(mq));
    }
    if (from_sheet) {   // the sheet's export, not the Deliver tab's output
        choice.source = "analytic";
        choice.ai_fill = false;
        choice.output = export_format == QLatin1String("exr") ? (deliver_.output == "still" ? "still" : "sequence") : "movie";
    }
    auto& q = batch_queue();
    const auto ids = q.add({shot}, choice, folder, render_start(),
                           {aces_trims_.strength, aces_trims_.saturation, aces_trims_.peak_nits, aces_trims_.exposure_ev, aces_trims_.contrast});
    if (BatchJob* j = q.find(ids.front())) {   // the conform's timecode and reel, as the Deliver tab has them
        j->analytic = analytic;
        j->choice.source = analytic ? "analytic" : "aces";
        j->request = request;
        j->steady = steady_;
        j->input_overrides = overrides;
        if (from_sheet && export_format != QLatin1String("exr")) j->movie_format = export_format;
        if (choice.output == "still" && shot.kind == "movie") j->first = j->last = current_;
        j->timecode = render_timecode();
        j->reel = render_reel();
        j->source_display = aces_source_display_;
        q.touch();
    }
    // The Deliver tab's name, when there is one, is the render's name.
    if (const QString name = findChild<QLineEdit*>("renderName")->text().trimmed(); !name.isEmpty() && name != "master")
        q.rename(ids.front(), name);
    log(QStringLiteral("Queue: added %1 (%2 in the queue)").arg(shot.title).arg(q.jobs().size()));
    if (statusBar()) statusBar()->showMessage(QStringLiteral("Added %1 to the queue").arg(shot.title), 5000);
    return true;
}

// 1.5.2: shots added without being opened went to the learned model whatever their source was. They start as an opened
// one does (new_clip_learned), with the grade in hand but nothing that belongs to the open shot's own pixels.
void MainWindow::route_queued_clips(const std::vector<QString>& ids) {
    if (ids.empty() || new_clip_learned()) return;
    MasterRequest mq = master_request();
    mq.masks.reset();
    mq.masks_file.clear();
    mq.dead_pixels.clear();
    mq.dead_pixels_width = mq.dead_pixels_height = 0;
    mq.reflection = {};
    mq.clip_peaks.clear();   // peaks set by hand on the open shot's own clipped regions
    int kept = 0;
    auto& q = batch_queue();
    for (const QString& id : ids) {
        BatchJob* j = q.find(id);
        if (!j) continue;
        const bool movie = j->shot.kind == "movie";
        if (movie && j->first >= 0 && j->choice.output == "movie") {   // the analytic movie export writes whole shots only
            ++kept;
            continue;
        }
        if (j->shot.kind == "still") j->choice.output = "still";
        if (j->shot.sources.empty()) continue;
        // The output settings the shot was added with: Deliver can change while a folder is read.
        mq.mattes = j->choice.mattes;
        mq.brackets = j->choice.brackets;
        mq.output_size = j->choice.size.toStdString();
        mq.lossy_source = !movie && is_lossy_still_path(from_path(j->shot.sources.front()).toStdString());
        j->analytic = true;
        j->choice.source = "analytic";
        QJsonObject request = QJsonDocument::fromJson(QByteArray::fromStdString(movie ? video_grade_json(mq) : master_request_json(mq))).object();
        // A movie's codec is read when its render starts, not here: a hundred movies held the window for half a minute.
        if (movie) request[QStringLiteral("codec_unread")] = true;
        j->request = QString::fromUtf8(QJsonDocument(request).toJson(QJsonDocument::Compact));
    }
    q.touch();
    if (kept)
        log(QStringLiteral("Queue: %1 part-shot movie(s) stay on the learned model: the analytic movie export writes whole "
                           "shots. Choose an EXR sequence for the analytic route.").arg(kept));
}

std::function<void()> MainWindow::batch_run_analytic(BatchJob& j, std::function<void(int, int)> progress,
                                                     std::function<void(const QJsonObject&)> done, QString* why) {
    auto refuse = [why](const QString& w) {
        if (why) *why = w;
        return std::function<void()>{};
    };
#ifdef RUDRA_HAVE_STILL_DECODE
    if (j.shot.sources.empty()) return refuse(QStringLiteral("The job has no source."));
    const bool export_movie = j.shot.kind == "movie" && j.choice.output == "movie";
    if (export_movie && j.first >= 0)
        return refuse(QStringLiteral("Analytic movies export the full shot. Clear the frame range or choose an EXR sequence."));
    auto parsed = export_movie ? video_grade_from_json(j.request.toStdString(), j.shot.sources.front())
                               : master_request_from_json(j.request.toStdString());
    if (!parsed) return refuse(QStringLiteral("Its settings could not be read: ") + QString::fromStdString(parsed.error().message));
    MasterRequest q = *parsed;
    // 1.5.2: a movie queued without being opened: its codec and colour tags, from the file's header alone.
    std::optional<VideoStreamInfo> header;
    if (j.shot.kind == "movie" && QJsonDocument::fromJson(j.request.toUtf8()).object().value("codec_unread").toBool()) {
        header = movie_header(j.shot.sources.front());
        if (header) q.lossy_source = is_lossy_video(header->codec_name, header->pix_fmt);
    }
    q.analytic = true;
    q.checkpoint.clear();
    const DeliverChoice& c = j.choice;
    const QString root = j.render_dir.trimmed();
    if (root.isEmpty()) return refuse(QStringLiteral("It has no render folder."));
    QString name = batch_clean_name(j.name);
    if (name.isEmpty()) name = batch_clean_name(j.shot.title);
    if (name.isEmpty()) name = QStringLiteral("shot");
    if (!export_movie) name.replace(' ', '_');   // 1.5.2: "001 (10).mp4" failed, master_targets takes no space
    // 1.5 final (the VFX layout): the shot's own folder, its files named after it, each pass in a folder inside it.
    const fs::path shot_dir = batch_shot_folder(to_path(root), name);
    if (shot_dir.empty()) return refuse(QStringLiteral("Too many renders called %1 here.").arg(name));
    name = from_path(shot_dir.filename());
    const QString folder = from_path(shot_dir);
    const int padding = std::clamp(QSettings().value(QStringLiteral("deliver/renderPadding"), 4).toInt(), 1, 10);
    const QPointer<MainWindow> self(this);
    const QString jid = j.id;

    // 10 Dec 2026 (A2): a MOV of an image sequence, as the Export sheet makes one (export_frames_to_movie): the frames
    // are mastered to <shot>/<shot>_frames, then encoded to <shot>/<shot>.<ext> by deliver_linear_frames. Batch refused
    // it before ("made on the learned route").
    const bool frames_movie = c.output == "movie" && j.shot.kind == "sequence";
    if (c.output == "movie" && !frames_movie) {   // a MOV of a movie: the video export, on this job's settings
        if (j.shot.kind != "movie") return refuse(QStringLiteral("A single still makes no movie: render it as EXR."));
        if (!queues_) return refuse(QStringLiteral("The video export is not available here."));
        // HDR10 is the export's hdr10, as the Export sheet's; a job from the sheet keeps the sheet's own format
        const QString format = j.movie_format.isEmpty() ? batch_analytic_movie_format(c) : j.movie_format;
        const bool prores = format.startsWith(QStringLiteral("prores")), mov16 = format == QLatin1String("rgb16mov");
        const QString ext = format == QLatin1String("ffv1rgb16") ? QStringLiteral(".mkv") : prores || mov16 ? QStringLiteral(".mov") : QStringLiteral(".mp4");
        std::error_code ec;
        if (!fs::create_directories(shot_dir, ec))
            return refuse(QStringLiteral("Cannot create a new render folder: ") + folder);
        const fs::path output = shot_dir / to_path(name + ext);   // <shot>/<shot>.mov
        fs::path grade = output;
        grade += ".settings.json";
        {
            std::ofstream gf(grade, std::ios::binary);
            gf << video_grade_json(q) << "\n";
            gf.close();
            if (!gf) return refuse(QStringLiteral("Could not write its settings beside the movie."));
        }
        VideoArgs input;
        input.input_transfer = j.input_overrides.value("transfer").toString("auto").toStdString();
        input.input_primaries = j.input_overrides.value("primaries").toString("auto").toStdString();
        input.input_matrix = j.input_overrides.value("matrix").toString("auto").toStdString();
        input.input_range = j.input_overrides.value("range").toString("auto").toStdString();
        if (header && j.input_overrides.isEmpty())   // it was never asked about its colour
            if (const QStringList took = assume_movie_input(*header, input); !took.isEmpty())
                log(QStringLiteral("Queue: %1 has no colour information; %2 used").arg(j.shot.title, took.join(", ")));
        auto queue = write_export_queue(j.shot.sources.front(), output, {}, format.toStdString(), grade,
                                        j.steady ? kShotHoldSeconds : 0.0, input);
        if (!queue) return refuse(QString::fromStdString(queue.error().message));
        j.out = from_path(output);
        queues_->run({*queue, (j.shot.title + QStringLiteral(" \u2192 ") + format).toStdString()}, queue_options());
        const fs::path qpath = *queue;
        auto timer = std::make_shared<QPointer<QTimer>>(new QTimer(this));
        (*timer)->setInterval(500);
        auto removed = std::make_shared<bool>(false);
        connect(*timer, &QTimer::timeout, this, [self, qpath, progress, done, timer, removed, out = j.out] {
            if (!self) return;
            const bool active = self->queues_->active(qpath);
            const QueueJobState s = read_queue_state(qpath);
            progress(s.frames_done, s.frames_total);
            const bool ended = s.status == "complete" || s.status == "failed" || s.status == "interrupted";
            if (!ended && active) return;
            if (*timer) (*timer)->deleteLater();
            // Waiting jobs have no state file. A runner can also fail before it creates one.
            if (!ended) {
                if (*removed) done(QJsonObject{{"ok", true}, {"cancelled", true}});
                else done(QJsonObject{{"ok", false}, {"error", "The export ended without a final queue state."}});
                return;
            }
            QJsonObject reply{{"ok", s.status != "failed"}, {"cancelled", s.status == "interrupted"},
                              {"frames", s.frames_done}, {"out", out}};
            if (s.status == "failed") reply.insert("error", QString::fromStdString(s.error.empty() ? std::string("the export failed") : s.error));
            done(reply);
        });
        (*timer)->start();
        return [self, qpath, removed] {
            if (self && self->queues_ && self->queues_->cancel(qpath)) *removed = true;
        };
    }

    // A2: the movie of a sequence: its format, its frame rate and what this ffmpeg can write, before anything is written.
    QString movie_format;
    fs::path frames_dir, movie_out;
    if (frames_movie) {
        movie_format = j.movie_format.isEmpty() ? batch_analytic_movie_format(c) : j.movie_format;
        const SequenceTarget* target = find_sequence_target(movie_format.toStdString());
        if (!target) return refuse(QStringLiteral("A movie from frames cannot be %1.").arg(movie_format));
        if (!(c.fps > 0.0 && c.fps <= 240.0)) return refuse(QStringLiteral("The frame rate must be between 0 and 240 fps."));
        auto caps = probe_ffmpeg();
        if (!caps) return refuse(QString::fromStdString(caps.error().message));
        const bool prores = target->suffix == ".mov" && movie_format != QLatin1String("rgb16mov");
        if (movie_format != QLatin1String("rgb16mov") &&
            !(movie_format == QLatin1String("ffv1rgb16") ? caps->ffv1 : prores ? caps->prores_ks : caps->libx265))
            return refuse(QStringLiteral("This FFmpeg build cannot write %1 (%2).").arg(movie_format, QString::fromStdString(caps->version)));
        frames_dir = shot_dir / to_path(name + QStringLiteral("_frames"));
        movie_out = shot_dir / to_path(name + QString::fromStdString(target->suffix));
        std::error_code ec;
        fs::create_directories(frames_dir, ec);
        if (ec) return refuse(QStringLiteral("Could not make %1: %2").arg(from_path(frames_dir), QString::fromStdString(ec.message())));
    }

    // EXR: a still, or the frames of a sequence or a movie (in to out when it has them).
    std::vector<fs::path> frames = j.shot.sources;
    if (j.shot.kind == "movie") {
        auto seq = open_sequence(j.shot.sources.front().string());
        if (!seq || seq->frames.empty())
            return refuse(QStringLiteral("The movie could not be read: ") +
                          (seq ? QStringLiteral("no frames") : QString::fromStdString(seq.error().message)));
        frames = seq->frames;
    }
    const int n_all = int(frames.size());
    int a = 0, b = n_all - 1;
    if (j.first >= 0 && j.last >= j.first) a = std::clamp(j.first, 0, n_all - 1), b = std::clamp(j.last, a, n_all - 1);
    const bool sequence = c.output != "still";
    std::vector<fs::path> sources = sequence ? std::vector<fs::path>(frames.begin() + a, frames.begin() + b + 1)
                                             : std::vector<fs::path>{frames[std::size_t(a)]};
    RenderPlan plan;
    const QString frames_folder = frames_movie ? from_path(frames_dir) : folder;   // A2: the movie's frames in their own folder
    plan.render_dir = frames_folder.toStdString();
    plan.render_name = name.toStdString();
    plan.render_count = int(sources.size());
    plan.frame_start = j.start + (sequence ? a : 0);
    plan.sequence = sequence;
    plan.padding = padding;
    if (q.mattes) q.mattes_dir = shot_dir / "mattes";   // a pass, in its own folder
    auto targets = master_targets(plan);
    if (!targets) return refuse(QString::fromStdString(targets.error().message));
    j.out = frames_movie ? from_path(movie_out) : folder;
    j.total = int(sources.size());
    // A2: the second stage of a movie of a sequence, on the main thread once the frames are written: measure and encode
    // them on a worker (Stop sets the flag); progress runs 0..N over the frames, N..2N measuring, 2N..3N encoding.
    auto cancel_encode = std::make_shared<std::atomic<bool>>(false);
    std::function<void()> start_encode;
    if (frames_movie)
        start_encode = [self, progress, done, frames_dir, movie_out, movie_format, fps = c.fps, cancel_encode,
                        n = int(sources.size())] {
            if (!self) return;
            auto paths = list_linear_frames(frames_dir);
            if (!paths) {
                done(QJsonObject{{"ok", false}, {"cancelled", false}, {"frames", 0}, {"out", from_path(frames_dir)},
                                 {"error", QStringLiteral("The frames were mastered, but the movie could not start: ") +
                                               QString::fromStdString(paths.error().message)}});
                return;
            }
            if (self->batch_encode_worker_.joinable()) self->batch_encode_worker_.join();
            SequenceEncodeOptions o;
            o.target = movie_format.toStdString();
            o.fps = fps;
            o.peak_nits = 1000.0;   // the video export's peak, as the Export sheet's movie of frames
            o.source = Primaries::Rec2020;
            self->batch_encode_worker_ = std::thread([self, progress, done, frames_dir, movie_out, o, n, cancel_encode,
                                                      paths = std::move(*paths)]() mutable {
                auto step = [self, progress, n](const LinearDeliveryProgress& p) {
                    const int at = (p.encoding ? 2 * n : n) + (p.total ? int(qint64(p.done) * n / qint64(p.total)) : 0);
                    QMetaObject::invokeMethod(qApp, [self, progress, at, n] {
                        if (self) progress(at, 3 * n);
                    }, Qt::QueuedConnection);
                };
                auto r = deliver_linear_frames(paths, movie_out, o, 203.0 /* the linear master: 1.0 = 203 nits */, step,
                                               cancel_encode.get());
                const bool stopped = cancel_encode->load();
                QJsonObject reply{{"ok", bool(r)}, {"cancelled", stopped && !r}, {"frames", r ? r->frames : 0},
                                  {"out", r ? from_path(r->file) : from_path(frames_dir)}};
                if (!r)
                    reply.insert("error", QString::fromStdString(r.error().message) + QStringLiteral(". The mastered frames are in ") +
                                              from_path(frames_dir));
                QMetaObject::invokeMethod(qApp, [self, done, reply] {
                    if (self) done(reply);
                }, Qt::QueuedConnection);
            });
        };
    const ExrInput exr = exr_input_;
    PrepareMasterFrame prepare = [sources, q, exr](std::size_t i) -> Result<MasterFrame> {
        auto file = ensure_frame_file(sources[i]);
        if (!file) return file.error();
        auto d = decode_sdr_file(*file, exr);
        if (!d) return d.error();
        apply_dead_pixel_fix(d->rgb.buffer(), q);   // 5 Dec 2026: the shot's dead pixel fix, as it was when added
        SdrImage sdr = clean_skies_frame(d->rgb, q, d->bits);
        Fields fields = analytic_fields_for(sdr, q);
        return MasterFrame{std::move(sdr), d->bits, std::move(fields), FrameScalars{}, *file, false,
                           primaries_id(d->colour.primaries), std::move(d->alpha)};
    };
    batch_master_ = std::make_shared<MasterJob>(kAnalyticConstants, q, *targets, std::move(prepare));
    batch_master_->set_reflection_seed_from(std::uint32_t(a));   // review row 55: frame a + i of the shot, as on screen
    const std::weak_ptr<MasterJob> weak = batch_master_;
    const auto written = *targets;
    batch_master_->start(
        [](std::size_t) {},
        [self, progress, frames_movie](const MasterProgress& p) {
            QMetaObject::invokeMethod(qApp, [self, progress, d = int(p.done), t = int(p.total), frames_movie] {
                if (self) progress(d, frames_movie ? 3 * t : t);
            }, Qt::QueuedConnection);
        },
        [self, done, frames_folder, written, start_encode, total = written.size()](const MasterOutcome& o) {
            QMetaObject::invokeMethod(qApp, [self, done, frames_folder, written, o, start_encode, total] {
                if (!self) return;
                QJsonObject reply{{"ok", !o.error.has_value()}, {"cancelled", o.cancelled}, {"frames", int(o.completed)}, {"out", frames_folder}};
                if (o.error) reply.insert("error", QString::fromStdString(o.error->message));
                if (o.completed > 0) {   // the QC report of what was written, as the Render button's
                    std::vector<fs::path> got(written.begin(), written.begin() + std::min(o.completed, written.size()));
                    (void)self->write_render_qc(frames_folder, got, QStringLiteral("Analytic reconstruction"));
                }
                self->batch_master_.reset();
                // A2: every frame written: the movie next (a stopped or failed render keeps its frames, and no movie)
                if (start_encode && !o.error && !o.cancelled && o.completed == total) {
                    start_encode();
                    return;
                }
                done(reply);
            }, Qt::QueuedConnection);
        });
    return [weak, cancel_encode] {
        cancel_encode->store(true);   // A2: stops the movie's encode, if it has started
        if (auto m = weak.lock()) m->cancel();
    };
#else
    (void)j, (void)progress, (void)done;
    return refuse(QStringLiteral("This build has no still decode."));
#endif
}

int MainWindow::batch_import_edl(const QString& edl, const QString& media_folder, int handles, const QString& render_dir,
                                 QString* report) {
    QFile f(edl);
    if (!f.open(QIODevice::ReadOnly)) {
        if (report) *report = QStringLiteral("Cannot read ") + edl;
        return 0;
    }
    QString title;
    const auto events = parse_edl(QString::fromUtf8(f.readAll()), &title);
    const auto media = edl_media_in(to_path(media_folder));
    const EdlMatch m = edl_match(events, media, handles);
    // A range renders as frames (or the MOV the Deliver tab chose), never a single still.
    DeliverChoice c = deliver_for_batch();   // 21 Nov 2026: no AI fill while AI generation is off
    if (c.output == "still") c.output = "sequence";
    std::vector<BatchShot> shots;
    for (const auto& s : m.shots) shots.push_back(s.shot);
    auto& q = batch_queue();
    const auto ids = q.add(shots, c, render_dir, render_start(), {aces_trims_.strength, aces_trims_.saturation, aces_trims_.peak_nits, aces_trims_.exposure_ev, aces_trims_.contrast});
    for (std::size_t i = 0; i < ids.size(); ++i) {
        if (BatchJob* j = q.find(ids[i])) {
            j->first = m.shots[i].first;
            j->last = m.shots[i].last;
            j->name = m.shots[i].name;
            j->source_display = aces_source_display_;
            const EdlShot& es = m.shots[i];
            j->edl = QJsonObject{{"event", es.event}, {"reel", es.name.section('_', 1)}, {"rec_in", es.rec_in},
                                 {"rec_out", es.rec_out}, {"src_in", es.src_in}, {"edl", title.isEmpty() ? QFileInfo(edl).fileName() : title},
                                 {"warnings", QJsonArray::fromStringList(es.warnings)}};
            if (!es.warnings.isEmpty()) j->note = es.warnings.join(" · ");
        }
    }
    route_queued_clips(ids);
    if (!ids.empty()) q.touch();
    int video_events = 0;
    for (const auto& e : events) video_events += e.video() ? 1 : 0;
    const QString text = QStringLiteral("EDL %1: %2 of %3 video events added (%4 handles), %5 movies searched")
                             .arg(title.isEmpty() ? QFileInfo(edl).fileName() : title)
                             .arg(m.shots.size())
                             .arg(video_events)
                             .arg(handles)
                             .arg(media.size()) +
                         (m.unmatched.isEmpty() ? QString() : QStringLiteral("; not matched: ") + m.unmatched.join("; ")) +
                         (m.warnings.isEmpty() ? QString() : QStringLiteral("; check: ") + m.warnings.join("; "));
    log("Queue: " + text);
    if (report)
        *report = text + (m.unmatched.isEmpty() ? QString() : "\n" + m.unmatched.join("\n")) +
                  (m.warnings.isEmpty() ? QString() : "\n" + m.warnings.join("\n"));
    return int(m.shots.size());
}

bool MainWindow::batch_start(QString* why) {
    if (aces_delivering() || genfill_running()) {
        if (why) *why = QStringLiteral("A Deliver render is running; wait for it or stop it.");
        return false;
    }
    return batch_runner().start(why);
}

void MainWindow::batch_check_async(std::function<void(const BatchPreflight&)> done) {
    // 1.5 (#14): the sheet reads every waiting shot's files (sizes, tags, that each frame is there) and asks
    // nvidia-smi: on a worker, from a copy of the waiting jobs, so 50 shots never freeze the window.
    auto jobs = std::make_shared<std::vector<BatchJob>>();
    for (const auto& j : batch_queue().jobs())
        if (j.status == "pending") jobs->push_back(j);
    const QPointer<MainWindow> self(this);
    QThreadPool::globalInstance()->start([self, jobs, done] {
        std::vector<const BatchJob*> waiting;
        for (const auto& j : *jobs) waiting.push_back(&j);
        std::vector<BatchPreflightItem> items;
        std::vector<BatchPreflightDrive> drives;
        batch_preflight_gather(waiting, &items, &drives);
        const int gpu = waiting.empty() ? -1 : genfill_gpu_load().first;
        auto sheet = batch_preflight(items, drives, gpu);
        QMetaObject::invokeMethod(qApp, [self, jobs, sheet = std::move(sheet), done]() mutable {
            if (!self) return;
            auto checked = jobs->cbegin();
            bool changed = false;
            for (const auto& current : self->batch_queue().jobs()) {
                if (current.status != "pending") continue;
                if (checked == jobs->cend() || *checked != current) {
                    changed = true;
                    break;
                }
                ++checked;
            }
            if (changed || checked != jobs->cend()) {
                sheet.ok = false;
                sheet.issues.insert(sheet.issues.begin(),
                                    {"changed", true, QStringLiteral("The waiting shots changed during the check. Press Start to check again.")});
            }
            self->log("Queue check: " + batch_preflight_text(sheet).replace(QLatin1Char('\n'), QStringLiteral(" | ")));
            done(sheet);
        }, Qt::QueuedConnection);
    });
}

}  // namespace rudra::app
