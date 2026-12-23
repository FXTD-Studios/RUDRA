// The editor-style timeline's window side (1.5, 4 Dec 2026): in and out, markers, the J K L shuttle, the loop, the
// analysis lanes kept current, and the shot's in/out and markers kept between sessions (timeline/<shot>).
#include "main_window.hpp"
#include "theme.hpp"

#include <QCheckBox>
#include <QCryptographicHash>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QMessageBox>
#include <QSpinBox>
#include <QStorageInfo>
#include <QVBoxLayout>
#include <QDateTime>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QKeyEvent>
#include <QLabel>
#include <QPushButton>
#include <QSettings>
#include <QSlider>
#include <QStatusBar>

#include <algorithm>
#include <cmath>

#include "aces_engine.hpp"
#include "disk_cache.hpp"
#include "paths.hpp"
#include "rudra/engine/frame_engine.hpp"
#include "widgets.hpp"

namespace rudra::app {

namespace {
// The shuttle's steps, as J and L walk them: 4x, 2x, 1x backward, stopped, 1x, 2x, 4x forward.
constexpr int kShuttleSpeeds[] = {-4, -2, -1, 0, 1, 2, 4};
constexpr int kShuttleStop = 3;
}  // namespace

QString MainWindow::tl_shot_key() const {
    if (frames_.empty()) return {};
    if (!sequence_clip_.isEmpty()) return sequence_clip_;
    if (shot_sources_.size() == 1) return from_path(shot_sources_.front());
    return from_path(frames_.front());
}

int MainWindow::tl_shuttle_speed() const { return kShuttleSpeeds[std::clamp(shuttle_ + kShuttleStop, 0, 6)]; }

bool MainWindow::tl_loop() const { return tl_loop_ && tl_loop_->isChecked(); }

void MainWindow::sync_timeline_bar() {
    if (!tl_shuttle_) return;
    // The shuttle: the speed in use.
    const bool fwd = play_.isActive() || aces_playing_ || headroom_playing_ || aces_rt_playing_;
    const bool back = tl_reverse_ && tl_reverse_->isActive();
    tl_shuttle_->set_speed(back || fwd ? tl_shuttle_speed() : 0, fwd);
    // In and out on their chips, and how long between them.
    const double fps = play_fps();
    const int in = scrub_->in_point(), out = scrub_->out_point();
    if (tl_in_btn_) tl_in_btn_->setText(QStringLiteral("I  %1").arg(in >= 0 ? ScrubBar::timecode(in, fps) : QStringLiteral("\u2014")));
    if (tl_out_btn_) tl_out_btn_->setText(QStringLiteral("O  %1").arg(out >= 0 ? ScrubBar::timecode(out, fps) : QStringLiteral("\u2014")));
    if (in < 0 && out < 0) {
        tl_inout_->setText(QString());
    } else {
        const int a = std::max(0, in), b = out >= 0 ? out : int(frames_.size()) - 1;
        const int len = std::max(0, b - a + 1);
        const int rate = std::max(1, int(std::lround(fps)));
        tl_inout_->setText(QStringLiteral("%1:%2 \u00b7 %3 f").arg(len / rate).arg(len % rate, 2, 10, QLatin1Char('0')).arg(len));
    }
    tl_sync_position();
}

void MainWindow::tl_sync_position() {
    if (!tl_pos_) return;
    const int n = int(frames_.size());
    if (tl_count_) tl_count_->setText(n == 0 ? QString() : QStringLiteral("%1 / %2").arg(current_ + 1).arg(n));
    if (n == 0) {
        tl_pos_->setText(QString());
        return;
    }
    tl_pos_->setText(QStringLiteral("/ %1 \u00b7 frame %2 of %3").arg(ScrubBar::timecode(n, play_fps())).arg(current_ + 1).arg(n));
}

void MainWindow::tl_sync_markers() {
    if (!tl_marker_count_) return;
    const auto& marks = scrub_->markers();
    tl_marker_count_->setText(marks.empty() ? QStringLiteral("No markers \u00b7 M adds one")
                                            : QStringLiteral("%1 marker%2 \u00b7 hover a flag for its note \u00b7 M adds one")
                                                  .arg(marks.size())
                                                  .arg(marks.size() == 1 ? "" : "s"));
}

void MainWindow::tl_set_in_out(int in, int out) {
    if (!scrub_) return;
    scrub_->set_in_out(in, out);
    tl_save();
    sync_timeline_bar();
    sync_deliver();   // 1.5: Deliver's Frames follows in and out
}

void MainWindow::tl_mark_in(int frame) {
    if (frames_.empty()) return;
    int out = scrub_->out_point();
    if (out >= 0 && out < frame) out = -1;   // an in after the out: the out goes, as an editor's does
    tl_set_in_out(frame, out);
    log(QStringLiteral("timeline: in at %1").arg(ScrubBar::timecode(frame, play_fps())));
}

void MainWindow::tl_mark_out(int frame) {
    if (frames_.empty()) return;
    int in = scrub_->in_point();
    if (in >= 0 && in > frame) in = -1;
    tl_set_in_out(in, frame);
    log(QStringLiteral("timeline: out at %1").arg(ScrubBar::timecode(frame, play_fps())));
}

void MainWindow::tl_add_marker(int frame, bool ask_note) {
    if (frames_.empty()) return;
    QString note;
    if (ask_note && isVisible()) {
        bool ok = false;
        note = QInputDialog::getText(this, QStringLiteral("Marker"),
                                     QStringLiteral("A note for %1 (optional)").arg(ScrubBar::timecode(frame, play_fps())),
                                     QLineEdit::Normal, QString(), &ok);
        if (!ok) return;
    }
    auto m = scrub_->markers();
    for (auto& e : m)
        if (e.frame == frame) {   // one marker a frame: a second updates its note
            e.note = note.isEmpty() ? e.note : note;
            scrub_->set_markers(m);
            tl_save();
            return;
        }
    QString who = qEnvironmentVariable("USERNAME", qEnvironmentVariable("USER"));
    if (!who.isEmpty()) who[0] = who[0].toUpper();
    m.push_back({frame, QColor(0x0a, 0x84, 0xff), note.trimmed(), who, QDateTime::currentMSecsSinceEpoch()});
    scrub_->set_markers(std::move(m));
    tl_save();
    log(QStringLiteral("timeline: marker at %1%2").arg(ScrubBar::timecode(frame, play_fps()),
                                                       note.isEmpty() ? QString() : QStringLiteral(": ") + note));
}

void MainWindow::tl_edit_marker(int index) {
    auto m = scrub_->markers();
    if (index < 0 || index >= int(m.size())) return;
    bool ok = false;
    const QString note = QInputDialog::getText(this, QStringLiteral("Marker"),
                                               QStringLiteral("Note at %1").arg(ScrubBar::timecode(m[std::size_t(index)].frame, play_fps())),
                                               QLineEdit::Normal, m[std::size_t(index)].note, &ok);
    if (!ok) return;
    m[std::size_t(index)].note = note.trimmed();
    scrub_->set_markers(std::move(m));
    tl_save();
}

void MainWindow::tl_remove_marker(int index) {
    auto m = scrub_->markers();
    if (index < 0 || index >= int(m.size())) return;
    m.erase(m.begin() + index);
    scrub_->set_markers(std::move(m));
    tl_save();
}

void MainWindow::tl_recolour_marker(int index, QColor c) {
    auto m = scrub_->markers();
    if (index < 0 || index >= int(m.size())) return;
    m[std::size_t(index)].colour = c;
    scrub_->set_markers(std::move(m));
    tl_save();
}

// ---- kept between sessions -----------------------------------------------------------------------------------

QJsonObject MainWindow::tl_json() const {
    if (!scrub_ || tl_shot_.isEmpty()) return {};
    QJsonArray marks;
    for (const auto& m : scrub_->markers())
        marks.append(QJsonObject{{"frame", m.frame}, {"colour", m.colour.name()}, {"note", m.note}, {"who", m.who},
                                 {"added", double(m.added)}});
    if (scrub_->in_point() < 0 && scrub_->out_point() < 0 && marks.isEmpty()) return {};
    return QJsonObject{{"in", scrub_->in_point()}, {"out", scrub_->out_point()}, {"markers", marks}};
}

void MainWindow::tl_save() {
    tl_sync_markers();
    if (tl_shot_.isEmpty() || !scrub_) return;
    mark_dirty();   // 1.5: the timeline is part of the project
    const QJsonObject o = tl_json();
    QJsonArray marks = o.value("markers").toArray();
    const QString key = QStringLiteral("timeline/") +
                        QString::fromLatin1(QCryptographicHash::hash(tl_shot_.toUtf8(), QCryptographicHash::Sha1).toHex().left(20));
    if (scrub_->in_point() < 0 && scrub_->out_point() < 0 && marks.isEmpty()) QSettings().remove(key);
    else QSettings().setValue(key, QJsonDocument(o).toJson(QJsonDocument::Compact));
}

void MainWindow::tl_load() {
    if (!scrub_) return;
    tl_shot_ = tl_shot_key();
    scrub_->set_fps(play_fps());
    shuttle_ = 0;
    if (tl_shot_.isEmpty()) {
        tl_sync_markers();
        sync_timeline_bar();
        return;
    }
    const QString key = QStringLiteral("timeline/") +
                        QString::fromLatin1(QCryptographicHash::hash(tl_shot_.toUtf8(), QCryptographicHash::Sha1).toHex().left(20));
    QJsonObject o = QJsonDocument::fromJson(QSettings().value(key).toByteArray()).object();
    if (tl_pending_set_) {   // 1.5: a project's own timeline wins over this machine's memory of the shot
        o = tl_pending_;
        tl_pending_set_ = false;
        tl_pending_ = {};
        if (o.isEmpty()) QSettings().remove(key);
        else QSettings().setValue(key, QJsonDocument(o).toJson(QJsonDocument::Compact));
    }
    std::vector<ScrubBar::Marker> marks;
    for (const auto& v : o.value("markers").toArray()) {
        const QJsonObject m = v.toObject();
        const int f = m.value("frame").toInt(-1);
        if (f < 0 || f >= int(frames_.size())) continue;
        marks.push_back({f, QColor(m.value("colour").toString(theme_colour(QStringLiteral("accent")).name())), m.value("note").toString(),
                         m.value("who").toString(), qint64(m.value("added").toDouble())});
    }
    scrub_->set_markers(std::move(marks));
    scrub_->set_in_out(o.value("in").toInt(-1), o.value("out").toInt(-1));
    tl_refresh_flags();
    tl_sync_markers();
    sync_timeline_bar();
    sync_deliver();
    if (!tl_flags_timer_) {   // the cache and AI fill lanes follow the engine and the fill
        tl_flags_timer_ = new QTimer(this);
        tl_flags_timer_->setInterval(700);
        connect(tl_flags_timer_, &QTimer::timeout, this, [this] { tl_refresh_flags(); });
        tl_flags_timer_->start();
    }
}

void MainWindow::tl_refresh_flags() {
    if (!scrub_ || frames_.empty() || scrub_->count() != int(frames_.size())) return;
    const int n = int(frames_.size());
    const bool learned = aces_cache_key_ == aces_cache_key() && aces_cache_.size() == frames_.size();
    auto& disk = DiskFrameCache::instance();
    for (int i = 0; i < n; ++i) {
        const bool ram = (learned && aces_cache_[std::size_t(i)] != nullptr) || (engine_ && engine_->is_cached(i));
        scrub_->set_flag(i, ScrubBar::Cached, ram);
        scrub_->set_flag(i, ScrubBar::DiskCached, learned && disk.has(aces_disk_id_, i));
        // AI fill: the frames the last finished fill made for this shot.
        scrub_->set_flag(i, ScrubBar::AiFill, i < fill_view_files_.size() && !fill_view_files_[i].isEmpty());
    }
    tl_sync_cache_button();
}

void MainWindow::tl_sync_cache_button() {
    if (!tl_cache_) return;
    auto gb = [](double bytes) { return bytes >= 1e9 ? QStringLiteral("%1 GB").arg(bytes / 1073741824.0, 0, 'f', 1)
                                                      : QStringLiteral("%1 MB").arg(bytes / 1048576.0, 0, 'f', 0); };
    auto& disk = DiskFrameCache::instance();
    QString text = QStringLiteral("Cache  RAM %1 / %2").arg(gb(double(aces_cache_bytes_)), gb(double(ram_cache_budget_bytes())));
    text += disk.enabled() ? QStringLiteral("  \u00b7  disk %1").arg(gb(double(disk.used_bytes()))) : QStringLiteral("  \u00b7  disk off");
    tl_cache_->setText(text);
}

// 1.5: the first time frames go to the disk cache, a one-time note says where, and offers a faster drive. Never
// modal (it would stop the frames being made), never again once answered or closed.
void MainWindow::maybe_ask_cache_folder() {
    QSettings st;
    if (st.value("cache/askedDir", false).toBool() || !st.value("cache/diskDir").toString().isEmpty() ||
        !qEnvironmentVariable("RUDRA_FRAME_CACHE").isEmpty() || !isVisible())
        return;
    st.setValue("cache/askedDir", true);
    auto& disk = DiskFrameCache::instance();
    QDir().mkpath(disk.root());
    const QStorageInfo where(disk.root());
    auto* box = new QMessageBox(QMessageBox::Information, QStringLiteral("Playback cache"),
                                QStringLiteral("Playback frames are kept on disk, so long shots play in real time and a "
                                               "shot opened again is not rendered twice.\n\nFolder: %1\nFree there: %2 GB "
                                               "(the cache keeps to %3 GB)\n\nA fast SSD (NVMe) plays best.")
                                    .arg(QDir::toNativeSeparators(disk.root()))
                                    .arg(double(where.bytesAvailable()) / 1073741824.0, 0, 'f', 0)
                                    .arg(double(disk.limit_bytes()) / 1073741824.0, 0, 'f', 0),
                                QMessageBox::NoButton, this);
    box->setObjectName("cacheFolderNote");
    box->setAttribute(Qt::WA_DeleteOnClose);
    box->addButton(QStringLiteral("Keep this folder"), QMessageBox::AcceptRole);
    QPushButton* pick = box->addButton(QStringLiteral("Choose a folder\u2026"), QMessageBox::ActionRole);
    connect(pick, &QPushButton::clicked, this, [this] {
        const QString f = QFileDialog::getExistingDirectory(this, QStringLiteral("Disk cache folder (a fast SSD)"),
                                                            DiskFrameCache::instance().root());
        if (f.isEmpty()) return;
        DiskFrameCache::instance().set_root(f);
        log(QStringLiteral("cache: playback frames go to %1").arg(QDir::toNativeSeparators(f)));
        tl_refresh_flags();
    });
    box->open();
}

void MainWindow::open_cache_settings() {
    auto& disk = DiskFrameCache::instance();
    QDialog d(this);
    d.setObjectName("cacheSettings");
    d.setWindowTitle(QStringLiteral("Playback cache"));
    auto* v = new QVBoxLayout(&d);
    auto* intro = new QLabel(QStringLiteral(
        "Frames the learned model makes for playback are kept in RAM, and on disk so a shot longer than RAM still "
        "plays in real time and a shot opened again does not render twice. A fast SSD (NVMe) is best."), &d);
    intro->setWordWrap(true);
    if (studio_preview_) {
        v->setContentsMargins(24,22,24,20);
        v->setSpacing(14);
        auto* title=new QLabel(tr("Playback cache"),&d);
        title->setProperty("role","title");
        v->addWidget(title);
        intro->setToolTip(intro->text());
        intro->setText(tr("Reuse rendered frames from memory and disk. An SSD works best for longer shots."));
    }
    v->addWidget(intro);
    auto* grid = new QGridLayout;
    if (studio_preview_) grid->setVerticalSpacing(12);
    // RAM
    const std::uint64_t phys = physical_memory_bytes();
    auto* ram_auto = new QCheckBox(QStringLiteral("RAM: automatic (a quarter of this machine's %1 GB)").arg(double(phys) / 1073741824.0, 0, 'f', 0), &d);
    ram_auto->setObjectName("cacheRamAuto");
    auto* ram = new QSpinBox(&d);
    ram->setObjectName("cacheRamGB");
    ram->setRange(1, std::max(2, int(phys / 1073741824ull)));
    ram->setSuffix(QStringLiteral(" GB"));
    const int set_mb = QSettings().value("aces/playCacheMB", 0).toInt();
    ram_auto->setChecked(set_mb <= 0);
    ram->setValue(int(std::lround(double(ram_cache_budget_bytes()) / 1073741824.0)));
    ram->setEnabled(set_mb > 0);
    connect(ram_auto, &QCheckBox::toggled, ram, [ram](bool on) { ram->setEnabled(!on); });
    grid->addWidget(ram_auto, 0, 0, 1, 2);
    grid->addWidget(new QLabel(QStringLiteral("RAM for playback"), &d), 1, 0);
    grid->addWidget(ram, 1, 1);
    // disk
    auto* disk_on = new QCheckBox(QStringLiteral("Keep playback frames on disk"), &d);
    disk_on->setObjectName("cacheDiskOn");
    disk_on->setChecked(disk.enabled());
    grid->addWidget(disk_on, 2, 0, 1, 2);
    auto* folder = new QLineEdit(disk.root(), &d);
    folder->setObjectName("cacheDiskDir");
    auto* browse = new QPushButton(QStringLiteral("Choose\u2026"), &d);
    connect(browse, &QPushButton::clicked, &d, [&d, folder] {
        const QString f = QFileDialog::getExistingDirectory(&d, QStringLiteral("Disk cache folder (a fast SSD)"), folder->text());
        if (!f.isEmpty()) folder->setText(f);
    });
    auto* frow = new QHBoxLayout;
    frow->addWidget(folder, 1);
    frow->addWidget(browse);
    grid->addWidget(new QLabel(QStringLiteral("Folder"), &d), 3, 0);
    grid->addLayout(frow, 3, 1);
    auto* limit = new QSpinBox(&d);
    limit->setObjectName("cacheDiskGB");
    limit->setRange(1, 8192);
    limit->setSuffix(QStringLiteral(" GB"));
    limit->setValue(int(disk.limit_bytes() / 1073741824ull));
    grid->addWidget(new QLabel(QStringLiteral("Disk limit"), &d), 4, 0);
    grid->addWidget(limit, 4, 1);
    v->addLayout(grid);
    auto* used = new QLabel(&d);
    used->setObjectName("cacheDiskUsed");
    auto sync_used = [used, &disk] {
        used->setText(QStringLiteral("On disk now: %1 GB (the shots used longest ago go first past the limit)")
                          .arg(double(disk.used_bytes()) / 1073741824.0, 0, 'f', 2));
    };
    sync_used();
    v->addWidget(used);
    auto* clear = new QPushButton(QStringLiteral("Clear the disk cache"), &d);
    clear->setObjectName("cacheClear");
    connect(clear, &QPushButton::clicked, &d, [this, sync_used, &disk] {
        disk.clear();
        sync_used();
        tl_refresh_flags();
        log(QStringLiteral("cache: the disk cache was cleared"));
    });
    v->addWidget(clear, 0, Qt::AlignLeft);
    auto* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &d);
    connect(bb, &QDialogButtonBox::accepted, &d, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    v->addWidget(bb);
    if (d.exec() != QDialog::Accepted) return;
    QSettings().setValue("aces/playCacheMB", ram_auto->isChecked() ? 0 : ram->value() * 1024);
    disk.set_enabled(disk_on->isChecked());
    if (folder->text() != disk.root()) disk.set_root(folder->text().trimmed());
    disk.set_limit_gb(limit->value());
    log(QStringLiteral("cache: RAM %1, disk %2 (%3, up to %4 GB)")
            .arg(ram_auto->isChecked() ? QStringLiteral("automatic") : QStringLiteral("%1 GB").arg(ram->value()),
                 disk_on->isChecked() ? QStringLiteral("on") : QStringLiteral("off"), disk.root())
            .arg(limit->value()));
    tl_refresh_flags();
}

// ---- J K L ----------------------------------------------------------------------------------------------------

void MainWindow::tl_stop_reverse() {
    if (tl_reverse_ && tl_reverse_->isActive()) {
        tl_reverse_->stop();
        if (btn_play_) btn_play_->set_glyph(IconButton::Glyph::Play);
    }
    if (shuttle_ < 0) shuttle_ = 0;
    sync_timeline_bar();
}

void MainWindow::tl_reverse_tick() {
    if (frames_.empty() || waiting_) return;   // a frame on its way: the next step when it is shown
    const int n = int(frames_.size());
    const int lo = std::max(0, scrub_->in_point());
    const int hi = scrub_->out_point() >= 0 ? scrub_->out_point() : n - 1;
    int next = current_ + tl_shuttle_speed();   // negative
    if (next < lo) {
        if (!tl_loop()) {
            step_to(lo);
            tl_stop_reverse();
            shuttle_ = 0;
            sync_timeline_bar();
            return;
        }
        next = hi;
    }
    step_to(next);
}

void MainWindow::tl_shuttle(int dir) {
    if (frames_.size() < 2) return;
    if (dir == 0) {   // K
        tl_stop_reverse();
        if (play_.isActive() || aces_playing_ || headroom_playing_ || aces_rt_playing_) stop_playback();
        shuttle_ = 0;
        sync_timeline_bar();
        return;
    }
    const bool reverse_on = tl_reverse_ && tl_reverse_->isActive();
    const bool forward_on = play_.isActive() || aces_playing_ || headroom_playing_ || aces_rt_playing_;
    if (dir > 0) {   // L
        if (reverse_on) {   // backward: L slows it, then stops
            shuttle_ = std::min(0, shuttle_ + 1);
            if (shuttle_ == 0) tl_stop_reverse();
            sync_timeline_bar();
            return;
        }
        if (!forward_on) {
            toggle_play();   // at the speed menu's speed
        } else {
            shuttle_ = std::clamp(std::max(shuttle_, 1) + 1, 1, 3);
        }
        sync_timeline_bar();
        return;
    }
    // J
    if (forward_on) {   // forward: J slows it, then stops
        shuttle_ = std::max(0, shuttle_ - 1);
        if (shuttle_ == 0) stop_playback();
        sync_timeline_bar();
        return;
    }
    shuttle_ = std::clamp(std::min(shuttle_, -1) - (reverse_on ? 1 : 0), -3, -1);
    if (!reverse_on) {
        if (!tl_reverse_) {
            tl_reverse_ = new QTimer(this);
            connect(tl_reverse_, &QTimer::timeout, this, [this] { tl_reverse_tick(); });
        }
        tl_reverse_->setInterval(std::max(1, int(std::lround(1000.0 / play_fps()))));
        tl_reverse_->start();
        if (btn_play_) btn_play_->set_glyph(IconButton::Glyph::Pause);
        log(QStringLiteral("playing backward as frames come (J again: faster; L or K: stop)"));
    }
    sync_timeline_bar();
}

bool MainWindow::tl_key(QKeyEvent* e) {
    if (e->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier)) return false;
    const int n = int(frames_.size());
    if (n == 0) return false;
    const bool shift = e->modifiers() & Qt::ShiftModifier;
    auto go = [this, n](int f) {
        halt_playback();
        tl_stop_reverse();
        step_to(std::clamp(f, 0, n - 1));
    };
    switch (e->key()) {
    case Qt::Key_I: tl_mark_in(current_); return true;
    case Qt::Key_O: tl_mark_out(current_); return true;
    case Qt::Key_M: tl_add_marker(current_, !shift); return true;
    case Qt::Key_J: tl_shuttle(-1); return true;
    case Qt::Key_K: tl_shuttle(0); return true;
    case Qt::Key_L: tl_shuttle(1); return true;
    case Qt::Key_Left: go(current_ - (shift ? int(std::lround(play_fps())) : 1)); return true;
    case Qt::Key_Right: go(current_ + (shift ? int(std::lround(play_fps())) : 1)); return true;
    case Qt::Key_Home: go(shift ? 0 : std::max(0, scrub_->in_point())); return true;
    case Qt::Key_End: go(shift ? n - 1 : (scrub_->out_point() >= 0 ? scrub_->out_point() : n - 1)); return true;
    case Qt::Key_Up:
    case Qt::Key_Down: {   // the previous / next marker
        const auto& m = scrub_->markers();
        int target = -1;
        if (e->key() == Qt::Key_Down) {
            for (const auto& k : m)
                if (k.frame > current_) { target = k.frame; break; }
        } else {
            for (auto it = m.rbegin(); it != m.rend(); ++it)
                if (it->frame < current_) { target = it->frame; break; }
        }
        if (target >= 0) go(target);
        return true;
    }
    default: return false;
    }
}

}  // namespace rudra::app
