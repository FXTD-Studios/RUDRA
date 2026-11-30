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

#include <algorithm>

#include "aces_engine.hpp"
#include "paths.hpp"
#include "batch_page.hpp"
#include "batch_preflight.hpp"
#include "genfill_job.hpp"
#include "edl.hpp"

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
        if (!batch_->load_warning().isEmpty()) log("Batch: " + batch_->load_warning());
    }
    return *batch_;
}

BatchRunner& MainWindow::batch_runner() {
    if (!batch_runner_) {
        batch_runner_ = std::make_unique<BatchRunner>(batch_queue(), [this] { return aces_engine(); });
        batch_runner_->changed = [this] { batch_changed(); };
        batch_runner_->log = [this](const QString& line) { log("Batch: " + line); };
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
        batch_runner_->fill = [this](const BatchJob& j, QString* why, std::function<void(bool, const QString&)> done) {
            return start_genfill_with(j.out, j.choice.ai, j.out,
                                      [done](bool ok, const QString& text) { done(ok, text); }, why);
        };
    }
    return *batch_runner_;
}

void MainWindow::batch_changed() {
    if (batch_page_) batch_page_->refresh();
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

QString MainWindow::render_dir() const {
    auto* d = findChild<QLineEdit*>("renderDir");
    return d ? d->text().trimmed() : QString();
}

int MainWindow::render_start() const {
    auto* s = findChild<QSpinBox*>("renderStart");
    return s ? s->value() : 1001;
}

bool MainWindow::batch_add_current(QString* why, const QString& dir) {
    auto refuse = [why](const QString& w) {
        if (why) *why = w;
        return false;
    };
    if (frames_.empty()) return refuse(QStringLiteral("Open a shot first."));
    // 1.5: Ctrl+B (no folder given) uses the Batch tab's folder when one was chosen there, else the Deliver tab's.
    QString folder = dir;
    if (folder.isEmpty()) folder = QSettings().value("batch/renderDir").toString().trimmed();
    if (folder.isEmpty()) folder = render_dir();
    if (folder.isEmpty()) return refuse(QStringLiteral("Choose a render folder first (Deliver tab)."));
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
    auto& q = batch_queue();
    const auto ids = q.add({shot}, deliver_, folder, render_start(),
                           {aces_trims_.strength, aces_trims_.saturation, aces_trims_.peak_nits, aces_trims_.exposure_ev, aces_trims_.contrast});
    if (BatchJob* j = q.find(ids.front())) {   // the conform's timecode and reel, as the Deliver tab has them
        if (deliver_.output == "still" && shot.kind == "movie") j->first = j->last = current_;
        j->timecode = render_timecode();
        j->reel = render_reel();
        j->source_display = aces_source_display_;
        q.touch();
    }
    // The Deliver tab's name, when there is one, is the render's name.
    if (const QString name = findChild<QLineEdit*>("renderName")->text().trimmed(); !name.isEmpty() && name != "master")
        q.rename(ids.front(), name);
    log(QStringLiteral("Batch: added %1 (%2 in the queue)").arg(shot.title).arg(q.jobs().size()));
    if (statusBar()) statusBar()->showMessage(QStringLiteral("Added %1 to the batch queue").arg(shot.title), 5000);
    return true;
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
    log("Batch: " + text);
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
        QMetaObject::invokeMethod(qApp, [self, items, drives, gpu, done] {
            if (!self) return;
            const BatchPreflight p = batch_preflight(items, drives, gpu);
            self->log("Batch check: " + batch_preflight_text(p).replace(QLatin1Char('\n'), QStringLiteral(" | ")));
            done(p);
        }, Qt::QueuedConnection);
    });
}

BatchPreflight MainWindow::batch_check() {
    std::vector<const BatchJob*> waiting;
    for (const auto& j : batch_queue().jobs())
        if (j.status == "pending") waiting.push_back(&j);
    std::vector<BatchPreflightItem> items;
    std::vector<BatchPreflightDrive> drives;
    batch_preflight_gather(waiting, &items, &drives);
    const BatchPreflight p = batch_preflight(items, drives, waiting.empty() ? -1 : genfill_gpu_load().first);
    log("Batch check: " + batch_preflight_text(p).replace(QLatin1Char('\n'), QStringLiteral(" | ")));
    return p;
}

}  // namespace rudra::app
