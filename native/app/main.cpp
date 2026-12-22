// RUDRA: the Qt application.
//
// The window is app/main_window.cpp: the Studio's menubar and actions
// (engine/actions, Phase 3 step 2) around the QRhi viewer (render/, ADR-010)
// and the frame engine. Its look is app/theme.cpp, from ui/theme.css (step 1).
//
//   RUDRA [package [still-or-folder]]   no package: the first-run check once, then the last or picked one
//   RUDRA --theme-check out.json      the fonts, weights and style as resolved here
//   RUDRA --grab out.png [...]        the window as drawn, then quit
//   RUDRA --tab grade|deliver ...     open on that inspector tab
//   RUDRA --splash-grab out.png       the start screen (splash.hpp), rendered at 2x, then quit
//   RUDRA --workflow-check report.json (--analytic | --package P) --frames DIR [--backend libtorch/cuda] [--out DIR] [--movie CLIP] [--timeout-ms N]
//                                     the Studio workflow, scripted, in this window (Phase 3 step 12)
//   RUDRA --headroom-check report.json --movie CLIP [--timeout-ms N]
//   RUDRA --preset-check report.json --movie CLIP --out DIR [--timeout-ms N]   (1.5 Step 18: the Deliver presets)
//   RUDRA --view-check report.json --movie CLIP --out DIR [--frame N]          (1.5 Step 18: SDR as graded, viewer PNGs)
//                                     the experimental headroom preview, end to end (developer acceptance, Windows)

#include <QApplication>
#include <QDir>
#include <QFile>
#include <QLockFile>
#include <QPixmap>
#include <QScrollArea>
#include <QScrollBar>
#include <QPainter>
#ifdef RUDRA_APP_VIEWER
#include "rudra/render/viewer_window.hpp"
#endif
#include <QSettings>
#include <QStandardPaths>
#include <QSysInfo>
#include <QTimer>
#include <QPushButton>
#include <QLabel>
#include <QElapsedTimer>

#include <algorithm>
#include <memory>

#include "genfill_job.hpp"
#include "main_window.hpp"
#include "live_scan.hpp"
#include "pixel_scan.hpp"
#include "splash.hpp"
#include "startup.hpp"
#include "rudra/platform/tools.hpp"
#include "headroom_check.hpp"
#include "preset_check.hpp"
#include "workflow_check.hpp"
#include "theme.hpp"

int main(int argc, char** argv) {
    // Before QApplication, which reads them to pick its platform plugin: a
    // packaged RUDRA ignores Qt settings other software left in the
    // environment (startup.hpp).
    const std::vector<std::string> ignored_env =
        rudra::app::ignore_foreign_qt_environment(rudra::app::shipped_platforms_dir(rudra::app::executable_dir()));
    QApplication app(argc, argv);
    rudra::app::keep_c_numbers();   // before anything formats or parses a number (startup.hpp)
    QApplication::setApplicationName("RUDRA Studio Preview");
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope,
                       QCoreApplication::applicationDirPath() + "/PreviewSettings");
    QApplication::setOrganizationName("FXTD Studios Preview");
    QSettings preview;
    if (!preview.contains("preview/initialized")) {
        preview.setValue("preview/initialized", true);
        preview.setValue("firstRun/done", true);
        preview.setValue("window/workspace", "full");
        preview.setValue("window/scopes", true);
        preview.setValue("ui/splash", false);
        preview.setValue("updates/auto", false);
    }
#ifdef RUDRA_VERSION_LABEL
    QApplication::setApplicationVersion(QStringLiteral(RUDRA_VERSION_LABEL));
#endif
    // The log file, so a failure leaves a record: on Windows
    // %LOCALAPPDATA%\FXTD Studios\RUDRA\logs\rudra.log, on macOS
    // ~/Library/Application Support/FXTD Studios/RUDRA/logs/rudra.log.
    const QString log_file = rudra::app::install_app_log(
        QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + QStringLiteral("/logs"));
    if (!log_file.isEmpty()) {
        rudra::app::app_log_line(QStringLiteral("RUDRA %1 started on %2, Qt %3; arguments: %4")
                                     .arg(QApplication::applicationVersion(), QSysInfo::prettyProductName(),
                                          QString::fromLatin1(qVersion()), QApplication::arguments().join(' ')));
    }
    for (const auto& line : ignored_env) rudra::app::app_log_line(QString::fromStdString(line));
    // The package's own ffmpeg and ffprobe, first on the PATH (platform/tools.hpp).
    const auto tools = rudra::use_bundled_tools(rudra::executable_dir());
    const QString tools_line = tools ? "ffmpeg: " + QDir::toNativeSeparators(QString::fromStdString(tools->string()))
                                     : QStringLiteral("ffmpeg: from the PATH");
    rudra::app::app_log_line(tools_line);
    const rudra::app::ThemeReport theme = rudra::app::apply_theme(app);
    // RUDRA --theme-check out.json: the look as this machine resolves it
    // (fonts, weights, style), for CI and the gates; exit 1 on a problem.
    const QStringList args = QApplication::arguments();
    if (const qsizetype i = args.indexOf("--theme-check"); i >= 0) {
        QFile f(i + 1 < args.size() ? args[i + 1] : QString("theme-check.json"));
        if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) f.write(rudra::app::theme_report_json(theme));
        return theme.ok() ? 0 : 1;
    }
    // RUDRA --splash-grab out.png: the start screen as drawn (2x), for the review.
    if (const qsizetype i = args.indexOf("--splash-grab"); i >= 0) {
        rudra::app::Splash s;
        s.set_status(QStringLiteral("Loading the learned ACES 2.0 engine"));
        s.set_progress(0.62);
        s.settle();
        QPixmap pm(QSize(rudra::app::Splash::kWidth, rudra::app::Splash::kHeight) * 2);
        pm.setDevicePixelRatio(2.0);
        pm.fill(Qt::transparent);
        s.render(&pm, QPoint(), QRegion(), QWidget::DrawChildren);
        return pm.save(i + 1 < args.size() ? args[i + 1] : QString("rudra-splash.png")) ? 0 : 1;
    }
    // RUDRA --grab out.png [package [source]]: the window as drawn, for the
    // side-by-side review against the Studio and the Pro-direction boards.
    QString grab_to;
    QStringList rest = args.mid(1);
    if (const qsizetype i = rest.indexOf("--grab"); i >= 0) {
        grab_to = i + 1 < rest.size() ? rest[i + 1] : QString("rudra-window.png");
        rest.remove(i, std::min<qsizetype>(2, rest.size() - i));
    }
    // The scripted workflow: a window of its own settings, shown, driven, closed.
    if (const qsizetype i = args.indexOf("--workflow-check"); i >= 0) {
        auto value = [&](const char* flag, const QString& fallback = {}) {
            const qsizetype k = args.indexOf(flag);
            return k >= 0 && k + 1 < args.size() ? args[k + 1] : fallback;
        };
        rudra::app::WorkflowArgs wa;
        wa.report = i + 1 < args.size() ? args[i + 1] : QString("rudra-workflow.json");
        wa.package = value("--package");
        wa.frames = value("--frames");
        wa.backend = value("--backend");
        wa.out = value("--out", QDir::temp().filePath("rudra-workflow-masters"));
        wa.movie = value("--movie");
        wa.analytic = args.contains("--analytic");
        wa.timeout_ms = value("--timeout-ms", "120000").toInt();
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, QDir::temp().filePath("rudra-workflow-settings"));
        QSettings().clear();
        QSettings().setValue("firstRun/done", true);
        rudra::app::MainWindow w;
        w.show();
        return rudra::app::run_workflow_check(w, wa);
    }
    // Developer acceptance of the experimental headroom preview (E1): the only
    // entry point that opts a window into the capability; not a user setting.
    if (const qsizetype i = args.indexOf("--headroom-check"); i >= 0) {
        auto value = [&](const char* flag, const QString& fallback = {}) {
            const qsizetype k = args.indexOf(flag);
            return k >= 0 && k + 1 < args.size() ? args[k + 1] : fallback;
        };
        rudra::app::HeadroomCheckArgs ha;
        ha.report = i + 1 < args.size() ? args[i + 1] : QString("rudra-headroom.json");
        ha.movie = value("--movie");
        ha.timeout_ms = value("--timeout-ms", "120000").toInt();
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, QDir::temp().filePath("rudra-headroom-settings"));
        QSettings().clear();
        QSettings().setValue("firstRun/done", true);
        rudra::app::MainWindow w(true, true);
        w.show();
        return rudra::app::run_headroom_check(w, ha);
    }
    // 1.5 Step 18 (3 Dec 2026): the viewer's pixels for "SDR as graded (100 nits)", saved as PNG (developer acceptance).
    if (const qsizetype i = args.indexOf("--view-check"); i >= 0) {
        auto value = [&](const char* flag, const QString& fallback = {}) {
            const qsizetype k = args.indexOf(flag);
            return k >= 0 && k + 1 < args.size() ? args[k + 1] : fallback;
        };
        rudra::app::ViewCheckArgs va;
        va.report = i + 1 < args.size() ? args[i + 1] : QString("rudra-view.json");
        va.movie = value("--movie");
        va.out = value("--out");
        bool valid_frame = false;
        va.frame = value("--frame", "48").toInt(&valid_frame);
        if (!valid_frame || va.frame < 0) return 1;
        va.playback = args.contains("--playback-check");
        // Keep the diagnostic on its exact input. An automatic clean can replace the shot mid-play.
        if (va.playback || args.contains("--no-compression-check") || qEnvironmentVariableIsSet("RUDRA_NO_COMPRESSION_CHECK"))
            rudra::app::set_auto_clean_for_tests(false);
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, QDir::temp().filePath("rudra-view-settings"));
        QSettings().clear();
        QSettings().setValue("firstRun/done", true);
        rudra::app::MainWindow w;
        w.apply_studio_style();
        w.set_workspace("full");
        w.show();
        return rudra::app::run_view_check(w, va);
    }
    // 1.5 Step 18 (3 Dec 2026): the Deliver presets rendered from the real window (developer acceptance).
    if (const qsizetype i = args.indexOf("--preset-check"); i >= 0) {
        auto value = [&](const char* flag, const QString& fallback = {}) {
            const qsizetype k = args.indexOf(flag);
            return k >= 0 && k + 1 < args.size() ? args[k + 1] : fallback;
        };
        rudra::app::PresetCheckArgs pa;
        pa.report = i + 1 < args.size() ? args[i + 1] : QString("rudra-presets.json");
        pa.movie = value("--movie");
        pa.out = value("--out");
        pa.timeout_ms = value("--timeout-ms", "1800000").toInt();
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, QDir::temp().filePath("rudra-preset-settings"));
        QSettings().clear();
        QSettings().setValue("firstRun/done", true);
        rudra::app::MainWindow w;
        w.show();
        return rudra::app::run_preset_check(w, pa);
    }
    // --grab-delay ms: time for a model and a frame to arrive (default 800).
    int grab_delay = 800;
    if (const qsizetype i = rest.indexOf("--grab-delay"); i >= 0 && i + 1 < rest.size()) {
        grab_delay = rest[i + 1].toInt();
        rest.remove(i, 2);
    }
    // 6 Dec 2026 (Ahmed): --no-compression-check, or RUDRA_NO_COMPRESSION_CHECK=1, opens shots without the automatic
    // compression check and clean (Clean skies' check on open). For this run only; Check compression still works by hand.
    if (const qsizetype i = rest.indexOf("--no-compression-check"); i >= 0 || qEnvironmentVariableIsSet("RUDRA_NO_COMPRESSION_CHECK")) {
        rudra::app::set_auto_clean_for_tests(false);
        if (i >= 0) rest.remove(i);
    }
    // 1.5 final (6 Dec 2026): --setting key=value (repeatable) sets a setting before the window is made, for the
    // review grabs (an open fold, a remembered choice). Values true / false are booleans.
    for (qsizetype i = rest.indexOf("--setting"); i >= 0 && i + 1 < rest.size(); i = rest.indexOf("--setting")) {
        const QString kv = rest[i + 1];
        const qsizetype eq = kv.indexOf('=');
        if (eq > 0) {
            const QString k = kv.left(eq), v = kv.mid(eq + 1);
            if (v == "true" || v == "false") QSettings().setValue(k, v == "true");
            else QSettings().setValue(k, v);
        }
        rest.remove(i, 2);
    }
    // --dialog welcome|export|models: grab that sheet instead of the window (the reviews).
    QString dialog;
    if (const qsizetype i = rest.indexOf("--dialog"); i >= 0 && i + 1 < rest.size()) {
        dialog = rest[i + 1];
        rest.remove(i, 2);
    }
    // The start screen while the window is made (splash.hpp); not for grabs, and
    // off with ui/splash = false.
    std::unique_ptr<rudra::app::Splash> splash;
    if (grab_to.isEmpty() && QSettings().value("ui/splash", true).toBool()) {
        splash = std::make_unique<rudra::app::Splash>();
        splash->show();
        splash->set_status(QStringLiteral("Starting"));
        splash->set_progress(0.12);
    }
    auto step = [&splash](const QString& what, double at) {
        if (splash) {
            splash->set_status(what);
            splash->set_progress(at);
        }
    };
    // Keep super-whites, turned on once (Reconstruct menu): the window opens
    // with headroom support so its projects reopen.
    step(QStringLiteral("Preparing the viewer"), 0.3);
    rudra::app::MainWindow w(true, QSettings().value("experimental/superWhites", false).toBool());
    step(QStringLiteral("Restoring your workspace"), 0.6);
    for (const auto& line : ignored_env) w.log(QString::fromStdString(line));
    if (!log_file.isEmpty()) w.log("log file: " + QDir::toNativeSeparators(log_file));
    {   // A new user starts in Simple (29 Oct 2026): Look, Check, Deliver. Full is one click away.
        QSettings st;
        if (!st.contains("window/workspace") && !st.value("firstRun/done", false).toBool())
            st.setValue("window/workspace", "simple");
    }
    w.use_merged_title_bar();   // Windows: one dark bar instead of the caption, the menu row and the toolbar
    w.restore_settings();   // the window, rails, tab, container and Render fields of the last run
    // 1.5 row 60 (8 Dec 2026): the start no longer turns the v4 region fill on where its LoRA is found and says
    // "switches to v3": v3 is retired and the region fill (v5) is the one AI fill whatever is installed.
    w.apply_studio_style();
    w.open_compare_view();  // SDR | RUDRA wipe at 1 000 nits; a project below sets its own peak
    // 12 Nov 2026: the technical readouts are off until asked for (View > Technical details)
    w.set_details(QSettings().value("ui/details", false).toBool());
    if (const qsizetype t = rest.indexOf("--tab"); t >= 0 && t + 1 < rest.size()) {   // for the review grabs
        w.show_tab(rest[t + 1]);
        rest.remove(t, 2);
    }
    // 1.5 UI review (3 Dec 2026): --workspace full|simple, --size WxH and --source PATH (a shot without a package)
    if (const qsizetype t = rest.indexOf("--workspace"); t >= 0 && t + 1 < rest.size()) {
        w.set_workspace(rest[t + 1]);
        rest.remove(t, 2);
    }
    QString grab_source;
    if (const qsizetype t = rest.indexOf("--source"); t >= 0 && t + 1 < rest.size()) {
        grab_source = rest[t + 1];
        rest.remove(t, 2);
    }
    if (const qsizetype t = rest.indexOf("--size"); t >= 0 && t + 1 < rest.size()) {
        const QStringList wh = rest[t + 1].split('x');
        if (wh.size() == 2) {
            w.setWindowState(Qt::WindowNoState);
            w.resize(wh[0].toInt(), wh[1].toInt());
        }
        rest.remove(t, 2);
    }
    step(QStringLiteral("Loading the model"), 0.8);
    w.show();
    // A package named on the command line, else the bare start: the first-run
    // check once, then the package used last or the catalog's pick (step 10).
    // A project on the command line (a double-clicked .rudra) opens after the
    // bare start, with its own model.
    const bool project_arg = rest.size() > 0 && rest[0].endsWith(".rudra", Qt::CaseInsensitive);
    if (project_arg) {
        w.open_project(std::filesystem::path(rest[0].toStdU16String()));
        if (!w.loading_model() && w.model_package().empty()) w.boot();   // its model is missing: the usual one
        w.open_compare_view();   // 1.2.6: a project opens on the same SDR | RUDRA (HDR 1000) wipe
    } else if (rest.size() > 0) {
        w.open_package(rest[0]);
    } else {
        w.boot();
    }
    if (!project_arg && rest.size() > 1) w.open_source(rest[1]);
    // 1.5 final: the pixel check grabs show the check itself, not the automatic clean Clean skies starts on open.
    if (dialog.startsWith("pixelscan") && !dialog.startsWith("pixelscan-auto")) rudra::app::set_auto_clean_for_tests(false);
    // 1.5 final (board A): the live check. livescan: part way in real time; livescan-done: run as fast as it can to
    // the end; livescan-pause: paused part way. The pixelscan grabs keep the one-frame check.
    if (dialog.startsWith("livescan")) rudra::app::set_auto_clean_for_tests(false);
    if (dialog.startsWith("pixelscan")) QSettings().setValue(QStringLiteral("pixelScan/live"), false);
    if (dialog.startsWith("livescan")) QSettings().setValue(QStringLiteral("pixelScan/live"), true);
    if (!grab_source.isEmpty()) w.open_source(grab_source);
    // The learned ACES 2.0 model loads in the background (Deliver > Learned ACES 2.0 master…).
    if (grab_to.isEmpty() || dialog=="fullCheck") w.preload_aces_engine();
    if (splash) {
        step(QStringLiteral("Ready"), 1.0);
        splash->finish(&w);
    }
    // The session is autosaved; the one the last run left is offered by File >
    // Reopen last session. One running RUDRA owns the autosave: a second one
    // (a .rudra double-clicked while the first is open) does without.
    const QString autosave_dir = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + "/autosave";
    QDir().mkpath(autosave_dir);
    QLockFile autosave_lock(autosave_dir + "/autosave.lock");
    if (grab_to.isEmpty()) {
        if (autosave_lock.tryLock(0))
            w.set_autosave_path(std::filesystem::path((autosave_dir + "/last-session.rudra").toStdU16String()));
        else
            w.log("another RUDRA is running and keeps the autosave; this window does not autosave");
        // Once a day at most; Help > Check for updates any time.
        w.maybe_check_for_updates();
        // The five steps once, after the first-run check has been through
        // (the check shows them itself when it closes).
        // 1.2.5: Check this computer opens by itself after an update, or when something needs it.
        if (QSettings().value("firstRun/done", false).toBool()) {
            w.maybe_open_system_check();
            w.show_getting_started_once();
        }
    }
    if (!grab_to.isEmpty()) {
        QTimer::singleShot(grab_delay, &w, [&w, grab_to, dialog] {
#ifdef RUDRA_APP_VIEWER
            if (dialog.startsWith("studio-") && w.viewer()) {
                auto* v = w.viewer();
                auto* host = w.findChild<QWidget*>("viewerHost");
                if (!host || !host->isVisible()) { QApplication::exit(7); return; }
                const auto group = dialog.mid(7);
                if (group=="range") {
                    auto region=w.session().grade.region;
                    region.enabled=true;
                    region.band=true;
                    w.session().region_input(region);
                    QTimer::singleShot(200,&w,[&w]{
                        auto* area=w.findChild<QScrollArea*>("railscroll");
                        auto* box=w.findChild<QWidget*>("regionBox");
                        if(area && box) area->verticalScrollBar()->setValue(box->mapTo(area->widget(),QPoint()).y()-58);
                    });
                } else if (group!="view") {
                    auto* seg=w.findChild<QWidget*>(group=="Destination" || group=="Options" ? "studioDelivery" : "previewTools");
                    bool hit=false;
                    if (seg) for (auto* b:seg->findChildren<QPushButton*>())
                        if (b->text()==group && b->isVisible()) { b->click(); hit=b->isChecked(); break; }
                    if (!hit) { QApplication::exit(8); return; }
                }
                QTimer::singleShot(11000,&w,[]{ QApplication::exit(9); });
                QTimer::singleShot(500,&w,[&w,v,host,grab_to]{
                    v->grab([&w,host,grab_to](const rudra::ViewerWindow::Grab& g) {
                        if (g.width<1 || g.height<1 || g.bytes.size()!=size_t(g.width)*g.height*4 ||
                            (g.format!="RGBA8" && g.format!="BGRA8")) { QApplication::exit(10); return; }
                        const QImage frame=QImage(g.bytes.data(),g.width,g.height,
                            g.format=="RGBA8" ? QImage::Format_RGBX8888 : QImage::Format_RGB32).copy();
                        QTimer::singleShot(0,&w,[&w,host,grab_to,frame] {
                            auto window=w.grab();
                            QPainter paint(&window);
                            paint.drawImage(QRect(host->mapTo(&w,QPoint()),host->size()),frame);
                            paint.end();
                            QApplication::exit(window.save(grab_to) ? 0 : 11);
                        });
                    });
                });
                return;
            }
#endif
            if (dialog=="fullCheck") {
                w.set_picture_only(true);
                QTimer::singleShot(850,&w,[&w,grab_to]{
                    int code=0;
                    for (auto id : {"float_look", "float_ai", "widgetRail"})
                        if (auto* panel=w.findChild<QWidget*>(id); panel && panel->isVisible())
                            panel->grab().save(grab_to+"."+id+".png");
                    auto* hud=w.findChild<QWidget*>("playbackHud");
                    auto* view=w.findChild<QWidget*>("viewerHost");
                    if(!hud || !hud->isVisible()) code|=1;
                    else hud->grab().save(grab_to);
                    QFile f(grab_to+".txt"); f.open(QIODevice::WriteOnly);
                    for(auto id:{"toolbar","viewerTools","studioViewerHeader","viewerPillRow","compareBar","transport","railRight","railLeft","pipe","viewerHost","playbackHud"}) {
                        if(auto* v=w.findChild<QWidget*>(id);v && v->isVisible()) {
                            f.write(QString("%1 %2 x %3\n").arg(id).arg(v->width()).arg(v->height()).toUtf8());
                            if(v!=view && v!=hud) code|=2;
                        }
                    }
                    f.write(QString("Window %1 x %2\n").arg(w.width()).arg(w.height()).toUtf8());
                    if(!view || view->size()!=w.size()) code|=4;
                    if(hud) hud->findChild<QPushButton*>("hudNext")->click();
                    QTimer::singleShot(3000,&w,[&w,hud,code]() mutable {
                        if(hud && hud->isVisible()) code|=8;
                        if(w.current_index()!=1) code|=16;
                        w.set_picture_only(false);
                        QTimer::singleShot(450,&w,[&w,code]{
                            QApplication::exit(code | (w.findChild<QWidget*>("transport")->isVisible()?0:32));
                        });
                    });
                });
                return;
            }
            if (dialog=="studioCheck") {
                auto click=[&](const char* id, const char* text) {
                    auto* seg=w.findChild<QWidget*>(id);
                    if (!seg) return false;
                    for (auto* b:seg->findChildren<QPushButton*>())
                        if (b->text()==text && b->isVisible()) {
                            b->click();
                            return b->isChecked();
                        }
                    return false;
                };
                auto visible=[&](const char* id) {
                    auto* item=w.findChild<QWidget*>(id);
                    return item && item->isVisible();
                };
                bool ok=click("previewTools","Repair") && visible("recHealthCard")
                    && click("previewTools","Glass") && visible("recReflectionCard")
                    && click("previewTools","Source") && visible("recSourceCard")
                    && click("previewTools","Light") && visible("recReconCard");
                int code=ok && visible("previewTools") && visible("studioScopes") ? 0 : 1;
                if (!visible("btnNext") || !visible("timelineZoom")) code+=8;
                if (w.presented_index()<0) code+=16;
                QTimer::singleShot(1400,&w,[&w,grab_to,code] {
                    w.grab().save(grab_to);
                    QApplication::exit(code);
                });
                return;
            }
            // 1.5 final: the dead pixel page once the finder is done (deadpixels), or with the fix on (deadpixels-fixed);
            // the pixel check after a clean, Before | After (pixelscan-clean). Each waits up to two minutes.
            // pixelscan-auto-during: Check compression while the automatic clean runs; pixelscan-auto-after: once the
            // cleaned copy is the shot (the original's frame and the copy's, Before | After).
            if (dialog.startsWith("pixelscan-auto")) {
                const bool after = dialog.endsWith("after");
                auto* poll = new QTimer(&w);
                auto started = std::make_shared<QElapsedTimer>();
                started->start();
                QObject::connect(poll, &QTimer::timeout, &w, [&w, poll, started, grab_to, after] {
                    auto* line = w.findChild<QLabel*>("sourceCompressionStatus");
                    const QString said = line ? line->text() : QString();
                    const bool ready = after ? said.startsWith("Cleaned") : said.contains("cleaning");
                    if (!ready && started->elapsed() < 150000) return;
                    poll->stop();
                    QTimer::singleShot(after ? 1500 : 0, &w, [&w, grab_to] {
                        w.check_compression_visual();
                        QTimer::singleShot(800, &w, [&w, grab_to] {
                            w.grab().save(grab_to);
                            QApplication::exit(0);
                        });
                    });
                });
                poll->start(200);
                return;
            }
            if (dialog.startsWith("deadpixels") || dialog == "pixelscan-clean") {
                if (dialog == "pixelscan-clean") {
                    w.check_compression_visual();
                    if (auto* go = w.findChild<QPushButton*>("scanGo")) go->click();
                } else {
                    w.open_dead_pixels();
                }
                auto* poll = new QTimer(&w);
                auto started = std::make_shared<QElapsedTimer>();
                started->start();
                QObject::connect(poll, &QTimer::timeout, &w, [&w, poll, started, grab_to, dialog] {
                    bool ready = false;
                    if (dialog == "pixelscan-clean") {
                        auto* v = static_cast<rudra::app::PixelScanView*>(w.findChild<QWidget*>("pixelScan"));
                        ready = v && v->comparing();
                    } else {
                        auto* fix = w.findChild<QPushButton*>("deadFix");
                        auto* head = w.findChild<QLabel*>("deadHead");
                        ready = head && !head->text().startsWith("Reading");
                        if (ready && dialog.endsWith("-fixed") && fix && fix->isVisible() && !w.dead_pixel_fix_on()) {
                            fix->click();
                            ready = false;
                        }
                    }
                    if (!ready && started->elapsed() < 120000) return;
                    poll->stop();
                    QTimer::singleShot(600, &w, [&w, grab_to] {
                        w.grab().save(grab_to);
                        QApplication::exit(0);
                    });
                });
                poll->start(250);
                return;
            }
            if (dialog.startsWith("livescan")) {
                auto* v = static_cast<rudra::app::LiveScanView*>(w.findChild<QWidget*>("liveScan"));
                if (v) v->set_fast(dialog.endsWith("-done"));
                w.check_compression_visual();
                if (v && dialog.endsWith("-done")) v->wait_done(600000);
                const int wait = dialog.endsWith("-done") ? 300 : 6000;
                QTimer::singleShot(wait, &w, [&w, grab_to, v, dialog] {
                    if (v && dialog.endsWith("-pause")) v->set_paused(true);
                    QTimer::singleShot(50, &w, [&w, grab_to] {
                        w.grab().save(grab_to);
                        QApplication::exit(0);
                    });
                });
                return;
            }
            if (dialog.startsWith("pixelscan")) {   // 1.5: the pixel check, part way (pixelscan) or done (pixelscan-done)
                w.check_compression_visual();
                auto* v = static_cast<rudra::app::PixelScanView*>(w.findChild<QWidget*>("pixelScan"));
                if (v && dialog.endsWith("-done")) v->finish_now();
                if (v && dialog.endsWith("-hidden")) v->set_inspector_shown(false);
                QTimer::singleShot(dialog.endsWith("-done") ? 300 : 3200, &w, [&w, grab_to] {
                    w.grab().save(grab_to);
                    QApplication::exit(0);
                });
                return;
            }
            if (!dialog.isEmpty()) {
                if (dialog == "welcome") w.open_first_run();
                else if (dialog == "export") w.open_export_sheet();
                else w.open_model_manager();
                QTimer::singleShot(400, &w, [&w, grab_to, dialog] {
                    const char* id = dialog == "welcome" ? "firstRun" : dialog == "export" ? "exportSheet" : "modelManager";
                    if (auto* d = w.findChild<QWidget*>(id)) d->grab().save(grab_to);
                    QApplication::exit(0);
                });
                return;
            }
            w.grab().save(grab_to);
            QApplication::exit(0);
        });
    }
    return QApplication::exec();
}
