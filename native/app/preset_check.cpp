#include "preset_check.hpp"

#include <QApplication>
#include <QScreen>
#include <QAbstractButton>
#include <QComboBox>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLineEdit>
#include <QMessageBox>
#include <QSaveFile>
#include <QSet>
#include <QThread>
#include <QTimer>

#include <cstdio>
#include <functional>

#include <QImage>

#include <algorithm>
#include <memory>
#include <vector>

#include "deliver_choice.hpp"
#include "main_window.hpp"

#ifdef RUDRA_APP_VIEWER
#include "rudra/render/viewer_window.hpp"
#endif

namespace rudra::app {
namespace {
QJsonObject choice_json(const DeliverChoice& c) {
    return QJsonObject{{"source", c.source}, {"output", c.output}, {"image", c.image}, {"gamut", c.gamut},
                       {"encoding", c.encoding}, {"bits", c.bits}, {"pq_peak", c.pq_peak}, {"codec", c.codec},
                       {"exr_compression", c.exr_compression}, {"size", c.size}};
}
// Every file under dir, relative, with its size (an EXR sequence writes a folder of frames).
QJsonObject files_under(const QString& dir) {
    QJsonObject out;
    QDir root(dir);
    std::function<void(const QString&)> walk = [&](const QString& sub) {
        QDir d(root.filePath(sub));
        for (const QFileInfo& fi : d.entryInfoList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
            const QString rel = sub.isEmpty() ? fi.fileName() : sub + "/" + fi.fileName();
            if (fi.isDir()) walk(rel);
            else out[rel] = qint64(fi.size());
        }
    };
    walk({});
    return out;
}
}  // namespace

int run_preset_check(MainWindow& w, const PresetCheckArgs& a) {
    if (QFileInfo::exists(a.report)) {
        std::fprintf(stderr, "Preset report already exists; choose a fresh report path.\n");
        return 1;
    }
    QJsonObject report;
    report["schema"] = "rudra-preset-check-v1";
    report["movie"] = a.movie;
    report["out"] = a.out;
    QJsonArray dialogs;
    QTimer dialog_watch;   // a dialog nobody answers would stop the check: record it and close it
    QObject::connect(&dialog_watch, &QTimer::timeout, [&] {
        for (QWidget* widget : QApplication::topLevelWidgets())
            if (auto* box = qobject_cast<QMessageBox*>(widget); box && box->isVisible()) {
                dialogs.append(QJsonObject{{"title", box->windowTitle()}, {"text", box->text()}});
                box->reject();
            }
    });
    dialog_watch.start(10);
    auto wait_for = [&](const std::function<bool()>& done, int ms) {
        QElapsedTimer t;
        t.start();
        while (!done()) {
            if (t.elapsed() >= ms) return false;
            QApplication::processEvents(QEventLoop::AllEvents, 20);
            QThread::msleep(5);
        }
        return true;
    };
    bool all = true;
    auto step = [&](const QString& name, QJsonObject o, bool ok) {
        o["ok"] = ok;
        report[name] = o;
        all = all && ok;
        std::printf("  %-14s %s\n", qPrintable(name), ok ? "PASS" : "FAIL");
        std::fflush(stdout);
        return ok;
    };
    auto finish = [&]() {
        report["unexpected_dialogs"] = dialogs;
        report["verdict"] = all ? "PASS" : "FAIL";
        QSaveFile f(a.report);
        if (f.open(QIODevice::WriteOnly)) {
            f.write(QJsonDocument(report).toJson());
            f.commit();
        }
        std::printf("  => %s (%s)\n", all ? "PASS" : "FAIL", qPrintable(a.report));
        return all ? 0 : 1;
    };

    // Arguments
    const bool args_ok = QFileInfo(a.movie).isFile() && QFileInfo(a.out).isDir();
    if (!step("arguments", QJsonObject{{"movie_exists", QFileInfo(a.movie).isFile()}, {"out_is_folder", QFileInfo(a.out).isDir()}},
              args_ok))
        return finish();

    // Open the movie on the analytic route, the render folder set
    QElapsedTimer t;
    t.start();
    w.open_source(a.movie);
    const bool opened = wait_for([&] { return w.shot_is_video(); }, 60000);
    w.set_deliver("source", "analytic");
    if (auto* dir = w.findChild<QLineEdit*>("renderDir")) dir->setText(QDir::toNativeSeparators(a.out));
    if (!step("open", QJsonObject{{"video", w.shot_is_video()}, {"source", w.deliver_choice().source}, {"ms", qint64(t.elapsed())}},
              opened && w.deliver_choice().source == "analytic"))
        return finish();

    auto* menu = w.findChild<QComboBox*>("deliverFor");
    auto shown = [&] { return menu ? menu->currentData().toString() : QString(); };
    if (!step("menu", QJsonObject{{"found", menu != nullptr}, {"items", menu ? menu->count() : 0}}, menu && menu->count() == 4))
        return finish();

    const QStringList names = {"09V_hdr_tv", "09V_hlg", "09V_aces"};
    const QStringList ids = {"hdr_tv_1000", "phone_web_hlg", "aces_master"};
    for (int k = 0; k < ids.size(); ++k) {
        const QString id = ids[k];
        // Pick it as the "For" menu does (QComboBox::activated -> apply_deliver_for)
        const int index = menu->findData(id);
        menu->setCurrentIndex(index);
        w.apply_deliver_for(id);
        const DeliverChoice c = w.deliver_effective();
        QJsonObject o{{"preset", id}, {"menu_shows", shown()}, {"effective", choice_json(c)}};
        bool ok = index >= 0 && shown() == id;
        if (auto* name = w.findChild<QLineEdit*>("renderName")) name->setText(names[k]);
        // Render it as the Render button does, into a folder of its own
        const QJsonObject before = files_under(a.out);
        t.restart();
        dialogs = QJsonArray();
        w.deliver_render();
        wait_for([&] { return w.render_busy() || w.video_queues().running(); }, 10000);
        const bool ended = wait_for([&] { return !w.render_busy() && !w.video_queues().running(); }, a.timeout_ms);
        QApplication::processEvents();
        const QJsonObject after = files_under(a.out);
        QJsonObject written;
        for (auto it = after.begin(); it != after.end(); ++it)
            if (!before.contains(it.key())) written[it.key()] = it.value();
        o["render_ms"] = qint64(t.elapsed());
        o["ended"] = ended;
        o["written"] = written;
        o["dialogs"] = dialogs;
        ok = ok && ended && !written.isEmpty() && dialogs.isEmpty();
        // An export queue says how it ended
        for (auto it = written.begin(); it != written.end(); ++it)
            if (it.key().endsWith(".queue.json")) {
                const auto s = read_queue_state(QDir(a.out).filePath(it.key()).toStdString());
                o["queue_status"] = QString::fromStdString(s.status);
                if (!s.error.empty()) o["queue_error"] = QString::fromStdString(s.error);
                ok = ok && s.status == "complete";
            }
        step(id, o, ok);
    }

    // One choice changed by hand: the menu says Custom
    w.set_deliver("exr_compression", "zip");   // the ACES master preset writes it uncompressed
    QApplication::processEvents();
    step("custom", QJsonObject{{"changed", "exr_compression zip"}, {"menu_shows", shown()}}, shown() == "custom");
    return finish();
}

int run_view_check(MainWindow& w, const ViewCheckArgs& a) {
    if (QFileInfo::exists(a.report)) {
        std::fprintf(stderr, "View report already exists; choose a fresh report path.\n");
        return 1;
    }
    QJsonObject report;
    report["schema"] = "rudra-view-check-v1";
    report["movie"] = a.movie;
    report["frame"] = a.frame;
    auto pump = [](int ms) {
        QElapsedTimer t;
        t.start();
        while (t.elapsed() < ms) {
            QApplication::processEvents(QEventLoop::AllEvents, 20);
            QThread::msleep(5);
        }
    };
    auto wait_for = [&](const std::function<bool()>& done, int ms) {
        QElapsedTimer t;
        t.start();
        while (!done()) {
            if (t.elapsed() >= ms) return false;
            QApplication::processEvents(QEventLoop::AllEvents, 20);
            QThread::msleep(5);
        }
        return true;
    };
    bool all = true;
    auto finish = [&]() {
        report["verdict"] = all ? "GRABBED" : "FAIL";
        QSaveFile f(a.report);
        const auto data = QJsonDocument(report).toJson();
        if (!f.open(QIODevice::WriteOnly) || f.write(data) != data.size() || !f.commit()) return 1;
        std::printf("  => %s (%s)\n", all ? "GRABBED" : "FAIL", qPrintable(a.report));
        return all ? 0 : 1;
    };
    if (!QFileInfo(a.movie).isFile() || !QFileInfo(a.out).isDir()) {
        report["problem"] = "movie or out folder missing";
        all = false;
        return finish();
    }
#ifndef RUDRA_APP_VIEWER
    report["problem"] = "this build has no GPU viewer";
    all = false;
    return finish();
#else
    w.open_source(a.movie);
    if (!wait_for([&] { return w.shot_is_video(); }, a.timeout_ms)) {
        report["problem"] = "the movie did not open";
        all = false;
        return finish();
    }
    auto fail = [&](const QString& why) {
        report["problem"] = why;
        all = false;
        return finish();
    };
    report["frame_count"] = int(w.frame_count());
    if (a.frame < 0 || std::size_t(a.frame) >= w.frame_count()) return fail("frame outside the movie");
    auto presented = [&](int index) {
        return wait_for([&] {
            return w.current_index() == index && w.presented_index() == index && w.frame_sdr() && !w.frame_proxy();
        }, a.timeout_ms);
    };
    auto* v = w.viewer();
    w.showNormal();
    const auto args = QApplication::arguments();
    const auto screen_arg = args.indexOf("--view-screen");
    QScreen* target = nullptr;
    if (screen_arg >= 0) {
        bool ok = false;
        const int index = args.value(screen_arg + 1).toInt(&ok);
        const auto screens = QApplication::screens();
        if (!ok || index < 0 || index >= screens.size()) return fail("invalid --view-screen index");
        target = screens[index];
        w.setScreen(target);
        w.move(target->availableGeometry().center() - w.rect().center());
    }
    w.raise();
    w.activateWindow();
    wait_for([&] { return v && v->isExposed(); }, 10000);
    if (!v || !v->isExposed()) {
        report["problem"] = "the viewer is not on screen (keep the window visible)";
        all = false;
        return finish();
    }
    // Optional timing pass for --view-check --playback-check. Keep the
    // normal viewer and diagnostic paths unchanged when it is absent.
    if (a.playback && QApplication::arguments().contains("--playback-benchmark")) {
        auto* loop = w.findChild<QAbstractButton*>("timelineLoop");
        if (!loop || w.frame_count() < 2 || w.using_model()) return fail("expected an analytic movie and timeline");
        loop->setChecked(false);
        const bool keep = QApplication::arguments().contains("--every-frame");
        if (keep) w.set_playback_realtime(false);
        report["mode"] = keep ? "every-frame" : "default";
        if (QApplication::arguments().contains("--scopes-open") && !w.scopes_wanted()) w.run("scopes");
        if (QApplication::arguments().contains("--scopes-closed") && w.scopes_wanted()) w.run("scopes");
        report["scopes_open"] = w.scopes_wanted();
        QJsonArray passes;
        for (int pass = 0; pass < 2; ++pass) {
            w.run("first");
            if (!presented(0)) return fail("first frame did not decode");
            const int width = w.frame_sdr()->width(), height = w.frame_sdr()->height();
            QElapsedTimer clock;
            const auto before_submit = v->status();
            clock.start();
            w.run("play");
            if (!w.playing()) return fail("playback did not start");
            QJsonArray samples;
            int count = 0;
            const int initial_scopes = w.live_scope_updates();
            QJsonArray scope_samples;
            int scopes = 0;
            int preview_width = 0;
            while (w.playing() && clock.elapsed() < 240000) {
                // Let Qt wake on the next timer, input or posted frame.
                // Sleeping between polls can stall both delivery and drawing.
                QApplication::processEvents(QEventLoop::AllEvents | QEventLoop::WaitForMoreEvents);
                const auto st = w.playback_stats();
                const int updates = w.live_scope_updates() - initial_scopes;
                if (updates != scopes) {
                    scopes = updates;
                    scope_samples.append(QJsonObject{{"ms", clock.elapsed()}, {"shown", st.shown}, {"updates", scopes}});
                }
                if (st.shown != count) {
                    count = st.shown;
                    if (w.frame_sdr()) preview_width = w.frame_sdr()->width();
                    samples.append(QJsonObject{{"ms", clock.elapsed()}, {"shown", count}, {"skipped", st.skipped}});
                }
                if (!w.isVisible() || !v->isExposed()) return fail("viewer hidden during timing");
            }
            const auto stats = w.playback_stats();
            const auto elapsed = clock.elapsed();
            const auto after_submit = v->status();
            const auto submissions = after_submit.playback_submissions - before_submit.playback_submissions;
            if (w.playing() || elapsed <= 0 || stats.shown == 0) return fail("playback failed to finish");
            if (!presented(int(w.frame_count()) - 1)) return fail("last frame failed to settle");
            if (w.frame_sdr()->width() != width || w.frame_sdr()->height() != height)
                return fail("paused preview dimensions changed");
            passes.append(QJsonObject{{"viewer_submissions", submissions},
                                      {"viewer_draws", after_submit.frames - before_submit.frames},
                                      {"gpu_scope_updates", w.live_scope_updates() - initial_scopes}, {"elapsed_ms", elapsed}, {"shown", stats.shown}, {"skipped", stats.skipped},
                                      {"preview_width", preview_width}, {"paused_width", width},
                                      {"paused_ms", clock.elapsed() - elapsed}, {"samples", samples},
                                      {"scope_samples", scope_samples}});
            report["passes"] = passes;
            report["max_gpu_scope_lag_frames"] = w.scope_lag_max();
            std::printf("pass %d: %d delivered, %d skipped, %.3f seconds\n", pass + 1,
                        stats.shown, stats.skipped, double(elapsed) / 1000.);
            std::fflush(stdout);
        }
    } else if (a.playback) {
        w.run("first");
        if (!presented(0)) return fail("first frame did not decode");
        w.set_playback_realtime(false);
        w.run("play");
        // The next tick invalidates presented_index while its successor decodes. Count successful deliveries.
        const bool advanced = wait_for([&] { return w.playback_stats().shown >= 12; }, a.timeout_ms);
        if (w.playing()) w.run("play");
        const auto stats = w.playback_stats();
        report["played"] = stats.shown;
        report["skipped"] = stats.skipped;
        report["seconds"] = stats.seconds;
        if (!advanced || w.current_index() <= 0) return fail("playback did not advance");
        if (!presented(w.current_index())) return fail("paused frame failed");
        w.run("last");
        if (!presented(int(w.frame_count()) - 1)) return fail("last frame was not delivered");
        w.run("first");
        if (!presented(0)) return fail("backward seek failed");
        const bool maximized = w.isMaximized();
        w.set_picture_only(true);
        if (!wait_for([&] { return w.isFullScreen() && v->isExposed(); }, 5000)) return fail("full screen failed");
        w.run("next");
        if (!presented(1)) return fail("full screen stepping failed");
        w.set_picture_only(false);
        if (!wait_for([&] { return !w.isFullScreen() && w.isMaximized() == maximized && v->isExposed(); }, 5000))
            return fail("window did not return from full screen");
        report["fullscreen_roundtrip"] = true;
    }
    w.run("first");
    for (int i = 0; i < a.frame; ++i) w.run("next");
    if (!presented(a.frame)) return fail("requested frame was not delivered");
    report["frame_shown"] = w.presented_index();
    std::vector<const char*> views{"sdr", "sdr_graded", "model"};
    if (QApplication::arguments().contains("--wipe-check"))
        views.insert(views.end(), {"wipe100", "sdr_203", "wipe100_after203", "wipe203", "wipe100_203",
                                   "wipe100_203_quarter", "wipe100_203_threequarters", "wipe100_203_center",
                                   "wipe203_100", "wipeCurve_100", "wipe203_Curve", "wipe100_return"});
    for (const char* show : views) {
        const auto label = QString::fromLatin1(show);
        if (label == "wipe100_203") w.session().set_wipe_sources("sdr_graded", "sdr_203");
        else if (label == "wipe100_203_quarter") w.session().set_wipe(0.25);
        else if (label == "wipe100_203_threequarters") w.session().set_wipe(0.75);
        else if (label == "wipe100_203_center") w.session().set_wipe(0.5);
        else if (label == "wipe203_100") w.session().set_wipe_sources("sdr_203", "sdr_graded");
        else if (label == "wipeCurve_100") w.session().set_wipe_sources("sdr", "sdr_graded");
        else if (label == "wipe203_Curve") w.session().set_wipe_sources("sdr_203", "sdr");
        else if (label.startsWith("wipe"))
            w.session().set_wipe_sources(label == "wipe203" ? "sdr_203" : "sdr_graded", "model");
        else w.session().set_show(show);
        pump(1500);   // the view parameters reach the viewer and a frame is presented
        struct GrabState { bool done = false; ViewerWindow::Grab g; };
        auto gs = std::make_shared<GrabState>();
        v->grab([gs](const ViewerWindow::Grab& g) { gs->g = g; gs->done = true; });
        wait_for([&] { return gs->done; }, 30000);
        QJsonObject o{{"grabbed", gs->done}};
        if (label.startsWith("wipe")) {
            o["wipe"] = v->view().wipe;
            o["sdr_nits"] = v->view().sdr_graded_nits;
            if (v->view().wipe < 0 || !v->view().sdr_as_graded ||
                v->view().sdr_graded_nits != (label.contains("203") && label != "wipe100_after203" ? 203.0f : 100.0f))
                return fail("wipe source white does not match its selection");
        }
        if (!v->isExposed() || !w.isVisible() || w.presented_index() != a.frame) return fail("viewer or frame lost");
        if (gs->done && gs->g.width > 0 && gs->g.height > 0) {
            const auto& g = gs->g;
            const auto expected = std::size_t(g.width) * g.height * (g.format == "RGBA16F" ? 8 : 4);
            if (g.bytes.size() < expected) return fail("incomplete viewer readback");
            QImage img;
            if (g.format == "RGBA8") img = QImage(g.bytes.data(), g.width, g.height, g.width * 4, QImage::Format_RGBA8888).copy();
            else if (g.format == "BGRA8") img = QImage(g.bytes.data(), g.width, g.height, g.width * 4, QImage::Format_ARGB32).copy();
            else if (g.format == "RGBA16F") img = QImage(g.bytes.data(), g.width, g.height, g.width * 8, QImage::Format_RGBA16FPx4).copy();
            else if (g.format == "RGB10A2") img = QImage(g.bytes.data(), g.width, g.height, g.width * 4, QImage::Format_A2BGR30_Premultiplied).copy();
            img = img.convertToFormat(QImage::Format_RGB888);
            const QString file = QDir(a.out).filePath(QStringLiteral("view_%1.png").arg(QString::fromLatin1(show)));
            o["file"] = file;
            o["format"] = QString::fromStdString(g.format);
            o["size"] = QStringLiteral("%1x%2").arg(g.width).arg(g.height);
            o["saved"] = img.save(file);
            std::vector<int> luma;   // what was drawn, in 8-bit display codes (Rec.709 weights)
            luma.reserve(std::size_t(img.width()) * img.height() / 16);
            double sum = 0;
            for (int y = 0; y < img.height(); y += 4) {
                const auto* row = img.constScanLine(y);
                for (int x = 0; x < img.width(); x += 4) {
                    const int l = int(0.2126 * row[3 * x] + 0.7152 * row[3 * x + 1] + 0.0722 * row[3 * x + 2] + 0.5);
                    luma.push_back(l);
                    sum += l;
                }
            }
            if (!luma.empty()) {
                std::sort(luma.begin(), luma.end());
                o["mean_code"] = sum / double(luma.size());
                o["p50_code"] = luma[luma.size() / 2];
                o["p99_code"] = luma[luma.size() * 99 / 100];
            }
            all = all && o["saved"].toBool();
        } else {
            all = false;
        }
        report[QString::fromLatin1(show)] = o;
        std::printf("  %-11s %s\n", show, o["saved"].toBool() ? "saved" : "FAIL");
        std::fflush(stdout);
    }
    w.session().set_show("model");
    if (target && v->screen() != target) return fail("viewer did not reach requested display");
    if (v->screen()) {
        report["screen"] = v->screen()->model();
        report["refresh_hz"] = v->screen()->refreshRate();
    }
    report["backend"] = QString::fromStdString(v->status().backend);
    report["peak_nits"] = v->status().target.peak_nits;
    report["swapchain"] = QString::fromStdString(v->status().swapchain);
    return finish();
#endif
}

}  // namespace rudra::app
